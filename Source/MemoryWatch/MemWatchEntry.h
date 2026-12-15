#pragma once

#include <optional>
#include <string>
#include <vector>

#include <QJsonObject>
#include <QString>

#include "../Common/CommonTypes.h"
#include "../Common/MemoryCommon.h"

class MemWatchEntry
{
public:
  MemWatchEntry();
  MemWatchEntry(QString label, u32 consoleAddress, Common::MemType type,
                Common::MemBase = Common::MemBase::base_decimal, bool m_isUnsigned = false,
                size_t length = 1, bool isBoundToPointer = false,
                const bool absoluteBranch = false);
  explicit MemWatchEntry(MemWatchEntry* entry);
  ~MemWatchEntry();

  MemWatchEntry(const MemWatchEntry&) = delete;
  MemWatchEntry(MemWatchEntry&&) = delete;
  MemWatchEntry& operator=(const MemWatchEntry&) = delete;
  MemWatchEntry& operator=(MemWatchEntry&&) = delete;

  QString getLabel() const;
  Common::MemType getType() const;
  u32 getConsoleAddress() const;
  bool isLocked() const;
  static bool anyLocked();
  bool isBoundToPointer() const;
  Common::MemBase getBase() const;
  size_t getLength() const;
  char* getMemory() const;
  bool isUnsigned() const;
  bool isAbsoluteBranch() const;
  int getPointerOffset(int index) const;
  std::vector<int> getPointerOffsets() const;
  size_t getPointerLevel() const;
  void setLabel(const QString& label);
  void setConsoleAddress(u32 address);
  void setTypeAndLength(Common::MemType type, size_t length = 1);
  void setBase(Common::MemBase base);
  void setLock(bool doLock);
  void setSignedUnsigned(bool isUnsigned);
  void setBranchType(bool absoluteBranch);  // true = absolute, false = relative
  void setBoundToPointer(bool boundToPointer);
  void setPointerOffset(int pointerOffset, int index);
  void addOffset(int offset);
  void removeOffset();

  QString getFormula() const;
  void setFormula(const QString& formula);
  static bool typeSupportsFormula(Common::MemType type);

  // Bit 0 is the least significant bit; a count of 0 means no bitfield
  int getBitOffset() const;
  int getBitCount() const;
  bool isBitfield() const;
  void setBitfield(int bitOffset, int bitCount);
  QString getBitfieldDescription() const;
  static bool typeSupportsBitfield(Common::MemType type);

  QString getStructName() const;
  void setStructName(QString structName);

  MemWatchEntry* getContainerEntry() const;
  void setContainerEntry(MemWatchEntry* elementEntry);
  size_t getContainerCount() const;
  void setContainerCount(size_t size);
  MemWatchEntry* getCountEntry() const;
  void setCountEntry(MemWatchEntry* countEntry);
  std::optional<size_t> readDynamicCount(size_t maxCount) const;
  std::optional<u64> getUnsignedIntegerValue() const;

  Common::MemOperationReturnCode freeze();

  u32 getAddressForPointerLevel(int level) const;
  u32 getActualAddress() const;
  void updateActualAddress(u32 addr);
  bool hasAddressChanged() const;
  std::string getAddressStringForPointerLevel(int level) const;
  Common::MemOperationReturnCode readMemoryFromRAM();
  // Set when a read changes what the value column shows, cleared once the view is told
  bool hasValueChanged() const;
  void clearValueChanged();

  std::string getStringFromMemory() const;
  std::string getDisplayStringFromMemory() const;
  Common::MemOperationReturnCode writeMemoryFromString(const std::string& inputString);

  void readFromJson(const QJsonObject& json);
  void writeToJson(QJsonObject& json) const;

private:
  Common::MemOperationReturnCode captureFreezeMemory();
  Common::MemOperationReturnCode resolveAndReadMemory();
  Common::MemOperationReturnCode writeMemoryToRAM(const char* memory, size_t size);
  u64 readInteger(const char* memory) const;
  void writeInteger(char* memory, u64 value) const;
  u64 getBitfieldMask() const;
  u64 extractBitfield(const char* memory) const;
  void insertBitfield(char* memory, u64 fieldValue) const;

  QString m_label;
  u32 m_consoleAddress;
  bool m_lock = false;
  Common::MemType m_type;
  Common::MemBase m_base;
  bool m_isUnsigned;
  bool m_absoluteBranch;  // true = absolute, false = relative
  bool m_boundToPointer = false;
  std::vector<int> m_pointerOffsets;
  bool m_isValidPointer = false;
  char* m_memory;
  char* m_freezeMemory = nullptr;
  size_t m_freezeMemSize = 0;
  size_t m_length = 1;
  QString m_structName;
  QString m_formula;
  int m_bitOffset = 0;
  int m_bitCount = 0;
  u32 m_curActualAddress;
  bool m_valueChanged = true;
  MemWatchEntry* m_containerEntry{};
  size_t m_collectionCount = 1;
  MemWatchEntry* m_countEntry{};
};
