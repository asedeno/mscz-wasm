//=============================================================================
//  Pure-QWidget GPL-2.0 Docked PaletteWidget for MuseScore 3.6.2 (WebAssembly)
//  SPDX-License-Identifier: GPL-2.0-only
//  Copyright (c) 2026 Alejandro R. Sedeño and contributors
//  Licensed under the GNU General Public License version 2.0 only.
//=============================================================================

#include "palettewidget_wasm.h"

#include "musescore.h"
#include "preferences.h"
#include "palette.h"
#include "palette/palettemodel.h"
#include "palette/palettetree.h"
#include "palette/paletteworkspace.h"
#include "libmscore/score.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QJsonDocument>
#include <QLabel>
#include <QRegularExpression>
#include <QResizeEvent>
#include <emscripten.h>
#include <algorithm>
#include <functional>

EM_JS(void, ms3_js_notify_palette_layout_changed, (const char* jsonUtf8), {
      if (typeof window === 'undefined' || !window.ms3 || typeof window.ms3.onPaletteLayoutChanged !== 'function') return;
      try { window.ms3.onPaletteLayoutChanged(JSON.parse(UTF8ToString(jsonUtf8))); } catch (e) { console.error(e); }
});

EM_JS(void, ms3_js_notify_palette_changed, (const char* filenameUtf8, const uchar* ptr, int len, int triggerDownload), {
      if (typeof window === 'undefined' || len <= 0 || !ptr) return;
      const copy = new Uint8Array(len);
      copy.set(HEAPU8.subarray(ptr, ptr + len));
      const filename = UTF8ToString(filenameUtf8) || 'custom.mpal';
      if (window.ms3 && typeof window.ms3.onPaletteChanged === 'function') {
            try { window.ms3.onPaletteChanged(filename, copy); } catch (e) { console.error(e); }
      }
      if (triggerDownload && typeof window.__ms3Download === 'function') {
            window.__ms3Download(copy, filename, 'application/octet-stream');
      }
});

EM_JS(void, ms3_js_notify_palette_deleted, (const char* filenameUtf8), {
      if (typeof window === 'undefined' || !window.ms3 || typeof window.ms3.onPaletteDeleted !== 'function') return;
      try { window.ms3.onPaletteDeleted(UTF8ToString(filenameUtf8)); } catch (e) { console.error(e); }
});

namespace Ms {

namespace {

static QString sanitizeMpalStem(const QString& name, const QString& fallback = QStringLiteral("Custom"))
      {
      static const QRegularExpression kBadChars(QStringLiteral("[^A-Za-z0-9._-]+"));
      QString safe = name.trimmed();
      safe.replace(kBadChars, QStringLiteral("_"));
      return safe.isEmpty() ? fallback : safe;
      }

static void readAndNotifyPalette(const QString& path, bool triggerDownload)
      {
      QFile f(path);
      if (!f.open(QIODevice::ReadOnly))
            return;
      const QByteArray bytes = f.readAll();
      f.close();
      if (bytes.isEmpty())
            return;
      const QByteArray fnUtf8 = QFileInfo(path).fileName().toUtf8();
      ms3_js_notify_palette_changed(fnUtf8.constData(), reinterpret_cast<const uchar*>(bytes.constData()), bytes.size(), triggerDownload ? 1 : 0);
      }

static Palette* createPaletteFromPanel(const PalettePanel& pp)
      {
      Palette* sp = new Palette();
      sp->setName(pp.name());
      const QSize gridSize = pp.gridSize();
      sp->setGrid(gridSize.width(), gridSize.height());
      sp->setMag(pp.mag());
      sp->setDrawGrid(pp.drawGrid());
      sp->setYOffset(pp.yOffset());
      sp->setMoreElements(false);

      for (int i = 0; i < pp.ncells(); ++i) {
            PaletteCellConstPtr cell = pp.cell(i);
            if (!cell || !cell->visible || !cell->element)
                  continue;
            Element* cloned = cell->element->clone();
            if (!cloned)
                  continue;
            if (PaletteCell* newCell = sp->append(cloned, cell->name, cell->tag, cell->mag)) {
                  newCell->drawStaff = cell->drawStaff;
                  newCell->xoffset = cell->xoffset;
                  newCell->yoffset = cell->yoffset;
                  newCell->readOnly = cell->readOnly;
                  }
            }
      return sp;
      }

static Palette* readPaletteArchive(const QString& path)
      {
      if (!gscore || !QFileInfo::exists(path))
            return nullptr;

      PalettePanel pp;
      if (pp.readFromFile(path) && pp.ncells() > 0) {
            Palette* sp = createPaletteFromPanel(pp);
            if (sp->size() > 0) {
                  if (sp->name().trimmed().isEmpty())
                        sp->setName(QFileInfo(path).completeBaseName());
                  return sp;
                  }
            delete sp;
            }

      Palette* legacy = new Palette();
      if (legacy->read(path)) {
            if (legacy->name().trimmed().isEmpty())
                  legacy->setName(QFileInfo(path).completeBaseName());
            return legacy;
            }
      delete legacy;
      return nullptr;
      }

} // namespace

PaletteWidget::PaletteWidget(PaletteWorkspace* w, QWidget* parent, Qt::WindowFlags flags)
   : QDockWidget(qApp->translate("Ms::PaletteBox", "Palettes"), parent, flags), _workspace(w)
      {
      setObjectName("palette-widget");
      setAllowedAreas(Qt::DockWidgetAreas(Qt::LeftDockWidgetArea | Qt::RightDockWidgetArea));

      QWidget* container = new QWidget(this);
      QVBoxLayout* vbox = new QVBoxLayout(container);
      vbox->setContentsMargins(4, 4, 4, 4);
      vbox->setSpacing(4);

      _searchBox = new QLineEdit(container);
      _searchBox->setPlaceholderText(qApp->translate("Ms::PaletteBox", "Search palettes…"));
      _searchBox->setClearButtonEnabled(true);
      vbox->addWidget(_searchBox);

      QHBoxLayout* btnBar = new QHBoxLayout();
      btnBar->setContentsMargins(0, 0, 0, 0);
      btnBar->setSpacing(4);
      _newBtn = new QPushButton(QStringLiteral("+ New"), container);
      _newBtn->setToolTip(QStringLiteral("Create a new custom editable palette (Ctrl+Shift+drag elements from score into it)"));
      _exportBtn = new QPushButton(QStringLiteral("Export"), container);
      _exportBtn->setToolTip(QStringLiteral("Download the selected custom palette as .mpal"));
      _exportBtn->setEnabled(false);
      _deleteBtn = new QPushButton(QStringLiteral("Delete"), container);
      _deleteBtn->setToolTip(QStringLiteral("Delete the selected custom palette"));
      _deleteBtn->setEnabled(false);
      btnBar->addWidget(_newBtn);
      btnBar->addWidget(_exportBtn);
      btnBar->addWidget(_deleteBtn);
      vbox->addLayout(btnBar);

      _splitter = new QSplitter(Qt::Vertical, container);
      _categoryList = new QListWidget(_splitter);
      _categoryList->setUniformItemSizes(true);
      _categoryList->setMinimumHeight(80);
      _categoryList->setSelectionMode(QAbstractItemView::MultiSelection);

      _scrollArea = new QScrollArea(_splitter);
      _scrollArea->setWidgetResizable(true);
      _scrollArea->setFrameShape(QFrame::NoFrame);
      _accordionContainer = new QWidget(_scrollArea);
      _accordionLayout = new QVBoxLayout(_accordionContainer);
      _accordionLayout->setContentsMargins(0, 0, 0, 0);
      _accordionLayout->setSpacing(6);
      _accordionLayout->addStretch(1);
      _scrollArea->setWidget(_accordionContainer);

      _splitter->addWidget(_categoryList);
      _splitter->addWidget(_scrollArea);
      _splitter->setStretchFactor(0, 2);
      _splitter->setStretchFactor(1, 5);
      vbox->addWidget(_splitter, 1);

      setWidget(container);

      _layoutNotifyTimer = new QTimer(this);
      _layoutNotifyTimer->setSingleShot(true);
      _layoutNotifyTimer->setInterval(250);
      connect(_layoutNotifyTimer, &QTimer::timeout, this, &PaletteWidget::emitLayoutChanged);

      connect(_categoryList, &QListWidget::itemSelectionChanged, this, [this]() {
            syncVisiblePalettes();
            scheduleLayoutNotify();
            });
      connect(_splitter, &QSplitter::splitterMoved, this, [this](int, int) {
            _userAdjustedSplitter = true;
            scheduleLayoutNotify();
            });
      connect(_searchBox, &QLineEdit::textChanged, this, &PaletteWidget::filterPalettes);
      connect(_newBtn, &QPushButton::clicked, this, &PaletteWidget::onNewCustomPalette);
      connect(_exportBtn, &QPushButton::clicked, this, &PaletteWidget::onExportCustomPalette);
      connect(_deleteBtn, &QPushButton::clicked, this, &PaletteWidget::onDeleteCustomPalette);

      ensureWorkspaceConnections();
      retranslate();
      if (gscore)
            populatePalettes();
      }

void PaletteWidget::ensureWorkspaceConnections()
      {
      if (!_workspace && mscore)
            _workspace = mscore->getPaletteWorkspace();
      if (_workspace) {
            connect(_workspace, &PaletteWorkspace::userPaletteChanged, this, &PaletteWidget::onWorkspacePalettesChanged, Qt::UniqueConnection);
            if (PaletteTreeModel* model = _workspace->userPaletteModel())
                  connect(model, &QAbstractItemModel::modelReset, this, &PaletteWidget::onWorkspacePalettesChanged, Qt::UniqueConnection);
            }
      if (mscore)
            connect(mscore, &MuseScore::workspacesChanged, this, &PaletteWidget::onWorkspacePalettesChanged, Qt::UniqueConnection);
      }

void PaletteWidget::onWorkspacePalettesChanged()
      {
      ensureWorkspaceConnections();
      if (gscore)
            rebuildPalettes();
      }

void PaletteWidget::clearPalettePages()
      {
      if (!_accordionLayout || !_categoryList)
            return;
      for (const PaletteEntry& e : qAsConst(_entries)) {
            _accordionLayout->removeWidget(e.section);
            delete e.section;
            }
      _entries.clear();
      _categoryList->clear();
      }

void PaletteWidget::addPalettePage(Palette* sp, bool isCustom, const QString& filePath)
      {
      if (!sp || !_accordionContainer || !_accordionLayout)
            return;
      sp->setReadOnly(!isCustom);
      sp->setShowContextMenu(isCustom);
      sp->setAcceptDrops(isCustom);
      const QString title = qApp->translate("Palette", sp->name().toUtf8().constData()).replace("&&", "&");

      QWidget* section = new QWidget(_accordionContainer);
      QVBoxLayout* secLayout = new QVBoxLayout(section);
      secLayout->setContentsMargins(0, 0, 0, 4);
      secLayout->setSpacing(2);

      QHBoxLayout* hdrLayout = new QHBoxLayout();
      hdrLayout->setContentsMargins(2, 2, 2, 0);
      hdrLayout->setSpacing(4);
      QLabel* hdrLabel = new QLabel(title, section);
      QFont hdrFont = hdrLabel->font();
      hdrFont.setBold(true);
      hdrLabel->setFont(hdrFont);
      hdrLayout->addWidget(hdrLabel, 1);

      auto indexOfSection = [this, section]() -> int {
            for (int i = 0; i < _entries.size(); ++i) {
                  if (_entries[i].section == section)
                        return i;
                  }
            return -1;
            };
      auto makeHdrBtn = [this, section, hdrLayout](const QString& text, const QString& tip, const std::function<void()>& onClick) {
            QPushButton* btn = new QPushButton(text, section);
            btn->setFlat(true);
            btn->setFixedSize(20, 20);
            btn->setToolTip(tip);
            connect(btn, &QPushButton::clicked, this, onClick);
            hdrLayout->addWidget(btn);
            };
      makeHdrBtn(QStringLiteral("↑"), QStringLiteral("Move palette up"), [this, indexOfSection]() {
            const int i = indexOfSection();
            if (i >= 0) movePalette(i, -1);
            });
      makeHdrBtn(QStringLiteral("↓"), QStringLiteral("Move palette down"), [this, indexOfSection]() {
            const int i = indexOfSection();
            if (i >= 0) movePalette(i, +1);
            });
      makeHdrBtn(QStringLiteral("×"), QStringLiteral("Hide palette"), [this, indexOfSection]() {
            const int i = indexOfSection();
            if (_categoryList && i >= 0 && i < _categoryList->count()) {
                  if (QListWidgetItem* item = _categoryList->item(i))
                        item->setSelected(false);
                  }
            });
      secLayout->addLayout(hdrLayout);

      sp->setParent(section);
      sp->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Minimum);
      secLayout->addWidget(sp);
      section->setVisible(false);

      _accordionLayout->insertWidget(qMax(0, _accordionLayout->count() - 1), section);
      _categoryList->addItem(title);
      _entries.push_back({ sp, section, title, filePath, isCustom });

      if (isCustom) {
            connect(sp, &Palette::changed, this, [this, sp]() {
                  for (int i = 0; i < _entries.size(); ++i) {
                        if (_entries[i].palette == sp) {
                              persistCustomPalette(i, false);
                              break;
                              }
                        }
                  });
            }
      }

void PaletteWidget::movePalette(int idx, int delta)
      {
      if (idx < 0 || idx >= _entries.size() || (delta != -1 && delta != 1))
            return;

      // Prefer swapping with the nearest visible/selected palette in the chosen direction
      // so reordering open palettes has an immediate visible effect.
      int targetIdx = -1;
      for (int i = idx + delta; i >= 0 && i < _entries.size(); i += delta) {
            if (_categoryList && _categoryList->item(i) && _categoryList->item(i)->isSelected() && !_categoryList->item(i)->isHidden()) {
                  targetIdx = i;
                  break;
                  }
            }
      if (targetIdx < 0)
            targetIdx = idx + delta;
      if (targetIdx < 0 || targetIdx >= _entries.size() || targetIdx == idx)
            return;

      _paletteOrder.clear();
      for (const PaletteEntry& e : qAsConst(_entries))
            _paletteOrder.append(e.palette->name());
      _paletteOrder.swapItemsAt(idx, targetIdx);

      rebuildPalettes();
      scheduleLayoutNotify();
      }

void PaletteWidget::syncVisiblePalettes()
      {
      if (!_categoryList)
            return;
      for (int i = 0; i < _entries.size() && i < _categoryList->count(); ++i) {
            QListWidgetItem* item = _categoryList->item(i);
            _entries[i].section->setVisible(item && item->isSelected() && !item->isHidden());
            }
      updateCustomToolbarState();
      }

void PaletteWidget::applySelectionByNames(const QSet<QString>& wanted, const QString& preferredSelection)
      {
      if (!_categoryList)
            return;
      const bool prevBlocked = _categoryList->blockSignals(true);
      _categoryList->clearSelection();
      int firstRow = -1;
      for (int i = 0; i < _entries.size() && i < _categoryList->count(); ++i) {
            if (wanted.contains(_entries[i].palette->name()) || wanted.contains(_entries[i].title)) {
                  _categoryList->item(i)->setSelected(true);
                  if (firstRow < 0)
                        firstRow = i;
                  }
            }
      if (!preferredSelection.isEmpty()) {
            for (int i = 0; i < _entries.size() && i < _categoryList->count(); ++i) {
                  if (_entries[i].palette->name() == preferredSelection || _entries[i].title == preferredSelection) {
                        _categoryList->item(i)->setSelected(true);
                        firstRow = i;
                        break;
                        }
                  }
            }
      if (firstRow < 0 && _categoryList->count() > 0) {
            _categoryList->item(0)->setSelected(true);
            firstRow = 0;
            }
      if (firstRow >= 0)
            _categoryList->setCurrentRow(firstRow, QItemSelectionModel::NoUpdate);
      _categoryList->blockSignals(prevBlocked);
      }

int PaletteWidget::activeCustomPaletteRow() const
      {
      if (!_categoryList)
            return -1;
      const int cur = _categoryList->currentRow();
      if (cur >= 0 && cur < _entries.size() && _entries[cur].isCustom) {
            QListWidgetItem* item = _categoryList->item(cur);
            if (item && item->isSelected())
                  return cur;
            }
      for (int i = 0; i < _entries.size() && i < _categoryList->count(); ++i) {
            if (_entries[i].isCustom && _categoryList->item(i) && _categoryList->item(i)->isSelected())
                  return i;
            }
      return -1;
      }

void PaletteWidget::ensurePopulated()
      {
      if (!_populated && gscore)
            populatePalettes();
      }

void PaletteWidget::populatePalettes()
      {
      if (!_populated && gscore)
            rebuildPalettes();
      }

void PaletteWidget::rebuildPalettes(const QString& preferredSelection)
      {
      if (!gscore)
            return;
      ensureWorkspaceConnections();

      QSet<QString> prevSelected;
      if (_categoryList) {
            for (int i = 0; i < _entries.size() && i < _categoryList->count(); ++i) {
                  if (_categoryList->item(i) && _categoryList->item(i)->isSelected())
                        prevSelected.insert(_entries[i].palette->name());
                  }
            }

      _populated = true;
      const bool prevBlocked = _categoryList->blockSignals(true);
      clearPalettePages();

      // 1. Discover custom .mpal files staged in dataPath/palettes or mscoreGlobalShare/palettes
      QStringList validCustomPaths;
      QSet<QString> seenFileNames;
      auto addUnique = [&](const QString& path) {
            const QFileInfo fi(path);
            const QString key = fi.fileName().toLower();
            if (fi.exists() && !seenFileNames.contains(key)) {
                  seenFileNames.insert(key);
                  validCustomPaths.append(fi.absoluteFilePath());
                  }
            };
      for (const QString& existing : qAsConst(_customPaletteFiles))
            addUnique(existing);
      for (const QString& dirPath : { dataPath + QStringLiteral("/palettes"), mscoreGlobalShare + QStringLiteral("palettes") }) {
            QDir dir(dirPath);
            if (!dir.exists())
                  continue;
            for (const QString& entry : dir.entryList({ QStringLiteral("*.mpal") }, QDir::Files, QDir::Name))
                  addUnique(dir.filePath(entry));
            }
      _customPaletteFiles = validCustomPaths;

      for (const QString& mpalPath : qAsConst(_customPaletteFiles)) {
            if (Palette* customSp = readPaletteArchive(mpalPath))
                  addPalettePage(customSp, true, mpalPath);
            }

      // 2. Populate palettes from the active Workspace's PaletteTree when available
      int addedWorkspacePanels = 0;
      if (_workspace && _workspace->userPaletteModel() && _workspace->userPaletteModel()->paletteTree()) {
            const PaletteTree* tree = _workspace->userPaletteModel()->paletteTree();
            for (const std::unique_ptr<PalettePanel>& panelPtr : tree->palettes) {
                  if (!panelPtr || !panelPtr->visible() || panelPtr->ncells() == 0)
                        continue;
                  Palette* sp = createPaletteFromPanel(*panelPtr);
                  if (!sp || sp->size() == 0) {
                        delete sp;
                        continue;
                        }
                  addPalettePage(sp, panelPtr->custom());
                  ++addedWorkspacePanels;
                  }
            }

      // 3. Fallback to built-in default palette constructors if no workspace PaletteTree is loaded yet
      if (addedWorkspacePanels == 0) {
            for (Palette* sp : {
                  MuseScore::newClefsPalette(), MuseScore::newKeySigPalette(), MuseScore::newTimePalette(),
                  MuseScore::newAccidentalsPalette(), MuseScore::newArticulationsPalette(), MuseScore::newOrnamentsPalette(),
                  MuseScore::newDynamicsPalette(), MuseScore::newTempoPalette(), MuseScore::newTextPalette(),
                  MuseScore::newLinesPalette(), MuseScore::newBarLinePalette(), MuseScore::newRepeatsPalette(),
                  MuseScore::newBreaksPalette(), MuseScore::newGraceNotePalette(), MuseScore::newNoteHeadsPalette(),
                  MuseScore::newBeamPalette(), MuseScore::newBreathPalette(), MuseScore::newArpeggioPalette(),
                  MuseScore::newTremoloPalette(), MuseScore::newFingeringPalette(), MuseScore::newFretboardDiagramPalette(),
                  MuseScore::newBracketsPalette(), MuseScore::newFramePalette()
                  })
                  addPalettePage(sp);
            }

      if (!_paletteOrder.isEmpty() && _entries.size() > 1) {
            std::stable_sort(_entries.begin(), _entries.end(), [this](const PaletteEntry& a, const PaletteEntry& b) {
                  const int pa = _paletteOrder.indexOf(a.palette->name());
                  const int pb = _paletteOrder.indexOf(b.palette->name());
                  if (pa >= 0 && pb >= 0) return pa < pb;
                  if (pa >= 0) return !b.isCustom;
                  if (pb >= 0) return a.isCustom;
                  return false;
                  });
            for (const PaletteEntry& e : qAsConst(_entries))
                  _accordionLayout->removeWidget(e.section);
            _categoryList->clear();
            for (int i = 0; i < _entries.size(); ++i) {
                  _accordionLayout->insertWidget(i, _entries[i].section);
                  _categoryList->addItem(_entries[i].title);
                  }
            }

      _categoryList->blockSignals(prevBlocked);
      applySelectionByNames(prevSelected, preferredSelection);

      if (_searchBox && !_searchBox->text().trimmed().isEmpty())
            filterPalettes(_searchBox->text());
      syncVisiblePalettes();
      }

void PaletteWidget::updateCustomToolbarState()
      {
      const int row = activeCustomPaletteRow();
      const bool isCustom = (row >= 0 && row < _entries.size() && _entries[row].isCustom);
      if (_exportBtn)
            _exportBtn->setEnabled(isCustom);
      if (_deleteBtn)
            _deleteBtn->setEnabled(isCustom && !_entries[row].filePath.isEmpty());
      }

void PaletteWidget::persistCustomPalette(int index, bool triggerDownload)
      {
      if (index < 0 || index >= _entries.size() || !_entries[index].palette)
            return;
      PaletteEntry& entry = _entries[index];
      const QString userPalDir = dataPath + QStringLiteral("/palettes");
      const QString sitePalPrefix = QFileInfo(mscoreGlobalShare + QStringLiteral("palettes")).absoluteFilePath();
      const bool isSitePalette = !entry.filePath.isEmpty() && QFileInfo(entry.filePath).absoluteFilePath().startsWith(sitePalPrefix);
      if (entry.filePath.isEmpty() || isSitePalette) {
            QDir().mkpath(userPalDir);
            const QString fileName = isSitePalette
                  ? QFileInfo(entry.filePath).fileName()
                  : sanitizeMpalStem(entry.palette->name()) + QStringLiteral(".mpal");
            const QString newPath = userPalDir + QLatin1Char('/') + fileName;
            _customPaletteFiles.removeAll(entry.filePath);
            _customPaletteFiles.removeAll(newPath);
            _customPaletteFiles.prepend(newPath);
            entry.filePath = newPath;
            }
      entry.palette->write(entry.filePath);
      readAndNotifyPalette(entry.filePath, triggerDownload);
      }

void PaletteWidget::onNewCustomPalette()
      {
      if (!gscore)
            return;
      bool ok = false;
      const QString name = QInputDialog::getText(
            this,
            QStringLiteral("New Custom Palette"),
            QStringLiteral("Palette name:"),
            QLineEdit::Normal,
            QStringLiteral("Custom Palette"),
            &ok).trimmed();
      if (!ok || name.isEmpty())
            return;

      const QString palDir = dataPath + QStringLiteral("/palettes");
      QDir().mkpath(palDir);
      const QString safe = sanitizeMpalStem(name);
      QString fullPath = palDir + QLatin1Char('/') + safe + QStringLiteral(".mpal");
      int suffix = 2;
      while (QFileInfo::exists(fullPath))
            fullPath = palDir + QLatin1Char('/') + safe + QLatin1Char('_') + QString::number(suffix++) + QStringLiteral(".mpal");

      Palette* sp = new Palette();
      sp->setName(name);
      sp->setGrid(42, 42);
      sp->setDrawGrid(true);
      sp->setMoreElements(false);
      sp->write(fullPath);
      delete sp;

      _customPaletteFiles.removeAll(fullPath);
      _customPaletteFiles.prepend(fullPath);
      rebuildPalettes(name);
      readAndNotifyPalette(fullPath, false);
      }

void PaletteWidget::onExportCustomPalette()
      {
      const int row = activeCustomPaletteRow();
      if (row >= 0)
            persistCustomPalette(row, true);
      }

void PaletteWidget::onDeleteCustomPalette()
      {
      const int row = activeCustomPaletteRow();
      if (row < 0 || row >= _entries.size() || _entries[row].filePath.isEmpty())
            return;
      const QString path = _entries[row].filePath;
      const QByteArray fnUtf8 = QFileInfo(path).fileName().toUtf8();
      QFile::remove(path);
      _customPaletteFiles.removeAll(path);
      ms3_js_notify_palette_deleted(fnUtf8.constData());
      rebuildPalettes();
      }

bool PaletteWidget::savePaletteToBytes(const QString& nameOrTitle, QByteArray* outBytes, QString* outFilename)
      {
      if (!outBytes)
            return false;
      ensurePopulated();
      int targetIdx = -1;
      const QString needle = nameOrTitle.trimmed();
      if (needle.isEmpty()) {
            targetIdx = _categoryList ? _categoryList->currentRow() : -1;
            }
      else {
            for (int i = 0; i < _entries.size(); ++i) {
                  if (_entries[i].palette->name().compare(needle, Qt::CaseInsensitive) == 0
                      || _entries[i].title.compare(needle, Qt::CaseInsensitive) == 0) {
                        targetIdx = i;
                        break;
                        }
                  }
            }
      if (targetIdx < 0 || targetIdx >= _entries.size() || !_entries[targetIdx].palette)
            return false;

      const QString fileName = sanitizeMpalStem(_entries[targetIdx].palette->name(), QStringLiteral("palette")) + QStringLiteral(".mpal");
      const QString tmpPath = QStringLiteral("/tmp/export_") + fileName;
      QDir().mkpath(QStringLiteral("/tmp"));
      _entries[targetIdx].palette->write(tmpPath);
      QFile f(tmpPath);
      if (!f.open(QIODevice::ReadOnly))
            return false;
      *outBytes = f.readAll();
      f.close();
      QFile::remove(tmpPath);
      if (outFilename)
            *outFilename = fileName;
      return !outBytes->isEmpty();
      }

bool PaletteWidget::loadCustomPaletteFile(const QString& path, QString* outName, int* outCells)
      {
      if (!gscore)
            return false;
      const QString absPath = QFileInfo(path).absoluteFilePath();
      Palette* testPalette = readPaletteArchive(absPath);
      if (!testPalette)
            return false;

      const QString loadedName = testPalette->name();
      const int loadedCells = testPalette->size();
      delete testPalette;

      _customPaletteFiles.removeAll(absPath);
      _customPaletteFiles.prepend(absPath);
      rebuildPalettes(loadedName);

      if (outName)
            *outName = loadedName;
      if (outCells)
            *outCells = loadedCells;
      return true;
      }

QJsonArray PaletteWidget::paletteSummaryJson() const
      {
      QJsonArray arr;
      for (int i = 0; i < _entries.size(); ++i) {
            const PaletteEntry& e = _entries[i];
            if (!e.palette)
                  continue;
            arr.append(QJsonObject{
                  { "index", i },
                  { "title", e.title },
                  { "rawName", e.palette->name() },
                  { "cells", e.palette->size() },
                  { "custom", e.isCustom },
                  { "selected", _categoryList && _categoryList->item(i) && _categoryList->item(i)->isSelected() }
                  });
            }
      return arr;
      }

QJsonObject PaletteWidget::paletteLayoutJson() const
      {
      QJsonObject obj;
      obj["dockWidth"] = width();
      QJsonArray splitArr;
      if (_splitter) {
            for (int sz : _splitter->sizes())
                  splitArr.append(sz);
            }
      obj["splitterSizes"] = splitArr;
      QJsonArray selArr;
      if (_categoryList) {
            for (int i = 0; i < _entries.size() && i < _categoryList->count(); ++i) {
                  if (_categoryList->item(i) && _categoryList->item(i)->isSelected())
                        selArr.append(_entries[i].palette->name());
                  }
            }
      obj["selectedPalettes"] = selArr;
      if (!_paletteOrder.isEmpty()) {
            QJsonArray orderArr;
            for (const QString& n : qAsConst(_paletteOrder))
                  orderArr.append(n);
            obj["paletteOrder"] = orderArr;
            }
      return obj;
      }

void PaletteWidget::applyPaletteLayout(const QJsonObject& layout)
      {
      ensurePopulated();
      _suppressLayoutNotify = true;
      if (layout.value("paletteOrder").isArray()) {
            QStringList nextOrder;
            for (const QJsonValue& v : layout.value("paletteOrder").toArray()) {
                  const QString s = v.toString();
                  if (!s.isEmpty() && !nextOrder.contains(s))
                        nextOrder.append(s);
                  }
            if (!nextOrder.isEmpty()) {
                  _paletteOrder = nextOrder;
                  rebuildPalettes();
                  }
            }
      if (layout.contains("dockWidth")) {
            const int w = layout.value("dockWidth").toInt(0);
            if (w >= 140 && w <= 700 && mscore)
                  mscore->resizeDocks({ this }, { w }, Qt::Horizontal);
            }
      if (_splitter && layout.value("splitterSizes").isArray()) {
            const QJsonArray arr = layout.value("splitterSizes").toArray();
            if (arr.size() == 2) {
                  const int s0 = arr[0].toInt(0), s1 = arr[1].toInt(0);
                  if (s0 >= 60 && s1 >= 60) {
                        _splitter->setSizes({ s0, s1 });
                        _userAdjustedSplitter = true;
                        }
                  }
            }
      if (_categoryList && layout.value("selectedPalettes").isArray()) {
            QSet<QString> wanted;
            for (const QJsonValue& v : layout.value("selectedPalettes").toArray())
                  wanted.insert(v.toString());
            if (!wanted.isEmpty()) {
                  applySelectionByNames(wanted);
                  syncVisiblePalettes();
                  }
            }
      _suppressLayoutNotify = false;
      }

void PaletteWidget::scheduleLayoutNotify()
      {
      if (!_suppressLayoutNotify && wasShown && _layoutNotifyTimer)
            _layoutNotifyTimer->start();
      }

void PaletteWidget::emitLayoutChanged()
      {
      if (_suppressLayoutNotify || !wasShown)
            return;
      const QByteArray json = QJsonDocument(paletteLayoutJson()).toJson(QJsonDocument::Compact);
      ms3_js_notify_palette_layout_changed(json.constData());
      }

void PaletteWidget::filterPalettes(const QString& text)
      {
      ensurePopulated();
      const QString trimmed = text.trimmed();
      int firstMatch = -1;
      for (int i = 0; i < _entries.size(); ++i) {
            Palette* sp = _entries[i].palette;
            QListWidgetItem* item = _categoryList->item(i);
            if (trimmed.isEmpty()) {
                  sp->filter(QString());
                  item->setHidden(false);
                  if (firstMatch < 0) firstMatch = i;
                  }
            else {
                  const bool titleMatch = item->text().contains(trimmed, Qt::CaseInsensitive);
                  const bool cellMatch = !sp->filter(trimmed);
                  if (titleMatch)
                        sp->filter(QString());
                  const bool visible = titleMatch || cellMatch;
                  item->setHidden(!visible);
                  if (visible && firstMatch < 0) firstMatch = i;
                  }
            }
      if (firstMatch >= 0) {
            bool anyVisibleSelected = false;
            for (int i = 0; i < _categoryList->count(); ++i) {
                  if (_categoryList->item(i)->isSelected() && !_categoryList->item(i)->isHidden()) {
                        anyVisibleSelected = true;
                        break;
                        }
                  }
            if (!anyVisibleSelected) {
                  const bool prevBlocked = _categoryList->blockSignals(true);
                  _categoryList->item(firstMatch)->setSelected(true);
                  _categoryList->setCurrentRow(firstMatch, QItemSelectionModel::NoUpdate);
                  _categoryList->blockSignals(prevBlocked);
                  }
            }
      syncVisiblePalettes();
      }

void PaletteWidget::retranslate()
      {
      setWindowTitle(qApp->translate("Ms::PaletteBox", "Palettes"));
      if (_searchBox)
            _searchBox->setPlaceholderText(qApp->translate("Ms::PaletteBox", "Search palettes…"));
      }

void PaletteWidget::activateSearchBox()
      {
      if (_searchBox) {
            _searchBox->setFocus();
            _searchBox->selectAll();
            }
      }

void PaletteWidget::applyCurrentPaletteElement()
      {
      if (!_categoryList)
            return;
      int idx = _categoryList->currentRow();
      if (idx < 0 || idx >= _entries.size() || !_categoryList->item(idx) || !_categoryList->item(idx)->isSelected()) {
            idx = -1;
            for (int i = 0; i < _entries.size() && i < _categoryList->count(); ++i) {
                  if (_categoryList->item(i) && _categoryList->item(i)->isSelected()) {
                        idx = i;
                        break;
                        }
                  }
            }
      if (idx >= 0 && idx < _entries.size())
            _entries[idx].palette->applyPaletteElement();
      }

void PaletteWidget::notifyElementDraggedToScoreView()
      {
      }

void PaletteWidget::applyDefaultSplitterSizes()
      {
      if (!_splitter || !_categoryList || _userAdjustedSplitter)
            return;
      const int totalH = qMax(_splitter->height(), height() - 90);
      if (totalH <= 160)
            return;
      const int rowH = qMax(18, _categoryList->sizeHintForRow(0));
      const int neededListH = (_categoryList->count() > 0) ? (rowH * _categoryList->count() + 10) : 220;
      const int maxListH = qMax(180, (totalH * 50) / 100);
      const int listH = qBound(120, neededListH, maxListH);
      _splitter->setSizes({ listH, qMax(160, totalH - listH) });
      }

void PaletteWidget::showEvent(QShowEvent* evt)
      {
      ensurePopulated();
      QDockWidget::showEvent(evt);
      if (!wasShown) {
            wasShown = true;
            _suppressLayoutNotify = true;
            if (mscore)
                  mscore->resizeDocks({ this }, { int(210 * guiScaling) }, Qt::Horizontal);
            applyDefaultSplitterSizes();
            _suppressLayoutNotify = false;
            QTimer::singleShot(0, this, [this]() {
                  if (!_userAdjustedSplitter) {
                        _suppressLayoutNotify = true;
                        applyDefaultSplitterSizes();
                        _suppressLayoutNotify = false;
                        }
                  });
            }
      }

void PaletteWidget::resizeEvent(QResizeEvent* evt)
      {
      QDockWidget::resizeEvent(evt);
      if (wasShown && evt && evt->oldSize().width() > 0 && evt->size().width() != evt->oldSize().width())
            scheduleLayoutNotify();
      }

void PaletteWidget::changeEvent(QEvent* evt)
      {
      QDockWidget::changeEvent(evt);
      if (evt->type() == QEvent::LanguageChange)
            retranslate();
      }

} // namespace Ms
