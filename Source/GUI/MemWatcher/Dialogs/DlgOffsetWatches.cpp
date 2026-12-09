#include "DlgOffsetWatches.h"

#include <QDialogButtonBox>
#include <QFormLayout>
#include <QLabel>
#include <QMessageBox>
#include <QVBoxLayout>

DlgOffsetWatches::DlgOffsetWatches(QWidget* const parent) : QDialog(parent)
{
  setWindowTitle(tr("Offset Addresses"));

  m_txbOffset = new QLineEdit(this);
  m_txbOffset->setPlaceholderText(tr("Hexadecimal, e.g. 1C or -1C"));
  m_txbFind = new QLineEdit(this);
  m_txbFind->setPlaceholderText(tr("Optional"));
  m_txbReplace = new QLineEdit(this);
  m_chkCopies = new QCheckBox(tr("Apply to copies (keep the original watches)"), this);

  QLabel* const lblHelp{
      new QLabel(tr("The offset is added to the address of every selected watch, including the "
                    "ones in selected groups. For pointers, it is added to the base address."),
                 this)};
  lblHelp->setWordWrap(true);

  QFormLayout* const formLayout{new QFormLayout};
  formLayout->setLabelAlignment(Qt::AlignRight);
  formLayout->addRow(tr("Offset:"), m_txbOffset);
  formLayout->addRow(tr("Find in labels:"), m_txbFind);
  formLayout->addRow(tr("Replace with:"), m_txbReplace);

  QDialogButtonBox* const buttonBox{
      new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel)};
  connect(buttonBox, &QDialogButtonBox::accepted, this, &DlgOffsetWatches::accept);
  connect(buttonBox, &QDialogButtonBox::rejected, this, &DlgOffsetWatches::reject);

  QVBoxLayout* const mainLayout{new QVBoxLayout};
  mainLayout->addWidget(lblHelp);
  mainLayout->addLayout(formLayout);
  mainLayout->addWidget(m_chkCopies);
  mainLayout->addWidget(buttonBox);
  setLayout(mainLayout);
}

bool DlgOffsetWatches::parseOffset(const QString& text, s64& offset)
{
  QString trimmed{text.trimmed()};
  if (trimmed.isEmpty())
  {
    offset = 0;
    return true;
  }

  bool negative{false};
  if (trimmed.startsWith('-') || trimmed.startsWith('+'))
  {
    negative = trimmed.startsWith('-');
    trimmed = trimmed.mid(1).trimmed();
  }
  if (trimmed.startsWith("0x", Qt::CaseInsensitive))
    trimmed = trimmed.mid(2);

  bool ok{};
  const qulonglong magnitude{trimmed.toULongLong(&ok, 16)};
  if (!ok || magnitude > 0xFFFFFFFFULL)
    return false;
  offset = negative ? -static_cast<s64>(magnitude) : static_cast<s64>(magnitude);
  return true;
}

void DlgOffsetWatches::accept()
{
  if (!parseOffset(m_txbOffset->text(), m_offset))
  {
    QMessageBox::critical(this, tr("Invalid offset"),
                          tr("The offset must be a hexadecimal number, optionally preceded by - "
                             "or +."));
    return;
  }
  QDialog::accept();
}

s64 DlgOffsetWatches::getOffset() const
{
  return m_offset;
}

QString DlgOffsetWatches::getFindText() const
{
  return m_txbFind->text();
}

QString DlgOffsetWatches::getReplaceText() const
{
  return m_txbReplace->text();
}

bool DlgOffsetWatches::applyToCopies() const
{
  return m_chkCopies->isChecked();
}
