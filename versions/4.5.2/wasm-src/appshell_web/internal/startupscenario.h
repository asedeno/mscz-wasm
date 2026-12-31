// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include "appshell/internal/istartupscenario.h"
#include "global/modularity/ioc.h"
#include "global/iinteractive.h"

namespace mu::appshell {
class StartupScenario : public IStartupScenario, public muse::Injectable, public muse::async::Asyncable
{
    muse::Inject<muse::IInteractive> interactive = { this };

public:
    explicit StartupScenario(const muse::modularity::ContextPtr& iocCtx)
        : muse::Injectable(iocCtx) {}

    void setStartupType(const std::optional<std::string>&) override {}
    bool isStartWithNewFileAsSecondaryInstance() const override { return false; }
    const project::ProjectFile& startupScoreFile() const override;
    void setStartupScoreFile(const std::optional<project::ProjectFile>&) override {}
    void runOnSplashScreen() override {}
    void runAfterSplashScreen() override;
    bool startupCompleted() const override { return m_startupCompleted; }

private:
    bool m_startupCompleted = false;
};
}
