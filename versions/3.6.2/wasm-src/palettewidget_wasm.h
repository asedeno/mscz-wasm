//=============================================================================
//  Pure-QWidget GPL-2.0 Docked PaletteWidget for MuseScore 3.6.2 (WebAssembly)
//  SPDX-License-Identifier: GPL-2.0-only
//  Copyright (c) 2026 Alejandro R. Sedeño and contributors
//  Licensed under the GNU General Public License version 2.0 only.
//=============================================================================

#ifndef __PALETTEWIDGET_WASM_H__
#define __PALETTEWIDGET_WASM_H__

#include <QDockWidget>
#include <QJsonArray>
#include <QJsonObject>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QScrollArea>
#include <QSet>
#include <QSplitter>
#include <QStringList>
#include <QTimer>
#include <QVBoxLayout>
#include <QVector>

namespace Ms {

class Palette;
class PaletteWorkspace;

class PaletteWidget : public QDockWidget
      {
      Q_OBJECT

      struct PaletteEntry {
            Palette* palette;
            QWidget* section;
            QString title;
            QString filePath;
            bool isCustom;
            };

      PaletteWorkspace* _workspace = nullptr;
      QLineEdit* _searchBox = nullptr;
      QSplitter* _splitter = nullptr;
      QListWidget* _categoryList = nullptr;
      QScrollArea* _scrollArea = nullptr;
      QWidget* _accordionContainer = nullptr;
      QVBoxLayout* _accordionLayout = nullptr;
      QVector<PaletteEntry> _entries;
      QStringList _customPaletteFiles;
      QStringList _paletteOrder;
      QPushButton* _newBtn = nullptr;
      QPushButton* _exportBtn = nullptr;
      QPushButton* _deleteBtn = nullptr;
      QTimer* _layoutNotifyTimer = nullptr;
      bool _populated = false;
      bool wasShown = false;
      bool _suppressLayoutNotify = false;
      bool _userAdjustedSplitter = false;

      void populatePalettes();
      void applyDefaultSplitterSizes();
      void clearPalettePages();
      void addPalettePage(Palette* sp, bool isCustom = false, const QString& filePath = QString());
      void movePalette(int idx, int delta);
      void syncVisiblePalettes();
      void applySelectionByNames(const QSet<QString>& wanted, const QString& preferredSelection = QString());
      int activeCustomPaletteRow() const;
      void filterPalettes(const QString& text);
      void retranslate();
      void ensureWorkspaceConnections();
      void updateCustomToolbarState();
      void persistCustomPalette(int index, bool triggerDownload = false);
      void scheduleLayoutNotify();
      void emitLayoutChanged();

   private slots:
      void onWorkspacePalettesChanged();
      void onNewCustomPalette();
      void onExportCustomPalette();
      void onDeleteCustomPalette();

   public:
      PaletteWidget(PaletteWorkspace* w, QWidget* parent = nullptr, Qt::WindowFlags flags = Qt::WindowFlags());

      void ensurePopulated();
      void rebuildPalettes(const QString& preferredSelection = QString());
      bool loadCustomPaletteFile(const QString& path, QString* outName = nullptr, int* outCells = nullptr);
      bool savePaletteToBytes(const QString& nameOrTitle, QByteArray* outBytes, QString* outFilename = nullptr);
      int paletteCount() const { return _entries.size(); }
      QJsonArray paletteSummaryJson() const;
      QJsonObject paletteLayoutJson() const;
      void applyPaletteLayout(const QJsonObject& layout);

      void activateSearchBox();
      void applyCurrentPaletteElement();
      void notifyElementDraggedToScoreView();

      void showEvent(QShowEvent* event) override;
      void resizeEvent(QResizeEvent* event) override;
      void changeEvent(QEvent* evt) override;
      };

} // namespace Ms

#endif // __PALETTEWIDGET_WASM_H__
