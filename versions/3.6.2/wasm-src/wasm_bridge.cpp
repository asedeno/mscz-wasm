//=============================================================================
//  Clean-room JavaScript <-> MuseScore Score Bridge for WebAssembly
//  SPDX-License-Identifier: GPL-2.0-only
//  Copyright (c) 2026 Alejandro R. Sedeño and contributors
//  Licensed under the GNU General Public License version 2.0 only.
//=============================================================================

#include "musescore.h"
#include "palette/palettewidget.h"
#include "preferences.h"
#include "scoretab.h"
#include "scoreview.h"
#include "seq.h"
#include "shortcut.h"
#include "inspector/inspector.h"
#include "mixer/mixer.h"
#include "navigator.h"
#include "pianotools.h"
#include "selectionwindow.h"
#include "timeline.h"
#include "workspace.h"
#include "audio/midi/msynthesizer.h"
#include "audio/midi/synthesizer.h"
#include "libmscore/excerpt.h"
#include "libmscore/measure.h"
#include "libmscore/page.h"
#include "libmscore/part.h"
#include "libmscore/score.h"
#include "thirdparty/qzip/qzipreader_p.h"

#include <QAbstractEventDispatcher>
#include <QAction>
#include <QApplication>
#include <QBuffer>
#include <QCoreApplication>
#include <QDir>
#include <QDockWidget>
#include <QDomDocument>
#include <QEvent>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMetaEnum>
#include <QPalette>
#include <QStyle>
#include <QTimer>
#include <QToolBar>

#include <emscripten.h>

namespace Ms {

namespace {

enum HostOp {
      OpNone = 0,
      OpGetScoreInfo = 1,
      OpLoadMscz = 2,
      OpSaveMscz = 3,
      OpSwitchPart = 4,
      OpTriggerAction = 5,
      OpExportSvg = 6,
      OpLoadSoundFont = 7,
      OpLoadShortcuts = 8,
      OpSaveShortcuts = 9,
      OpResetShortcuts = 10,
      OpGetShortcut = 11,
      OpLoadPalette = 12,
      OpGetPalettes = 13,
      OpLoadWorkspace = 14,
      OpSwitchWorkspace = 15,
      OpSetTheme = 16,
      OpSavePalette = 17,
      OpGetPaletteLayout = 18,
      OpSetPaletteLayout = 19,
      OpGetUiLayout = 20,
      OpSetUiLayout = 21
      };

EM_JS(void, ms3_js_init_api, (), {
      if (typeof window === 'undefined' || window.ms3) return;

      window.__ms3Queue = [];
      window.__ms3Resolvers = {};
      window.__ms3NextId = 1;
      window.__ms3Ready = false;
      window.__ms3ReadyWaiters = [];

      window.__ms3Download = function(bytes, filename, mime) {
            if (typeof document === 'undefined' || !bytes || !bytes.length) return;
            const blob = new Blob([bytes], { type: mime || 'application/octet-stream' });
            const a = document.createElement('a');
            a.href = URL.createObjectURL(blob);
            a.download = filename || 'download';
            a.click();
            setTimeout(() => URL.revokeObjectURL(a.href), 5000);
      };

      function wakeQtLoop() {
            if (window.__qcanvas2dPushEvent) {
                  window.__qcanvas2dPushEvent({ t: 9 });
            } else if (window.__qcanvas2dWake) {
                  const w = window.__qcanvas2dWake;
                  window.__qcanvas2dWake = null;
                  w();
            }
      }

      function enqueueOp(op, strArg = "", intArg = 0, bytes = null) {
            return new Promise((resolve, reject) => {
                  const id = window.__ms3NextId++;
                  const u8 = bytes ? ((bytes instanceof Uint8Array) ? bytes : new Uint8Array(bytes)) : null;
                  window.__ms3Resolvers[id] = { resolve, reject };
                  window.__ms3Queue.push({ id, op, strArg: strArg || "", intArg: intArg | 0, bytes: u8 });
                  wakeQtLoop();
            });
      }

      function toBytes(input) {
            if (!input) return null;
            if (typeof input === 'string') return new TextEncoder().encode(input);
            return (input instanceof Uint8Array) ? input : new Uint8Array(input);
      }

      function jsonBytes(val) {
            return toBytes(typeof val === 'string' ? val : JSON.stringify(val || {}));
      }

      window.ms3 = {
            isReady: () => !!window.__ms3Ready,
            waitUntilReady() {
                  if (window.__ms3Ready) return Promise.resolve(true);
                  return new Promise((resolve) => { window.__ms3ReadyWaiters.push(resolve); wakeQtLoop(); });
            },
            getScoreInfo: () => enqueueOp(1),
            loadMscz: (bytes, filename) => enqueueOp(2, filename || "score.mscz", 0, toBytes(bytes)),
            saveMscz: () => enqueueOp(3),
            switchPart: (partIndex) => enqueueOp(4, "", partIndex | 0),
            triggerAction: (actionName) => enqueueOp(5, String(actionName || "")),
            exportSvg: (pageIndex) => enqueueOp(6, "", pageIndex | 0),
            loadSoundFont: (bytes, filename) => enqueueOp(7, filename || "MuseScore_General.sf3", 0, toBytes(bytes)),
            loadShortcuts: (xmlOrBytes) => enqueueOp(8, "shortcuts.xml", 0, toBytes(xmlOrBytes)),
            saveShortcuts: () => enqueueOp(9),
            resetShortcuts: () => enqueueOp(10),
            getShortcut: (actionName) => enqueueOp(11, String(actionName || "")),
            loadPalette: (bytes, filename) => enqueueOp(12, filename || "custom.mpal", 0, toBytes(bytes)),
            getPalettes: () => enqueueOp(13),
            loadWorkspace: (bytes, filename) => enqueueOp(14, filename || "Custom.workspace", 0, toBytes(bytes)),
            switchWorkspace: (workspaceName) => enqueueOp(15, String(workspaceName || "")),
            savePalette: (name) => enqueueOp(17, String(name || "")),
            getPaletteLayout: () => enqueueOp(18),
            setPaletteLayout: (layout) => enqueueOp(19, "", 0, jsonBytes(layout)),
            getUiLayout: () => enqueueOp(20),
            setUiLayout: (layout) => enqueueOp(21, "", 0, jsonBytes(layout)),
            setTheme(theme, custom) {
                  const t = String(theme || "").toLowerCase() === "dark" ? "dark" : "light";
                  let customBytes = null;
                  if (custom && typeof custom === "object") customBytes = toBytes(JSON.stringify(custom));
                  else if (typeof custom === "string" && custom.trim().length > 0) customBytes = toBytes(custom);
                  return enqueueOp(16, t, t === "dark" ? 1 : 0, customBytes);
            }
      };
});

EM_JS(void, ms3_js_notify_ready, (), {
      if (typeof window === 'undefined' || window.__ms3Ready) return;
      window.__ms3Ready = true;
      const waiters = window.__ms3ReadyWaiters || [];
      window.__ms3ReadyWaiters = [];
      for (const fn of waiters) {
            try { fn(true); } catch (e) { console.error(e); }
      }
      window.dispatchEvent(new CustomEvent('ms3-ready'));
});

EM_JS(int, ms3_js_peek_header, (int* outId, int* outOp, int* outIntArg, int* outByteLen, char* strBuf, int strCap), {
      if (typeof window === 'undefined' || !window.__ms3Queue || window.__ms3Queue.length === 0) return 0;
      const item = window.__ms3Queue[0];
      HEAP32[outId >> 2] = item.id | 0;
      HEAP32[outOp >> 2] = item.op | 0;
      HEAP32[outIntArg >> 2] = item.intArg | 0;
      HEAP32[outByteLen >> 2] = item.bytes ? item.bytes.byteLength : 0;

      const enc = new TextEncoder().encode(item.strArg || "");
      const n = Math.min(enc.length, strCap - 1);
      HEAPU8.set(enc.subarray(0, n), strBuf);
      HEAPU8[strBuf + n] = 0;
      return 1;
});

EM_JS(void, ms3_js_pop_bytes_into, (uchar* dstPtr, int maxLen), {
      if (typeof window === 'undefined' || !window.__ms3Queue || window.__ms3Queue.length === 0) return;
      const item = window.__ms3Queue.shift();
      if (item.bytes && dstPtr && maxLen > 0) {
            const n = Math.min(item.bytes.byteLength, maxLen);
            HEAPU8.set(item.bytes.subarray(0, n), dstPtr);
      }
});

EM_JS(void, ms3_js_resolve_json, (int id, const char* jsonUtf8), {
      if (typeof window === 'undefined') return;
      const entry = window.__ms3Resolvers && window.__ms3Resolvers[id];
      if (!entry) return;
      delete window.__ms3Resolvers[id];
      try { entry.resolve(JSON.parse(UTF8ToString(jsonUtf8))); } catch (err) { entry.reject(err); }
});

EM_JS(void, ms3_js_resolve_bytes, (int id, const uchar* ptr, int len, const char* filenameUtf8), {
      if (typeof window === 'undefined') return;
      const entry = window.__ms3Resolvers && window.__ms3Resolvers[id];
      if (!entry) return;
      delete window.__ms3Resolvers[id];
      const copy = new Uint8Array(len);
      if (len > 0 && ptr) copy.set(HEAPU8.subarray(ptr, ptr + len));
      entry.resolve({ ok: len > 0, filename: UTF8ToString(filenameUtf8), size: len, data: copy });
});

EM_JS(void, ms3_js_emit_json, (const char* cbName, const char* jsonUtf8), {
      if (typeof window === 'undefined' || !window.ms3) return;
      const fn = window.ms3[UTF8ToString(cbName)];
      if (typeof fn !== 'function') return;
      try { fn(JSON.parse(UTF8ToString(jsonUtf8))); } catch (e) { console.error(e); }
});

static void resolveJson(int id, const QJsonObject& obj)
      {
      const QByteArray json = QJsonDocument(obj).toJson(QJsonDocument::Compact);
      ms3_js_resolve_json(id, json.constData());
      }

static void resolveError(int id, const QString& err)
      {
      resolveJson(id, QJsonObject{{ QStringLiteral("ok"), false }, { QStringLiteral("error"), err }});
      }

static void resolveBytes(int id, const QByteArray& bytes, const QString& filename)
      {
      if (bytes.isEmpty()) {
            ms3_js_resolve_bytes(id, nullptr, 0, "");
            return;
            }
      const QByteArray fnUtf8 = filename.toUtf8();
      ms3_js_resolve_bytes(id, reinterpret_cast<const uchar*>(bytes.constData()), bytes.size(), fnUtf8.constData());
      }

static bool writeFileToDir(const QString& dir, const QString& rawName, const QString& fallback,
                           const QString& requiredExt, const QByteArray& data, QString& outPath)
      {
      QDir().mkpath(dir);
      QString clean = QFileInfo(rawName).fileName();
      if (clean.isEmpty() || clean == QLatin1String(".") || clean == QLatin1String(".."))
            clean = fallback;
      if (!requiredExt.isEmpty() && !clean.endsWith(requiredExt, Qt::CaseInsensitive))
            clean += requiredExt;
      outPath = dir + QLatin1Char('/') + clean;
      QFile out(outPath);
      if (!out.open(QIODevice::WriteOnly | QIODevice::Truncate))
            return false;
      const bool ok = (out.write(data) == data.size());
      out.close();
      return ok;
      }

static void flushGuiFrame()
      {
      QCoreApplication::sendPostedEvents();
      if (auto* disp = QAbstractEventDispatcher::instance())
            disp->flush();
      }

static int validateShortcutsXml(const QByteArray& xmlBytes)
      {
      QDomDocument doc;
      if (xmlBytes.isEmpty() || !doc.setContent(xmlBytes) || doc.documentElement().tagName() != QLatin1String("Shortcuts"))
            return -1;
      int scCount = 0;
      for (QDomElement el = doc.documentElement().firstChildElement(QStringLiteral("SC")); !el.isNull(); el = el.nextSiblingElement(QStringLiteral("SC")))
            ++scCount;
      return scCount;
      }

static bool validateWorkspaceArchive(const QString& archivePath)
      {
      MQZipReader zip(archivePath);
      if (!zip.exists())
            return false;
      QDomDocument cdoc;
      if (!cdoc.setContent(zip.fileData(QStringLiteral("META-INF/container.xml"))))
            return false;
      const QDomNodeList roots = cdoc.elementsByTagName(QStringLiteral("rootfile"));
      const QString rootFile = roots.isEmpty() ? QString() : roots.at(0).toElement().attribute(QStringLiteral("full-path"));
      if (rootFile.isEmpty())
            return false;
      QDomDocument wdoc;
      if (!wdoc.setContent(zip.fileData(rootFile)))
            return false;
      const QDomElement root = wdoc.documentElement();
      return root.tagName() == QLatin1String("museScore") && !root.firstChildElement(QStringLiteral("Workspace")).isNull();
      }

static QJsonArray workspaceNamesJson()
      {
      QJsonArray arr;
      for (Workspace* w : WorkspacesManager::visibleWorkspaces()) {
            if (w)
                  arr.append(w->name());
            }
      return arr;
      }

static QJsonObject activateWorkspace(Workspace* target, const QString& path = QString())
      {
      mscore->changeWorkspace(target);
      if (PaletteWidget* pw = mscore->getPaletteWidget())
            pw->rebuildPalettes();
      flushGuiFrame();
      QJsonObject res;
      res["ok"] = true;
      res["workspace"] = target->name();
      if (!path.isEmpty())
            res["path"] = path;
      res["workspaces"] = workspaceNamesJson();
      res["palettes"] = mscore->getPaletteWidget() ? mscore->getPaletteWidget()->paletteSummaryJson() : QJsonArray();
      return res;
      }

static QJsonObject buildScoreInfoJson()
      {
      QJsonObject root;
      root["ready"] = (mscore != nullptr && mscore->isVisible());
      root["soundFontLoaded"] = (synti != nullptr && synti->hasSoundFontsLoaded());
      root["playing"] = (seq != nullptr && seq->isPlaying());
      root["playFrame"] = (seq != nullptr && seq->score()) ? seq->getCurTick() : 0;
      root["workspace"] = WorkspacesManager::currentWorkspace() ? WorkspacesManager::currentWorkspace()->name() : QString();
      root["customShortcuts"] = Shortcut::customSource();
      if (!mscore) {
            root["hasScore"] = false;
            return root;
            }
      if (PaletteWidget* pw = mscore->getPaletteWidget()) {
            pw->ensurePopulated();
            root["paletteCount"] = pw->paletteCount();
            }

      Score* current = mscore->currentScore();
      if (!current) {
            root["hasScore"] = false;
            return root;
            }

      MasterScore* master = current->masterScore();
      root["hasScore"] = true;
      root["currentTitle"] = current->title();
      root["workTitle"] = master->metaTag("workTitle");
      root["isMaster"] = current->isMaster();
      root["dirty"] = !master->saved();
      root["state"] = int(mscore->state());
      root["noteEntryMode"] = (mscore->currentScoreView() && mscore->currentScoreView()->noteEntryMode());
      root["currentPages"] = current->pages().size();

      QJsonArray partsArr;
      const QList<Score*> allScores = master->scoreList();
      for (int i = 0; i < allScores.size(); ++i) {
            Score* s = allScores.at(i);
            if (s->pages().isEmpty()) {
                  s->setLayoutMode(LayoutMode::PAGE);
                  s->doLayout();
                  }
            int measureCount = 0;
            for (Measure* m = s->firstMeasure(); m; m = m->nextMeasure())
                  ++measureCount;

            QJsonObject p;
            p["index"] = i;
            p["title"] = s->isMaster() ? QStringLiteral("Full Score") : s->title();
            p["rawTitle"] = s->title();
            p["isMaster"] = s->isMaster();
            p["active"] = (s == current);
            p["pages"] = s->pages().size();
            p["measures"] = measureCount;
            p["staves"] = s->nstaves();
            partsArr.append(p);
            }
      root["parts"] = partsArr;
      return root;
      }

static void syncTabShortcutsIfNeeded()
      {
      if (!mscore || mscore->state() != STATE_NOTE_ENTRY_STAFF_TAB)
            return;
      static const char* const kTabSwapped[] = {
            "note-longa", "note-breve", "pad-note-1", "pad-note-2", "pad-note-4",
            "pad-note-8", "pad-note-16", "pad-note-32", "pad-note-64", "pad-note-128",
            "pad-note-256", "pad-note-512", "pad-note-1024", "pad-rest", "rest"
            };
      for (const char* name : kTabSwapped) {
            QAction* act = getAction(name);
            const Shortcut* srt = Shortcut::getShortcut((QByteArray(name) + "-TAB").constData());
            if (act && srt)
                  act->setShortcuts(srt->keys());
            }
      }

struct DockDesc {
      const char* jsonKey;
      const char* actionName;
      bool defaultVisible;
      QWidget* (*widget)();
      };

static const DockDesc kDocks[] = {
      { "showPalette",         "toggle-palette",          true,  []() -> QWidget* { return mscore->getPaletteWidget(); } },
      { "showInspector",       "inspector",               true,  []() -> QWidget* { return mscore->inspector(); } },
      { "showNavigator",       "toggle-navigator",        false, []() -> QWidget* { return mscore->navigatorScrollArea(); } },
      { "showTimeline",        "toggle-timeline",         false, []() -> QWidget* { return mscore->timelineScrollArea(); } },
      { "showPianoKeyboard",   "toggle-piano",            false, []() -> QWidget* { return mscore->pianoTools(); } },
      { "showSelectionWindow", "toggle-selection-window", false, []() -> QWidget* { return mscore->getSelectionWindow(); } },
      { "showMixer",           "toggle-mixer",            false, []() -> QWidget* { return mscore->getMixer(); } },
      };

static bool s_suppressUiLayoutNotify = false;
static QByteArray s_lastUiLayoutJson;

static QJsonObject captureUiLayoutJson()
      {
      QJsonObject obj;
      if (!mscore)
            return obj;
      obj["version"] = 1;
      obj["windowState"] = QString::fromLatin1(mscore->saveState().toBase64());
      for (const DockDesc& d : kDocks) {
            QWidget* w = d.widget();
            obj[QLatin1String(d.jsonKey)] = (w && w->isVisible());
            }
      if (PaletteWidget* pw = mscore->getPaletteWidget())
            obj["palette"] = pw->paletteLayoutJson();
      return obj;
      }

static void setDockVisibleByAction(const DockDesc& d, bool wantVisible)
      {
      QWidget* w = d.widget();
      const bool curVisible = (w && w->isVisible());
      if ((!wantVisible && !w) || curVisible == wantVisible)
            return;
      if (QAction* a = getAction(d.actionName)) {
            const bool prevEnabled = a->isEnabled();
            a->setEnabled(true);
            a->setChecked(wantVisible);
            mscore->cmd(a);
            a->setEnabled(prevEnabled);
            }
      }

static void applyUiLayout(const QJsonObject& layout)
      {
      if (!mscore)
            return;
      s_suppressUiLayoutNotify = true;

      for (const DockDesc& d : kDocks) {
            if (layout.contains(QLatin1String(d.jsonKey)))
                  setDockVisibleByAction(d, layout.value(QLatin1String(d.jsonKey)).toBool(d.defaultVisible));
            }

      const QString stateB64 = layout.value("windowState").toString();
      if (!stateB64.isEmpty()) {
            const QByteArray st = QByteArray::fromBase64(stateB64.toLatin1());
            if (!st.isEmpty())
                  mscore->restoreState(st);
            }

      if (layout.contains("showNavigator"))
            setDockVisibleByAction(kDocks[2], layout.value("showNavigator").toBool(false));

      for (const DockDesc& d : kDocks) {
            if (QAction* a = getAction(d.actionName)) {
                  QWidget* w = d.widget();
                  a->setChecked(w && w->isVisible());
                  }
            }

      if (layout.value("palette").isObject()) {
            if (PaletteWidget* pw = mscore->getPaletteWidget())
                  pw->applyPaletteLayout(layout.value("palette").toObject());
            }

      s_lastUiLayoutJson = QJsonDocument(captureUiLayoutJson()).toJson(QJsonDocument::Compact);
      s_suppressUiLayoutNotify = false;
      }

class UiLayoutWatcher : public QObject {
      QTimer* _timer = nullptr;
   public:
      explicit UiLayoutWatcher(QObject* parent = nullptr)
         : QObject(parent)
            {
            _timer = new QTimer(this);
            _timer->setSingleShot(true);
            _timer->setInterval(400);
            connect(_timer, &QTimer::timeout, this, []() {
                  if (s_suppressUiLayoutNotify || !mscore || !mscore->isVisible())
                        return;
                  const QByteArray json = QJsonDocument(captureUiLayoutJson()).toJson(QJsonDocument::Compact);
                  if (s_lastUiLayoutJson.isEmpty()) {
                        s_lastUiLayoutJson = json;
                        return;
                        }
                  if (json != s_lastUiLayoutJson) {
                        s_lastUiLayoutJson = json;
                        ms3_js_emit_json("onUiLayoutChanged", json.constData());
                        }
                  });
            }

      bool eventFilter(QObject* obj, QEvent* ev) override
            {
            if (s_suppressUiLayoutNotify || !ev || !mscore)
                  return false;
            switch (ev->type()) {
                  case QEvent::Show:
                  case QEvent::Hide:
                  case QEvent::Resize:
                  case QEvent::Move:
                  case QEvent::LayoutRequest:
                        if (obj == mscore
                            || qobject_cast<QDockWidget*>(obj)
                            || qobject_cast<QToolBar*>(obj)
                            || obj == mscore->navigatorScrollArea()) {
                              if (_timer)
                                    _timer->start();
                              }
                        break;
                  default:
                        break;
                  }
            return false;
            }
      };

static UiLayoutWatcher* s_uiLayoutWatcher = nullptr;

static void ensureUiLayoutWatcher()
      {
      if (!s_uiLayoutWatcher && QCoreApplication::instance() && mscore) {
            s_uiLayoutWatcher = new UiLayoutWatcher(QCoreApplication::instance());
            QCoreApplication::instance()->installEventFilter(s_uiLayoutWatcher);
            if (s_lastUiLayoutJson.isEmpty())
                  s_lastUiLayoutJson = QJsonDocument(captureUiLayoutJson()).toJson(QJsonDocument::Compact);
            }
      }

static bool s_inDrain = false;

static void drainWasmHostCommands()
      {
      if (s_inDrain || !mscore || !mscore->isVisible())
            return;

      ms3_js_notify_ready();
      ensureUiLayoutWatcher();

      s_inDrain = true;
      int id = 0, op = 0, intArg = 0, byteLen = 0;
      char strBuf[1024];

      while (ms3_js_peek_header(&id, &op, &intArg, &byteLen, strBuf, sizeof(strBuf))) {
            QByteArray payload;
            if (byteLen > 0) {
                  payload.resize(byteLen);
                  ms3_js_pop_bytes_into(reinterpret_cast<uchar*>(payload.data()), byteLen);
                  }
            else {
                  ms3_js_pop_bytes_into(nullptr, 0);
                  }

            const QString strArg = QString::fromUtf8(strBuf);

            if (op == OpGetScoreInfo) {
                  resolveJson(id, buildScoreInfoJson());
                  }
            else if (op == OpLoadMscz) {
                  QString fullPath;
                  if (!writeFileToDir(QStringLiteral("/tmp/scores"), strArg, QStringLiteral("score.mscz"), QString(), payload, fullPath)) {
                        resolveError(id, QStringLiteral("Failed to write score to MEMFS"));
                        continue;
                        }
                  // Close previously open scores to prevent unbounded MasterScore/MEMFS RAM growth
                  const QList<MasterScore*> existingList = mscore->scores();
                  for (MasterScore* existing : existingList) {
                        if (existing) {
                              existing->setSaved(true);
                              mscore->closeScore(existing);
                              }
                        }
                  QDir scoresDir(QStringLiteral("/tmp/scores"));
                  for (const QString& entry : scoresDir.entryList(QDir::Files)) {
                        const QString candidate = scoresDir.filePath(entry);
                        if (candidate != fullPath)
                              QFile::remove(candidate);
                        }
                  Score* opened = mscore->openScore(fullPath, true, true);
                  if (opened && mscore->currentScoreView())
                        mscore->currentScoreView()->setFocus();
                  flushGuiFrame();
                  QJsonObject res = buildScoreInfoJson();
                  res["ok"] = (opened != nullptr && res["hasScore"].toBool());
                  res["path"] = fullPath;
                  resolveJson(id, res);
                  }
            else if (op == OpSaveMscz) {
                  Score* current = mscore->currentScore();
                  if (!current) {
                        resolveBytes(id, QByteArray(), QString());
                        continue;
                        }
                  MasterScore* master = current->masterScore();
                  QString baseName = master->fileInfo()->completeBaseName();
                  if (baseName.isEmpty())
                        baseName = QStringLiteral("export");
                  QByteArray msczBytes;
                  QBuffer buf(&msczBytes);
                  buf.open(QIODevice::WriteOnly);
                  const bool ok = master->saveCompressedFile(&buf, baseName + QStringLiteral(".mscx"), false, true);
                  buf.close();
                  resolveBytes(id, ok ? msczBytes : QByteArray(), baseName + QStringLiteral(".mscz"));
                  }
            else if (op == OpSwitchPart) {
                  ScoreTab* tab = mscore->currentScoreTab();
                  if (tab && mscore->currentScore()) {
                        const int maxParts = mscore->currentScore()->masterScore()->scoreList().size();
                        if (intArg >= 0 && intArg < maxParts) {
                              tab->setExcerpt(intArg);
                              flushGuiFrame();
                              }
                        }
                  QJsonObject res = buildScoreInfoJson();
                  res["ok"] = true;
                  resolveJson(id, res);
                  }
            else if (op == OpTriggerAction) {
                  QAction* a = getAction(strArg.toUtf8().constData());
                  if (a) {
                        a->trigger();
                        flushGuiFrame();
                        }
                  QJsonObject res = buildScoreInfoJson();
                  res["ok"] = (a != nullptr);
                  if (!a)
                        res["error"] = QStringLiteral("Unknown action: ") + strArg;
                  resolveJson(id, res);
                  }
            else if (op == OpExportSvg) {
                  Score* current = mscore->currentScore();
                  if (!current || intArg < 0 || intArg >= current->pages().size()) {
                        resolveError(id, QStringLiteral("Invalid score or page index"));
                        continue;
                        }
                  QByteArray svgBytes;
                  QBuffer buf(&svgBytes);
                  buf.open(QIODevice::WriteOnly);
                  const bool ok = mscore->saveSvg(current, &buf, intArg, true);
                  buf.close();
                  resolveJson(id, QJsonObject{{ "ok", ok }, { "page", intArg }, { "svg", QString::fromUtf8(svgBytes) }});
                  }
            else if (op == OpLoadSoundFont) {
                  QString sfPath;
                  if (!synti || !writeFileToDir(mscoreGlobalShare + QStringLiteral("sound"), strArg, QStringLiteral("MuseScore_General.sf3"), QString(), payload, sfPath)) {
                        resolveError(id, QStringLiteral("Failed to write SoundFont to MEMFS"));
                        continue;
                        }
                  synti->init();
                  bool added = false;
                  if (Synthesizer* fl = synti->synthesizer(QStringLiteral("Fluid"))) {
                        added = fl->addSoundFont(sfPath);
                        for (MasterScore* ms : mscore->scores()) {
                              if (ms)
                                    ms->rebuildAndUpdateExpressive(fl);
                              }
                        }
                  if (seq && !seq->isPlaying() && mscore->currentScoreView())
                        seq->setScoreView(mscore->currentScoreView());
                  resolveJson(id, QJsonObject{{ "ok", added && synti->hasSoundFontsLoaded() }, { "path", sfPath }, { "size", payload.size() }});
                  }
            else if (op == OpLoadShortcuts) {
                  const int scCount = validateShortcutsXml(payload);
                  if (scCount < 0) {
                        resolveError(id, QStringLiteral("Invalid shortcuts.xml (expected <Shortcuts> XML)"));
                        continue;
                        }
                  QString scPath;
                  if (!writeFileToDir(dataPath, QStringLiteral("shortcuts.xml"), QStringLiteral("shortcuts.xml"), QString(), payload, scPath)) {
                        resolveError(id, QStringLiteral("Failed to write shortcuts.xml to MEMFS"));
                        continue;
                        }
                  Shortcut::resetToDefault();
                  Shortcut::loadFromNewFile(scPath);
                  Shortcut::dirty = false;
                  syncTabShortcutsIfNeeded();
                  flushGuiFrame();
                  resolveJson(id, QJsonObject{
                        { "ok", true },
                        { "path", scPath },
                        { "loadedEntries", scCount },
                        { "customShortcuts", Shortcut::customSource() }
                        });
                  }
            else if (op == OpSaveShortcuts) {
                  const QString tmpPath = QStringLiteral("/tmp/shortcuts_export.xml");
                  QFile::remove(tmpPath);
                  Shortcut::saveToNewFile(tmpPath);
                  QFile in(tmpPath);
                  const QByteArray xmlBytes = in.open(QIODevice::ReadOnly) ? in.readAll() : QByteArray();
                  in.close();
                  QFile::remove(tmpPath);
                  resolveBytes(id, xmlBytes, QStringLiteral("shortcuts.xml"));
                  }
            else if (op == OpResetShortcuts) {
                  QFile::remove(dataPath + QStringLiteral("/shortcuts.xml"));
                  Shortcut::resetToDefault();
                  Shortcut::dirty = false;
                  syncTabShortcutsIfNeeded();
                  flushGuiFrame();
                  resolveJson(id, QJsonObject{{ "ok", true }, { "customShortcuts", Shortcut::customSource() }});
                  }
            else if (op == OpGetShortcut) {
                  Shortcut* sc = Shortcut::getShortcut(strArg.toUtf8().constData());
                  QJsonObject res{{ "action", strArg }};
                  if (!sc) {
                        res["ok"] = false;
                        res["error"] = QStringLiteral("Unknown shortcut action: ") + strArg;
                        }
                  else {
                        QJsonArray keysArr, activeArr;
                        for (const QKeySequence& ks : sc->keys())
                              keysArr.append(Shortcut::keySeqToString(ks, QKeySequence::PortableText));
                        if (QAction* act = sc->action()) {
                              for (const QKeySequence& ks : act->shortcuts())
                                    activeArr.append(Shortcut::keySeqToString(ks, QKeySequence::PortableText));
                              }
                        res["ok"] = true;
                        res["keys"] = keysArr;
                        res["activeKeys"] = activeArr;
                        res["display"] = sc->keysToString();
                        }
                  resolveJson(id, res);
                  }
            else if (op == OpLoadPalette) {
                  PaletteWidget* pw = mscore->getPaletteWidget();
                  if (!pw || payload.isEmpty()) {
                        resolveError(id, QStringLiteral("Palette widget unavailable or empty .mpal payload"));
                        continue;
                        }
                  QString fullPath;
                  QString loadedName;
                  int loadedCells = 0;
                  if (!writeFileToDir(dataPath + QStringLiteral("/palettes"), strArg, QStringLiteral("custom.mpal"), QStringLiteral(".mpal"), payload, fullPath)
                      || !pw->loadCustomPaletteFile(fullPath, &loadedName, &loadedCells)) {
                        QFile::remove(fullPath);
                        resolveError(id, QStringLiteral("Failed to parse .mpal palette archive"));
                        continue;
                        }
                  flushGuiFrame();
                  resolveJson(id, QJsonObject{
                        { "ok", true },
                        { "name", loadedName },
                        { "cells", loadedCells },
                        { "path", fullPath },
                        { "palettes", pw->paletteSummaryJson() }
                        });
                  }
            else if (op == OpSavePalette) {
                  PaletteWidget* pw = mscore->getPaletteWidget();
                  QByteArray palBytes;
                  QString fileName;
                  const bool ok = pw && pw->savePaletteToBytes(strArg, &palBytes, &fileName);
                  resolveBytes(id, ok ? palBytes : QByteArray(), fileName);
                  }
            else if (op == OpGetPaletteLayout) {
                  PaletteWidget* pw = mscore->getPaletteWidget();
                  QJsonObject res = pw ? pw->paletteLayoutJson() : QJsonObject();
                  res["ok"] = (pw != nullptr);
                  resolveJson(id, res);
                  }
            else if (op == OpSetPaletteLayout) {
                  PaletteWidget* pw = mscore->getPaletteWidget();
                  const QJsonDocument doc = QJsonDocument::fromJson(payload.isEmpty() ? strArg.toUtf8() : payload);
                  if (pw && doc.isObject()) {
                        pw->applyPaletteLayout(doc.object());
                        flushGuiFrame();
                        QJsonObject res = pw->paletteLayoutJson();
                        res["ok"] = true;
                        resolveJson(id, res);
                        }
                  else {
                        resolveJson(id, QJsonObject{{ "ok", false }});
                        }
                  }
            else if (op == OpGetUiLayout) {
                  QJsonObject res = captureUiLayoutJson();
                  s_lastUiLayoutJson = QJsonDocument(res).toJson(QJsonDocument::Compact);
                  res["ok"] = !res.isEmpty();
                  resolveJson(id, res);
                  }
            else if (op == OpSetUiLayout) {
                  const QJsonDocument doc = QJsonDocument::fromJson(payload.isEmpty() ? strArg.toUtf8() : payload);
                  if (doc.isObject()) {
                        applyUiLayout(doc.object());
                        flushGuiFrame();
                        QJsonObject res = captureUiLayoutJson();
                        s_lastUiLayoutJson = QJsonDocument(res).toJson(QJsonDocument::Compact);
                        res["ok"] = true;
                        resolveJson(id, res);
                        }
                  else {
                        resolveJson(id, QJsonObject{{ "ok", false }});
                        }
                  }
            else if (op == OpGetPalettes) {
                  PaletteWidget* pw = mscore->getPaletteWidget();
                  if (pw)
                        pw->ensurePopulated();
                  resolveJson(id, QJsonObject{
                        { "ok", pw != nullptr },
                        { "workspace", WorkspacesManager::currentWorkspace() ? WorkspacesManager::currentWorkspace()->name() : QString() },
                        { "workspaces", workspaceNamesJson() },
                        { "palettes", pw ? pw->paletteSummaryJson() : QJsonArray() }
                        });
                  }
            else if (op == OpLoadWorkspace) {
                  if (payload.isEmpty()) {
                        resolveError(id, QStringLiteral("Empty .workspace payload"));
                        continue;
                        }
                  QString probePath;
                  if (!writeFileToDir(QStringLiteral("/tmp"), QStringLiteral("probe_upload.workspace"), QStringLiteral("probe_upload.workspace"), QString(), payload, probePath)
                      || !validateWorkspaceArchive(probePath)) {
                        QFile::remove(probePath);
                        resolveError(id, QStringLiteral("Invalid .workspace archive"));
                        continue;
                        }
                  const QString wsDir = dataPath + QStringLiteral("/workspaces");
                  QDir().mkpath(wsDir);
                  QString cleanName = QFileInfo(strArg).fileName();
                  if (cleanName.isEmpty() || cleanName == QLatin1String(".") || cleanName == QLatin1String(".."))
                        cleanName = QStringLiteral("Custom.workspace");
                  if (!cleanName.endsWith(QStringLiteral(".workspace"), Qt::CaseInsensitive))
                        cleanName += QStringLiteral(".workspace");
                  const QString fullPath = wsDir + QLatin1Char('/') + cleanName;
                  QFile::remove(fullPath);
                  const bool moved = QFile::rename(probePath, fullPath);
                  if (!moved)
                        QFile::remove(probePath);

                  WorkspacesManager::refreshWorkspaces();
                  const QString absFull = QFileInfo(fullPath).absoluteFilePath();
                  const QString baseName = QFileInfo(fullPath).completeBaseName();
                  Workspace* target = nullptr;
                  for (Workspace* w : WorkspacesManager::workspaces()) {
                        if (w && (QFileInfo(w->path()).absoluteFilePath() == absFull || w->name() == baseName)) {
                              target = w;
                              break;
                              }
                        }
                  if (!moved || !target)
                        resolveError(id, QStringLiteral("Workspace could not be registered"));
                  else
                        resolveJson(id, activateWorkspace(target, fullPath));
                  }
            else if (op == OpSwitchWorkspace) {
                  Workspace* target = WorkspacesManager::findByName(strArg);
                  if (!target)
                        target = WorkspacesManager::findByTranslatableName(strArg);
                  if (!target) {
                        resolveJson(id, QJsonObject{
                              { "ok", false },
                              { "error", QStringLiteral("Unknown workspace: ") + strArg },
                              { "workspaces", workspaceNamesJson() }
                              });
                        }
                  else {
                        resolveJson(id, activateWorkspace(target));
                        }
                  }
            else if (op == OpSetTheme) {
                  static bool s_hasCustomTheme = false;
                  const bool isDark = (intArg != 0) || (strArg.compare(QStringLiteral("dark"), Qt::CaseInsensitive) == 0);
                  const bool hasCustomPayload = !payload.isEmpty();
                  if (preferences.isThemeDark() != isDark || hasCustomPayload || s_hasCustomTheme) {
                        preferences.setCustomPreference<MuseScorePreferredStyleType>(
                              PREF_UI_APP_GLOBALSTYLE,
                              isDark ? MuseScorePreferredStyleType::DARK_FUSION : MuseScorePreferredStyleType::LIGHT_FUSION
                              );
                        // Reset QApplication's palette to Fusion's clean defaults before layering
                        // palette_{light,dark}_fusion.json, since those JSONs omit roles like
                        // Light/Mid/Dark/Shadow/HighlightedText that custom themes may override.
                        if (QStyle* st = QApplication::style())
                              QApplication::setPalette(st->standardPalette());
                        MuseScore::updateUiStyleAndTheme();
                        s_hasCustomTheme = false;

                        if (hasCustomPayload) {
                              const QJsonDocument doc = QJsonDocument::fromJson(payload);
                              if (doc.isObject()) {
                                    const QJsonObject obj = doc.object();
                                    bool appliedCustom = false;
                                    if (obj.value(QStringLiteral("palette")).isObject()) {
                                          const QJsonObject palObj = obj.value(QStringLiteral("palette")).toObject();
                                          QPalette p(QApplication::palette());
                                          const QMetaEnum roles = QMetaEnum::fromType<QPalette::ColorRole>();
                                          for (auto it = palObj.begin(); it != palObj.end(); ++it) {
                                                const int role = roles.keyToValue(it.key().toLatin1().constData());
                                                const QColor c(it.value().toString());
                                                if (role >= 0 && role < QPalette::NColorRoles && c.isValid()) {
                                                      p.setColor(static_cast<QPalette::ColorRole>(role), c);
                                                      appliedCustom = true;
                                                      }
                                                }
                                          if (appliedCustom)
                                                QApplication::setPalette(p);
                                          }
                                    const QString extraQss = obj.value(QStringLiteral("qss")).toString();
                                    if (!extraQss.isEmpty()) {
                                          qApp->setStyleSheet(qApp->styleSheet() + QLatin1Char('\n') + extraQss);
                                          appliedCustom = true;
                                          }
                                    s_hasCustomTheme = appliedCustom;
                                    }
                              }

                        mscore->updateIcons();
                        if (mscore->inspector())
                              mscore->inspector()->update();
                        if (mscore->timeline())
                              mscore->timeline()->updateTimelineTheme();
                        flushGuiFrame();
                        }
                  resolveJson(id, QJsonObject{
                        { "ok", true },
                        { "theme", isDark ? QStringLiteral("dark") : QStringLiteral("light") },
                        { "custom", s_hasCustomTheme }
                        });
                  }
            }

      s_inDrain = false;
      }

} // namespace

static bool s_bridgeConnected = false;

void initWasmBridge()
      {
      if (MScore::noGui)
            return;
      ms3_js_init_api();
      if (!s_bridgeConnected) {
            if (auto* disp = QAbstractEventDispatcher::instance()) {
                  s_bridgeConnected = true;
                  QObject::connect(disp, &QAbstractEventDispatcher::awake, &drainWasmHostCommands);
                  }
            }
      }

} // namespace Ms
