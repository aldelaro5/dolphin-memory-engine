#include "MemViewerWidget.h"

#include <algorithm>
#include <bitset>
#include <cstring>
#include <iomanip>
#include <sstream>
#include <vector>

#include <QFontDatabase>
#include <QGridLayout>
#include <QLabel>
#include <QVBoxLayout>

#include "../../Common/CommonUtils.h"
#include "../../DolphinProcess/DolphinAccessor.h"

MemViewerWidget::MemViewerWidget(QWidget* const parent) : QWidget(parent)
{
  setWindowTitle(tr("Memory Viewer"));
  initialiseWidgets();
  makeLayouts();

  connect(m_memViewer, &MemViewer::addWatch, this,
          [this](MemWatchEntry* entry) { emit addWatchRequested(entry); });
}

MemViewerWidget::~MemViewerWidget()
{
  delete m_memViewer;
}

void MemViewerWidget::initialiseWidgets()
{
  m_txtJumpAddress = new AddressInputWidget(this);
  connect(m_txtJumpAddress, &QLineEdit::textChanged, this,
          &MemViewerWidget::onJumpToAddressTextChanged);
  m_btnGoToMEM1Start = new QPushButton(tr("Go to MEM1"));
  connect(m_btnGoToMEM1Start, &QPushButton::clicked, this, &MemViewerWidget::onGoToMEM1Start);
  m_btnGoToSecondaryRAMStart = new QPushButton(tr("Go to ARAM"));
  connect(m_btnGoToSecondaryRAMStart, &QPushButton::clicked, this,
          &MemViewerWidget::onGoToSecondaryRAMStart);
  m_memViewer = new MemViewer(this);
  connect(m_memViewer, &MemViewer::memErrorOccured, this, &MemViewerWidget::mustUnhook);
  m_updateMemoryTimer = new QTimer(this);
  connect(m_updateMemoryTimer, &QTimer::timeout, m_memViewer, &MemViewer::updateViewer);
  connect(m_updateMemoryTimer, &QTimer::timeout, this, &MemViewerWidget::updateSelectionInfo);

  const QFont fixedFont{QFontDatabase::systemFont(QFontDatabase::SystemFont::FixedFont)};
  for (QLineEdit** const field :
       {&m_txtSelAddress, &m_txtSelHex, &m_txtSelSigned, &m_txtSelUnsigned, &m_txtSelFloat,
        &m_txtSelDouble, &m_txtSelBinary})
  {
    *field = new QLineEdit(this);
    (*field)->setReadOnly(true);
    (*field)->setFont(fixedFont);
  }
}

void MemViewerWidget::makeLayouts()
{
  QLabel* lblJumpToAddress = new QLabel(tr("Jump to an address: "));

  QHBoxLayout* controls_layout = new QHBoxLayout();
  controls_layout->addWidget(lblJumpToAddress);
  controls_layout->addWidget(m_txtJumpAddress);
  controls_layout->addWidget(m_btnGoToMEM1Start);
  controls_layout->addWidget(m_btnGoToSecondaryRAMStart);

  QGridLayout* selection_layout = new QGridLayout();
  selection_layout->setContentsMargins(0, 0, 0, 0);
  const auto addField = [selection_layout](const QString& label, QLineEdit* const field,
                                           const int row, const int column, const int span = 1) {
    selection_layout->addWidget(new QLabel(label), row, column * 2, Qt::AlignRight);
    selection_layout->addWidget(field, row, column * 2 + 1, 1, span * 2 - 1);
  };
  addField(tr("Selection:"), m_txtSelAddress, 0, 0);
  addField(tr("Hex:"), m_txtSelHex, 0, 1, 2);
  addField(tr("Signed:"), m_txtSelSigned, 1, 0);
  addField(tr("Unsigned:"), m_txtSelUnsigned, 1, 1);
  addField(tr("Float:"), m_txtSelFloat, 1, 2);
  addField(tr("Binary:"), m_txtSelBinary, 2, 0, 2);
  addField(tr("Double:"), m_txtSelDouble, 2, 2);
  for (int column = 1; column < 6; column += 2)
    selection_layout->setColumnStretch(column, 1);

  QVBoxLayout* main_layout = new QVBoxLayout();
  main_layout->addLayout(controls_layout);
  main_layout->addWidget(m_memViewer);
  main_layout->addLayout(selection_layout);
  setLayout(main_layout);
}

void MemViewerWidget::updateSelectionInfo()
{
  if (!isVisible())
    return;

  const auto [address, length] = m_memViewer->getSelection();

  const QString addressStr{QString("%1").arg(address, 8, 16, QChar('0')).toUpper()};
  m_txtSelAddress->setText(length == 1 ? tr("%1 (1 byte)").arg(addressStr) :
                                         tr("%1 (%2 bytes)").arg(addressStr).arg(length));

  constexpr size_t maxHexBytes = 64;
  std::vector<char> bytes(std::min(length, maxHexBytes));
  const bool readOk{
      DolphinComm::DolphinAccessor::isValidConsoleAddress(address) &&
      DolphinComm::DolphinAccessor::isValidConsoleAddress(address + static_cast<u32>(bytes.size()) -
                                                          1) &&
      DolphinComm::DolphinAccessor::readFromRAM(
          Common::dolphinAddrToOffset(address, DolphinComm::DolphinAccessor::isARAMAccessible()),
          bytes.data(), bytes.size(), false)};

  for (QLineEdit* const field : {m_txtSelHex, m_txtSelSigned, m_txtSelUnsigned, m_txtSelFloat,
                                 m_txtSelDouble, m_txtSelBinary})
  {
    if (!field->hasSelectedText())
      field->clear();
  }
  if (!readOk)
    return;

  const auto setText = [](QLineEdit* const field, const QString& text) {
    // Keep text the user is selecting
    if (!field->hasSelectedText())
      field->setText(text);
  };

  QString hex;
  for (const char byte : bytes)
    hex += QString("%1 ").arg(static_cast<u8>(byte), 2, 16, QChar('0')).toUpper();
  if (length > bytes.size())
    hex += "...";
  setText(m_txtSelHex, hex.trimmed());

  if (length > sizeof(u64))
    return;

  u64 unsignedValue{};
  for (size_t i = 0; i < length; ++i)
    unsignedValue = (unsignedValue << 8) | static_cast<u8>(bytes[i]);
  const unsigned bits{static_cast<unsigned>(length * 8)};
  s64 signedValue{static_cast<s64>(unsignedValue)};
  if (bits < 64 && (unsignedValue >> (bits - 1)) & 1)
    signedValue = static_cast<s64>(unsignedValue | (~0ULL << bits));

  setText(m_txtSelSigned, QString::number(signedValue));
  setText(m_txtSelUnsigned, QString::number(unsignedValue));
  setText(m_txtSelBinary,
          QString::fromStdString(std::bitset<64>(unsignedValue).to_string().substr(64 - bits)));

  std::ostringstream ss;
  if (length == sizeof(float))
  {
    ss << std::setprecision(9) << Common::bit_cast<float>(static_cast<u32>(unsignedValue));
    setText(m_txtSelFloat, QString::fromStdString(ss.str()));
  }
  else if (length == sizeof(double))
  {
    ss << std::setprecision(17) << Common::bit_cast<double>(unsignedValue);
    setText(m_txtSelDouble, QString::fromStdString(ss.str()));
  }
}

QTimer* MemViewerWidget::getUpdateTimer() const
{
  return m_updateMemoryTimer;
}

void MemViewerWidget::onJumpToAddressTextChanged()
{
  std::stringstream ss(m_txtJumpAddress->text().toStdString());
  u32 jumpAddress = 0;
  ss >> std::hex >> std::uppercase >> jumpAddress;
  if (!ss.fail())
    m_memViewer->jumpToAddress(jumpAddress);
}

void MemViewerWidget::onGoToMEM1Start()
{
  m_memViewer->jumpToAddress(Common::MEM1_START);
}

void MemViewerWidget::onGoToSecondaryRAMStart()
{
  if (DolphinComm::DolphinAccessor::isARAMAccessible())
    m_memViewer->jumpToAddress(Common::ARAM_START);
  else
    m_memViewer->jumpToAddress(Common::MEM2_START);
}

void MemViewerWidget::hookStatusChanged(bool hook)
{
  m_txtJumpAddress->setEnabled(hook);
  m_btnGoToMEM1Start->setEnabled(hook);
  m_btnGoToSecondaryRAMStart->setEnabled(hook);
  m_memViewer->memoryValidityChanged(hook);
}

void MemViewerWidget::onMEM2StatusChanged(bool enabled)
{
  m_btnGoToSecondaryRAMStart->setText(enabled ? tr("Go to MEM2") : tr("Go to ARAM"));
  if ((!enabled && m_memViewer->getCurrentFirstAddress() >= Common::MEM2_START) ||
      (enabled && m_memViewer->getCurrentFirstAddress() < Common::MEM1_START))
    m_memViewer->jumpToAddress(Common::MEM1_START);

  if (!enabled)
    m_btnGoToSecondaryRAMStart->setEnabled(DolphinComm::DolphinAccessor::isARAMAccessible());
}

void MemViewerWidget::goToAddress(u32 address)
{
  m_memViewer->jumpToAddress(address);
}

void MemViewerWidget::setStructDefs(StructTreeNode* baseNode)
{
  m_memViewer->setStructDefs(baseNode);
}

void MemViewerWidget::setWatchModel(const MemWatchModel* const watchModel)
{
  m_memViewer->setWatchModel(watchModel);
}
