#pragma once

#include <QLineEdit>
#include <QPushButton>
#include <QWidget>

#include "MemViewer.h"

#include "../../Structs/StructTreeNode.h"
#include "../Widgets/AddressInputWidget.h"

class MemViewerWidget : public QWidget
{
  Q_OBJECT

public:
  explicit MemViewerWidget(QWidget* parent);
  ~MemViewerWidget() override;

  MemViewerWidget(const MemViewerWidget&) = delete;
  MemViewerWidget(MemViewerWidget&&) = delete;
  MemViewerWidget& operator=(const MemViewerWidget&) = delete;
  MemViewerWidget& operator=(MemViewerWidget&&) = delete;

  void onJumpToAddressTextChanged();
  void onGoToMEM1Start();
  void onGoToSecondaryRAMStart();
  QTimer* getUpdateTimer() const;
  void hookStatusChanged(bool hook);
  void onMEM2StatusChanged(bool enabled);
  void goToAddress(u32 address);
  void setStructDefs(StructTreeNode* baseNode);
  void setWatchModel(const MemWatchModel* watchModel);

signals:
  void mustUnhook();
  void addWatchRequested(MemWatchEntry* entry);

private:
  void initialiseWidgets();
  void makeLayouts();
  void updateSelectionInfo();

  AddressInputWidget* m_txtJumpAddress{};
  QPushButton* m_btnGoToMEM1Start{};
  QPushButton* m_btnGoToSecondaryRAMStart{};
  QTimer* m_updateMemoryTimer{};
  MemViewer* m_memViewer{};
  QLineEdit* m_txtSelAddress{};
  QLineEdit* m_txtSelHex{};
  QLineEdit* m_txtSelSigned{};
  QLineEdit* m_txtSelUnsigned{};
  QLineEdit* m_txtSelFloat{};
  QLineEdit* m_txtSelDouble{};
  QLineEdit* m_txtSelBinary{};
};
