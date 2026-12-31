// SPDX-License-Identifier: GPL-3.0-only
#ifndef MU_APPSHELL_APPSHELLMODULE_H
#define MU_APPSHELL_APPSHELLMODULE_H

#include "modularity/imodulesetup.h"

namespace mu::appshell {
class AppShellModule : public muse::modularity::IModuleSetup
{
public:
    std::string moduleName() const override;

    void registerExports() override;
    void resolveImports() override;
    void registerResources() override;
    void registerUiTypes() override;
};
}

#endif // MU_APPSHELL_APPSHELLMODULE_H
