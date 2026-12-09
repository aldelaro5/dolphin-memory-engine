#pragma once

#include <QCheckBox>
#include <QDialog>
#include <QLineEdit>

#include "../../../Common/CommonTypes.h"

class DlgOffsetWatches : public QDialog
{
public:
  explicit DlgOffsetWatches(QWidget* parent);

  s64 getOffset() const;
  QString getFindText() const;
  QString getReplaceText() const;
  bool applyToCopies() const;

  void accept() override;

  static bool parseOffset(const QString& text, s64& offset);

private:
  QLineEdit* m_txbOffset{};
  QLineEdit* m_txbFind{};
  QLineEdit* m_txbReplace{};
  QCheckBox* m_chkCopies{};
  s64 m_offset{};
};
