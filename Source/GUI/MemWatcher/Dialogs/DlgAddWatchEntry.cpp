#include "DlgAddWatchEntry.h"

#include <QApplication>
#include <QClipboard>
#include <QDialogButtonBox>
#include <QFontDatabase>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QMenu>
#include <QMessageBox>
#include <QSignalBlocker>
#include <QVBoxLayout>
#include <QtGlobal>
#include <algorithm>
#include <sstream>

#include "../../../Common/ExpressionEvaluator.h"
#include "../../../DolphinProcess/DolphinAccessor.h"
#include "../../GUICommon.h"

DlgAddWatchEntry::DlgAddWatchEntry(const bool newEntry, MemWatchEntry* const entry,
                                   QVector<QString> const structs, QWidget* const parent,
                                   bool isForStructField, int arrayDepth)
    : QDialog(parent)
{
  m_isForStructField = isForStructField;
  m_structNames = structs;
  m_structNames.push_front(QString());
  m_curArrayDepth = arrayDepth;
  if (arrayDepth > 0)
    setWindowTitle((newEntry ? tr("Add Watch for Container at level %1") :
                               tr("Edit Watch for Container at level %1"))
                       .arg(arrayDepth));
  else
    setWindowTitle(newEntry ? tr("Add Watch") : tr("Edit Watch"));
  initialiseWidgets();
  makeLayouts();
  fillFields(entry);

  // These are connected at the end to avoid triggering the events when initialising.
  connect(m_cmbTypes, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
          &DlgAddWatchEntry::onTypeChange);
  connect(m_spnLength, QOverload<int>::of(&QSpinBox::valueChanged), this,
          &DlgAddWatchEntry::onLengthChanged);
}

DlgAddWatchEntry::~DlgAddWatchEntry()
{
  delete m_entry;
}

void DlgAddWatchEntry::initialiseWidgets()
{
  m_chkBoundToPointer = new QCheckBox(tr("This is a pointer"), this);
#if QT_VERSION >= QT_VERSION_CHECK(6, 8, 0)
  connect(m_chkBoundToPointer, &QCheckBox::checkStateChanged, this,
          &DlgAddWatchEntry::onIsPointerChanged);
#else
  connect(m_chkBoundToPointer, &QCheckBox::stateChanged, this,
          &DlgAddWatchEntry::onIsPointerChanged);
#endif

  if (!m_isForStructField)
  {
    m_lblValuePreview = new QLineEdit("", this);
    m_lblValuePreview->setReadOnly(true);

    m_txbAddress = new AddressInputWidget(this);
    connect(m_txbAddress, &QLineEdit::textEdited, this, &DlgAddWatchEntry::onAddressChanged);

    const QFont fixedFont{QFontDatabase::systemFont(QFontDatabase::SystemFont::FixedFont)};
    m_lblValuePreview->setFont(fixedFont);
  }

  m_offsetsLayout = new QGridLayout;

  m_offsets = QVector<QLineEdit*>();

  m_btnAddOffset = new QPushButton(tr("Add offset"));
  connect(m_btnAddOffset, &QPushButton::clicked, this, &DlgAddWatchEntry::addPointerOffset);

  m_btnRemoveOffset = new QPushButton(tr("Remove offset"));
  connect(m_btnRemoveOffset, &QPushButton::clicked, this, &DlgAddWatchEntry::removePointerOffset);

  m_pointerWidget = new QGroupBox(tr("Offsets (in hex)"), this);

  m_txbLabel = new QLineEdit(this);

  m_bitfieldWidget = new QWidget(this);
  m_chkBitfield = new QCheckBox(tr("Only use some bits"), m_bitfieldWidget);
  m_chkBitfield->setToolTip(
      tr("Watch a range of bits of the value (bit 0 being the least significant), for example a "
         "single flag of a bitfield.\nThe bits are shown and written as an unsigned number, "
         "the other bits are left untouched."));
  m_spnBitOffset = new QSpinBox(m_bitfieldWidget);
  m_spnBitOffset->setPrefix(tr("First bit: "));
  m_spnBitCount = new QSpinBox(m_bitfieldWidget);
  m_spnBitCount->setPrefix(tr("Count: "));
  m_spnBitCount->setMinimum(1);
  connect(m_chkBitfield, &QCheckBox::toggled, this, [this] {
    updateBitfieldControls();
    if (!m_isForStructField)
      updatePreview();
  });
  for (QSpinBox* const spinBox : {m_spnBitOffset, m_spnBitCount})
  {
    connect(spinBox, QOverload<int>::of(&QSpinBox::valueChanged), this, [this] {
      updateBitfieldControls();
      if (!m_isForStructField)
        updatePreview();
    });
  }

  m_txbFormula = new QLineEdit(this);
  m_txbFormula->setPlaceholderText(tr("Optional, e.g. x * 40"));
  m_txbFormula->setToolTip(
      tr("Expression used to display the value transformed, where x is the raw value.\n"
         "Supports + - * / % ^, parentheses, pi, e and functions such as abs, sqrt, round, min, "
         "max, sin, cos, log.\nEditing the value still writes the raw value."));
  connect(m_txbFormula, &QLineEdit::textEdited, this, [this] {
    if (!m_isForStructField)
      updatePreview();
  });

  m_cmbTypes = new QComboBox(this);
  m_cmbTypes->addItems(GUICommon::g_memTypeNames);

  m_spnLength = new QSpinBox(this);
  m_spnLength->setPrefix(tr("Length: "));
  m_spnLength->setMinimum(1);
  m_spnLength->setMaximum(9999);

  m_structSelect = new QComboBox(this);
  m_structSelect->addItems(m_structNames);

  m_spnContainerCount = new QSpinBox(this);
  m_spnContainerCount->setPrefix("");
  m_spnContainerCount->setMinimum(1);
  m_spnContainerCount->setMaximum(9999);

  m_btnSetupContainerEntry = new QPushButton(tr("Setup Contents"), this);
  connect(m_btnSetupContainerEntry, &QPushButton::clicked, this,
          &DlgAddWatchEntry::onSetupContainerContents);

  m_lblContainerType = new QLabel(this);
  m_lblContainerType->setText(noContainerSetText);

  m_countSourceWidget = new QWidget(this);
  m_chkCountFromMemory = new QCheckBox(tr("Read the count from memory"), m_countSourceWidget);
  m_chkCountFromMemory->setToolTip(
      tr("Use the value of an integer in memory (which can be behind a pointer) as the number of "
         "elements, updated live."));
  m_btnSetupCountSource = new QPushButton(tr("Setup Count Source"), m_countSourceWidget);
  m_lblCountSource = new QLabel(m_countSourceWidget);
  connect(m_chkCountFromMemory, &QCheckBox::toggled, this, [this](const bool checked) {
    if (checked && m_entry->getCountEntry() == nullptr)
    {
      onSetupCountSource();
      if (m_entry->getCountEntry() == nullptr)
      {
        const QSignalBlocker blocker(m_chkCountFromMemory);
        m_chkCountFromMemory->setChecked(false);
      }
    }
    else if (!checked)
    {
      m_entry->setCountEntry(nullptr);
    }
    updateCountSourceControls();
  });
  connect(m_btnSetupCountSource, &QPushButton::clicked, this,
          &DlgAddWatchEntry::onSetupCountSource);
}

void DlgAddWatchEntry::makeLayouts()
{
  QFormLayout* formLayout = new QFormLayout;
  formLayout->setLabelAlignment(Qt::AlignRight);
  if (!m_isForStructField)
  {
    formLayout->addRow(tr("Preview:"), m_lblValuePreview);
    formLayout->addRow(tr("Address:"), m_txbAddress);
  }
  formLayout->addRow(tr("Label:"), m_txbLabel);

  QHBoxLayout* layout_type = new QHBoxLayout;
  layout_type->setContentsMargins(0, 0, 0, 0);
  layout_type->addWidget(m_cmbTypes, 1);
  layout_type->addWidget(m_spnLength);
  layout_type->addWidget(m_structSelect);
  layout_type->addWidget(m_spnContainerCount);

  QVBoxLayout* super_layout_type = new QVBoxLayout;
  super_layout_type->addLayout(layout_type);
  super_layout_type->addWidget(m_lblContainerType);
  super_layout_type->addWidget(m_btnSetupContainerEntry);
  QHBoxLayout* const countSourceLayout{new QHBoxLayout(m_countSourceWidget)};
  countSourceLayout->setContentsMargins(0, 0, 0, 0);
  countSourceLayout->addWidget(m_chkCountFromMemory);
  countSourceLayout->addWidget(m_lblCountSource, 1);
  countSourceLayout->addWidget(m_btnSetupCountSource);
  super_layout_type->addWidget(m_countSourceWidget);

  QWidget* widget_type = new QWidget;
  widget_type->setLayout(super_layout_type);
  widget_type->setContentsMargins(0, 0, 0, 0);
  formLayout->addRow(tr("Type:"), widget_type);
  QHBoxLayout* const bitfieldLayout{new QHBoxLayout(m_bitfieldWidget)};
  bitfieldLayout->setContentsMargins(0, 0, 0, 0);
  bitfieldLayout->addWidget(m_chkBitfield);
  bitfieldLayout->addWidget(m_spnBitOffset);
  bitfieldLayout->addWidget(m_spnBitCount);
  bitfieldLayout->addStretch();
  formLayout->addRow(tr("Bits:"), m_bitfieldWidget);
  formLayout->addRow(tr("Formula:"), m_txbFormula);

  QWidget* offsetsWidget = new QWidget();
  offsetsWidget->setLayout(m_offsetsLayout);
  offsetsWidget->setContentsMargins(0, 0, 0, 0);
  m_offsetsLayout->setContentsMargins(0, 0, 0, 0);

  QHBoxLayout* pointerButtons_layout = new QHBoxLayout;
  pointerButtons_layout->setContentsMargins(0, 0, 0, 0);
  pointerButtons_layout->addWidget(m_btnAddOffset);
  pointerButtons_layout->addWidget(m_btnRemoveOffset);
  QWidget* pointerButtons_widget = new QWidget();
  pointerButtons_widget->setContentsMargins(0, 0, 0, 0);
  pointerButtons_widget->setLayout(pointerButtons_layout);

  QVBoxLayout* pointerOffset_layout = new QVBoxLayout;
  pointerOffset_layout->addWidget(pointerButtons_widget);
  pointerOffset_layout->addWidget(offsetsWidget);
  pointerOffset_layout->addStretch();
  m_pointerWidget->setLayout(pointerOffset_layout);

  QDialogButtonBox* buttonBox =
      new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);

  QVBoxLayout* main_layout = new QVBoxLayout;
  main_layout->addLayout(formLayout);
  main_layout->addWidget(m_chkBoundToPointer);
  main_layout->addWidget(m_pointerWidget);
  main_layout->addStretch();
  main_layout->addWidget(buttonBox);
  setLayout(main_layout);

  connect(buttonBox, &QDialogButtonBox::accepted, this, &DlgAddWatchEntry::accept);
  connect(buttonBox, &QDialogButtonBox::rejected, this, &DlgAddWatchEntry::reject);
}

void DlgAddWatchEntry::fillFields(MemWatchEntry* entry)
{
  if (entry == nullptr)
  {
    m_entry = new MemWatchEntry();

    m_cmbTypes->setCurrentIndex(0);
    m_spnLength->setValue(1);
    m_spnLength->hide();
    if (!m_isForStructField)
      m_lblValuePreview->setText("???");
    m_chkBoundToPointer->setChecked(false);
    m_pointerWidget->hide();
    m_structSelect->setCurrentIndex(0);
    m_structSelect->hide();
    m_spnContainerCount->hide();
    m_lblContainerType->hide();
    m_btnSetupContainerEntry->hide();
  }
  else
  {
    m_entry = entry;

    m_spnLength->setValue(static_cast<int>(m_entry->getLength()));
    m_cmbTypes->setCurrentIndex(static_cast<int>(m_entry->getType()));
    m_spnContainerCount->setValue(static_cast<int>(m_entry->getContainerCount()));
    if (m_entry->getType() == Common::MemType::type_string ||
        m_entry->getType() == Common::MemType::type_byteArray)
    {
      m_spnLength->show();
      m_structSelect->hide();
      m_spnContainerCount->hide();
      m_lblContainerType->hide();
      m_btnSetupContainerEntry->hide();
    }
    else if (m_entry->getType() == Common::MemType::type_struct)
    {
      if (m_structNames.contains(m_entry->getStructName()))
        m_structSelect->setCurrentIndex(
            static_cast<int>(m_structNames.indexOf(m_entry->getStructName())));

      m_structSelect->show();
      m_spnLength->hide();
      m_spnContainerCount->hide();
      m_lblContainerType->hide();
      m_btnSetupContainerEntry->hide();
    }
    else if (m_entry->getType() == Common::MemType::type_array)
    {
      m_spnContainerCount->show();
      m_lblContainerType->show();
      m_lblContainerType->setText(getContainerTypeText(m_entry));
      m_btnSetupContainerEntry->show();
      m_spnLength->hide();
      m_structSelect->hide();
    }
    else
    {
      m_spnLength->hide();
      m_structSelect->hide();
      m_spnContainerCount->hide();
      m_lblContainerType->hide();
      m_btnSetupContainerEntry->hide();
    }
    m_txbLabel->setText(m_entry->getLabel());
    m_txbFormula->setText(m_entry->getFormula());
    {
      const QSignalBlocker blockCheck(m_chkBitfield);
      const QSignalBlocker blockOffset(m_spnBitOffset);
      const QSignalBlocker blockCount(m_spnBitCount);
      m_chkBitfield->setChecked(m_entry->isBitfield());
      m_spnBitOffset->setMaximum(63);
      m_spnBitCount->setMaximum(64);
      m_spnBitOffset->setValue(m_entry->getBitOffset());
      m_spnBitCount->setValue(std::max(1, m_entry->getBitCount()));
    }
    if (!m_isForStructField)
    {
      std::stringstream ssAddress;
      ssAddress << std::hex << std::uppercase << m_entry->getConsoleAddress();
      m_txbAddress->setText(QString::fromStdString(ssAddress.str()));
    }
    if (m_entry->isBoundToPointer())
    {
      m_pointerWidget->show();
      for (int i{0}; i < static_cast<int>(m_entry->getPointerLevel()); ++i)
      {
        std::stringstream ss;
        ss << std::hex << std::uppercase << m_entry->getPointerOffset(i);
        QLabel* lblLevel = new QLabel(tr("Level %1:").arg(i + 1));
        QLineEdit* txbOffset = new QLineEdit();
        txbOffset->setFixedWidth(100);
        txbOffset->setMaxLength(8);
        txbOffset->setText(QString::fromStdString(ss.str()));
        connect(txbOffset, &QLineEdit::textEdited, this, &DlgAddWatchEntry::onOffsetChanged);
        m_offsets.append(txbOffset);
        QLabel* lblAddressOfPath = new QLabel();
        lblAddressOfPath->setText(
            QString::fromStdString(" -> " + m_entry->getAddressStringForPointerLevel(i + 1)));
        lblAddressOfPath->setProperty("addr", m_entry->getAddressForPointerLevel(i + 1));
        lblAddressOfPath->setContextMenuPolicy(Qt::CustomContextMenu);
        connect(lblAddressOfPath, &QWidget::customContextMenuRequested, this,
                &DlgAddWatchEntry::onPointerOffsetContextMenuRequested);
        m_addressPath.append(lblAddressOfPath);
        m_offsetsLayout->addWidget(lblLevel, i, 0);
        m_offsetsLayout->addWidget(txbOffset, i, 1);
        m_offsetsLayout->addWidget(lblAddressOfPath, i, 2);
      }
    }
    else
    {
      m_pointerWidget->hide();
    }

    m_chkBoundToPointer->setChecked(m_entry->isBoundToPointer());
    if (!m_isForStructField)
      updatePreview();
  }
  updateFormulaAvailability();
  updateBitfieldControls();
  {
    const QSignalBlocker blocker(m_chkCountFromMemory);
    m_chkCountFromMemory->setChecked(m_entry->getCountEntry() != nullptr);
  }
  updateCountSourceControls();
}

void DlgAddWatchEntry::updateCountSourceControls()
{
  const bool isArray = m_entry->getType() == Common::MemType::type_array;
  m_countSourceWidget->setVisible(isArray);
  const bool fromMemory = m_entry->getCountEntry() != nullptr;
  m_btnSetupCountSource->setVisible(fromMemory);
  m_lblCountSource->setVisible(fromMemory);
  m_lblCountSource->setText(getCountSourceText());
  m_spnContainerCount->setEnabled(!fromMemory);
}

QString DlgAddWatchEntry::getCountSourceText() const
{
  const MemWatchEntry* const countEntry{m_entry->getCountEntry()};
  if (countEntry == nullptr)
    return {};
  QString text =
      tr("%1 at %2")
          .arg(GUICommon::getStringFromType(countEntry->getType()))
          .arg(QString("%1").arg(countEntry->getConsoleAddress(), 8, 16, QChar('0')).toUpper());
  if (countEntry->isBoundToPointer())
    text += tr(" (pointer, %n level(s))", "", static_cast<int>(countEntry->getPointerLevel()));
  return text;
}

void DlgAddWatchEntry::onSetupCountSource()
{
  // The dialog takes ownership
  MemWatchEntry* const countEntry{
      m_entry->getCountEntry() != nullptr ? new MemWatchEntry(m_entry->getCountEntry()) : nullptr};
  DlgAddWatchEntry dlg(countEntry == nullptr, countEntry, {}, this);
  dlg.setWindowTitle(tr("Array Count Source"));
  if (dlg.exec() != QDialog::Accepted)
    return;

  MemWatchEntry* const newCountEntry{dlg.stealEntry()};
  if (!MemWatchEntry::typeSupportsBitfield(newCountEntry->getType()))
  {
    delete newCountEntry;
    QMessageBox::critical(this, tr("Invalid count source"),
                          tr("The count must be read from an integer type (byte, halfword, word "
                             "or doubleword)."));
    return;
  }
  newCountEntry->setSignedUnsigned(true);
  m_entry->setCountEntry(newCountEntry);
  updateCountSourceControls();
}

void DlgAddWatchEntry::updateBitfieldControls()
{
  const bool supported = MemWatchEntry::typeSupportsBitfield(m_entry->getType());
  m_bitfieldWidget->setEnabled(supported);
  if (!supported)
    m_chkBitfield->setChecked(false);

  const int totalBits = static_cast<int>(Common::getSizeForType(m_entry->getType(), 1) * 8);
  const bool enabled = supported && m_chkBitfield->isChecked();
  m_spnBitOffset->setEnabled(enabled);
  m_spnBitCount->setEnabled(enabled);
  if (supported)
  {
    const QSignalBlocker blockOffset(m_spnBitOffset);
    const QSignalBlocker blockCount(m_spnBitCount);
    m_spnBitOffset->setMaximum(totalBits - 1);
    m_spnBitCount->setMaximum(totalBits - m_spnBitOffset->value());
  }

  if (enabled)
    m_entry->setBitfield(m_spnBitOffset->value(), m_spnBitCount->value());
  else
    m_entry->setBitfield(0, 0);
}

void DlgAddWatchEntry::updateFormulaAvailability()
{
  const bool supported = MemWatchEntry::typeSupportsFormula(m_entry->getType());
  m_txbFormula->setEnabled(supported);
  if (!supported)
    m_txbFormula->clear();
}

bool DlgAddWatchEntry::validateFormula()
{
  const QString formula = m_txbFormula->text().trimmed();
  if (formula.isEmpty())
    return true;
  std::string error;
  if (Common::evaluateExpression(formula.toStdString(), 0.0, &error))
    return true;
  QMessageBox* errorBox = new QMessageBox(
      QMessageBox::Critical, tr("Invalid formula"),
      tr("The formula could not be understood: %1").arg(QString::fromStdString(error)),
      QMessageBox::Ok, this);
  errorBox->exec();
  return false;
}

void DlgAddWatchEntry::addPointerOffset()
{
  int level = static_cast<int>(m_entry->getPointerLevel());
  m_entry->addOffset(0);
  QLabel* lblLevel = new QLabel(tr("Level %1:").arg(level + 1));
  QLineEdit* txbOffset = new QLineEdit();
  m_offsets.append(txbOffset);
  QLabel* lblAddressOfPath = new QLabel(" -> ");
  lblAddressOfPath->setText(
      QString::fromStdString(" -> " + m_entry->getAddressStringForPointerLevel(level + 1)));
  lblAddressOfPath->setProperty("addr", m_entry->getAddressForPointerLevel(level + 1));
  lblAddressOfPath->setContextMenuPolicy(Qt::CustomContextMenu);
  connect(lblAddressOfPath, &QWidget::customContextMenuRequested, this,
          &DlgAddWatchEntry::onPointerOffsetContextMenuRequested);
  m_addressPath.append(lblAddressOfPath);
  m_offsetsLayout->addWidget(lblLevel, level, 0);
  m_offsetsLayout->addWidget(txbOffset, level, 1);
  m_offsetsLayout->addWidget(lblAddressOfPath, level, 2);

  connect(txbOffset, &QLineEdit::textEdited, this, &DlgAddWatchEntry::onOffsetChanged);
  if (m_entry->getPointerLevel() > 1)
    m_btnRemoveOffset->setEnabled(true);
  else
    m_btnRemoveOffset->setDisabled(true);
}

void DlgAddWatchEntry::removePointerOffset()
{
  int level = static_cast<int>(m_entry->getPointerLevel());

  QLayoutItem* lblLevelItem = m_offsetsLayout->takeAt(
      m_offsetsLayout->indexOf(m_offsetsLayout->itemAtPosition(level - 1, 0)->widget()));
  QLayoutItem* txbOffsetItem = m_offsetsLayout->takeAt(
      m_offsetsLayout->indexOf(m_offsetsLayout->itemAtPosition(level - 1, 1)->widget()));
  QLayoutItem* lblAddressOfPathItem = m_offsetsLayout->takeAt(
      m_offsetsLayout->indexOf(m_offsetsLayout->itemAtPosition(level - 1, 2)->widget()));

  delete lblLevelItem->widget();
  delete txbOffsetItem->widget();
  delete lblAddressOfPathItem->widget();

  m_offsetsLayout->setRowMinimumHeight(level - 1, 0);
  m_offsetsLayout->setRowStretch(level - 1, 0);

  m_offsets.removeLast();
  m_addressPath.removeLast();
  m_entry->removeOffset();
  if (!m_isForStructField)
    updatePreview();
  if (m_entry->getPointerLevel() == 1)
  {
    m_btnRemoveOffset->setDisabled(true);
    m_btnAddOffset->setFocus();
  }
}

void DlgAddWatchEntry::removeAllPointerOffset()
{
  int level = static_cast<int>(m_entry->getPointerLevel());
  while (level != 0)
  {
    QLayoutItem* lblLevelItem = m_offsetsLayout->takeAt(
        m_offsetsLayout->indexOf(m_offsetsLayout->itemAtPosition(level - 1, 0)->widget()));
    QLayoutItem* txbOffsetItem = m_offsetsLayout->takeAt(
        m_offsetsLayout->indexOf(m_offsetsLayout->itemAtPosition(level - 1, 1)->widget()));
    QLayoutItem* lblAddressOfPathItem = m_offsetsLayout->takeAt(
        m_offsetsLayout->indexOf(m_offsetsLayout->itemAtPosition(level - 1, 2)->widget()));

    delete lblLevelItem->widget();
    delete txbOffsetItem->widget();
    delete lblAddressOfPathItem->widget();

    m_offsets.removeLast();
    m_addressPath.removeLast();
    m_entry->removeOffset();

    level--;
  }

  if (!m_isForStructField)
    updatePreview();
}

void DlgAddWatchEntry::onOffsetChanged()
{
  QLineEdit* theLineEdit = static_cast<QLineEdit*>(sender());
  int index = 0;
  // Dummy variable for getItemPosition
  int column{};
  int rowSpan{};
  int columnSpan{};
  m_offsetsLayout->getItemPosition(m_offsetsLayout->indexOf(theLineEdit), &index, &column, &rowSpan,
                                   &columnSpan);
  if (!m_isForStructField && validateAndSetOffset(index))
    updatePreview();
}

void DlgAddWatchEntry::onTypeChange(int index)
{
  Common::MemType theType = static_cast<Common::MemType>(index);
  if (theType == Common::MemType::type_string || theType == Common::MemType::type_byteArray)
  {
    m_spnLength->show();
    m_structSelect->hide();
    m_spnContainerCount->hide();
    m_lblContainerType->hide();
    m_btnSetupContainerEntry->hide();
  }
  else if (theType == Common::MemType::type_struct)
  {
    m_spnLength->hide();
    m_structSelect->show();
    m_spnContainerCount->hide();
    m_lblContainerType->hide();
    m_btnSetupContainerEntry->hide();
  }
  else if (theType == Common::MemType::type_array)
  {
    m_spnLength->hide();
    m_structSelect->hide();
    m_spnContainerCount->show();
    m_lblContainerType->show();
    m_btnSetupContainerEntry->show();
  }
  else
  {
    m_spnLength->hide();
    m_structSelect->hide();
    m_spnContainerCount->hide();
    m_lblContainerType->hide();
    m_btnSetupContainerEntry->hide();
  }
  m_entry->setTypeAndLength(theType, m_spnLength->value());
  updateFormulaAvailability();
  updateBitfieldControls();
  updateCountSourceControls();
  if (!m_isForStructField && validateAndSetAddress())
    updatePreview();
}

void DlgAddWatchEntry::accept()
{
  if (!m_isForStructField && !validateAndSetAddress())
  {
    QString errorMsg = tr("The address you entered is invalid, make sure it is an "
                          "hexadecimal number between 0x%1 and 0x%2")
                           .arg(QString::number(Common::MEM1_START, 16).toUpper())
                           .arg(QString::number(Common::GetMEM1End() - 1, 16).toUpper());
    if (DolphinComm::DolphinAccessor::isMEM2Present())
      errorMsg.append(tr(" or between 0x%1 and 0x%2")
                          .arg(QString::number(Common::MEM2_START, 16).toUpper())
                          .arg(QString::number(Common::GetMEM2End() - 1, 16).toUpper()));
    QMessageBox* errorBox = new QMessageBox(QMessageBox::Critical, tr("Invalid address"), errorMsg,
                                            QMessageBox::Ok, this);
    errorBox->exec();
  }
  else if (m_entry->getType() == Common::MemType::type_struct &&
           m_structSelect->currentIndex() == 0)
  {
    QString errorMsg =
        tr("A struct name must be selected with the struct type, it cannot be an empty string");
    QMessageBox* errorBox = new QMessageBox(QMessageBox::Critical, tr("Invalid Struct Type"),
                                            errorMsg, QMessageBox::Ok, this);
    errorBox->exec();
  }
  else if (m_entry->getType() == Common::MemType::type_array &&
           m_entry->getContainerEntry() == nullptr)
  {
    QString errorMsg = tr("Must define the array contents");
    QMessageBox* errorBox = new QMessageBox(QMessageBox::Critical, tr("Invalid Array Type"),
                                            errorMsg, QMessageBox::Ok, this);
    errorBox->exec();
  }
  else if (validateFormula())
  {
    if (m_isForStructField)
      m_entry->setConsoleAddress(0);
    if (m_chkBoundToPointer->isChecked())
    {
      bool allOffsetsValid = true;
      int i = 0;
      for (; i < m_offsets.count(); ++i)
      {
        allOffsetsValid = validateAndSetOffset(i);
        if (!allOffsetsValid)
          break;
      }
      if (!allOffsetsValid)
      {
        QMessageBox* errorBox = new QMessageBox(
            QMessageBox::Critical, tr("Invalid offset"),
            tr("The offset you entered for the level %1 is invalid, make sure it is a "
               "hexadecimal number")
                .arg(i + 1),
            QMessageBox::Ok, this);
        errorBox->exec();
        return;
      }
    }
    m_entry->setFormula(m_txbFormula->text());
    updateBitfieldControls();
    if (m_txbLabel->text() == "")
      m_entry->setLabel("No label");
    else
      m_entry->setLabel(m_txbLabel->text());
    if (m_entry->getBase() == Common::MemBase::base_none)
      m_entry->setBase(Common::MemBase::base_decimal);
    if (m_entry->getType() == Common::MemType::type_struct)
      m_entry->setStructName(m_structNames[m_structSelect->currentIndex()]);
    else
      m_entry->setStructName(QString());
    if (m_entry->getType() == Common::MemType::type_array)
    {
      if (m_entry->getCountEntry() == nullptr)
        m_entry->setContainerCount(m_spnContainerCount->value());
    }
    else
    {
      m_entry->setContainerCount(1);
      m_entry->setCountEntry(nullptr);
    }
    setResult(QDialog::Accepted);
    hide();
  }
}

bool DlgAddWatchEntry::validateAndSetAddress()
{
  std::string addressStr = m_txbAddress->text().toStdString();
  std::stringstream ss(addressStr);
  ss >> std::hex;
  u32 address = 0;
  ss >> address;
  if (!ss.fail())
  {
    if (DolphinComm::DolphinAccessor::isValidConsoleAddress(address))
    {
      m_entry->setConsoleAddress(address);
      return true;
    }
  }
  return false;
}

bool DlgAddWatchEntry::validateAndSetOffset(int index)
{
  std::string offsetStr = m_offsets[index]->text().toStdString();
  std::stringstream ss(offsetStr);
  ss >> std::hex;
  u32 offset = 0;
  ss >> offset;
  if (!ss.fail())
  {
    m_entry->setPointerOffset(static_cast<int>(offset), index);
    return true;
  }
  return false;
}

void DlgAddWatchEntry::onAddressChanged()
{
  if (validateAndSetAddress())
    updatePreview();
  else
    m_lblValuePreview->setText("???");
}

void DlgAddWatchEntry::updatePreview()
{
  if (GUICommon::isContainerType(m_entry->getType()))
  {
    if (!m_isForStructField)
      m_lblValuePreview->setText("???");
    return;
  }

  m_entry->readMemoryFromRAM();
  QString preview = QString::fromStdString(m_entry->getStringFromMemory());
  if (m_txbFormula->isEnabled() && !m_txbFormula->text().trimmed().isEmpty())
  {
    m_entry->setFormula(m_txbFormula->text());
    preview += " -> " + QString::fromStdString(m_entry->getDisplayStringFromMemory());
  }
  m_lblValuePreview->setText(preview);
  if (m_entry->isBoundToPointer())
  {
    const int level{static_cast<int>(m_entry->getPointerLevel())};
    for (int i = 0; i < level; ++i)
    {
      QLabel* lblAddressOfPath =
          qobject_cast<QLabel*>(m_offsetsLayout->itemAtPosition(i, 2)->widget());
      lblAddressOfPath->setText(
          QString::fromStdString(" -> " + m_entry->getAddressStringForPointerLevel(i + 1)));
      lblAddressOfPath->setProperty("addr", m_entry->getAddressForPointerLevel(i + 1));
    }
  }
}

void DlgAddWatchEntry::onLengthChanged()
{
  Common::MemType theType = static_cast<Common::MemType>(m_cmbTypes->currentIndex());
  m_entry->setTypeAndLength(theType, m_spnLength->value());
  if (!m_isForStructField && validateAndSetAddress())
    updatePreview();
}

void DlgAddWatchEntry::onIsPointerChanged()
{
  if (m_chkBoundToPointer->isChecked())
  {
    m_pointerWidget->show();
    if (m_entry->getPointerLevel() == 0)
      addPointerOffset();
  }
  else
  {
    m_pointerWidget->hide();
    removeAllPointerOffset();
  }
  adjustSize();
  m_entry->setBoundToPointer(m_chkBoundToPointer->isChecked());
  if (!m_isForStructField && !GUICommon::isContainerType(m_entry->getType()))
    updatePreview();
}

MemWatchEntry* DlgAddWatchEntry::stealEntry()
{
  MemWatchEntry* entry{m_entry};
  m_entry = nullptr;
  return entry;
}

void DlgAddWatchEntry::onPointerOffsetContextMenuRequested(const QPoint& pos)
{
  QLabel* const lbl = qobject_cast<QLabel*>(sender());

  QMenu* const contextMenu = new QMenu(this);
  QAction* const copyAddr = new QAction(tr("&Copy Address"), this);

  const QString text{QString::number(lbl->property("addr").toUInt(), 16).toUpper()};
  connect(copyAddr, &QAction::triggered, this,
          [text] { QApplication::clipboard()->setText(text); });
  contextMenu->addAction(copyAddr);

  if (!lbl->property("addr").toUInt())
  {
    copyAddr->setEnabled(false);
  }

  contextMenu->popup(lbl->mapToGlobal(pos));
}

QString DlgAddWatchEntry::getContainerTypeText(MemWatchEntry* entry)
{
  if (!GUICommon::isContainerType(entry->getType()))
    return GUICommon::getStringFromType(entry->getType());

  if (entry->getType() == Common::MemType::type_struct)
  {
    return "Struct<" + entry->getStructName() + ">";
  }

  if (entry->getContainerEntry() == nullptr)
    return noContainerSetText;

  return GUICommon::getStringFromType(entry->getType()) + "<" +
         getContainerTypeText(entry->getContainerEntry()) + ">";
}

void DlgAddWatchEntry::onSetupContainerContents()
{
  bool isNewEntry = true;
  MemWatchEntry* curEntry = nullptr;
  if (m_entry->getContainerEntry())
  {
    curEntry = new MemWatchEntry(m_entry->getContainerEntry());
    isNewEntry = false;
  }

  DlgAddWatchEntry dlg(isNewEntry, curEntry, m_structNames, this, true, m_curArrayDepth + 1);
  if (dlg.exec() == QDialog::Accepted)
  {
    m_entry->setContainerEntry(dlg.stealEntry());
    m_lblContainerType->setText(getContainerTypeText(m_entry));
  }
}
