#include <NetBotTool/NetSweepMachine.h>

#include <Core/FileError.h>
#include <Core/Move.h>
#include <Platform/Clock.h>
#include <Platform/Process.h>
#include <Platform/Thread.h>

namespace rocks::net {
namespace {

// QueryCpuTimes의 단위다.
constexpr uint64 NsPerCpuTick = 100;
constexpr uint32 KilledExit = 0xFFFF'FFFF;

class ProcessChild final : public NetSweepChild {
public:
    platform::Process process;

    bool HasExited(uint32& code) noexcept override {
        if (process.Wait(0) != platform::WaitResult::Signaled) {
            return false;
        }

        platform::ProcessExit exit;
        const bool isOwn = process.GetExit(exit) && exit.kind == platform::ProcessExitKind::Exited;
        code = isOwn ? exit.code : KilledExit;
        return true;
    }

    usize Read(Span<char> out) noexcept override {
        return process.Read(platform::ProcessStream::Output, out.Data(), out.Size(), 0).bytes;
    }

    void CloseInput() noexcept override {
        (void)process.CloseInput();
    }

    void Kill() noexcept override {
        (void)process.Terminate();
    }

    bool TryCpuTime(uint64& nanoseconds) noexcept override {
        return static_cast<bool>(process.CpuTime(nanoseconds));
    }
};

} // namespace

uint64 NetSweepMachine::NowNs() noexcept {
    return platform::MonotonicNanoseconds();
}

void NetSweepMachine::Pause(uint32 milliseconds) noexcept {
    platform::SleepFor(milliseconds);
}

platform::FileSystem& NetSweepMachine::Files() noexcept {
    return platform::PhysicalFileSystem();
}

bool NetSweepMachine::TryCpuTimes(uint64& machineNs, uint64& ownNs) noexcept {
    platform::CpuTimes times;
    if (platform::QueryCpuTimes(times) != platform::CpuTimesQuery::Ok) {
        return false;
    }

    machineNs = times.systemBusy * NsPerCpuTick;
    ownNs = times.process * NsPerCpuTick;
    return true;
}

Result<UniquePtr<NetSweepChild>> NetSweepMachine::TryStart(const NetSweepLaunch& launch) noexcept {
    using Started = Result<UniquePtr<NetSweepChild>>;
    Array<platform::ProcessArgument> arguments(NetAllocator());
    for (const String& argument : launch.arguments) {
        const StringView text = argument.View();
        if (auto added = arguments.TryPushBack({text.Data(), text.ByteCount()}); !added) {
            return Started::Failure(added.Error());
        }
    }

    auto made = UniquePtr<ProcessChild>::TryMake(NetAllocator());
    if (!made) {
        return Started::Failure(made.Error());
    }

    platform::ProcessStartInfo info;
    info.executable = launch.program.Data();
    info.executableBytes = launch.program.ByteCount();
    info.arguments = arguments.Data();
    info.argumentCount = arguments.Size();
    // 입력을 닫아 끝낸다. 이 프로세스가 죽어도 닫힌다.
    info.input = platform::ProcessStreamMode::Pipe;
    info.output = platform::ProcessStreamMode::Pipe;
    info.mergeErrorIntoOutput = true;
    info.processors = launch.processors;
    if (auto started = made.Value()->process.Start(info); !started) {
        return Started::Failure(FileErrorCode(started));
    }

    return Started::Success(UniquePtr<NetSweepChild>(Move(made.Value())));
}

} // namespace rocks::net
