// SPDX-License-Identifier: GPL-3.0-only
#include "appmenumodel.h"

#include "types/translatablestring.h"
#include "log.h"

using namespace muse;
using namespace mu::appshell;
using namespace muse::uicomponents;
using namespace muse::actions;

AppMenuModel::AppMenuModel(QObject* parent)
    : AbstractMenuModel(parent)
{
}

void AppMenuModel::load()
{
    TRACEFUNC;

    AbstractMenuModel::load();

    setItems({
        makeFileMenu(),
        makeEditMenu(),
        makeViewMenu(),
        makeAddMenu(),
        makeFormatMenu(),
        makeToolsMenu(),
    });

    setupConnections();
}

bool AppMenuModel::isGlobalMenuAvailable()
{
    return uiConfiguration()->isGlobalMenuAvailable();
}

void AppMenuModel::setupConnections()
{
    globalContext()->currentNotationChanged().onNotify(this, [this]() {
        if (auto stack = undoStack()) {
            stack->stackChanged().onNotify(this, [this]() { updateUndoRedoItems(); });
        }
        updateUndoRedoItems();
    });
}

MenuItem* AppMenuModel::makeFileMenu()
{
    MenuItemList fileItems {
        makeMenuItem("file-new"),
        makeMenuItem("file-open"),
        makeSeparator(),
        makeMenuItem("file-save"),
        makeSeparator(),
        makeMenuItem("parts"),
    };
    return makeMenu(TranslatableString("appshell/menu/file", "&File"), fileItems, "menu-file");
}

MenuItem* AppMenuModel::makeEditMenu()
{
    MenuItemList editItems {
        makeMenuItem("undo"),
        makeMenuItem("redo"),
        makeSeparator(),
        makeMenuItem("notation-cut"),
        makeMenuItem("notation-copy"),
        makeMenuItem("notation-paste"),
        makeMenuItem("notation-paste-half"),
        makeMenuItem("notation-paste-double"),
        makeMenuItem("notation-swap"),
        makeMenuItem("notation-delete"),
        makeSeparator(),
        makeMenuItem("notation-select-all"),
        makeMenuItem("notation-select-section"),
        makeMenuItem("find"),
    };
    return makeMenu(TranslatableString("appshell/menu/edit", "&Edit"), editItems, "menu-edit");
}

mu::notation::INotationUndoStackPtr AppMenuModel::undoStack() const
{
    mu::notation::INotationPtr notation = globalContext()->currentNotation();
    return notation ? notation->undoStack() : nullptr;
}

void AppMenuModel::updateUndoRedoItems()
{
    auto stack = undoStack();

    MenuItem& undoItem = findItem(ActionCode("undo"));
    const TranslatableString undoActionName = stack ? stack->topMostUndoActionName() : TranslatableString();
    undoItem.setTitle(undoActionName.isEmpty()
                      ? TranslatableString("action", "Undo")
                      : TranslatableString("action", "Undo ‘%1’").arg(undoActionName));

    MenuItem& redoItem = findItem(ActionCode("redo"));
    const TranslatableString redoActionName = stack ? stack->topMostRedoActionName() : TranslatableString();
    redoItem.setTitle(redoActionName.isEmpty()
                      ? TranslatableString("action", "Redo")
                      : TranslatableString("action", "Redo ‘%1’").arg(redoActionName));
}

MenuItem* AppMenuModel::makeViewMenu()
{
    MenuItemList viewItems {
        makeMenuItem("masterpalette"),
        makeSeparator(),
        makeMenu(TranslatableString("appshell/menu/view", "&Show"), makeShowItems(), "menu-show"),
    };
    return makeMenu(TranslatableString("appshell/menu/view", "&View"), viewItems, "menu-view");
}

MenuItem* AppMenuModel::makeAddMenu()
{
    MenuItemList addItems {
        makeMenu(TranslatableString("appshell/menu/add", "&Notes"), makeNotesItems(), "menu-notes"),
        makeMenu(TranslatableString("appshell/menu/add", "&Intervals"), makeIntervalsItems(), "menu-intervals"),
        makeMenu(TranslatableString("appshell/menu/add", "T&uplets"), makeTupletsItems(), "menu-tuplets"),
        makeSeparator(),
        makeMenu(TranslatableString("appshell/menu/add", "&Measures"), makeMeasuresItems(), "menu-measures"),
        makeMenu(TranslatableString("appshell/menu/add", "&Frames"), makeFramesItems(), "menu-frames"),
        makeMenu(TranslatableString("appshell/menu/add", "&Text"), makeTextItems(), "menu-text"),
        makeMenu(TranslatableString("appshell/menu/add", "&Lines"), makeLinesItems(), "menu-lines"),
    };
    return makeMenu(TranslatableString("appshell/menu/add", "&Add"), addItems, "menu-add");
}

MenuItem* AppMenuModel::makeFormatMenu()
{
    MenuItemList stretchItems {
        makeMenuItem("stretch+"),
        makeMenuItem("stretch-"),
        makeMenuItem("reset-stretch"),
    };
    MenuItemList formatItems {
        makeMenuItem("edit-style"),
        makeMenuItem("page-settings"),
        makeSeparator(),
        makeMenuItem("measures-per-system"),
        makeMenu(TranslatableString("appshell/menu/format", "Str&etch"), stretchItems, "menu-stretch"),
        makeSeparator(),
        makeMenuItem("reset-text-style-overrides"),
        makeMenuItem("reset-beammode"),
        makeMenuItem("reset"),
        makeMenuItem("reset-to-default-layout"),
    };
    return makeMenu(TranslatableString("appshell/menu/format", "F&ormat"), formatItems, "menu-format");
}

MenuItem* AppMenuModel::makeToolsMenu()
{
    MenuItemList voicesItems {
        makeMenuItem("voice-x12"), makeMenuItem("voice-x13"), makeMenuItem("voice-x14"),
        makeMenuItem("voice-x23"), makeMenuItem("voice-x24"), makeMenuItem("voice-x34"),
    };
    MenuItemList measuresItems {
        makeMenuItem("split-measure"),
        makeMenuItem("join-measures"),
    };
    MenuItemList toolsItems {
        makeMenuItem("transpose"),
        makeSeparator(),
        makeMenuItem("explode"),
        makeMenuItem("implode"),
        makeMenuItem("realize-chord-symbols"),
        makeMenu(TranslatableString("appshell/menu/tools", "&Voices"), voicesItems, "menu-voices"),
        makeMenu(TranslatableString("appshell/menu/tools", "&Measures"), measuresItems, "menu-tools-measures"),
        makeMenuItem("time-delete"),
        makeSeparator(),
        makeMenuItem("slash-fill"),
        makeMenuItem("slash-rhythm"),
        makeSeparator(),
        makeMenuItem("pitch-spell"),
        makeMenuItem("reset-groupings"),
        makeMenuItem("resequence-rehearsal-marks"),
        makeSeparator(),
        makeMenuItem("del-empty-measures"),
    };
    return makeMenu(TranslatableString("appshell/menu/tools", "&Tools"), toolsItems, "menu-tools");
}

MenuItemList AppMenuModel::makeNotesItems()
{
    return {
        makeMenuItem("note-input"), makeSeparator(),
        makeMenuItem("note-c"), makeMenuItem("note-d"), makeMenuItem("note-e"), makeMenuItem("note-f"),
        makeMenuItem("note-g"), makeMenuItem("note-a"), makeMenuItem("note-b"), makeSeparator(),
        makeMenuItem("chord-c"), makeMenuItem("chord-d"), makeMenuItem("chord-e"), makeMenuItem("chord-f"),
        makeMenuItem("chord-g"), makeMenuItem("chord-a"), makeMenuItem("chord-b"),
    };
}

MenuItemList AppMenuModel::makeIntervalsItems()
{
    return {
        makeMenuItem("interval1"), makeMenuItem("interval2"), makeMenuItem("interval3"),
        makeMenuItem("interval4"), makeMenuItem("interval5"), makeMenuItem("interval6"),
        makeMenuItem("interval7"), makeMenuItem("interval8"), makeMenuItem("interval9"), makeMenuItem("interval10"),
        makeSeparator(),
        makeMenuItem("interval-2"), makeMenuItem("interval-3"), makeMenuItem("interval-4"),
        makeMenuItem("interval-5"), makeMenuItem("interval-6"), makeMenuItem("interval-7"),
        makeMenuItem("interval-8"), makeMenuItem("interval-9"), makeMenuItem("interval-10"),
    };
}

MenuItemList AppMenuModel::makeTupletsItems()
{
    return {
        makeMenuItem("duplet"), makeMenuItem("triplet"), makeMenuItem("quadruplet"),
        makeMenuItem("quintuplet"), makeMenuItem("sextuplet"), makeMenuItem("septuplet"),
        makeMenuItem("octuplet"), makeMenuItem("nonuplet"), makeMenuItem("tuplet-dialog"),
    };
}

MenuItemList AppMenuModel::makeMeasuresItems()
{
    return {
        makeMenuItem("insert-measures-after-selection", TranslatableString("notation", "Insert &after selection…")),
        makeMenuItem("insert-measures", TranslatableString("notation", "Insert &before selection…")),
        makeSeparator(),
        makeMenuItem("insert-measures-at-start-of-score", TranslatableString("notation", "Insert at &start of score…")),
        makeMenuItem("append-measures", TranslatableString("notation", "Insert at &end of score…")),
    };
}

MenuItemList AppMenuModel::makeFramesItems()
{
    return {
        makeMenuItem("insert-hbox"), makeMenuItem("insert-vbox"), makeMenuItem("insert-textframe"),
        makeSeparator(),
        makeMenuItem("append-hbox"), makeMenuItem("append-vbox"), makeMenuItem("append-textframe"),
    };
}

MenuItemList AppMenuModel::makeTextItems()
{
    return {
        makeMenuItem("title-text"), makeMenuItem("subtitle-text"), makeMenuItem("composer-text"),
        makeMenuItem("poet-text"), makeMenuItem("part-text"), makeSeparator(),
        makeMenuItem("system-text"), makeMenuItem("staff-text"), makeMenuItem("add-dynamic"),
        makeMenuItem("expression-text"), makeMenuItem("rehearsalmark-text"), makeMenuItem("instrument-change-text"),
        makeMenuItem("fingering-text"), makeSeparator(),
        makeMenuItem("sticking-text"), makeMenuItem("chord-text"), makeMenuItem("roman-numeral-text"),
        makeMenuItem("nashville-number-text"), makeMenuItem("lyrics"), makeMenuItem("figured-bass"),
        makeMenuItem("tempo"),
    };
}

MenuItemList AppMenuModel::makeLinesItems()
{
    return {
        makeMenuItem("add-slur"), makeMenuItem("add-hairpin"), makeMenuItem("add-hairpin-reverse"),
        makeMenuItem("add-8va"), makeMenuItem("add-8vb"), makeMenuItem("add-noteline"),
    };
}

MenuItemList AppMenuModel::makeShowItems()
{
    return {
        makeMenuItem("show-invisible"), makeMenuItem("show-unprintable"), makeMenuItem("show-frames"),
        makeMenuItem("show-pageborders"), makeMenuItem("show-irregular"), makeMenuItem("show-soundflags"),
    };
}
