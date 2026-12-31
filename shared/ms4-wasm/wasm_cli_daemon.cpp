// SPDX-License-Identifier: GPL-3.0-only
// Shared headless Node.js Wasm daemon entrypoint for MuseScore Studio 4.x.
// Exposes ms4_daemon_{init,run_job}.
// Optional compile-time feature macros for older 4.x APIs:
//   - MS4_DAEMON_LEGACY_APP_PERFORM  (IApplication::perform() + QTextCodec, e.g. 4.5.x)
//   - MS4_DAEMON_LEGACY_PROJECT_LOAD (3-arg INotationProject::load(), e.g. 4.5.x)

#if __has_include("app_config.h")
#include "app_config.h"
#endif

#ifdef MUE_CONFIGURATION_IS_WASMCLI

#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#include <emscripten.h>

#include <QApplication>
#include <QDir>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPixmapCache>
#ifdef MS4_DAEMON_LEGACY_APP_PERFORM
#include <QTextCodec>
#endif

#include "appfactory.h"
#include "cmdoptions.h"
#include "defer.h"
#include "log.h"
#include "muse_framework_config.h"

#include "context/iglobalcontext.h"
#include "converter/internal/compat/notationmeta.h"
#include "engraving/dom/score.h"
#include "global/iapplication.h"
#include "global/io/file.h"
#include "global/modularity/ioc.h"
#include "importexport/imagesexport/iimagesexportconfiguration.h"
#include "notation/iexcerptnotation.h"
#include "notation/imasternotation.h"
#include "notation/inotation.h"
#include "notation/inotationelements.h"
#include "project/inotationproject.h"
#include "project/inotationwritersregister.h"
#include "project/iprojectcreator.h"

static constexpr const char* MS4_GRAYSCALE_ENV = "MS4_PNG_GRAYSCALE";

using namespace muse;
using namespace muse::io;
using namespace mu::app;
using namespace mu::project;
using namespace mu::notation;
using namespace mu::iex::imagesexport;
using namespace mu::converter;

namespace {

static QApplication* g_qapp = nullptr;
static std::shared_ptr<muse::IApplication> g_app;
static bool g_inited = false;
static char g_arg0[] = "mscore-cli";
static char* g_argv[] = { g_arg0, nullptr };
static int g_argc = 1;

static char* dupJson(const QJsonObject& obj)
{
    QByteArray bytes = QJsonDocument(obj).toJson(QJsonDocument::Compact);
    char* out = static_cast<char*>(std::malloc(static_cast<size_t>(bytes.size()) + 1));
    if (!out) {
        return nullptr;
    }
    std::memcpy(out, bytes.constData(), static_cast<size_t>(bytes.size()));
    out[bytes.size()] = '\0';
    return out;
}

static char* makeErrorJson(int status, const std::string& msg)
{
    return dupJson(QJsonObject{
        { "ok", false },
        { "status", status },
        { "error", QString::fromStdString(msg) },
    });
}

static QString sanitizePartFileName(const QString& raw, size_t idx)
{
    QString s = raw.trimmed();
    for (QChar& c : s) {
        if (c == '/' || c == '\\' || c == '\0' || c == ':' || c == '*' || c == '?' || c == '"' || c == '<' || c == '>' || c == '|') {
            c = '_';
        }
    }
    while (s.contains("..")) {
        s.replace("..", "_");
    }
    return (s.isEmpty() || s == ".") ? QString("Part_%1").arg(idx + 1) : s;
}

static void prepareNotationForExport(INotationPtr notation)
{
    if (!notation) {
        return;
    }
    notation->setViewMode(ViewMode::PAGE);
    if (notation->elements() && notation->elements()->msScore()) {
        auto* score = notation->elements()->msScore();
        if (!score->autoLayoutEnabled()) {
            score->doLayout();
        }
    }
}

static Ret writePerPageFormat(INotationWriterPtr writer,
                              INotationPtr notation,
                              const std::string& outDir,
                              const QString& stem,
                              const std::string& ext,
                              bool transparent,
                              QJsonArray& outFiles,
                              int& totalPages)
{
    auto elements = notation->elements();
    if (!elements) {
        return make_ret(Ret::Code::InternalError);
    }
    const size_t pageCount = elements->pages().size();
    for (size_t p = 0; p < pageCount; ++p) {
        QString fileName = QString("%1-%2.%3").arg(stem).arg(p + 1).arg(QString::fromStdString(ext));
        File file(io::path_t(outDir) + fileName.toStdString());
        if (!file.open(File::WriteOnly)) {
            return make_ret(Ret::Code::UnknownError);
        }
        INotationWriter::Options opts {
            { INotationWriter::OptionKey::UNIT_TYPE, Val(INotationWriter::UnitType::PER_PAGE) },
            { INotationWriter::OptionKey::PAGE_NUMBER, Val(static_cast<int>(p)) },
            { INotationWriter::OptionKey::TRANSPARENT_BACKGROUND, Val(transparent) },
        };
        Ret r = writer->write(notation, file, opts);
        file.close();
        if (!r) {
            return r;
        }
        outFiles.append(fileName);
        ++totalPages;
    }
    return make_ret(Ret::Code::Ok);
}

static Ret writePerPartPdf(INotationWriterPtr writer,
                           INotationPtr notation,
                           const std::string& outDir,
                           const QString& stem,
                           bool transparent,
                           QJsonArray& outFiles)
{
    QString fileName = QString("%1.pdf").arg(stem);
    File file(io::path_t(outDir) + fileName.toStdString());
    if (!file.open(File::WriteOnly)) {
        return make_ret(Ret::Code::UnknownError);
    }
    INotationWriter::Options opts {
        { INotationWriter::OptionKey::UNIT_TYPE, Val(INotationWriter::UnitType::PER_PART) },
        { INotationWriter::OptionKey::TRANSPARENT_BACKGROUND, Val(transparent) },
    };
    Ret r = writer->write(notation, file, opts);
    file.close();
    if (!r) {
        return r;
    }
    outFiles.append(fileName);
    return make_ret(Ret::Code::Ok);
}

} // namespace

static void daemon_init_qrc()
{
    Q_INIT_RESOURCE(app);
    Q_INIT_RESOURCE(wasm_share);
}

extern "C" {

EMSCRIPTEN_KEEPALIVE
int ms4_daemon_init()
{
    if (g_inited) {
        return 0;
    }

#ifdef MS4_DAEMON_LEGACY_APP_PERFORM
    QTextCodec::setCodecForLocale(QTextCodec::codecForName("UTF-8"));
#endif
    daemon_init_qrc();
    qputenv("QT_STYLE_OVERRIDE", "Fusion");
    qputenv("QML_DISABLE_DISK_CACHE", "true");
    qputenv("QT_QPA_PLATFORM", "headless");

    QCoreApplication::setApplicationName("MuseScore4");
    QCoreApplication::setOrganizationName("MuseScore");
    QCoreApplication::setOrganizationDomain("musescore.org");
    QCoreApplication::setApplicationVersion(MUSE_APP_VERSION);

    g_qapp = new QApplication(g_argc, g_argv);

    CmdOptions opts;
    opts.runMode = IApplication::RunMode::ConsoleApp;

    AppFactory factory;
    g_app = factory.newApp(opts);
#ifdef MS4_DAEMON_LEGACY_APP_PERFORM
    // Initialize modules and flush queued onStartApp callbacks without running qApp->exec().
    g_app->perform();
#else
    g_app->setup();
    g_app->setupNewContext();
#endif

    QCoreApplication::processEvents();

    g_inited = true;
    return 0;
}

EMSCRIPTEN_KEEPALIVE
char* ms4_daemon_run_job(const char* requestJson)
{
    if (!g_inited && ms4_daemon_init() != 0) {
        return makeErrorJson(500, "Failed to initialize MuseScore daemon runtime");
    }
    if (!requestJson) {
        return makeErrorJson(400, "Null request JSON");
    }

    QJsonParseError parseErr;
    QJsonDocument doc = QJsonDocument::fromJson(QByteArray(requestJson), &parseErr);
    if (parseErr.error != QJsonParseError::NoError || !doc.isObject()) {
        return makeErrorJson(400, std::string("Invalid JSON request: ") + parseErr.errorString().toStdString());
    }

    QJsonObject req = doc.object();
    std::string inPath = req.value("in").toString().toStdString();
    std::string outDir = req.value("out_dir").toString().toStdString();
    if (inPath.empty() || outDir.empty()) {
        return makeErrorJson(400, "Missing 'in' or 'out_dir'");
    }
    if (outDir.back() != '/') {
        outDir.push_back('/');
    }

    float dpi = static_cast<float>(req.value("dpi").toDouble(144.0));
    if (dpi < 36.0f || dpi > 1200.0f) {
        dpi = 144.0f;
    }
    const bool grayscale = req.value("grayscale").toBool(true);
    const bool transparent = req.value("transparent").toBool(false);
    const int trim = req.value("trim").toInt(-1);
    const bool forceMode = req.value("force").toBool(true);
    const std::string scope = req.value("scope").toString("parts").toStdString();

    bool wantPng = false, wantPdf = false, wantSvg = false, wantMeta = false;
    for (const QJsonValue& v : req.value("formats").toArray()) {
        QString f = v.toString().trimmed().toLower();
        if (f == "png") wantPng = true;
        else if (f == "pdf") wantPdf = true;
        else if (f == "svg") wantSvg = true;
        else if (f == "metajson") wantMeta = true;
    }
    if (!wantPng && !wantPdf && !wantSvg && !wantMeta) {
        wantPng = true;
    }

    auto ioc = muse::modularity::globalIoc();
    auto projectCreator = ioc->resolve<IProjectCreator>("wasm_daemon");
    auto writers = ioc->resolve<INotationWritersRegister>("wasm_daemon");
    auto globalContext = ioc->resolve<mu::context::IGlobalContext>("wasm_daemon");
    auto imgCfg = ioc->resolve<IImagesExportConfiguration>("wasm_daemon");
    if (!projectCreator || !writers || !globalContext || !imgCfg) {
        return makeErrorJson(500, "Required MuseScore services not registered");
    }

    imgCfg->setExportPngDpiResolutionOverride(dpi);
    imgCfg->setExportPngWithTransparentBackground(transparent);
    imgCfg->setExportPdfWithTransparentBackground(transparent);
    imgCfg->setExportSvgWithTransparentBackground(transparent);
    if (trim >= 0) {
        imgCfg->setTrimMarginPixelSize(trim);
    } else {
        imgCfg->setTrimMarginPixelSize(std::nullopt);
    }
    setenv(MS4_GRAYSCALE_ENV, grayscale ? "1" : "0", 1);

    auto project = projectCreator->newProject(muse::modularity::globalCtx());
    if (!project) {
        return makeErrorJson(500, "Failed to create notation project");
    }

#ifdef MS4_DAEMON_LEGACY_PROJECT_LOAD
    Ret loadRet = project->load(inPath, "", forceMode);
#else
    OpenParams openParams;
    openParams.forceMode = forceMode;
    openParams.disablePlayback = true;
    Ret loadRet = project->load(inPath, openParams);
#endif
    if (!loadRet) {
        return makeErrorJson(422, std::string("Failed to load score: ") + loadRet.toString());
    }

    globalContext->setCurrentProject(project);
    DEFER {
        globalContext->setCurrentProject(nullptr);
        project.reset();
        QPixmapCache::clear();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    };

    IMasterNotationPtr masterNotation = project->masterNotation();
    if (!masterNotation || !masterNotation->notation()) {
        return makeErrorJson(422, "Loaded project has no master notation");
    }

    auto pngWriter = wantPng ? writers->writer("png") : nullptr;
    auto pdfWriter = wantPdf ? writers->writer("pdf") : nullptr;
    auto svgWriter = wantSvg ? writers->writer("svg") : nullptr;

    QJsonArray outFiles;
    QJsonArray partNames;
    int totalPages = 0;

    auto exportNotation = [&](INotationPtr notation, const QString& stem, const char* label) -> char* {
        prepareNotationForExport(notation);
        if (wantPng && pngWriter) {
            Ret r = writePerPageFormat(pngWriter, notation, outDir, stem, "png", transparent, outFiles, totalPages);
            if (!r) return makeErrorJson(500, std::string(label) + "PNG export failed: " + r.toString());
        }
        if (wantSvg && svgWriter) {
            int svgPages = 0;
            Ret r = writePerPageFormat(svgWriter, notation, outDir, stem, "svg", transparent, outFiles, svgPages);
            if (!r) return makeErrorJson(500, std::string(label) + "SVG export failed: " + r.toString());
        }
        if (wantPdf && pdfWriter) {
            Ret r = writePerPartPdf(pdfWriter, notation, outDir, stem, transparent, outFiles);
            if (!r) return makeErrorJson(500, std::string(label) + "PDF export failed: " + r.toString());
        }
        return nullptr;
    };

    if (wantMeta) {
        prepareNotationForExport(masterNotation->notation());
        RetVal<std::string> metaRv = NotationMeta::metaJson(masterNotation->notation());
        if (!metaRv.ret) {
            return makeErrorJson(500, std::string("metajson failed: ") + metaRv.ret.toString());
        }
        ByteArray bytes(metaRv.val.data(), metaRv.val.size());
        if (!File::writeFile(io::path_t(outDir) + "meta.json", bytes)) {
            return makeErrorJson(500, "Failed writing meta.json");
        }
        outFiles.append("meta.json");
    }

    if (scope == "full" || scope == "both") {
        if (char* err = exportNotation(masterNotation->notation(), QStringLiteral("score"), "")) {
            return err;
        }
    }

    if (scope == "parts" || scope == "both") {
        ExcerptNotationList excerpts = masterNotation->excerpts();
        std::unordered_map<std::string, int> seen;
        for (size_t i = 0; i < excerpts.size(); ++i) {
            IExcerptNotationPtr ex = excerpts[i];
            if (!ex || !ex->notation()) {
                continue;
            }
            QString stem = sanitizePartFileName(ex->notation()->name(), i);
            const int count = ++seen[stem.toStdString()];
            if (count > 1) {
                stem = QString("%1_%2").arg(stem).arg(count);
            }
            partNames.append(stem);
            if (char* err = exportNotation(ex->notation(), stem, "Part ")) {
                return err;
            }
        }
    }

    return dupJson(QJsonObject{
        { "ok", true },
        { "parts", partNames },
        { "files", outFiles },
        { "pages", totalPages },
    });
}

} // extern "C"

#endif // MUE_CONFIGURATION_IS_WASMCLI
