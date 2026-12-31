// SPDX-License-Identifier: GPL-3.0-only
#include "webbridgemodule.h"

#include "internal/webinteractive.h"
#include "webapi.h"

using namespace mu::webbridge;

std::string WebBridgeModule::moduleName() const
{
    return "webbridge";
}

void WebBridgeModule::registerExports()
{
    ioc()->unregister<muse::IInteractive>(moduleName());
    ioc()->registerExport<muse::IInteractive>(moduleName(), new WebInteractive(iocContext()));
}

void WebBridgeModule::onInit(const muse::IApplication::RunMode&)
{
    WebApi::instance()->init();
}

void WebBridgeModule::onDeinit()
{
    WebApi::instance()->deinit();
}
