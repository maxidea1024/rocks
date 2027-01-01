#pragma once

#include <NetBotTool/NetSweepRun.h>

namespace rocks::net {

// 이 기계의 시각과 프로세스와 파일이다. 그만두라고 했는지와 글을 적는 것은 프로그램이 정한다.
class ROCKS_NETBOTTOOL_API NetSweepMachine : public NetSweepSystem {
public:
    uint64 NowNs() noexcept override;
    void Sleep(uint32 milliseconds) noexcept override;
    Result<UniquePtr<NetSweepChild>> TryStart(const NetSweepLaunch& launch) noexcept override;
    bool TryCpuTimes(uint64& machineNs, uint64& ownNs) noexcept override;
    platform::FileSystem& Files() noexcept override;

protected:
    ~NetSweepMachine() noexcept = default;
};

} // namespace rocks::net
