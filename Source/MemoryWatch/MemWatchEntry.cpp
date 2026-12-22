#include "MemWatchEntry.h"

#include <algorithm>
#include <array>
#include <bitset>
#include <cstring>
#include <iomanip>
#include <ios>
#include <limits>
#include <sstream>
#include <utility>

#include <QJsonArray>

#include "../Common/CommonUtils.h"
#include "../Common/ExpressionEvaluator.h"
#include "../DolphinProcess/DolphinAccessor.h"

namespace
{
int s_lockedCount{0};
}

MemWatchEntry::MemWatchEntry(QString label, const u32 consoleAddress, const Common::MemType type,
                             const Common::MemBase base, const bool isUnsigned, const size_t length,
                             const bool isBoundToPointer, const bool absoluteBranch)
    : m_label(std::move(label)), m_consoleAddress(consoleAddress), m_type(type), m_base(base),
      m_isUnsigned(isUnsigned), m_absoluteBranch(absoluteBranch),
      m_boundToPointer(isBoundToPointer), m_length(length)

{
  m_memory = new char[getSizeForType(m_type, m_length)];
  m_curActualAddress = getActualAddress();
}

MemWatchEntry::MemWatchEntry()
{
  m_type = Common::MemType::type_byte;
  m_base = Common::MemBase::base_decimal;
  m_memory = new char[sizeof(u8)];
  *m_memory = 0;
  m_isUnsigned = false;
  m_consoleAddress = 0x80000000;
  m_curActualAddress = 0x80000000;
  m_absoluteBranch = false;
}

MemWatchEntry::MemWatchEntry(MemWatchEntry* entry)
    : m_label(entry->m_label), m_consoleAddress(entry->m_consoleAddress), m_type(entry->m_type),
      m_base(entry->m_base), m_isUnsigned(entry->m_isUnsigned),
      m_absoluteBranch(entry->m_absoluteBranch), m_boundToPointer(entry->m_boundToPointer),
      m_pointerOffsets(entry->m_pointerOffsets), m_isValidPointer(entry->m_isValidPointer),
      m_length(entry->m_length), m_structName(entry->m_structName), m_formula(entry->m_formula),
      m_bitOffset(entry->m_bitOffset), m_bitCount(entry->m_bitCount),
      m_curActualAddress(entry->m_curActualAddress), m_collectionCount(entry->m_collectionCount)
{
  m_memory = new char[getSizeForType(entry->getType(), entry->getLength())];
  std::memcpy(m_memory, entry->getMemory(), getSizeForType(entry->getType(), entry->getLength()));

  if (entry->getContainerEntry() != nullptr)
    m_containerEntry = new MemWatchEntry(entry->m_containerEntry);
  if (entry->m_countEntry != nullptr)
    m_countEntry = new MemWatchEntry(entry->m_countEntry);
}

MemWatchEntry::~MemWatchEntry()
{
  if (m_lock)
    --s_lockedCount;
  delete[] m_memory;
  delete[] m_freezeMemory;
  delete m_containerEntry;
  delete m_countEntry;
}

QString MemWatchEntry::getLabel() const
{
  return m_label;
}

size_t MemWatchEntry::getLength() const
{
  return m_length;
}

Common::MemType MemWatchEntry::getType() const
{
  return m_type;
}

u32 MemWatchEntry::getConsoleAddress() const
{
  return m_consoleAddress;
}

bool MemWatchEntry::isLocked() const
{
  return m_lock;
}

bool MemWatchEntry::anyLocked()
{
  return s_lockedCount > 0;
}

bool MemWatchEntry::isBoundToPointer() const
{
  return m_boundToPointer;
}

Common::MemBase MemWatchEntry::getBase() const
{
  return m_base;
}

int MemWatchEntry::getPointerOffset(const int index) const
{
  return m_pointerOffsets.at(index);
}

std::vector<int> MemWatchEntry::getPointerOffsets() const
{
  return m_pointerOffsets;
}

size_t MemWatchEntry::getPointerLevel() const
{
  return m_pointerOffsets.size();
}

char* MemWatchEntry::getMemory() const
{
  return m_memory;
}

bool MemWatchEntry::isUnsigned() const
{
  return m_isUnsigned;
}

bool MemWatchEntry::isAbsoluteBranch() const
{
  return m_absoluteBranch;
}

void MemWatchEntry::setLabel(const QString& label)
{
  m_label = label;
}

void MemWatchEntry::setConsoleAddress(const u32 address)
{
  m_consoleAddress = address;
  updateActualAddress(getActualAddress());
}

void MemWatchEntry::setTypeAndLength(const Common::MemType type, const size_t length)
{
  size_t oldSize = getSizeForType(m_type, m_length);
  m_type = type;
  m_length = length;
  size_t newSize = getSizeForType(m_type, m_length);
  if (oldSize != newSize)
  {
    delete[] m_memory;
    m_memory = new char[newSize];
    std::fill(m_memory, m_memory + newSize, 0);
    // freeze() captures it again at the new size
    delete[] m_freezeMemory;
    m_freezeMemory = nullptr;
    m_freezeMemSize = 0;
  }
}

void MemWatchEntry::setBase(const Common::MemBase base)
{
  m_base = base;
}

void MemWatchEntry::setLock(const bool doLock)
{
  if (doLock != m_lock)
    s_lockedCount += doLock ? 1 : -1;
  m_lock = doLock;
  if (m_lock)
  {
    captureFreezeMemory();
  }
  else if (m_freezeMemory != nullptr)
  {
    m_freezeMemSize = 0;
    delete[] m_freezeMemory;
    m_freezeMemory = nullptr;
  }
}

void MemWatchEntry::setSignedUnsigned(const bool isUnsigned)
{
  m_isUnsigned = isUnsigned;
}

void MemWatchEntry::setBranchType(const bool absoluteBranch)
{
  m_absoluteBranch = absoluteBranch;
}

void MemWatchEntry::setBoundToPointer(const bool boundToPointer)
{
  m_boundToPointer = boundToPointer;
}

void MemWatchEntry::setPointerOffset(const int pointerOffset, int index)
{
  m_pointerOffsets[index] = pointerOffset;
}

void MemWatchEntry::removeOffset()
{
  m_pointerOffsets.pop_back();
}

QString MemWatchEntry::getFormula() const
{
  return m_formula;
}

void MemWatchEntry::setFormula(const QString& formula)
{
  m_formula = formula.trimmed();
}

bool MemWatchEntry::typeSupportsFormula(const Common::MemType type)
{
  return type == Common::MemType::type_byte || type == Common::MemType::type_halfword ||
         type == Common::MemType::type_word || type == Common::MemType::type_doubleword ||
         type == Common::MemType::type_float || type == Common::MemType::type_double;
}

int MemWatchEntry::getBitOffset() const
{
  return m_bitOffset;
}

int MemWatchEntry::getBitCount() const
{
  return m_bitCount;
}

bool MemWatchEntry::isBitfield() const
{
  // The range may be stale after a type change
  return m_bitCount > 0 && typeSupportsBitfield(m_type) && m_bitOffset >= 0 &&
         static_cast<size_t>(m_bitOffset + m_bitCount) <= getSizeForType(m_type, m_length) * 8;
}

void MemWatchEntry::setBitfield(const int bitOffset, const int bitCount)
{
  m_bitOffset = bitOffset;
  m_bitCount = bitCount;
}

QString MemWatchEntry::getBitfieldDescription() const
{
  if (!isBitfield())
    return {};
  if (m_bitCount == 1)
    return QString("bit %1").arg(m_bitOffset);
  return QString("bits %1-%2").arg(m_bitOffset).arg(m_bitOffset + m_bitCount - 1);
}

bool MemWatchEntry::typeSupportsBitfield(const Common::MemType type)
{
  return type == Common::MemType::type_byte || type == Common::MemType::type_halfword ||
         type == Common::MemType::type_word || type == Common::MemType::type_doubleword;
}

u64 MemWatchEntry::readInteger(const char* const memory) const
{
  switch (m_type)
  {
  case Common::MemType::type_byte:
    return static_cast<u8>(memory[0]);
  case Common::MemType::type_halfword:
  {
    u16 value{};
    std::memcpy(&value, memory, sizeof(value));
    return value;
  }
  case Common::MemType::type_word:
  {
    u32 value{};
    std::memcpy(&value, memory, sizeof(value));
    return value;
  }
  case Common::MemType::type_doubleword:
  {
    u64 value{};
    std::memcpy(&value, memory, sizeof(value));
    return value;
  }
  default:
    return 0;
  }
}

void MemWatchEntry::writeInteger(char* const memory, const u64 value) const
{
  switch (m_type)
  {
  case Common::MemType::type_byte:
    memory[0] = static_cast<char>(value);
    break;
  case Common::MemType::type_halfword:
  {
    const u16 v = static_cast<u16>(value);
    std::memcpy(memory, &v, sizeof(v));
    break;
  }
  case Common::MemType::type_word:
  {
    const u32 v = static_cast<u32>(value);
    std::memcpy(memory, &v, sizeof(v));
    break;
  }
  case Common::MemType::type_doubleword:
    std::memcpy(memory, &value, sizeof(value));
    break;
  default:
    break;
  }
}

u64 MemWatchEntry::getBitfieldMask() const
{
  return m_bitCount >= 64 ? ~0ULL : (1ULL << m_bitCount) - 1;
}

u64 MemWatchEntry::extractBitfield(const char* const memory) const
{
  return (readInteger(memory) >> m_bitOffset) & getBitfieldMask();
}

void MemWatchEntry::insertBitfield(char* const memory, const u64 fieldValue) const
{
  const u64 mask = getBitfieldMask() << m_bitOffset;
  writeInteger(memory, (readInteger(memory) & ~mask) | ((fieldValue << m_bitOffset) & mask));
}

QString MemWatchEntry::getStructName() const
{
  return m_structName;
}

void MemWatchEntry::setStructName(QString structName)
{
  m_structName = structName;
}

MemWatchEntry* MemWatchEntry::getContainerEntry() const
{
  return m_containerEntry;
}

void MemWatchEntry::setContainerEntry(MemWatchEntry* elementEntry)
{
  delete m_containerEntry;
  m_containerEntry = elementEntry;
}

size_t MemWatchEntry::getContainerCount() const
{
  return m_collectionCount;
}

void MemWatchEntry::setContainerCount(size_t size)
{
  m_collectionCount = size;
}

MemWatchEntry* MemWatchEntry::getCountEntry() const
{
  return m_countEntry;
}

void MemWatchEntry::setCountEntry(MemWatchEntry* const countEntry)
{
  if (countEntry == m_countEntry)
    return;
  delete m_countEntry;
  m_countEntry = countEntry;
}

std::optional<size_t> MemWatchEntry::readDynamicCount(const size_t maxCount) const
{
  if (m_countEntry == nullptr)
    return std::nullopt;
  if (m_countEntry->readMemoryFromRAM() != Common::MemOperationReturnCode::OK)
    return std::nullopt;
  if (m_countEntry->isBoundToPointer() && !m_countEntry->m_isValidPointer)
    return std::nullopt;
  if (!DolphinComm::DolphinAccessor::isValidConsoleAddress(m_countEntry->getActualAddress()))
    return std::nullopt;
  const std::optional<u64> value = m_countEntry->getUnsignedIntegerValue();
  if (!value)
    return std::nullopt;
  return static_cast<size_t>(std::min<u64>(*value, maxCount));
}

std::optional<u64> MemWatchEntry::getUnsignedIntegerValue() const
{
  if (!typeSupportsBitfield(m_type))
    return std::nullopt;
  return isBitfield() ? extractBitfield(m_memory) : readInteger(m_memory);
}

void MemWatchEntry::addOffset(const int offset)
{
  m_pointerOffsets.push_back(offset);
}

Common::MemOperationReturnCode MemWatchEntry::captureFreezeMemory()
{
  const Common::MemOperationReturnCode readCode = readMemoryFromRAM();
  if (readCode != Common::MemOperationReturnCode::OK)
    return readCode;
  delete[] m_freezeMemory;
  m_freezeMemSize = getSizeForType(m_type, m_length);
  m_freezeMemory = new char[m_freezeMemSize];
  std::memcpy(m_freezeMemory, m_memory, m_freezeMemSize);
  return readCode;
}

Common::MemOperationReturnCode MemWatchEntry::freeze()
{
  // The value couldn't be read when locked, e.g. the pointer was invalid
  if (m_freezeMemory == nullptr)
    return captureFreezeMemory();

  if (isBitfield())
  {
    const Common::MemOperationReturnCode readCode = readMemoryFromRAM();
    if (readCode != Common::MemOperationReturnCode::OK)
      return readCode;
    std::vector<char> merged(m_memory, m_memory + m_freezeMemSize);
    insertBitfield(merged.data(), extractBitfield(m_freezeMemory));
    return writeMemoryToRAM(merged.data(), m_freezeMemSize);
  }
  Common::MemOperationReturnCode writeCode = writeMemoryToRAM(m_freezeMemory, m_freezeMemSize);
  return writeCode;
}

u32 MemWatchEntry::getAddressForPointerLevel(const int level) const
{
  if (!m_boundToPointer && level > static_cast<int>(m_pointerOffsets.size()) && level > 0)
    return 0;

  u32 address = m_consoleAddress;
  std::array<char, sizeof(u32)> addressBuffer{};
  for (int i = 0; i < level; ++i)
  {
    if (DolphinComm::DolphinAccessor::readFromRAM(
            Common::dolphinAddrToOffset(address, DolphinComm::DolphinAccessor::isARAMAccessible()),
            addressBuffer.data(), sizeof(u32), true))
    {
      std::memcpy(&address, addressBuffer.data(), sizeof(u32));
      if (DolphinComm::DolphinAccessor::isValidConsoleAddress(address))
        address += m_pointerOffsets.at(i);
      else
        return 0;
    }
    else
    {
      return 0;
    }
  }
  return address;
}

u32 MemWatchEntry::getActualAddress() const
{
  return getPointerLevel() == 0 ? m_consoleAddress :
                                  getAddressForPointerLevel(static_cast<int>(getPointerLevel()));
}

void MemWatchEntry::updateActualAddress(u32 addr)
{
  m_curActualAddress = addr;
}

bool MemWatchEntry::hasAddressChanged() const
{
  return getActualAddress() != m_curActualAddress;
}

std::string MemWatchEntry::getAddressStringForPointerLevel(const int level) const
{
  u32 address = getAddressForPointerLevel(level);
  if (address == 0)
  {
    return "???";
  }

  std::stringstream ss;
  ss << std::hex << std::uppercase << address;
  return ss.str();
}

Common::MemOperationReturnCode MemWatchEntry::readMemoryFromRAM()
{
  const bool wasValidPointer{m_isValidPointer};
  const Common::MemOperationReturnCode code{resolveAndReadMemory()};
  if (m_isValidPointer != wasValidPointer)
    m_valueChanged = true;
  return code;
}

bool MemWatchEntry::hasValueChanged() const
{
  return m_valueChanged;
}

void MemWatchEntry::clearValueChanged()
{
  m_valueChanged = false;
}

Common::MemOperationReturnCode MemWatchEntry::resolveAndReadMemory()
{
  u32 realConsoleAddress = m_consoleAddress;
  if (m_boundToPointer)
  {
    std::array<char, sizeof(u32)> realConsoleAddressBuffer{};
    for (int offset : m_pointerOffsets)
    {
      if (DolphinComm::DolphinAccessor::readFromRAM(
              Common::dolphinAddrToOffset(realConsoleAddress,
                                          DolphinComm::DolphinAccessor::isARAMAccessible()),
              realConsoleAddressBuffer.data(), sizeof(u32), true))
      {
        std::memcpy(&realConsoleAddress, realConsoleAddressBuffer.data(), sizeof(u32));
        if (DolphinComm::DolphinAccessor::isValidConsoleAddress(realConsoleAddress))
        {
          realConsoleAddress += offset;
        }
        else
        {
          m_isValidPointer = false;
          return Common::MemOperationReturnCode::invalidPointer;
        }
      }
      else
      {
        return Common::MemOperationReturnCode::operationFailed;
      }
    }
    // Resolve sucessful
    m_isValidPointer = true;
  }

  if (!DolphinComm::DolphinAccessor::isValidConsoleAddress(realConsoleAddress))
    return Common::MemOperationReturnCode::OK;

  const size_t size{getSizeForType(m_type, m_length)};
  std::array<char, 16> smallBuffer{};
  std::vector<char> largeBuffer;
  char* buffer{smallBuffer.data()};
  if (size > smallBuffer.size())
  {
    largeBuffer.resize(size);
    buffer = largeBuffer.data();
  }

  if (!DolphinComm::DolphinAccessor::readFromRAM(
          Common::dolphinAddrToOffset(realConsoleAddress,
                                      DolphinComm::DolphinAccessor::isARAMAccessible()),
          buffer, size, shouldBeBSwappedForType(m_type)))
    return Common::MemOperationReturnCode::operationFailed;

  if (std::memcmp(buffer, m_memory, size) != 0)
  {
    std::memcpy(m_memory, buffer, size);
    m_valueChanged = true;
  }
  return Common::MemOperationReturnCode::OK;
}

Common::MemOperationReturnCode MemWatchEntry::writeMemoryToRAM(const char* memory,
                                                               const size_t size)
{
  u32 realConsoleAddress = m_consoleAddress;
  if (m_boundToPointer)
  {
    std::array<char, sizeof(u32)> realConsoleAddressBuffer{};
    for (int offset : m_pointerOffsets)
    {
      if (DolphinComm::DolphinAccessor::readFromRAM(
              Common::dolphinAddrToOffset(realConsoleAddress,
                                          DolphinComm::DolphinAccessor::isARAMAccessible()),
              realConsoleAddressBuffer.data(), sizeof(u32), true))
      {
        std::memcpy(&realConsoleAddress, realConsoleAddressBuffer.data(), sizeof(u32));
        if (DolphinComm::DolphinAccessor::isValidConsoleAddress(realConsoleAddress))
        {
          realConsoleAddress += offset;
        }
        else
        {
          m_isValidPointer = false;
          return Common::MemOperationReturnCode::invalidPointer;
        }
      }
      else
      {
        return Common::MemOperationReturnCode::operationFailed;
      }
    }
    // Resolve sucessful
    m_isValidPointer = true;
  }

  if (!DolphinComm::DolphinAccessor::isValidConsoleAddress(realConsoleAddress))
    return Common::MemOperationReturnCode::OK;

  if (DolphinComm::DolphinAccessor::writeToRAM(
          Common::dolphinAddrToOffset(realConsoleAddress,
                                      DolphinComm::DolphinAccessor::isARAMAccessible()),
          memory, size, shouldBeBSwappedForType(m_type)))
    return Common::MemOperationReturnCode::OK;
  return Common::MemOperationReturnCode::operationFailed;
}

std::string MemWatchEntry::getStringFromMemory() const
{
  if ((m_boundToPointer && !m_isValidPointer) ||
      !DolphinComm::DolphinAccessor::isValidConsoleAddress(m_consoleAddress))
    return "???";
  if (isBitfield())
  {
    const u64 value = extractBitfield(m_memory);
    std::stringstream ss;
    switch (m_base)
    {
    case Common::MemBase::base_binary:
      return std::bitset<64>(value).to_string().substr(static_cast<size_t>(64 - m_bitCount));
    case Common::MemBase::base_hexadecimal:
      ss << std::hex << std::uppercase << value;
      break;
    case Common::MemBase::base_octal:
      ss << std::oct << value;
      break;
    default:
      ss << value;
      break;
    }
    return ss.str();
  }
  return Common::formatMemoryToString(m_memory, m_type, m_length, m_base, m_isUnsigned, false,
                                      m_absoluteBranch ? m_consoleAddress : 0);
}

std::string MemWatchEntry::getDisplayStringFromMemory() const
{
  const std::string raw = getStringFromMemory();
  if (m_formula.isEmpty() || !typeSupportsFormula(m_type) || raw == "???")
    return raw;

  double x = 0.0;
  switch (isBitfield() ? Common::MemType::type_none : m_type)
  {
  case Common::MemType::type_none:
    x = static_cast<double>(extractBitfield(m_memory));
    break;
  case Common::MemType::type_byte:
    x = m_isUnsigned ? Common::bit_cast<u8>(*m_memory) :
                       static_cast<double>(Common::bit_cast<s8>(*m_memory));
    break;
  case Common::MemType::type_halfword:
  {
    u16 v{};
    std::memcpy(&v, m_memory, sizeof(v));
    x = m_isUnsigned ? v : static_cast<double>(static_cast<s16>(v));
    break;
  }
  case Common::MemType::type_word:
  {
    u32 v{};
    std::memcpy(&v, m_memory, sizeof(v));
    x = m_isUnsigned ? v : static_cast<double>(static_cast<s32>(v));
    break;
  }
  case Common::MemType::type_doubleword:
  {
    u64 v{};
    std::memcpy(&v, m_memory, sizeof(v));
    x = m_isUnsigned ? static_cast<double>(v) : static_cast<double>(static_cast<s64>(v));
    break;
  }
  case Common::MemType::type_float:
  {
    float v{};
    std::memcpy(&v, m_memory, sizeof(v));
    x = v;
    break;
  }
  case Common::MemType::type_double:
    std::memcpy(&x, m_memory, sizeof(x));
    break;
  default:
    return raw;
  }

  const std::optional<double> result = Common::evaluateExpression(m_formula.toStdString(), x);
  if (!result)
    return "Invalid formula";
  std::ostringstream ss;
  ss << std::setprecision(10) << *result;
  return ss.str();
}

Common::MemOperationReturnCode MemWatchEntry::writeMemoryFromString(const std::string& inputString)
{
  Common::MemOperationReturnCode writeReturn = Common::MemOperationReturnCode::OK;
  size_t sizeToWrite = 0;
  if (isBitfield())
  {
    if (inputString.find('-') != std::string::npos)
      return Common::MemOperationReturnCode::invalidInput;
    char* const parsed =
        Common::formatStringToMemory(writeReturn, sizeToWrite, inputString, m_base,
                                     Common::MemType::type_doubleword, sizeof(u64));
    if (writeReturn != Common::MemOperationReturnCode::OK)
    {
      delete[] parsed;
      return writeReturn;
    }
    u64 fieldValue{};
    std::memcpy(&fieldValue, parsed, sizeof(fieldValue));
    delete[] parsed;
    if (fieldValue > getBitfieldMask())
      return Common::MemOperationReturnCode::inputTooLong;

    writeReturn = readMemoryFromRAM();
    if (writeReturn != Common::MemOperationReturnCode::OK)
      return writeReturn;
    sizeToWrite = getSizeForType(m_type, m_length);
    std::vector<char> merged(m_memory, m_memory + sizeToWrite);
    insertBitfield(merged.data(), fieldValue);
    writeReturn = writeMemoryToRAM(merged.data(), sizeToWrite);
    if (writeReturn == Common::MemOperationReturnCode::OK && m_lock && m_freezeMemory)
      insertBitfield(m_freezeMemory, fieldValue);
    return writeReturn;
  }

  char* buffer = Common::formatStringToMemory(writeReturn, sizeToWrite, inputString, m_base, m_type,
                                              m_length, m_consoleAddress);
  if (writeReturn != Common::MemOperationReturnCode::OK)
    return writeReturn;

  writeReturn = writeMemoryToRAM(buffer, sizeToWrite);
  if (writeReturn == Common::MemOperationReturnCode::OK)
  {
    if (m_lock && m_freezeMemory != nullptr)
      std::memcpy(m_freezeMemory, buffer, std::min(sizeToWrite, m_freezeMemSize));
  }
  delete[] buffer;
  return writeReturn;
}

void MemWatchEntry::readFromJson(const QJsonObject& json)
{
  setLabel(json["label"].toString());
  std::stringstream ss(json["address"].toString().toStdString());
  u32 address = 0;
  ss >> std::hex >> std::uppercase >> address;
  setConsoleAddress(address);
  size_t length = 1;
  if (json["length"] != QJsonValue::Undefined)
    length = static_cast<size_t>(json["length"].toDouble());
  setTypeAndLength(static_cast<Common::MemType>(json["typeIndex"].toInt()), length);

  if (json["structName"] != QJsonValue::Undefined)
    setStructName(json["structName"].toString());

  if (json["containerCount"] != QJsonValue::Undefined)
  {
    setContainerCount(static_cast<size_t>(json["containerCount"].toDouble()));
    MemWatchEntry* containerEntry = new MemWatchEntry();
    containerEntry->readFromJson(json["containerEntry"].toObject());
    setContainerEntry(containerEntry);
  }

  if (json["countEntry"] != QJsonValue::Undefined)
  {
    MemWatchEntry* countEntry = new MemWatchEntry();
    countEntry->readFromJson(json["countEntry"].toObject());
    setCountEntry(countEntry);
  }

  setSignedUnsigned(json["unsigned"].toBool());
  setBase(static_cast<Common::MemBase>(json["baseIndex"].toInt()));
  if (json["pointerOffsets"] != QJsonValue::Undefined)
  {
    setBoundToPointer(true);
    QJsonArray pointerOffsets = json["pointerOffsets"].toArray();
    for (auto i : pointerOffsets)
    {
      std::stringstream ssOffset(i.toString().toStdString());
      // u32 for negative offsets
      u32 offset = 0;
      ssOffset >> std::hex >> std::uppercase >> offset;
      addOffset(static_cast<int>(offset));
    }
  }
  else
  {
    setBoundToPointer(false);
  }

  if (json["absoluteBranch"] != QJsonValue::Undefined)
    m_absoluteBranch = json["absoluteBranch"].toBool();

  if (json["formula"] != QJsonValue::Undefined)
    setFormula(json["formula"].toString());

  if (json["bitCount"] != QJsonValue::Undefined)
    setBitfield(json["bitOffset"].toInt(), json["bitCount"].toInt());
}

void MemWatchEntry::writeToJson(QJsonObject& json) const
{
  json["label"] = getLabel();
  std::stringstream ss;
  ss << std::hex << std::uppercase << getConsoleAddress();
  json["address"] = QString::fromStdString(ss.str());
  json["typeIndex"] = static_cast<double>(getType());
  json["unsigned"] = isUnsigned();
  if (getType() == Common::MemType::type_string || getType() == Common::MemType::type_byteArray)
    json["length"] = static_cast<double>(getLength());
  else if (getType() == Common::MemType::type_struct)
    json["structName"] = getStructName();
  else if (getType() == Common::MemType::type_array)
  {
    if (getContainerEntry() != nullptr)
    {
      QJsonObject containerEntryJson{};
      getContainerEntry()->writeToJson(containerEntryJson);
      json["containerEntry"] = containerEntryJson;
      json["containerCount"] = static_cast<double>(getContainerCount());
    }
    if (m_countEntry != nullptr)
    {
      QJsonObject countEntryJson{};
      m_countEntry->writeToJson(countEntryJson);
      json["countEntry"] = countEntryJson;
    }
  }

  json["baseIndex"] = static_cast<double>(getBase());
  if (isBoundToPointer())
  {
    QJsonArray offsets;
    for (int i{0}; i < static_cast<int>(getPointerOffsets().size()); ++i)
    {
      std::stringstream ssOffset;
      ssOffset << std::hex << std::uppercase << getPointerOffset(i);
      offsets.append(QString::fromStdString(ssOffset.str()));
    }
    json["pointerOffsets"] = offsets;
  }

  json["absoluteBranch"] = m_absoluteBranch;
  if (!m_formula.isEmpty())
    json["formula"] = m_formula;
  if (isBitfield())
  {
    json["bitOffset"] = m_bitOffset;
    json["bitCount"] = m_bitCount;
  }
}
