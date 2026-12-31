// SPDX-License-Identifier: GPL-3.0-only
#include "webinteractive.h"

#include "../webapi.h"
#include "log.h"

using namespace muse;
using namespace mu::webbridge;

static IInteractive::Result nonBlockingDefaultResult(const char* kind, const std::string& title, const std::string& text, int defBtn)
{
    LOGW() << "[WebInteractive:" << kind << "] " << title << " - " << text;
    return IInteractive::Result(defBtn != int(IInteractive::Button::NoButton) ? defBtn : int(IInteractive::Button::Ok));
}

IInteractive::Result WebInteractive::question(const std::string& t, const std::string& body, const Buttons&, const Button& def, const Options&, const std::string&) const
{
    return nonBlockingDefaultResult("question", t, body, int(def));
}

IInteractive::Result WebInteractive::question(const std::string& t, const Text& body, const ButtonDatas&, int defBtn, const Options&, const std::string&) const
{
    return nonBlockingDefaultResult("question", t, body.text, defBtn);
}

IInteractive::Result WebInteractive::info(const std::string& t, const std::string& body, const Buttons&, int defBtn, const Options&, const std::string&) const
{
    return nonBlockingDefaultResult("info", t, body, defBtn);
}

IInteractive::Result WebInteractive::info(const std::string& t, const Text& body, const ButtonDatas&, int defBtn, const Options&, const std::string&) const
{
    return nonBlockingDefaultResult("info", t, body.text, defBtn);
}

IInteractive::Result WebInteractive::warning(const std::string& t, const std::string& body, const Buttons&, const Button& def, const Options&, const std::string&) const
{
    return nonBlockingDefaultResult("warning", t, body, int(def));
}

IInteractive::Result WebInteractive::warning(const std::string& t, const Text& body, const ButtonDatas&, int defBtn, const Options&, const std::string&) const
{
    return nonBlockingDefaultResult("warning", t, body.text, defBtn);
}

IInteractive::Result WebInteractive::warning(const std::string& t, const Text& body, const std::string&, const ButtonDatas&, int defBtn, const Options&, const std::string&) const
{
    return nonBlockingDefaultResult("warning", t, body.text, defBtn);
}

IInteractive::Result WebInteractive::error(const std::string& t, const std::string& body, const Buttons&, const Button& def, const Options&, const std::string&) const
{
    return nonBlockingDefaultResult("error", t, body, int(def));
}

IInteractive::Result WebInteractive::error(const std::string& t, const Text& body, const ButtonDatas&, int defBtn, const Options&, const std::string&) const
{
    return nonBlockingDefaultResult("error", t, body.text, defBtn);
}

IInteractive::Result WebInteractive::error(const std::string& t, const Text& body, const std::string&, const ButtonDatas&, int defBtn, const Options&, const std::string&) const
{
    return nonBlockingDefaultResult("error", t, body.text, defBtn);
}

Ret WebInteractive::showProgress(const std::string&, Progress*) const
{
    return make_ok();
}

io::path_t WebInteractive::selectOpeningFile(const QString&, const io::path_t&, const std::vector<std::string>&)
{
#ifdef Q_OS_WASM
    WebApi::instance()->openFileDialog();
#endif
    return io::path_t();
}

io::path_t WebInteractive::selectSavingFile(const QString&, const io::path_t& path, const std::vector<std::string>&, bool)
{
    return path.empty() ? io::path_t("/mu/temp/current.mscz") : path;
}

io::path_t WebInteractive::selectDirectory(const QString&, const io::path_t&)
{
    return io::path_t();
}

io::paths_t WebInteractive::selectMultipleDirectories(const QString&, const io::path_t&, const io::paths_t& selected)
{
    return selected;
}

QColor WebInteractive::selectColor(const QColor& color, const QString&)
{
    return color;
}

bool WebInteractive::isSelectColorOpened() const
{
    return false;
}

RetVal<Val> WebInteractive::open(const UriQuery& uri) const
{
    // Never spin a nested modal QEventLoop on single-threaded Wasm (no Asyncify).
    UriQuery q = uri;
    q.addParam("sync", Val(false));
    return muse::Interactive::open(q);
}
