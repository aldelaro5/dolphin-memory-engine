#ifdef _WIN32

#include "WindowsDolphinProcess.h"
#include "../../Common/CommonUtils.h"
#include "../../Common/MemoryCommon.h"

#include <Psapi.h>
#ifdef UNICODE
#include <codecvt>
#endif
#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <string>
#include <tlhelp32.h>
#include <vector>

namespace
{
#ifdef UNICODE
std::wstring utf8_to_wstring(const std::string& str)
{
  std::wstring_convert<std::codecvt_utf8<wchar_t>> myconv;
  return myconv.from_bytes(str);
}
#endif

constexpr u64 L1_CACHE_SIZE{0x00040000};
constexpr u64 FAKE_VMEM_SIZE{0x02000000};
constexpr size_t CONSOLE_HEADER_SIZE{DolphinComm::WII_SPECIFIC_INFO_OFFSET +
                                     sizeof(DolphinComm::WiiSpecificInfo)};

struct ConsoleInfo
{
  u32 mem1Size;
  u32 mem1PhysicalSize;
  u32 mem2Size;
  u32 aramSize;
  bool wii;
};

bool parseConsoleHeader(const char* const header, ConsoleInfo& console)
{
  using namespace DolphinComm;

  SystemInfo systemInfo{};
  DolphinOSGlobals dolphinOSGlobals{};
  WiiSpecificInfo wiiSpecificInfo{};
  std::memcpy(&systemInfo, header + SYSTEM_INFO_OFFSET, sizeof(systemInfo));
  std::memcpy(&dolphinOSGlobals, header + DOLPHIN_OS_GLOBALS_OFFSET, sizeof(dolphinOSGlobals));
  std::memcpy(&wiiSpecificInfo, header + WII_SPECIFIC_INFO_OFFSET, sizeof(wiiSpecificInfo));

  // GameCube or Triforce game.
  if (systemInfo.isDiscMagicWordGCKnown() && systemInfo.isBootCodeKnown())
  {
    console = {dolphinOSGlobals.getSimulatedMemorySize(), systemInfo.getPhysicalMemorySize(), 0,
               dolphinOSGlobals.getARAMSize(), false};
    return true;
  }

  // Wii game.
  if (systemInfo.isDiscMagicWordWiiKnown() && systemInfo.isBootCodeKnown())
  {
    console = {wiiSpecificInfo.getSimulatedMEM1Size(), wiiSpecificInfo.getPhysicalMEM1Size(),
               wiiSpecificInfo.getSimulatedMEM2Size(), 0, true};
    return true;
  }

  // WAD game.
  // NOTE: All magic words happen to be null when a WAD game is running. One consistency check
  // that can be performed is compare the physical and simulated memory in the two structures
  // where they are written: if they match and have a reasonable size, it is likely a WAD game.
  if (systemInfo.isNull() &&
      Common::isInBounds(0x01800000U, systemInfo.getPhysicalMemorySize(), 0x08000000U) &&
      systemInfo.getPhysicalMemorySize() == wiiSpecificInfo.getPhysicalMEM1Size() &&
      Common::isInBounds(0x01800000U, dolphinOSGlobals.getSimulatedMemorySize(), 0x08000000U) &&
      dolphinOSGlobals.getSimulatedMemorySize() == wiiSpecificInfo.getSimulatedMEM1Size())
  {
    console = {wiiSpecificInfo.getSimulatedMEM1Size(), wiiSpecificInfo.getPhysicalMEM1Size(),
               wiiSpecificInfo.getSimulatedMEM2Size(), 0, true};
    return true;
  }

  return false;
}
}  // namespace

namespace DolphinComm
{

WindowsDolphinProcess::~WindowsDolphinProcess()
{
  releaseSharedView();
  if (m_hDolphin)
    CloseHandle(m_hDolphin);
}

void WindowsDolphinProcess::reset()
{
  IDolphinProcess::reset();
  releaseSharedView();
  if (m_hDolphin)
    CloseHandle(m_hDolphin);
  m_hDolphin = nullptr;
}

void WindowsDolphinProcess::releaseSharedView()
{
  if (m_sharedView)
    UnmapViewOfFile(m_sharedView);
  m_sharedView = nullptr;
  m_sectionName.clear();
  m_localMEM1 = {};
  m_localARAM = {};
  m_localMEM2 = {};
}

bool WindowsDolphinProcess::findPID()
{
  PROCESSENTRY32 entry;
  entry.dwSize = sizeof(PROCESSENTRY32);

  static const char* const s_dolphinProcessName{std::getenv("DME_DOLPHIN_PROCESS_NAME")};

  HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, NULL);

  m_PID = -1;
  if (Process32First(snapshot, &entry) == TRUE)
  {
    do
    {
#ifdef UNICODE
      const std::wstring exeFile{entry.szExeFile};
      const bool match{s_dolphinProcessName ?
                           (exeFile == utf8_to_wstring(s_dolphinProcessName) ||
                            exeFile == utf8_to_wstring(s_dolphinProcessName) + L".exe") :
                           (exeFile == L"Dolphin.exe" || exeFile == L"DolphinQt2.exe" ||
                            exeFile == L"DolphinWx.exe")};
#else
      const std::string exeFile{entry.szExeFile};
      const bool match{s_dolphinProcessName ?
                           (exeFile == s_dolphinProcessName ||
                            exeFile == std::string(s_dolphinProcessName) + ".exe") :
                           (exeFile == "Dolphin.exe" || exeFile == "DolphinQt2.exe" ||
                            exeFile == "DolphinWx.exe")};
#endif
      if (match)
      {
        m_PID = entry.th32ProcessID;
        break;
      }
    } while (Process32Next(snapshot, &entry) == TRUE);
  }

  CloseHandle(snapshot);
  if (m_PID == -1)
    // Here, Dolphin doesn't appear to be running on the system
    return false;

  // Get the handle if Dolphin is running since it's required on Windows to read or write into the
  // RAM of the process and to query the RAM mapping information
  m_hDolphin = OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_VM_OPERATION | PROCESS_VM_READ |
                               PROCESS_VM_WRITE,
                           FALSE, m_PID);
  return true;
}

bool WindowsDolphinProcess::obtainEmuRAMInformations()
{
  if (obtainEmuRAMInformationsFromSharedMemory())
    return true;

  return obtainEmuRAMInformationsByScanning();
}

bool WindowsDolphinProcess::obtainEmuRAMInformationsFromSharedMemory()
{
  // Only the view is kept. Holding the handle would keep the name alive after emulation stops,
  // and Dolphin's next boot would reuse the old section even if it needs a different size.
  const std::string name{"dolphin-emu." + std::to_string(m_PID)};
  DWORD access{FILE_MAP_READ | FILE_MAP_WRITE};
  HANDLE mapping{OpenFileMappingA(access, FALSE, name.c_str())};
  if (!mapping)
  {
    access = FILE_MAP_READ;
    mapping = OpenFileMappingA(access, FALSE, name.c_str());
  }
  if (!mapping)
    return false;

  void* const view{MapViewOfFile(mapping, access, 0, 0, 0)};
  CloseHandle(mapping);
  if (!view)
    return false;

  MEMORY_BASIC_INFORMATION info{};
  const bool found{VirtualQuery(view, &info, sizeof(info)) == sizeof(info) &&
                   locateSharedMemoryViews(static_cast<char*>(view), info.RegionSize)};

  // A read-only view is only good for locating; reads and writes then go through the process.
  if (found && (access & FILE_MAP_WRITE))
  {
    m_sharedView = view;
    m_sectionName = name;
  }
  else
  {
    UnmapViewOfFile(view);
    m_localMEM1 = {};
    m_localARAM = {};
    m_localMEM2 = {};
  }
  return found;
}

bool WindowsDolphinProcess::isHookAlive() const
{
  if (!m_sharedView)
    return true;

  // The name goes away once Dolphin closes its handle at the end of emulation.
  const HANDLE mapping{OpenFileMappingA(FILE_MAP_READ, FALSE, m_sectionName.c_str())};
  if (!mapping)
    return false;
  CloseHandle(mapping);
  return true;
}

bool WindowsDolphinProcess::locateSharedMemoryViews(char* const section, const u64 sectionSize)
{
  if (sectionSize < CONSOLE_HEADER_SIZE)
    return false;

  ConsoleInfo console{};
  if (!parseConsoleHeader(section, console))
    return false;

  // Layout: MEM1, L1 cache, then fake VMEM (GameCube) or MEM2 (Wii).
  // On GameCube the simulated size can stay at 24 MiB when MEM1 is overridden.
  const u32 mem1PhysicalSize{
      Common::isInBounds(0x01800000U, console.mem1PhysicalSize, 0x04000000U) ?
          console.mem1PhysicalSize :
          0};
  const u64 mem1RegionSize{Common::NextPowerOf2((std::max)(console.mem1Size, mem1PhysicalSize))};
  const u64 mem2Offset{mem1RegionSize + L1_CACHE_SIZE};
  u64 mem2RegionSize{0};
  if (console.wii)
  {
    if (sectionSize <= mem2Offset)
      return false;
    mem2RegionSize = sectionSize - mem2Offset;
    if (Common::NextPowerOf2(static_cast<u32>(mem2RegionSize)) != mem2RegionSize)
      return false;
  }
  else if (sectionSize != mem2Offset && sectionSize != mem2Offset + FAKE_VMEM_SIZE)
  {
    return false;
  }

  const std::vector<MemoryRegion> regions{queryMappedRegions()};

  const u64 mem1Address{findMatchingView(regions, section, mem1RegionSize)};
  if (!mem1Address)
    return false;

  // DME's ARAM is fake VMEM.
  u64 aramAddress{0};
  if (console.aramSize && sectionSize == mem2Offset + FAKE_VMEM_SIZE)
    aramAddress = findMatchingView(regions, section + mem2Offset, FAKE_VMEM_SIZE);

  u64 mem2Address{0};
  if (console.wii)
  {
    mem2Address = findMatchingView(regions, section + mem2Offset, mem2RegionSize);
    if (!mem2Address)
      return false;
  }

  m_emuRAMAddressStart = mem1Address;
  m_localMEM1 = {section, mem1RegionSize};
  m_MEM1Size = console.mem1Size;
  m_ARAMSize = console.aramSize;
  if (aramAddress)
  {
    m_emuARAMAdressStart = aramAddress;
    m_localARAM = {section + mem2Offset, FAKE_VMEM_SIZE};
    m_ARAMAccessible = true;
  }
  if (mem2Address)
  {
    m_MEM2AddressStart = mem2Address;
    m_localMEM2 = {section + mem2Offset, mem2RegionSize};
    m_MEM2Present = true;
    m_MEM2Size = console.mem2Size && console.mem2Size <= mem2RegionSize ?
                     console.mem2Size :
                     static_cast<u32>(mem2RegionSize);
  }
  return true;
}

std::vector<WindowsDolphinProcess::MemoryRegion> WindowsDolphinProcess::queryMappedRegions() const
{
  std::vector<MemoryRegion> regions;
  MEMORY_BASIC_INFORMATION info{};
  for (unsigned char* p{nullptr};
       VirtualQueryEx(m_hDolphin, p, &info, sizeof(info)) == sizeof(info); p += info.RegionSize)
  {
    if (info.State == MEM_COMMIT && info.Type == MEM_MAPPED)
      regions.push_back({Common::bit_cast<u64>(info.BaseAddress), info.RegionSize});
  }
  return regions;
}

u64 WindowsDolphinProcess::findMatchingView(const std::vector<MemoryRegion>& regions,
                                            const char* const expected, const u64 size) const
{
  for (const auto& [baseAddress, regionSize] : regions)
  {
    if (regionSize == size && viewMatches(baseAddress, expected, size))
      return baseAddress;
  }
  return 0;
}

bool WindowsDolphinProcess::viewMatches(const u64 baseAddress, const char* const expected,
                                        const u64 size) const
{
  constexpr u64 chunkSize{0x10000};
  constexpr int attempts{5};
  std::vector<char> chunk(chunkSize);
  for (u64 offset{0}; offset < size; offset += chunkSize)
  {
    const u64 length{(std::min)(chunkSize, size - offset)};
    bool matched{false};
    for (int i{0}; i < attempts && !matched; ++i)
    {
      SIZE_T nread{};
      if (!ReadProcessMemory(m_hDolphin, reinterpret_cast<void*>(baseAddress + offset),
                             chunk.data(), length, &nread) ||
          nread != length)
        return false;
      matched = std::memcmp(chunk.data(), expected + offset, length) == 0;
    }
    if (!matched)
      return false;
  }
  return true;
}

bool WindowsDolphinProcess::obtainEmuRAMInformationsByScanning()
{
  // In a first pass, attempt to parse data structures from the top of the memory region.
  std::vector<MemoryRegion> memoryMapLines;
  {
    MEMORY_BASIC_INFORMATION info{};

    for (unsigned char* p{nullptr};
         VirtualQueryEx(m_hDolphin, p, &info, sizeof(info)) == sizeof(info); p += info.RegionSize)
    {
      PSAPI_WORKING_SET_EX_INFORMATION wsInfo{};
      wsInfo.VirtualAddress = info.BaseAddress;
      if (!QueryWorkingSetEx(m_hDolphin, &wsInfo, sizeof(PSAPI_WORKING_SET_EX_INFORMATION)) ||
          !wsInfo.VirtualAttributes.Valid)
        continue;

      memoryMapLines.push_back({Common::bit_cast<u64>(info.BaseAddress), info.RegionSize});
    }
  }

  std::vector<char> header(CONSOLE_HEADER_SIZE);
  for (const auto& [baseAddress, size] : memoryMapLines)
  {
    SIZE_T nread{};
    if (!ReadProcessMemory(m_hDolphin, reinterpret_cast<void*>(baseAddress), header.data(),
                           header.size(), &nread) ||
        nread != header.size())
      continue;

    ConsoleInfo console{};
    if (!parseConsoleHeader(header.data(), console))
      continue;

    m_emuRAMAddressStart = baseAddress;
    m_MEM1Size = console.mem1Size;
    m_MEM2Size = console.mem2Size;
    m_ARAMSize = console.aramSize;
    break;
  }

  // Second loop to find either the ARAM address (GameCube or Triforce) or the MEM2 address (Wii).
  for (const auto& [baseAddress, size] : memoryMapLines)
  {
    if (m_ARAMSize && size == Common::NextPowerOf2(m_MEM1Size) &&
        baseAddress == m_emuRAMAddressStart + Common::NextPowerOf2(m_MEM1Size))
    {
      m_emuARAMAdressStart = baseAddress;
      m_ARAMAccessible = true;
      break;
    }

    if (m_MEM2Size && size == Common::NextPowerOf2(m_MEM2Size))
    {
      // In some cases, MEM2 can actually be before MEM1. Once MEM1 is found, regions of the
      // expected size that are too far away are ignored: there apparently are other non-MEM2
      // regions of 64 MiB.
      if (baseAddress >= m_emuRAMAddressStart + 0x10000000)
        continue;

      m_MEM2AddressStart = baseAddress;
      m_MEM2Present = true;
      break;
    }

    // TODO(CA): Ideally, we'd inspect the memory to try to determine whether it's pointing to the
    // expected data, as opposed to relying on these fragile size and offset checks.
  }

  return m_emuRAMAddressStart != 0;
}

namespace
{
void swapBytes(char* const buffer, const size_t size)
{
  switch (size)
  {
  case 2:
  {
    u16 halfword = 0;
    std::memcpy(&halfword, buffer, sizeof(u16));
    halfword = Common::bSwap16(halfword);
    std::memcpy(buffer, &halfword, sizeof(u16));
    break;
  }
  case 4:
  {
    u32 word = 0;
    std::memcpy(&word, buffer, sizeof(u32));
    word = Common::bSwap32(word);
    std::memcpy(buffer, &word, sizeof(u32));
    break;
  }
  case 8:
  {
    u64 doubleword = 0;
    std::memcpy(&doubleword, buffer, sizeof(u64));
    doubleword = Common::bSwap64(doubleword);
    std::memcpy(buffer, &doubleword, sizeof(u64));
    break;
  }
  default:
    break;
  }
}
}  // namespace

u64 WindowsDolphinProcess::remoteAddress(const u32 offset) const
{
  if (m_ARAMAccessible)
  {
    if (offset >= Common::ARAM_FAKESIZE)
      return m_emuRAMAddressStart + offset - Common::ARAM_FAKESIZE;
    return m_emuARAMAdressStart + offset;
  }
  if (offset >= (Common::MEM2_START - Common::MEM1_START))
    return m_MEM2AddressStart + offset - (Common::MEM2_START - Common::MEM1_START);
  return m_emuRAMAddressStart + offset;
}

char* WindowsDolphinProcess::localPointer(const u32 offset, const size_t size) const
{
  if (!m_sharedView)
    return nullptr;

  LocalRegion region{};
  u64 regionOffset{};
  if (m_ARAMAccessible)
  {
    if (offset >= Common::ARAM_FAKESIZE)
    {
      region = m_localMEM1;
      regionOffset = offset - Common::ARAM_FAKESIZE;
    }
    else
    {
      region = m_localARAM;
      regionOffset = offset;
    }
  }
  else if (offset >= (Common::MEM2_START - Common::MEM1_START))
  {
    region = m_localMEM2;
    regionOffset = offset - (Common::MEM2_START - Common::MEM1_START);
  }
  else
  {
    region = m_localMEM1;
    regionOffset = offset;
  }

  if (!region.base || regionOffset > region.size || size > region.size - regionOffset)
    return nullptr;
  return region.base + regionOffset;
}

bool WindowsDolphinProcess::readFromRAM(const u32 offset, char* buffer, const size_t size,
                                        const bool withBSwap)
{
  if (const char* const local{localPointer(offset, size)})
  {
    std::memcpy(buffer, local, size);
  }
  else
  {
    SIZE_T nread = 0;
    if (!ReadProcessMemory(m_hDolphin, reinterpret_cast<void*>(remoteAddress(offset)), buffer, size,
                           &nread) ||
        nread != size)
      return false;
  }

  if (withBSwap)
    swapBytes(buffer, size);
  return true;
}

bool WindowsDolphinProcess::writeToRAM(const u32 offset, const char* buffer, const size_t size,
                                       const bool withBSwap)
{
  std::vector<char> bufferCopy(buffer, buffer + size);
  if (withBSwap)
    swapBytes(bufferCopy.data(), size);

  if (char* const local{localPointer(offset, size)})
  {
    std::memcpy(local, bufferCopy.data(), size);
    return true;
  }

  SIZE_T nwritten = 0;
  const bool bResult{static_cast<bool>(
      WriteProcessMemory(m_hDolphin, reinterpret_cast<void*>(remoteAddress(offset)),
                         bufferCopy.data(), size, &nwritten))};
  return bResult && nwritten == size;
}
}  // namespace DolphinComm
#endif
