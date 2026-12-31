// SPDX-License-Identifier: GPL-3.0-only
#include "appshellmodule.h"

#include <QQmlEngine>

#include "modularity/ioc.h"
#include "ui/iinteractiveuriregister.h"

#include "internal/startupscenario.h"
#include "view/navigableappmenumodel.h"

using namespace mu::appshell;
using namespace muse;
using namespace muse::ui;

static void appshell_init_qrc()
{
    Q_INIT_RESOURCE(appshell);
}

std::string AppShellModule::moduleName() const
{
    return "appshell";
}

void AppShellModule::registerExports()
{
    ioc()->registerExport<IStartupScenario>(moduleName(), new StartupScenario(iocContext()));
}

void AppShellModule::resolveImports()
{
    if (auto ir = ioc()->resolve<IInteractiveUriRegister>(moduleName())) {
        ir->registerUri(Uri("musescore://notation"), ContainerMeta(ContainerType::PrimaryPage));
    }
}

void AppShellModule::registerResources()
{
    appshell_init_qrc();
}

void AppShellModule::registerUiTypes()
{
    qmlRegisterType<NavigableAppMenuModel>("MuseScore.AppShell", 1, 0, "AppMenuModel");
}
