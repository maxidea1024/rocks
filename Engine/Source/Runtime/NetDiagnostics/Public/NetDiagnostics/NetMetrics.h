#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <NetBase/NetMemory.h>
#include <NetBase/NetStageClock.h>
#include <NetBase/NetStat.h>
#include <NetDiagnostics/NetMetricsWriter.h>

namespace rocks::net {

class NetConnection;
class NetEndpoint;

inline constexpr uint32 NetMetricsDefaultIntervalMs = 10'000;
inline constexpr uint32 NetMetricsMinIntervalMs = 1'000;
inline constexpr uint32 NetMetricsMaxIntervalMs = 60'000;
// keepsSamples일 때의 상한이다. 줄이 길어진다.
inline constexpr uint32 NetMetricsMaxSampledIntervalMs = 10'000;
inline constexpr usize NetMetricsMaxPrefixBytes = 200;

// 어디에 얼마마다 내보낼지다. 글은 빌린 것이다.
struct NetMetricsSettings {
    // 0이면 끈다. 그 밖은 NetMetricsMinIntervalMs부터 NetMetricsMaxIntervalMs까지로 맞춘다.
    uint32 intervalMs = NetMetricsDefaultIntervalMs;
    // 묶음마다 JSON 한 줄을 붙이는 파일이다. 비면 로그에만 쓴다.
    StringView filePath{};
    // 파일의 줄에 tick마다의 값을 그대로 싣는다("samples"). 로그와 statsd에는 가지 않는다. 여러
    // 묶음의 분위 값을 정확히 구하는 도구가 켠다. 간격은 NetMetricsMaxSampledIntervalMs까지가 된다.
    bool keepsSamples = false;
    // 월드의 레벨 명단을 두는 파일이다(net.levels.file, 7.58절). 간격이 0이어도 쓴다. 비면 쓰지
    // 않는다.
    StringView levelsPath{};
    // statsd를 받는 곳이다. "IP:port"만 된다. 비면 보내지 않는다.
    StringView statsd{};
    // statsd 이름의 앞이다. NetMetricsMaxPrefixBytes까지다. 비면 "rocks.<기계 이름>.<port>"다.
    StringView prefix{};
    // 끝낼 때 남은 것을 다 쓰기를 기다리는 시간이다. 넘으면 남은 것을 잃는다.
    uint32 stopTimeoutMs = NetMetricsWriter::DefaultStopMs;
};

// net.metrics.*와 net.levels.file의 지금 값이다. 게임 스레드에서 부른다. 글은 다음 설정 적용까지
// 유효하다.
ROCKS_NETDIAGNOSTICS_API NetMetricsSettings NetMetricsSetting() noexcept;

struct NetMetricsDesc {
    NetMetricsSettings settings{};
    // 서버가 도는 동안 바뀌지 않는 값이다. 글은 복사한다. 긴 이름은 잘린다.
    StringView serverName{};
    StringView build{};
    StringView configuration{};
    // 서버를 띄울 때마다의 난수다(NetSessionServer::Instance).
    uint64 run = 0;
    uint32 maxPlayers = 0;
    uint32 tickRate = 60;
    // 파일을 쓰는 곳이다. null이면 OS의 것이다. 시험이 바꾼다.
    platform::FileSystem* files = nullptr;
};

// 호스트만 아는 지금의 값이다.
struct NetMetricsState {
    StringView world{};
    uint32 players = 0;
    uint32 bots = 0;
    // 네트워크의 일을 나눠 맡은 스레드 수다. 게임 스레드도 든다.
    uint32 workers = 1;
    uint64 objects = 0;
};

// 끝점 하나의 운영 지표다(Docs/Design/GameNetworking 7.56절). 간격마다 값을 모아 로그, 파일,
// statsd로 내보낸다. 배포 빌드에도 있다. 세션과 게임의 통계는 이름으로 찾으므로 등록한 뒤에 켠다.
//
// 사용 예(서버를 돌리는 쪽):
//   NetMetrics metrics;
//   metrics.TryStart(endpoint, {.settings = NetMetricsSetting(), .serverName = "eu-1"});
//   for (;;) {                                     // tick마다
//       endpoint.Receive(tick); ... endpoint.Send(tick);
//       metrics.NoteTick(endpoint.Stages().Last(), lastTickNs);
//       metrics.Update({.world = "Arena", .players = count});
//   }
//   metrics.Finish({.world = "Arena"});            // 끝점을 없애기 전에
//
// 끝점과 같은 스레드에서 쓴다. 끝점은 Finish까지 살아 있어야 한다.
class ROCKS_NETDIAGNOSTICS_API NetMetrics {
public:
    NetMetrics() noexcept;
    // Finish를 부르지 않았으면 모은 것을 버린다.
    ~NetMetrics() noexcept;

    NetMetrics(const NetMetrics&) = delete;
    NetMetrics& operator=(const NetMetrics&) = delete;

    // 지금부터 모은다. statsd의 주소가 틀렸거나 명단과 지표의 파일이 같으면 오류를 남기고 그것 없이
    // 돈다. 오류: 이미 켰으면 Busy, NetMetricsWriter::TryStart의 것.
    Result<void> TryStart(NetEndpoint& endpoint, const NetMetricsDesc& desc) noexcept;

    bool IsStarted() const noexcept {
        return endpoint_ != nullptr;
    }

    // 묶음의 간격을 바꾼다. 0이면 멈추고, 다시 켜면 그때부터 새로 센다.
    void SetInterval(uint32 intervalMs) noexcept;

    // 끝난 tick 하나다. tickNs는 서버 루프가 잰 tick의 작업 시간이고 모르면 0이다.
    void NoteTick(const NetStageTimes& stages, uint64 tickNs) noexcept;

    // tick마다 부른다. 간격이 지났으면 묶음을 넘긴다.
    void Update(const NetMetricsState& state) noexcept;

    // 레벨 명단의 파일을 쓰는지다.
    bool WritesLevels() const noexcept;
    // 명단의 파일을 바꾸게 한다(NetMetricsWriter::PostLevels). WritesLevels일 때만 부른다.
    void PostLevels(UniquePtr<NetMetricsDocument>&& levels) noexcept;

    // 마지막 묶음을 내보내고 끝낸다. NetMetricsSettings::stopTimeoutMs까지 기다린다. 켜지 않았으면
    // 아무것도 하지 않는다.
    void Finish(const NetMetricsState& state) noexcept;

    // 켠 뒤에 만든 묶음 수다. 버린 것도 든다. 켜지 않았으면 0이다.
    uint64 BatchCount() const noexcept;

    // 쓰는 쪽이 밀려 버린 묶음 수다.
    uint64 DroppedBatches() const noexcept {
        return droppedBatches_;
    }

private:
    struct Impl;

    NetEndpoint* endpoint_ = nullptr;
    UniquePtr<Impl> impl_;
    uint64 droppedBatches_ = 0;
};

} // namespace rocks::net
