// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include "global/internal/interactive.h"

namespace mu::webbridge {
class WebInteractive : public muse::Interactive
{
public:
    explicit WebInteractive(const muse::modularity::ContextPtr& ctx)
        : muse::Interactive(ctx) {}

    using muse::Interactive::open;

    Result question(const std::string& contentTitle, const std::string& text, const Buttons& buttons,
                    const Button& def = Button::NoButton, const Options& options = {},
                    const std::string& dialogTitle = "") const override;
    Result question(const std::string& contentTitle, const Text& text, const ButtonDatas& buttons,
                    int defBtn = int(Button::NoButton), const Options& options = {},
                    const std::string& dialogTitle = "") const override;

    Result info(const std::string& contentTitle, const std::string& text, const Buttons& buttons = {},
                int defBtn = int(Button::NoButton), const Options& options = {},
                const std::string& dialogTitle = "") const override;
    Result info(const std::string& contentTitle, const Text& text, const ButtonDatas& buttons = {},
                int defBtn = int(Button::NoButton), const Options& options = {},
                const std::string& dialogTitle = "") const override;

    Result warning(const std::string& contentTitle, const std::string& text, const Buttons& buttons = {},
                   const Button& def = Button::NoButton, const Options& options = { WithIcon },
                   const std::string& dialogTitle = "") const override;
    Result warning(const std::string& contentTitle, const Text& text, const ButtonDatas& buttons = {},
                   int defBtn = int(Button::NoButton), const Options& options = { WithIcon },
                   const std::string& dialogTitle = "") const override;
    Result warning(const std::string& contentTitle, const Text& text, const std::string& detailedText,
                   const ButtonDatas& buttons = {}, int defBtn = int(Button::NoButton),
                   const Options& options = { WithIcon }, const std::string& dialogTitle = "") const override;

    Result error(const std::string& contentTitle, const std::string& text, const Buttons& buttons = {},
                 const Button& def = Button::NoButton, const Options& options = { WithIcon },
                 const std::string& dialogTitle = "") const override;
    Result error(const std::string& contentTitle, const Text& text, const ButtonDatas& buttons = {},
                 int defBtn = int(Button::NoButton), const Options& options = { WithIcon },
                 const std::string& dialogTitle = "") const override;
    Result error(const std::string& contentTitle, const Text& text, const std::string& detailedText,
                 const ButtonDatas& buttons = {}, int defBtn = int(Button::NoButton),
                 const Options& options = { WithIcon }, const std::string& dialogTitle = "") const override;

    muse::Ret showProgress(const std::string& title, muse::Progress* progress) const override;

    muse::io::path_t selectOpeningFile(const QString& title, const muse::io::path_t& dir,
                                       const std::vector<std::string>& filter) override;
    muse::io::path_t selectSavingFile(const QString& title, const muse::io::path_t& path,
                                      const std::vector<std::string>& filter, bool confirmOverwrite = true) override;
    muse::io::path_t selectDirectory(const QString& title, const muse::io::path_t& dir) override;
    muse::io::paths_t selectMultipleDirectories(const QString& title, const muse::io::path_t& dir,
                                                const muse::io::paths_t& selectedDirectories) override;

    QColor selectColor(const QColor& color = Qt::white, const QString& title = "") override;
    bool isSelectColorOpened() const override;

    muse::RetVal<muse::Val> open(const muse::UriQuery& uri) const override;
};
}
