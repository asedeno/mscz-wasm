// SPDX-License-Identifier: GPL-3.0-only
#include "startupscenario.h"

using namespace mu::appshell;

const mu::project::ProjectFile& StartupScenario::startupScoreFile() const
{
    static mu::project::ProjectFile file;
    return file;
}

void StartupScenario::runAfterSplashScreen()
{
    interactive()->open("musescore://notation");
    m_startupCompleted = true;
}
