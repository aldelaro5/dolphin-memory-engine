#include "MemoryScanner.h"

#include <algorithm>
#include <memory>
#include <string_view>

#include "../Common/CommonUtils.h"
#include "../DolphinProcess/DolphinAccessor.h"

MemScanner::MemScanner() = default;

MemScanner::~MemScanner()
{
  delete[] m_scanRAMCache;
}

Common::MemOperationReturnCode MemScanner::firstScan(const MemScanner::ScanFilter filter,
                                                     const std::string& searchTerm1,
                                                     const std::string& searchTerm2)
{
  delete[] m_scanRAMCache;
  u32 ramSize = static_cast<u32>(DolphinComm::DolphinAccessor::getRAMTotalSize());
  m_scanRAMCache = new char[ramSize];
  m_scanRAMCacheSize = ramSize;
  DolphinComm::DolphinAccessor::readEntireRAM(m_scanRAMCache);

  u32 beginA = m_searchInRangeBegin ? m_beginSearchRange : 0;
  u32 endA = m_searchInRangeEnd ? m_endSearchRange : ramSize;

  if (m_searchInRangeBegin || m_searchInRangeEnd)
  {
    ramSize = endA - beginA;
  }

  if (filter == ScanFilter::unknownInitial)
  {
    if (m_searchInRangeBegin || m_searchInRangeEnd)
    {
      int alignmentDivision =
          m_enforceMemAlignment ? Common::getNbrBytesAlignmentForType(m_memType) : 1;
      m_wasUnknownInitialValue = false;
      m_memSize = Common::getSizeForType(m_memType, static_cast<size_t>(1));
      m_scanStarted = true;

      bool aram = DolphinComm::DolphinAccessor::isARAMAccessible();

      u32 alignedBeginA =
          beginA + ((alignmentDivision - (beginA % alignmentDivision)) % alignmentDivision);

      // Unsigned, so a range smaller than the type would wrap around
      const u32 endSearch{endA > m_memSize ? endA - static_cast<u32>(m_memSize) : 0};
      for (u32 i = alignedBeginA; i < endSearch; i += alignmentDivision)
      {
        m_resultsConsoleAddr.push_back(
            Common::offsetToDolphinAddr(Common::cacheIndexToOffset(i, aram), aram));
      }

      m_resultCount = m_resultsConsoleAddr.size();
    }
    else
    {
      int alignementDivision =
          m_enforceMemAlignment ? Common::getNbrBytesAlignmentForType(m_memType) : 1;
      m_resultCount = ((ramSize / alignementDivision) -
                       Common::getSizeForType(m_memType, static_cast<size_t>(1)));
      m_wasUnknownInitialValue = true;
      m_memSize = 1;
      m_scanStarted = true;
    }

    return Common::MemOperationReturnCode::OK;
  }

  m_wasUnknownInitialValue = false;
  Common::MemOperationReturnCode scanReturn = Common::MemOperationReturnCode::OK;
  size_t termActualLength = 0;
  size_t termMaxLength = 0;
  if (m_memType == Common::MemType::type_string)
    // This is just to have the string formatted with the appropriate length, byte arrays don't need
    // this because they get copied byte per byte
    termMaxLength = searchTerm1.length();
  else
    // Have no restriction on the length for the rest
    termMaxLength = ramSize;

  std::vector<u8> wildcardMask;
  const std::unique_ptr<char[]> memoryToCompare1Buffer{Common::formatStringToMemory(
      scanReturn, termActualLength, searchTerm1, m_memBase, m_memType, termMaxLength, 0,
      m_memType == Common::MemType::type_byteArray ? &wildcardMask : nullptr)};
  if (scanReturn != Common::MemOperationReturnCode::OK)
  {
    delete[] m_scanRAMCache;
    m_scanRAMCache = nullptr;
    return scanReturn;
  }

  std::unique_ptr<char[]> memoryToCompare2Buffer;
  if (filter == ScanFilter::between)
  {
    memoryToCompare2Buffer.reset(Common::formatStringToMemory(
        scanReturn, termActualLength, searchTerm2, m_memBase, m_memType, ramSize));
    if (scanReturn != Common::MemOperationReturnCode::OK)
    {
      delete[] m_scanRAMCache;
      m_scanRAMCache = nullptr;
      return scanReturn;
    }
  }
  const char* const memoryToCompare1{memoryToCompare1Buffer.get()};
  const char* const memoryToCompare2{memoryToCompare2Buffer.get()};

  // in the case of PPC instructions, we don't want to grab this same information per address check,
  // so we do it once here and use it everywhere else
  std::string mem_back_to_str1 = "";
  u32 absolute_b_addr1 = 0;
  u32 absolute_b_addr2 = 0;
  if (m_memType == Common::MemType::type_ppc)
  {
    mem_back_to_str1 = Common::formatMemoryToString(memoryToCompare1, m_memType,
                                                    Common::getSizeForType(m_memType, m_memSize),
                                                    m_memBase, !m_memIsSigned);
    try
    {
      absolute_b_addr1 = static_cast<u32>(std::stoul(searchTerm1, nullptr, 16));
    }
    catch (...)
    {
      absolute_b_addr1 = 0;
    }
    try
    {
      absolute_b_addr2 = static_cast<u32>(std::stoul(searchTerm2, nullptr, 16));
    }
    catch (...)
    {
      absolute_b_addr2 = 0;
    }

    if (m_branchIsAbsolute && absolute_b_addr1 < 0x10000000)
      return Common::MemOperationReturnCode::noAbsoluteBranchForPPC;
    if (m_branchIsAbsolute && absolute_b_addr2 < 0x10000000 && filter == ScanFilter::between)
      return Common::MemOperationReturnCode::noAbsoluteBranchForPPC;
  }

  m_memSize = Common::getSizeForType(m_memType, termActualLength);

  const std::unique_ptr<char[]> noOffsetBuffer{new char[m_memSize]()};
  const char* const noOffset{noOffsetBuffer.get()};

  int increment = m_enforceMemAlignment ? Common::getNbrBytesAlignmentForType(m_memType) : 1;

  u32 beginSearch = beginA;
  u32 endSearch = endA > m_memSize ? endA - static_cast<u32>(m_memSize) : 0;

  for (u32 i = beginSearch; i < endSearch; i += increment)
  {
    char* memoryCandidate = &m_scanRAMCache[i];
    bool isResult = false;

    bool aramAccessible = DolphinComm::DolphinAccessor::isARAMAccessible();
    u32 consoleOffset = Common::cacheIndexToOffset(i, aramAccessible);
    u32 cur_address = Common::offsetToDolphinAddr(consoleOffset, aramAccessible);

    switch (filter)
    {
    case ScanFilter::exact:
    {
      if (m_memType == Common::MemType::type_string || m_memType == Common::MemType::type_byteArray)
      {
        isResult =
            wildcardMask.empty() ?
                (std::memcmp(memoryCandidate, memoryToCompare1, m_memSize) == 0) :
                matchesWithWildcardMask(memoryCandidate, memoryToCompare1, wildcardMask, m_memSize);
      }
      else if (m_branchIsAbsolute && m_memType == Common::MemType::type_ppc)
      {
        if (!(Common::shouldBeBSwappedForType(m_memType) ? memoryCandidate[3] & 0xF8 :
                                                           memoryCandidate[0] & 0xF8))
        {
          // invalid opcode
          isResult = false;
          break;
        }
        // when searching for absolute branches, we need to calculate the branch target of the
        // instruction at this memory location and see if it matches the desired target
        u32 cur_b_tar = memoryToStringWithAbsoluteBranchAmount(
            memoryCandidate, Common::shouldBeBSwappedForType(m_memType), cur_address);
        isResult = (cur_b_tar != 0xFFFFFFFF) && (cur_b_tar == absolute_b_addr1);
      }
      else if (m_memType == Common::MemType::type_ppc &&
               (Common::shouldBeBSwappedForType(m_memType) ? memoryCandidate[3] & 0xF8 :
                                                             memoryCandidate[0] & 0xF8))
      {
        // accounts for situations where an instruction can be represented in different ways. i.e.
        // blr is 0x4FFF0020 and 0x4E800020. invalid opcodes skipped for performance
        isResult = mem_back_to_str1 ==
                   Common::formatMemoryToString(
                       memoryCandidate, m_memType,
                       Common::getSizeForType(Common::MemType::type_ppc, m_memSize), m_memBase,
                       !m_memIsSigned, Common::shouldBeBSwappedForType(m_memType));
      }
      else
      {
        isResult = (compareMemoryAsNumbers(memoryCandidate, memoryToCompare1, noOffset, false,
                                           false, m_memSize) == MemScanner::CompareResult::equal);
      }
      break;
    }
    case ScanFilter::between:
    {
      if (m_branchIsAbsolute && m_memType == Common::MemType::type_ppc)
      {
        if (!(Common::shouldBeBSwappedForType(m_memType) ? memoryCandidate[3] & 0xF8 :
                                                           memoryCandidate[0] & 0xF8))
        {
          // invalid opcode
          isResult = false;
          break;
        }
        u32 cur_b_tar = memoryToStringWithAbsoluteBranchAmount(
            memoryCandidate, Common::shouldBeBSwappedForType(m_memType), cur_address);
        isResult = (cur_b_tar != 0xFFFFFFFF) &&
                   (cur_b_tar >= absolute_b_addr1 && cur_b_tar <= absolute_b_addr2);
        break;
      }
      MemScanner::CompareResult result1 = compareMemoryAsNumbers(memoryCandidate, memoryToCompare1,
                                                                 noOffset, false, false, m_memSize);
      MemScanner::CompareResult result2 = compareMemoryAsNumbers(memoryCandidate, memoryToCompare2,
                                                                 noOffset, false, false, m_memSize);
      isResult = ((result1 == MemScanner::CompareResult::bigger ||
                   result1 == MemScanner::CompareResult::equal) &&
                  (result2 == MemScanner::CompareResult::smaller ||
                   result2 == MemScanner::CompareResult::equal));
      break;
    }
    case ScanFilter::biggerThan:
    {
      if (m_branchIsAbsolute && m_memType == Common::MemType::type_ppc)
      {
        if (!(Common::shouldBeBSwappedForType(m_memType) ? memoryCandidate[3] & 0xF8 :
                                                           memoryCandidate[0] & 0xF8))
        {
          // invalid opcode
          isResult = false;
          break;
        }
        u32 cur_b_tar = memoryToStringWithAbsoluteBranchAmount(
            memoryCandidate, Common::shouldBeBSwappedForType(m_memType), cur_address);
        isResult = (cur_b_tar != 0xFFFFFFFF) && (cur_b_tar > absolute_b_addr1);
        break;
      }
      isResult = (compareMemoryAsNumbers(memoryCandidate, memoryToCompare1, noOffset, false, false,
                                         m_memSize) == MemScanner::CompareResult::bigger);
      break;
    }
    case ScanFilter::smallerThan:
    {
      if (m_branchIsAbsolute && m_memType == Common::MemType::type_ppc)
      {
        if (!(Common::shouldBeBSwappedForType(m_memType) ? memoryCandidate[3] & 0xF8 :
                                                           memoryCandidate[0] & 0xF8))
        {
          // invalid opcode
          isResult = false;
          break;
        }
        u32 cur_b_tar = memoryToStringWithAbsoluteBranchAmount(
            memoryCandidate, Common::shouldBeBSwappedForType(m_memType), cur_address);
        isResult = (cur_b_tar != 0xFFFFFFFF) && (cur_b_tar < absolute_b_addr1);
        break;
      }
      isResult = (compareMemoryAsNumbers(memoryCandidate, memoryToCompare1, noOffset, false, false,
                                         m_memSize) == MemScanner::CompareResult::smaller);
      break;
    }
    default:
      break;
    }

    if (isResult)
    {
      m_resultsConsoleAddr.push_back(cur_address);
    }
  }
  m_resultCount = m_resultsConsoleAddr.size();
  m_scanStarted = true;
  return Common::MemOperationReturnCode::OK;
}

Common::MemOperationReturnCode MemScanner::nextScan(const MemScanner::ScanFilter filter,
                                                    const std::string& searchTerm1,
                                                    const std::string& searchTerm2)
{
  u32 ramSize = static_cast<u32>(DolphinComm::DolphinAccessor::getRAMTotalSize());
  std::unique_ptr<char[]> newerRAMCache{new char[ramSize]};
  DolphinComm::DolphinAccessor::readEntireRAM(newerRAMCache.get());

  Common::MemOperationReturnCode scanReturn = Common::MemOperationReturnCode::OK;
  size_t termActualLength = 0;
  size_t termMaxLength = 0;
  if (m_memType == Common::MemType::type_string)
    // This is just to have the string formatted with the appropriate length, byte arrays don't need
    // this because they get copied byte per byte
    termMaxLength = searchTerm1.length();
  else
    // Have no restriction on the length for the rest
    termMaxLength = ramSize;

  std::unique_ptr<char[]> memoryToCompare1;
  std::vector<u8> wildcardMask;
  if (filter != ScanFilter::increased && filter != ScanFilter::decreased &&
      filter != ScanFilter::changed && filter != ScanFilter::unchanged)
  {
    memoryToCompare1.reset(Common::formatStringToMemory(
        scanReturn, termActualLength, searchTerm1, m_memBase, m_memType, termMaxLength, 0,
        m_memType == Common::MemType::type_byteArray ? &wildcardMask : nullptr));
    if (scanReturn != Common::MemOperationReturnCode::OK)
      return scanReturn;
  }

  std::unique_ptr<char[]> memoryToCompare2;
  if (filter == ScanFilter::between)
  {
    memoryToCompare2.reset(Common::formatStringToMemory(scanReturn, termActualLength, searchTerm2,
                                                        m_memBase, m_memType, ramSize));
    if (scanReturn != Common::MemOperationReturnCode::OK)
      return scanReturn;
  }

  const size_t previousMemSize{m_memSize};
  m_memSize = Common::getSizeForType(m_memType, termActualLength);

  const std::unique_ptr<char[]> noOffsetBuffer{new char[m_memSize]()};
  const char* const noOffset{noOffsetBuffer.get()};

  std::vector<u32> newerResults = std::vector<u32>();
  bool aramAccessible = DolphinComm::DolphinAccessor::isARAMAccessible();

  bool wasUninitialized = m_wasUnknownInitialValue;

  if (m_wasUnknownInitialValue)
  {
    m_wasUnknownInitialValue = false;

    int increment = m_enforceMemAlignment ? Common::getNbrBytesAlignmentForType(m_memType) : 1;
    for (u32 i = 0; i < (ramSize - m_memSize); i += increment)
    {
      if (isHitNextScan(filter, memoryToCompare1.get(), memoryToCompare2.get(), noOffset,
                        newerRAMCache.get(), m_memSize, i, wildcardMask))
      {
        u32 offset = Common::cacheIndexToOffset(i, aramAccessible);
        newerResults.push_back(Common::offsetToDolphinAddr(offset, aramAccessible));
      }
    }
  }
  else
  {
    for (auto i : m_resultsConsoleAddr)
    {
      u32 offset = Common::dolphinAddrToOffset(i, aramAccessible);
      u32 ramIndex = Common::offsetToCacheIndex(offset, aramAccessible);
      if (ramIndex + m_memSize > std::min<size_t>(ramSize, m_scanRAMCacheSize))
        continue;
      if (isHitNextScan(filter, memoryToCompare1.get(), memoryToCompare2.get(), noOffset,
                        newerRAMCache.get(), m_memSize, ramIndex, wildcardMask))
      {
        newerResults.push_back(i);
      }
    }
  }

  MemScannerUndoAction undoAction{};
  undoAction.wasUnknownInitialState = wasUninitialized;
  undoAction.memSize = previousMemSize;
  if (wasUninitialized)
  {
    undoAction.scanRAMCache.reset(m_scanRAMCache);
    undoAction.scanRAMCacheSize = m_scanRAMCacheSize;
  }
  else
  {
    undoAction.scannedValues.resize(m_resultsConsoleAddr.size() * previousMemSize);
    char* value{undoAction.scannedValues.data()};
    for (const u32 address : m_resultsConsoleAddr)
    {
      const u32 ramIndex{Common::offsetToCacheIndex(
          Common::dolphinAddrToOffset(address, aramAccessible), aramAccessible)};
      if (ramIndex + previousMemSize <= m_scanRAMCacheSize)
        std::memcpy(value, &m_scanRAMCache[ramIndex], previousMemSize);
      value += previousMemSize;
    }
    delete[] m_scanRAMCache;
  }
  undoAction.data = std::move(m_resultsConsoleAddr);
  m_UndoStack.push(std::move(undoAction));
  m_undoCount = m_UndoStack.size();

  m_resultsConsoleAddr = std::move(newerResults);

  m_scanRAMCache = newerRAMCache.release();
  m_scanRAMCacheSize = ramSize;
  m_resultCount = m_resultsConsoleAddr.size();
  return Common::MemOperationReturnCode::OK;
}

void MemScanner::reset()
{
  m_resultsConsoleAddr.clear();
  m_resultsConsoleAddr.shrink_to_fit();
  m_wasUnknownInitialValue = false;
  delete[] m_scanRAMCache;
  m_scanRAMCache = nullptr;
  m_resultCount = 0;
  m_scanStarted = false;
  std::stack<MemScannerUndoAction> empty;
  std::swap(m_UndoStack, empty);
  m_undoCount = 0;
}

inline bool MemScanner::isHitNextScan(const MemScanner::ScanFilter filter,
                                      const char* memoryToCompare1, const char* memoryToCompare2,
                                      const char* noOffset, const char* newerRAMCache,
                                      const size_t realSize, const u32 consoleOffset,
                                      const std::vector<u8>& wildcardMask) const
{
  char* olderMemory = &m_scanRAMCache[consoleOffset];
  const char* newerMemory = &newerRAMCache[consoleOffset];

  // in the case of PPC instructions, we don't want to do the same MemoryToString operation for
  // every address, so get it here once and use it later.
  std::string MemoryBackToString = "";
  if (m_memType == Common::MemType::type_ppc && filter == ScanFilter::exact)
  {
    MemoryBackToString = Common::formatMemoryToString(
        memoryToCompare1, m_memType, Common::getSizeForType(Common::MemType::type_ppc, m_memSize),
        m_memBase, !m_memIsSigned, false);
  }

  switch (filter)
  {
  case ScanFilter::exact:
  {
    if (m_memType == Common::MemType::type_string || m_memType == Common::MemType::type_byteArray)
    {
      if (!wildcardMask.empty())
        return matchesWithWildcardMask(newerMemory, memoryToCompare1, wildcardMask, realSize);
      return (std::memcmp(newerMemory, memoryToCompare1, realSize) == 0);
    }
    if (m_memType == Common::MemType::type_ppc &&
        (Common::shouldBeBSwappedForType(m_memType) ? newerMemory[3] & 0xF8 :
                                                      newerMemory[0] & 0xF8))
    {
      // accounts for situations where an instruction can be represented in different ways. i.e.
      // blr is 0x4FFF0020 and 0x4E800020. Code doesn't enter here to speedup performance if
      // opcode is 0 or 1 as no instruction can have these opcodes
      return MemoryBackToString == Common::formatMemoryToString(
                                       newerMemory, m_memType,
                                       Common::getSizeForType(Common::MemType::type_ppc, m_memSize),
                                       m_memBase, !m_memIsSigned,
                                       Common::shouldBeBSwappedForType(m_memType));
    }

    return (compareMemoryAsNumbers(newerMemory, memoryToCompare1, noOffset, false, false,
                                   realSize) == MemScanner::CompareResult::equal);
  }
  case ScanFilter::between:
  {
    MemScanner::CompareResult result1 =
        compareMemoryAsNumbers(newerMemory, memoryToCompare1, noOffset, false, false, realSize);
    MemScanner::CompareResult result2 =
        compareMemoryAsNumbers(newerMemory, memoryToCompare2, noOffset, false, false, realSize);
    return ((result1 == MemScanner::CompareResult::bigger ||
             result1 == MemScanner::CompareResult::equal) &&
            (result2 == MemScanner::CompareResult::smaller ||
             result2 == MemScanner::CompareResult::equal));
  }
  case ScanFilter::biggerThan:
  {
    return (compareMemoryAsNumbers(newerMemory, memoryToCompare1, noOffset, false, false,
                                   realSize) == MemScanner::CompareResult::bigger);
  }
  case ScanFilter::smallerThan:
  {
    return (compareMemoryAsNumbers(newerMemory, memoryToCompare1, noOffset, false, false,
                                   realSize) == MemScanner::CompareResult::smaller);
  }
  case ScanFilter::increasedBy:
  {
    return (compareMemoryAsNumbers(newerMemory, olderMemory, memoryToCompare1, false, true,
                                   realSize) == MemScanner::CompareResult::equal);
  }
  case ScanFilter::decreasedBy:
  {
    return (compareMemoryAsNumbers(newerMemory, olderMemory, memoryToCompare1, true, true,
                                   realSize) == MemScanner::CompareResult::equal);
  }
  case ScanFilter::increased:
  {
    return (compareMemoryAsNumbers(newerMemory, olderMemory, noOffset, false, true, realSize) ==
            MemScanner::CompareResult::bigger);
  }
  case ScanFilter::decreased:
  {
    return (compareMemoryAsNumbers(newerMemory, olderMemory, noOffset, false, true, realSize) ==
            MemScanner::CompareResult::smaller);
  }
  case ScanFilter::changed:
  {
    MemScanner::CompareResult result =
        compareMemoryAsNumbers(newerMemory, olderMemory, noOffset, false, true, realSize);
    return (result == MemScanner::CompareResult::bigger ||
            result == MemScanner::CompareResult::smaller);
  }
  case ScanFilter::unchanged:
  {
    return (compareMemoryAsNumbers(newerMemory, olderMemory, noOffset, false, true, realSize) ==
            MemScanner::CompareResult::equal);
  }
  default:
  {
    return false;
  }
  }
}

inline MemScanner::CompareResult
MemScanner::compareMemoryAsNumbers(const char* first, const char* second, const char* offset,
                                   bool offsetInvert, bool bswapSecond, size_t length) const
{
  (void)length;

  switch (m_memType)
  {
  case Common::MemType::type_byte:
    if (m_memIsSigned)
      return compareMemoryAsNumbersWithType<s8>(first, second, offset, offsetInvert, bswapSecond);
    return compareMemoryAsNumbersWithType<u8>(first, second, offset, offsetInvert, bswapSecond);
  case Common::MemType::type_halfword:
    if (m_memIsSigned)
      return compareMemoryAsNumbersWithType<s16>(first, second, offset, offsetInvert, bswapSecond);
    return compareMemoryAsNumbersWithType<u16>(first, second, offset, offsetInvert, bswapSecond);
  case Common::MemType::type_word:
    if (m_memIsSigned)
      return compareMemoryAsNumbersWithType<s32>(first, second, offset, offsetInvert, bswapSecond);
    return compareMemoryAsNumbersWithType<u32>(first, second, offset, offsetInvert, bswapSecond);
  case Common::MemType::type_doubleword:
    if (m_memIsSigned)
      return compareMemoryAsNumbersWithType<s64>(first, second, offset, offsetInvert, bswapSecond);
    return compareMemoryAsNumbersWithType<u64>(first, second, offset, offsetInvert, bswapSecond);
  case Common::MemType::type_float:
    return compareMemoryAsNumbersWithType<float>(first, second, offset, offsetInvert, bswapSecond);
  case Common::MemType::type_double:
    return compareMemoryAsNumbersWithType<double>(first, second, offset, offsetInvert, bswapSecond);
  case Common::MemType::type_ppc:
    return compareMemoryAsNumbersWithType<u32>(first, second, offset, offsetInvert, bswapSecond);
  default:
    return MemScanner::CompareResult::nan;
  }
}

void MemScanner::setType(const Common::MemType type)
{
  m_memType = type;
}

void MemScanner::setBase(const Common::MemBase base)
{
  m_memBase = base;
}

void MemScanner::setEnforceMemAlignment(const bool enforceAlignment)
{
  m_enforceMemAlignment = enforceAlignment;
}

void MemScanner::setIsSigned(const bool isSigned)
{
  m_memIsSigned = isSigned;
}

void MemScanner::setBranchIsAbsolute(const bool isAbsolute)
{
  m_branchIsAbsolute = isAbsolute;
}

void MemScanner::resetSearchRange()
{
  m_searchInRangeBegin = false;
  m_searchInRangeEnd = false;
  m_beginSearchRange = 0;
  m_endSearchRange = 0;
}

bool MemScanner::setSearchRange(u32 beginRange, u32 endRange)
{
  if (!DolphinComm::DolphinAccessor::isValidConsoleAddress(beginRange) ||
      !DolphinComm::DolphinAccessor::isValidConsoleAddress(endRange))
  {
    return false;
  }

  m_searchInRangeBegin = true;
  m_searchInRangeEnd = true;
  bool aram = DolphinComm::DolphinAccessor::isARAMAccessible();
  m_beginSearchRange =
      Common::offsetToCacheIndex(Common::dolphinAddrToOffset(beginRange, aram), aram);
  m_endSearchRange = Common::offsetToCacheIndex(Common::dolphinAddrToOffset(endRange, aram), aram);

  return true;
}

bool MemScanner::setSearchRangeBegin(u32 beginRange)
{
  if (!DolphinComm::DolphinAccessor::isValidConsoleAddress(beginRange))
  {
    return false;
  }

  m_searchInRangeBegin = true;
  bool aram = DolphinComm::DolphinAccessor::isARAMAccessible();
  m_beginSearchRange =
      Common::offsetToCacheIndex(Common::dolphinAddrToOffset(beginRange, aram), aram);

  return true;
}

bool MemScanner::setSearchRangeEnd(u32 endRange)
{
  if (!DolphinComm::DolphinAccessor::isValidConsoleAddress(endRange))
  {
    return false;
  }

  m_searchInRangeEnd = true;
  bool aram = DolphinComm::DolphinAccessor::isARAMAccessible();
  m_endSearchRange =
      Common::offsetToCacheIndex(Common::dolphinAddrToOffset(endRange, aram), aram) + 1;

  return true;
}

bool MemScanner::matchesWithWildcardMask(const char* memory, const char* pattern,
                                         const std::vector<u8>& wildcardMask, const size_t length)
{
  for (size_t i = 0; i < length; ++i)
  {
    const u8 mask = wildcardMask[i];
    if ((static_cast<u8>(memory[i]) & mask) != (static_cast<u8>(pattern[i]) & mask))
      return false;
  }
  return true;
}

int MemScanner::getTermsNumForFilter(const MemScanner::ScanFilter filter)
{
  if (filter == MemScanner::ScanFilter::between)
    return 2;
  if (filter == MemScanner::ScanFilter::exact || filter == MemScanner::ScanFilter::increasedBy ||
      filter == MemScanner::ScanFilter::decreasedBy ||
      filter == MemScanner::ScanFilter::biggerThan || filter == MemScanner::ScanFilter::smallerThan)
    return 1;
  return 0;
}

bool MemScanner::typeSupportsAdditionalOptions(const Common::MemType type)
{
  return (type == Common::MemType::type_byte || type == Common::MemType::type_halfword ||
          type == Common::MemType::type_word || type == Common::MemType::type_doubleword ||
          type == Common::MemType::type_float || type == Common::MemType::type_double);
}

std::vector<u32> MemScanner::getResultsConsoleAddr() const
{
  return m_resultsConsoleAddr;
}

u32 MemScanner::getResultAddressAt(const int index) const
{
  return m_resultsConsoleAddr.at(index);
}

std::string MemScanner::getFormattedScannedValueAt(const int index) const
{
  bool aramAccessible = DolphinComm::DolphinAccessor::isARAMAccessible();
  u32 offset = Common::dolphinAddrToOffset(m_resultsConsoleAddr.at(index), aramAccessible);
  u32 ramIndex = Common::offsetToCacheIndex(offset, aramAccessible);
  if (ramIndex >= m_scanRAMCacheSize)
    return {};
  // Strings show up to their terminator, which may be missing before the end of the cache
  const size_t length{m_memType == Common::MemType::type_string ? m_scanRAMCacheSize - ramIndex :
                                                                  m_memSize};
  return Common::formatMemoryToString(&m_scanRAMCache[ramIndex], m_memType, length, m_memBase,
                                      !m_memIsSigned, Common::shouldBeBSwappedForType(m_memType),
                                      m_branchIsAbsolute ? m_resultsConsoleAddr.at(index) : 0);
}

std::string MemScanner::getFormattedCurrentValueAt(const int index) const
{
  if (DolphinComm::DolphinAccessor::isValidConsoleAddress(m_resultsConsoleAddr.at(index)))
  {
    bool aramAccessible = DolphinComm::DolphinAccessor::isARAMAccessible();
    u32 offset = Common::dolphinAddrToOffset(m_resultsConsoleAddr.at(index), aramAccessible);
    return DolphinComm::DolphinAccessor::getFormattedValueFromMemory(
        offset, m_memType, m_memSize, m_memBase, !m_memIsSigned,
        m_branchIsAbsolute ? m_resultsConsoleAddr.at(index) : 0);
  }
  return "";
}

u32 MemScanner::memoryToStringWithAbsoluteBranchAmount(const char* memory, const bool bSwap,
                                                       const u32 ppcBranchOrigin) const
{
  std::string str =
      Common::formatMemoryToString(memory, m_memType, Common::getSizeForType(m_memType, m_memSize),
                                   m_memBase, !m_memIsSigned, bSwap, ppcBranchOrigin);

  size_t arrow_pos = str.find("->0x");
  if (arrow_pos != std::string::npos)
  {
    // str always ends with ->0xADDR if branch
    return static_cast<u32>(std::stoul(str.substr(arrow_pos + 4), nullptr, 16));
  }
  return 0xFFFFFFFF;
}

void MemScanner::removeResultAt(int index)
{
  m_resultsConsoleAddr.erase(m_resultsConsoleAddr.begin() + index);
  m_resultCount--;
}

bool MemScanner::undoScan()
{
  if (m_undoCount > 0)
  {
    MemScannerUndoAction undoAction{std::move(m_UndoStack.top())};
    m_UndoStack.pop();
    m_undoCount = m_UndoStack.size();

    m_resultsConsoleAddr = std::move(undoAction.data);
    m_resultCount = m_resultsConsoleAddr.size();
    m_memSize = undoAction.memSize;

    if (undoAction.wasUnknownInitialState)
    {
      delete[] m_scanRAMCache;
      m_scanRAMCache = undoAction.scanRAMCache.release();
      m_scanRAMCacheSize = undoAction.scanRAMCacheSize;

      u32 ramSize = static_cast<u32>(DolphinComm::DolphinAccessor::getRAMTotalSize());
      int alignementDivision =
          m_enforceMemAlignment ? Common::getNbrBytesAlignmentForType(m_memType) : 1;
      m_resultCount = ((ramSize / alignementDivision) -
                       Common::getSizeForType(m_memType, static_cast<size_t>(1)));
      m_wasUnknownInitialValue = true;
    }
    else
    {
      const bool aramAccessible{DolphinComm::DolphinAccessor::isARAMAccessible()};
      const char* value{undoAction.scannedValues.data()};
      for (const u32 address : m_resultsConsoleAddr)
      {
        const u32 ramIndex{Common::offsetToCacheIndex(
            Common::dolphinAddrToOffset(address, aramAccessible), aramAccessible)};
        if (ramIndex + m_memSize <= m_scanRAMCacheSize)
          std::memcpy(&m_scanRAMCache[ramIndex], value, m_memSize);
        value += m_memSize;
      }
    }

    return true;
  }
  return false;
}

size_t MemScanner::getResultCount() const
{
  return m_resultCount;
}

bool MemScanner::hasUndo() const
{
  return m_undoCount > 0;
}

size_t MemScanner::getUndoCount() const
{
  return m_undoCount;
}

bool MemScanner::hasScanStarted() const
{
  return m_scanStarted;
}

Common::MemType MemScanner::getType() const
{
  return m_memType;
}

Common::MemBase MemScanner::getBase() const
{
  return m_memBase;
}

size_t MemScanner::getLength() const
{
  return m_memSize;
}

bool MemScanner::getIsUnsigned() const
{
  return !m_memIsSigned;
}

bool MemScanner::getIsBranchAbsolute() const
{
  return m_branchIsAbsolute;
}
