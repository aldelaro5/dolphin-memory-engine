#ifdef _WIN32

#pragma once

#include <windows.h>

#include <string>
#include <vector>

#include "../IDolphinProcess.h"

namespace DolphinComm
{
class WindowsDolphinProcess : public IDolphinProcess
{
public:
  WindowsDolphinProcess() = default;
  ~WindowsDolphinProcess() override;
  void reset() override;
  bool findPID() override;
  bool obtainEmuRAMInformations() override;
  bool readFromRAM(u32 offset, char* buffer, size_t size, bool withBSwap) override;
  bool writeToRAM(u32 offset, const char* buffer, size_t size, bool withBSwap) override;
  bool isHookAlive() const override;

private:
  struct MemoryRegion
  {
    u64 baseAddress;
    u64 size;
  };

  struct LocalRegion
  {
    char* base;
    u64 size;
  };

  bool obtainEmuRAMInformationsFromSharedMemory();
  bool obtainEmuRAMInformationsByScanning();
  bool locateSharedMemoryViews(char* section, u64 sectionSize);
  std::vector<MemoryRegion> queryMappedRegions() const;
  u64 findMatchingView(const std::vector<MemoryRegion>& regions, const char* expected,
                       u64 size) const;
  bool viewMatches(u64 baseAddress, const char* expected, u64 size) const;
  u64 remoteAddress(u32 offset) const;
  char* localPointer(u32 offset, size_t size) const;
  void releaseSharedView();

  HANDLE m_hDolphin{};
  std::string m_sectionName;
  void* m_sharedView{};
  LocalRegion m_localMEM1{};
  LocalRegion m_localARAM{};
  LocalRegion m_localMEM2{};
};
}  // namespace DolphinComm
#endif
