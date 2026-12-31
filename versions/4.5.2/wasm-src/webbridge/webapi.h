// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <string>
#include <unordered_map>
#include <vector>
#include <QString>
#include "global/async/asyncable.h"
#include "global/modularity/ioc.h"
#include "global/iinteractive.h"
#include "actions/iactionsdispatcher.h"
#include "context/iglobalcontext.h"
#include "audio/iaudioconfiguration.h"
#include "ui/iuiconfiguration.h"
#include "palette/internal/ipaletteprovider.h"

namespace mu::webbridge {
class WebApi : public muse::async::Asyncable
{
    inline static muse::GlobalInject<muse::IInteractive> interactive;
    inline static muse::GlobalInject<muse::actions::IActionsDispatcher> dispatcher;
    inline static muse::GlobalInject<mu::context::IGlobalContext> globalContext;
    inline static muse::GlobalInject<muse::audio::IAudioConfiguration> audioConfiguration;
    inline static muse::GlobalInject<muse::ui::IUiConfiguration> uiConfiguration;
    inline static muse::GlobalInject<mu::palette::IPaletteProvider> paletteProvider;

public:
    WebApi() = default;

    static WebApi* instance();

    void init();
    void deinit();

    void load(const void* source, unsigned int len);
    void save();
    void openFileDialog();
    void startAudioProcessing();
    void reloadSoundFonts();
    void setTheme(bool dark, const char* overridesJson = nullptr);
    int loadPalette(const void* source, unsigned int len, const char* filename, bool isSite);
    int deletePalette(const char* filenameOrName);

private:
    void onProjectSaved(const muse::io::path_t& path, mu::project::SaveMode mode);
    void onUserPaletteTreeChanged();

    struct TrackedPalette {
        QString id;
        QString name;
        QString filename;
        muse::ByteArray lastBytes;
    };

    TrackedPalette* findTracked(const QString& id, const QString& name, const QString& filename = QString());

    project::INotationProjectPtr m_currentProject;
    std::vector<TrackedPalette> m_trackedCustomPalettes;
    std::unordered_map<std::string, muse::ByteArray> m_sitePaletteBackups;
    bool m_hasCustomTheme = false;
};
}
