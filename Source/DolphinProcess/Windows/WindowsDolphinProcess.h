#ifdef _WIN32

#pragma once

#include <windows.h>

#include <vector>

#include "../IDolphinProcess.h"

namespace DolphinComm
{
class WindowsDolphinProcess : public IDolphinProcess
{
public:
  WindowsDolphinProcess() = default;
  bool findPID() override;
  bool obtainEmuRAMInformations() override;
  bool readFromRAM(u32 offset, char* buffer, size_t size, bool withBSwap) override;
  bool writeToRAM(u32 offset, const char* buffer, size_t size, bool withBSwap) override;

private:
  struct MemoryRegion
  {
    u64 baseAddress;
    u64 size;
  };

  bool obtainEmuRAMInformationsFromSharedMemory();
  bool obtainEmuRAMInformationsByScanning();
  bool locateSharedMemoryViews(const char* section, u64 sectionSize);
  std::vector<MemoryRegion> queryMappedRegions() const;
  u64 findMatchingView(const std::vector<MemoryRegion>& regions, const char* expected,
                       u64 size) const;
  bool viewMatches(u64 baseAddress, const char* expected, u64 size) const;

  HANDLE m_hDolphin;
};
}  // namespace DolphinComm
#endif
