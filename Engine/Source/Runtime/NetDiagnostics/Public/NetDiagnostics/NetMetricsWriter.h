#pragma once

#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <NetBase/NetAddress.h>
#include <NetDiagnostics/NetMetricsDocument.h>

namespace rocks::platform {
class FileSystem;
} // namespace rocks::platform

namespace rocks::net {

struct NetMetricsBatch;
struct NetMetricsIdentity;

struct NetMetricsWriterDesc {
    // 묶음마다 한 줄을 붙이는 파일이다. 없는 폴더는 만든다. 비면 쓰지 않는다.
    StringView filePath{};
    // filePath의 줄에 tick마다의 값을 그대로 더한다(NetMetricsSettings::keepsSamples).
    bool keepsSamples = false;
    // PostLevels의 것으로 통째로 바꾸는 파일이다. 읽는 쪽은 반쪽 파일을 보지 않는다. 비면 쓰지
    // 않는다.
    StringView levelsPath{};
    // statsd를 받는 곳이다. 비면 보내지 않는다.
    NetAddress statsd{};
    // statsd 이름의 앞이다. 쓸 수 없는 글자는 _가 된다.
    StringView statsdPrefix{};
    // null이면 OS의 파일이다. 시험이 바꾼다. 놓아둔 스레드보다 오래 살아야 한다.
    platform::FileSystem* files = nullptr;
    // 쓰지 못한 levelsPath를 다시 쓰는 간격이다.
    uint32 levelsRetryMs = 1'000;
};

// 지표의 묶음을 쓰는 스레드다(Docs/Design/GameNetworking 7.57절). 디스크가 막혀도 게임 스레드와
// worker는 기다리지 않는다. NetMetrics가 갖는다. HasAbandoned 말고는 한 스레드에서 부른다.
class ROCKS_NETDIAGNOSTICS_API NetMetricsWriter {
public:
    // 쓰기를 기다리는 묶음의 상한이다. 넘으면 새 것이 버려진다.
    static constexpr usize MaxBatches = 64;
    static constexpr uint32 DefaultStopMs = 5'000;

    NetMetricsWriter() noexcept;
    // 도는 중이면 Stop을 부른다.
    ~NetMetricsWriter() noexcept;

    NetMetricsWriter(const NetMetricsWriter&) = delete;
    NetMetricsWriter& operator=(const NetMetricsWriter&) = delete;

    // 글은 복사한다. statsd의 소켓을 열지 못하면 경고하고 그것 없이 돈다. 오류: 도는 중이면 Busy,
    // OutOfMemory, 스레드를 만들지 못하면 DependencyFailed.
    Result<void> TryStart(const NetMetricsWriterDesc& desc, NetMetricsIdentity&& identity) noexcept;

    bool IsRunning() const noexcept {
        return static_cast<bool>(state_);
    }

    const NetMetricsIdentity& Identity() const noexcept;

    // 빈 묶음이다. 넘기거나 멈출 때까지 부른 쪽이 쓴다. 모두 쓰기를 기다리거나 메모리가 없으면
    // null이다.
    NetMetricsBatch* TryBorrow() noexcept;

    // 빌린 것을 쓰게 한다. 기다리지 않는다.
    void Post(NetMetricsBatch& batch) noexcept;

    // levelsPath가 있는지다. 도는 중이 아니면 거짓이다.
    bool WritesLevels() const noexcept;

    // levelsPath를 이것으로 바꾸게 한다. 기다리지 않는다. 앞의 것을 아직 쓰지 못했으면 그것은
    // 버린다. 명단은 드물게 바뀌므로 쓰지 못하면 levelsRetryMs마다 다시 쓴다. 끝낼 때는 묶음을 모두
    // 쓴 뒤에 한 번만 더 해 본다. 경로가 파일이 될 수 없으면(폴더, 링크) 알리고 버린다.
    // WritesLevels일 때만 부른다.
    void PostLevels(UniquePtr<NetMetricsDocument>&& levels) noexcept;

    // 넘긴 것을 모두 쓸 때까지 timeoutMs까지 기다려 끝낸다. 그래도 쓰기에 걸려 있으면 스레드를
    // 놓아두고 거짓이다. 놓아둔 스레드는 쓰기에서 돌아오면 로그 없이 끝난다.
    bool Stop(uint32 timeoutMs = DefaultStopMs) noexcept;

    // 이 프로세스에 놓아둔 스레드가 있는지다. 끝난 것은 이때 거둔다. 있으면 프로세스는 정적 소멸을
    // 하지 않고 끝나야 한다. 어느 스레드에서나 부른다.
    static bool HasAbandoned() noexcept;

private:
    struct State;

    UniquePtr<State> state_;
};

} // namespace rocks::net
