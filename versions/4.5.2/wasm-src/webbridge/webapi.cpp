// SPDX-License-Identifier: GPL-3.0-only
#include "webapi.h"

#ifdef Q_OS_WASM
#include <emscripten/bind.h>
#include <emscripten/val.h>
#endif

#include <algorithm>
#include <QColor>
#include <QDir>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSet>
#include <QUrl>

#include "global/io/file.h"
#include "muse_framework_config.h"
#include "ui/internal/themeconverter.h"
#ifdef MUSE_MODULE_AUDIO
#include "audio/internal/platform/web/webaudiodriver.h"
#endif
#include "log.h"

using namespace muse;
using namespace mu::webbridge;

#ifdef Q_OS_WASM
static void callJsWithBytes(const char* fnname, const uint8_t* data, size_t size)
{
    emscripten::val jsArray = emscripten::val::global("Uint8Array").new_(
        emscripten::typed_memory_view(size, data)
    );
    emscripten::val::module_property(fnname)(jsArray);
}

static void callJsPaletteChanged(const std::string& filename, const uint8_t* data, size_t size)
{
    emscripten::val mod = emscripten::val::module_property("onPaletteChanged");
    if (mod.typeOf().as<std::string>() != "function") {
        return;
    }
    emscripten::val jsArray = emscripten::val::global("Uint8Array").new_(
        emscripten::typed_memory_view(size, data)
    );
    mod(filename, jsArray);
}

static void callJsPaletteDeleted(const std::string& filename)
{
    emscripten::val mod = emscripten::val::module_property("onPaletteDeleted");
    if (mod.typeOf().as<std::string>() != "function") {
        return;
    }
    mod(filename);
}

static void onJsFileSelected(const std::string& fileName, const emscripten::val& uint8Array)
{
    if (fileName.empty()) {
        return;
    }
    const size_t length = uint8Array["length"].as<size_t>();
    ByteArray data(length);
    emscripten::val memoryView = emscripten::val(emscripten::typed_memory_view(length, data.data()));
    memoryView.call<void>("set", uint8Array);
    WebApi::instance()->load(data.constData(), static_cast<unsigned int>(data.size()));
}

EMSCRIPTEN_BINDINGS(webbridge_file_open)
{
    emscripten::function("onFileSelected", &onJsFileSelected);
}
#else
static void callJsWithBytes(const char*, const uint8_t*, size_t) { NOT_SUPPORTED; }
static void callJsPaletteChanged(const std::string&, const uint8_t*, size_t) {}
static void callJsPaletteDeleted(const std::string&) {}
#endif

static QString sanitizePaletteFilename(const QString& raw, const QString& fallbackName)
{
    static const QRegularExpression kBadChars(QStringLiteral("[^A-Za-z0-9._ -]+"));
    QString base = QFileInfo(raw.trimmed()).fileName();
    if (base.isEmpty()) {
        base = fallbackName.trimmed();
    }
    base.replace(kBadChars, QStringLiteral("_"));
    if (base.isEmpty()) {
        base = QStringLiteral("Custom");
    }
    if (!base.endsWith(QStringLiteral(".mpal"), Qt::CaseInsensitive)) {
        base += QStringLiteral(".mpal");
    }
    return base;
}

static muse::ByteArray serializePaletteToBytes(const mu::palette::PalettePtr& pp)
{
    muse::ByteArray out;
    if (!pp) {
        return out;
    }
    const QString tmpPath = QStringLiteral("/mu/temp/_pal_export.mpal");
    io::File::remove(tmpPath.toStdString());
    if (pp->writeToFile(tmpPath)) {
        io::File::readFile(tmpPath.toStdString(), out);
    }
    io::File::remove(tmpPath.toStdString());
    return out;
}

WebApi* WebApi::instance()
{
    static WebApi a;
    return &a;
}

void WebApi::init()
{
    QDir().mkpath("/mu/temp");

    auto onProjectChanged = [this]() {
        if (m_currentProject) {
            m_currentProject->saveComplited().resetOnReceive(this);
        }
        m_currentProject = globalContext()->currentProject();
        if (m_currentProject) {
            m_currentProject->saveComplited().onReceive(this, [this](const muse::io::path_t& path, project::SaveMode mode) {
                onProjectSaved(path, mode);
            });
        }
    };

    globalContext()->currentProjectChanged().onNotify(this, onProjectChanged);
    onProjectChanged();

    if (paletteProvider()) {
        paletteProvider()->userPaletteTreeChanged().onNotify(this, [this]() {
            onUserPaletteTreeChanged();
        });
    }
}

void WebApi::deinit()
{
    if (m_currentProject) {
        m_currentProject->saveComplited().resetOnReceive(this);
        m_currentProject = nullptr;
    }
    if (paletteProvider()) {
        paletteProvider()->userPaletteTreeChanged().resetOnNotify(this);
    }
    m_trackedCustomPalettes.clear();
    m_sitePaletteBackups.clear();
}

void WebApi::load(const void* source, unsigned int len)
{
    LOGI() << "WebApi::load len=" << len;
    ByteArray data = ByteArray::fromRawData(reinterpret_cast<const char*>(source), len);
    io::path_t tempFilePath = "/mu/temp/current.mscz";
    io::File::remove(tempFilePath);
    io::File::writeFile(tempFilePath, data);
    dispatcher()->dispatch("file-open", actions::ActionData::make_arg1(QUrl::fromLocalFile(tempFilePath.toQString())));
}

void WebApi::save()
{
    project::INotationProjectPtr project = m_currentProject;
    const bool isSubscribed = (project != nullptr);
    if (!project) {
        project = globalContext()->currentProject();
    }
    if (!project) {
        LOGW() << "WebApi::save: no current project";
        return;
    }

    io::path_t exportPath = "/mu/temp/export.mscz";
    io::File::remove(exportPath);
    Ret ret = project->save(exportPath, project::SaveMode::SaveCopy);
    if (!ret) {
        LOGE() << "WebApi::save failed: " << ret.toString();
        return;
    }
    if (!isSubscribed) {
        onProjectSaved(exportPath, project::SaveMode::SaveCopy);
    }
}

void WebApi::openFileDialog()
{
#ifdef Q_OS_WASM
    emscripten::val::module_property("openFileDialog")(emscripten::val::module_property("onFileSelected"));
#endif
}

void WebApi::startAudioProcessing()
{
#if defined(Q_OS_WASM) && defined(MUSE_MODULE_AUDIO)
    muse::audio::WebAudioDriver::startFromUserGesture();
#endif
}

void WebApi::reloadSoundFonts()
{
#if defined(Q_OS_WASM) && defined(MUSE_MODULE_AUDIO)
    QDir().mkpath("/mu/sound");
    if (audioConfiguration()) {
        audioConfiguration()->setUserSoundFontDirectories({ "/mu/sound" });
    }
#endif
}

WebApi::TrackedPalette* WebApi::findTracked(const QString& id, const QString& name, const QString& filename)
{
    for (auto& t : m_trackedCustomPalettes) {
        if ((!id.isEmpty() && t.id == id)
            || (!filename.isEmpty() && t.filename.compare(filename, Qt::CaseInsensitive) == 0)
            || (!name.isEmpty() && t.name.compare(name, Qt::CaseInsensitive) == 0)) {
            return &t;
        }
    }
    return nullptr;
}

void WebApi::setTheme(bool dark, const char* overridesJson)
{
    if (!uiConfiguration()) {
        return;
    }
    const bool hasOverrides = overridesJson && overridesJson[0];
    if (m_hasCustomTheme || hasOverrides) {
        uiConfiguration()->resetThemes();
        m_hasCustomTheme = false;
    }
    uiConfiguration()->setCurrentTheme(dark ? muse::ui::DARK_THEME_CODE : muse::ui::LIGHT_THEME_CODE);

    if (!hasOverrides) {
        return;
    }

    const QJsonDocument doc = QJsonDocument::fromJson(QByteArray(overridesJson));
    if (!doc.isObject()) {
        return;
    }

    const auto parsed = muse::ui::ThemeConverter::fromMap(doc.object().toVariantMap());
    for (auto it = parsed.values.cbegin(); it != parsed.values.cend(); ++it) {
        if (it.key() == muse::ui::ThemeStyleKey::UNKNOWN) {
            continue;
        }
        if (it.key() <= muse::ui::RECORD_COLOR) {
            const QColor c(it.value().toString());
            if (c.isValid()) {
                uiConfiguration()->setCurrentThemeStyleValue(it.key(), muse::Val(c));
                m_hasCustomTheme = true;
            }
        } else {
            bool ok = false;
            const double d = it.value().toDouble(&ok);
            if (ok) {
                uiConfiguration()->setCurrentThemeStyleValue(it.key(), muse::Val(d));
                m_hasCustomTheme = true;
            }
        }
    }
}

int WebApi::loadPalette(const void* source, unsigned int len, const char* filename, bool isSite)
{
    if (!source || len == 0 || !paletteProvider()) {
        return 0;
    }

    const QString rawName = filename ? QString::fromUtf8(filename) : QString();
    const io::path_t tmpPath = "/mu/temp/_pal_import.mpal";
    ByteArray rawBytes(reinterpret_cast<const char*>(source), len);
    io::File::remove(tmpPath);
    if (!io::File::writeFile(tmpPath, rawBytes)) {
        return 0;
    }

    mu::palette::PalettePtr pp = std::make_shared<mu::palette::Palette>(mu::palette::Palette::Type::Custom);
    const bool ok = pp->readFromFile(tmpPath.toQString());
    io::File::remove(tmpPath);
    if (!ok || pp->empty()) {
        return 0;
    }

    pp->setType(mu::palette::Palette::Type::Custom);
    pp->setVisible(true);
    pp->setExpanded(true);
    const QString safeFilename = sanitizePaletteFilename(rawName, pp->name());
    if (pp->name().trimmed().isEmpty()) {
        pp->setName(QFileInfo(safeFilename).completeBaseName());
    }

    if (isSite) {
        m_sitePaletteBackups[safeFilename.toLower().toStdString()] = rawBytes;
    }

    mu::palette::PaletteTreePtr tree = paletteProvider()->userPaletteTree();
    if (!tree) {
        return 0;
    }

    int replaceIdx = -1;
    for (size_t i = 0; i < tree->palettes.size(); ++i) {
        const auto& existing = tree->palettes[i];
        if (!existing || !existing->isCustom()) {
            continue;
        }
        const TrackedPalette* byId = findTracked(existing->id(), QString());
        if (existing->name().compare(pp->name(), Qt::CaseInsensitive) == 0
            || (byId && byId->filename.compare(safeFilename, Qt::CaseInsensitive) == 0)) {
            replaceIdx = static_cast<int>(i);
            break;
        }
    }

    if (replaceIdx >= 0) {
        tree->palettes[static_cast<size_t>(replaceIdx)] = pp;
    } else {
        tree->palettes.insert(tree->palettes.begin(), pp);
    }

    const ByteArray serialized = serializePaletteToBytes(pp);
    if (TrackedPalette* tracked = findTracked(QString(), pp->name(), safeFilename)) {
        tracked->id = pp->id();
        tracked->name = pp->name();
        tracked->filename = safeFilename;
        tracked->lastBytes = serialized;
    } else {
        m_trackedCustomPalettes.push_back({ pp->id(), pp->name(), safeFilename, serialized });
    }

    paletteProvider()->setUserPaletteTree(tree);
    return pp->cellsCount();
}

int WebApi::deletePalette(const char* filenameOrName)
{
    if (!filenameOrName || !*filenameOrName || !paletteProvider()) {
        return 0;
    }
    mu::palette::PaletteTreePtr tree = paletteProvider()->userPaletteTree();
    if (!tree) {
        return 0;
    }

    const QString needle = QString::fromUtf8(filenameOrName).trimmed();
    QString matchedFilename;
    QString matchedId;
    if (TrackedPalette* t = findTracked(QString(), needle, needle)) {
        matchedFilename = t->filename;
        matchedId = t->id;
    }

    const QString targetFilename = matchedFilename.isEmpty() ? needle : matchedFilename;
    auto backupIt = m_sitePaletteBackups.find(targetFilename.toLower().toStdString());
    if (backupIt != m_sitePaletteBackups.end()) {
        // Restore site backup in-place with a single setUserPaletteTree() call (no spurious onPaletteDeleted).
        const ByteArray& backupBytes = backupIt->second;
        return loadPalette(backupBytes.constData(), static_cast<unsigned int>(backupBytes.size()),
                           targetFilename.toUtf8().constData(), true) > 0 ? 1 : 0;
    }

    if (!matchedFilename.isEmpty()) {
        m_trackedCustomPalettes.erase(
            std::remove_if(m_trackedCustomPalettes.begin(), m_trackedCustomPalettes.end(),
                           [&](const TrackedPalette& t) { return t.id == matchedId && t.filename == matchedFilename; }),
            m_trackedCustomPalettes.end());
    }

    bool removed = false;
    for (size_t i = 0; i < tree->palettes.size(); ++i) {
        const auto& p = tree->palettes[i];
        if (!p || !p->isCustom()) {
            continue;
        }
        if ((!matchedId.isEmpty() && p->id() == matchedId)
            || p->name().compare(needle, Qt::CaseInsensitive) == 0) {
            tree->palettes.erase(tree->palettes.begin() + static_cast<ptrdiff_t>(i));
            removed = true;
            break;
        }
    }

    if (!removed && matchedFilename.isEmpty()) {
        return 0;
    }

    paletteProvider()->setUserPaletteTree(tree);
    return 1;
}

void WebApi::onUserPaletteTreeChanged()
{
    if (!paletteProvider()) {
        return;
    }
    mu::palette::PaletteTreePtr tree = paletteProvider()->userPaletteTree();
    if (!tree) {
        return;
    }

    QSet<QString> presentIds;
    for (const auto& pp : tree->palettes) {
        if (!pp || !pp->isCustom()) {
            continue;
        }
        presentIds.insert(pp->id());
        const ByteArray bytes = serializePaletteToBytes(pp);
        if (bytes.empty()) {
            continue;
        }

        TrackedPalette* tracked = findTracked(pp->id(), pp->name());
        if (!tracked) {
            const QString fname = sanitizePaletteFilename(QString(), pp->name());
            m_trackedCustomPalettes.push_back({ pp->id(), pp->name(), fname, bytes });
            callJsPaletteChanged(fname.toStdString(), bytes.constData(), bytes.size());
        } else if (tracked->lastBytes != bytes) {
            tracked->id = pp->id();
            tracked->name = pp->name();
            tracked->lastBytes = bytes;
            callJsPaletteChanged(tracked->filename.toStdString(), bytes.constData(), bytes.size());
        }
    }

    for (auto it = m_trackedCustomPalettes.begin(); it != m_trackedCustomPalettes.end();) {
        if (!presentIds.contains(it->id)) {
            const std::string fname = it->filename.toStdString();
            it = m_trackedCustomPalettes.erase(it);
            callJsPaletteDeleted(fname);
        } else {
            ++it;
        }
    }
}

void WebApi::onProjectSaved(const muse::io::path_t& path, mu::project::SaveMode)
{
    IF_ASSERT_FAILED(io::File::exists(path)) {
        LOGE() << "file does not exist, path: " << path;
        return;
    }

    ByteArray data;
    Ret ret = io::File::readFile(path, data);
    if (!ret) {
        LOGE() << "failed read file, path: " << path;
        return;
    }

    callJsWithBytes("onProjectSaved", data.constData(), data.size());
}
