#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <NetDiagnostics/NetOverlay.h>
#include <NetSocket/NetSimulation.h>
#include <NetTransport/NetCapture.h>
#include <NetTransport/NetEndpoint.h>

namespace rocks::config {
class ConfigContext;
} // namespace rocks::config

namespace rocks::net {

// net.capture.directory·net.capture.max_dumps·net.metrics.*와 net.* 콘솔 명령을 등록한다. 모듈
// RegisterSettings가 부르고, 설정 문맥을 직접 만드는 시험도 부른다. 같은 문맥에 다시 불러도 된다.
ROCKS_NETDIAGNOSTICS_API Result<void>
RegisterNetDiagnosticsSettings(config::ConfigContext& context) noexcept;

struct NetDiagnosticsDesc {
    // 캡처 파일을 두는 폴더다. 없으면 만든다. 콘솔에 묶으면 net.capture.directory를 따른다.
    StringView captureDirectory = "Saved/NetCaptures";
    // 1분에 저절로 쓰는 캡처 파일 수의 상한이다. 0이면 저절로 쓰지 않는다. 콘솔에 묶으면
    // net.capture.max_dumps를 따른다.
    uint32 maxDumpsPerMinute = 6;
    // 캡처 파일 머리에 적는 값이다.
    uint32 tickRate = 60;
};

// 살아 있는 끝점들을 들여다보는 도구다(Docs/Design/GameNetworking 10.6·10.9·10.10절). 끝점의
// 소유자가 넣고 뺀다. 통신은 이 객체를 모른다.
//
// 사용 예:
//   NetDiagnostics diagnostics;
//   if (auto ready = diagnostics.TryInitialize({.tickRate = 60}); !ready) { return ready; }
//   diagnostics.TryAdd("server", endpoint);
//   diagnostics.TryBindCommands(settings);     // 콘솔: net.conns, net.conn 3, net.capture dump …
//   for (;;) {                                 // tick마다
//       endpoint.Receive(tick); ... endpoint.Send(tick);
//       diagnostics.Update();
//   }
//   diagnostics.UnbindCommands(settings);
//   diagnostics.Remove(endpoint);
//
// 연결을 가리키는 글: "3"은 어느 끝점이든 3번 연결, "server:3"은 그 끝점의 3번 연결이다. 끝점만
// 가리킬 때는 "server"다. 빈 글은 첫 끝점이다.
//
// 끝점과 같은 스레드에서 쓴다. 콘솔 명령도 그 스레드에서 실행된다.
class ROCKS_NETDIAGNOSTICS_API NetDiagnostics final : private NetEndpointObserver {
public:
    NetDiagnostics() noexcept;
    // 남은 끝점에서 떨어진다. 콘솔에 묶은 채면 안 된다.
    ~NetDiagnostics() noexcept;

    NetDiagnostics(const NetDiagnostics&) = delete;
    NetDiagnostics& operator=(const NetDiagnostics&) = delete;

    // 오류: OutOfMemory.
    Result<void> TryInitialize(const NetDiagnosticsDesc& desc) noexcept;

    // 초기화한 끝점을 넣는다. name은 짧은 소문자 이름이다(콜론을 쓸 수 없다). 같은 끝점이나 이름이
    // 있으면 AlreadyExists, 이름이 비었거나 콜론이 있으면 InvalidArgument, 그리고 OutOfMemory.
    Result<void> TryAdd(StringView name, NetEndpoint& endpoint) noexcept;

    // 캡처 파일 머리에 적는 tick rate를 바꾼다(접속한 뒤에야 아는 클라이언트).
    void SetTickRate(uint32 tickRate) noexcept {
        tickRate_ = tickRate;
    }

    // 끝점을 없애기 전에 부른다. 그 끝점의 연속 캡처는 파일로 쓰고 끝낸다.
    void Remove(NetEndpoint& endpoint) noexcept;

    // net.* 명령의 대상을 이 객체로 삼는다. 그 뒤로 Update가 net.sim.*와 net.capture.*를 따른다.
    // 오류: ConfigContext::BindCommand와 같다.
    Result<void> TryBindCommands(config::ConfigContext& context) noexcept;
    void UnbindCommands(config::ConfigContext& context) noexcept;

    // tick마다 부른다. 바뀐 조건을 끝점에 걸고 연속 캡처를 모은다.
    void Update() noexcept;

    // 모든 끝점에 망 조건을 건다. 시뮬레이터가 빠진 빌드에서는 아무 일도 없다. 콘솔에 묶었으면
    // net.sim.*가 바뀔 때 덮인다.
    void SetSimulation(const NetSimulationConditions& conditions, uint64 seed) noexcept;

    // 보고를 글로 쓴다. 줄마다 끝에 줄바꿈이 있다. 오류: 대상이 없으면 NotFound, OutOfMemory.
    Result<void> DescribeConnections(StringBuilderBase& out) const noexcept;
    Result<void> DescribeConnection(StringBuilderBase& out, StringView target) const noexcept;
    // 이름이 "net.<area>"로 시작하고 값이 있는 통계다. area가 비면 전부다.
    Result<void> DescribeStats(StringBuilderBase& out, StringView area) const noexcept;
    Result<void> DescribeSimulation(StringBuilderBase& out) const noexcept;
    void ResetStats() noexcept;

    // 화면에 띄울 연결 상태다. target이 비면 열려 있는 첫 연결이다. 오류: 없으면 NotFound.
    Result<NetOverlay> TryMakeOverlay(StringView target = {}) const noexcept;

    // 연결 하나의 ring과 이벤트 이력을 파일로 쓰고 경로를 준다. 오류: NotFound, 폴더·파일
    // 오류(FileErrorCode), OutOfMemory.
    Result<String> TryDumpCapture(StringView target) noexcept;

    // 연속 캡처를 시작한다. target은 끝점이나 연결이다. ring이 꺼져 있으면 캡처하는 동안 켠다.
    // MaxCaptureFileBytes에 닿으면 저절로 끝난다. 오류: 하고 있으면 AlreadyExists, NotFound,
    // 캡처가 빠진 빌드(배포용 클라이언트)면 Unsupported.
    Result<void> TryStartCapture(StringView target) noexcept;

    // 끝내고 파일로 쓴다. 오류: 하고 있지 않으면 NotFound, 나머지는 TryDumpCapture와 같다.
    Result<String> TryStopCapture() noexcept;

    bool IsCapturing() const noexcept {
        return static_cast<bool>(session_);
    }

    // 마지막으로 쓴 캡처 파일이다(저절로 쓴 것도). 없으면 비어 있다.
    StringView LastCapturePath() const noexcept {
        return lastCapturePath_.View();
    }

    // 연결 하나에만 조건을 건다(그 끝점에서 그 상대에게). 오류: NotFound, OutOfMemory,
    // 시뮬레이터가 없으면 Unsupported.
    Result<void> TrySetConnectionSimulation(StringView target,
                                            const NetSimulationConditions& conditions) noexcept;

    // 그 연결의 지금 주소와 오가는 것을 모두 버린다(경로가 끊긴 상황). 상대가 다른 주소로 옮기면
    // 이어지고 옛 주소는 막힌 채로 남는다. 옮기기 전이면 TrySetConnectionSimulation으로 푼다.
    // 오류도 그것과 같다.
    Result<void> TryFailPath(StringView target) noexcept;

    // 끝점의 소켓을 새 포트로 다시 연다(주소 이동). 오류: NotFound, NetEndpoint::TryRebind의 것.
    Result<void> TryRebind(StringView endpointName) noexcept;

    // 모든 끝점이 이 시간 동안 아무것도 주고받지 않게 한다(hitch, 짧은 단절).
    void FreezeSimulation(uint32 milliseconds) noexcept;

    static constexpr usize MaxCaptureFileBytes = usize{64} << 20;

private:
    struct Entry;
    struct Session;
    struct Target;

    void OnConnectionClosed(NetEndpoint& endpoint, NetConnection& connection) noexcept override;

    // connectionRequired면 연결까지 찾아야 한다.
    Result<Target> TryResolve(StringView text, bool connectionRequired) const noexcept;
    const Entry* FindEntry(const NetEndpoint& endpoint) const noexcept;
    void SyncSettings() noexcept;
    void ApplySimulation(NetEndpoint& endpoint) const noexcept;
    void CollectPackets() noexcept;
    void CollectConnection(NetConnection& connection) noexcept;
    void BeginFile(NetCaptureWriter& writer) const noexcept;
    Result<String> TryWriteFile(NetCaptureWriter& writer, StringView label) noexcept;
    bool AdmitDump(uint64 nowNs) noexcept;

    Array<UniquePtr<Entry>> entries_;
    UniquePtr<Session> session_;
    String captureDirectory_;
    String lastCapturePath_;
    NetSimulationConditions simulation_;
    uint64 simulationSeed_ = 1;
    uint64 dumpWindowNs_ = 0;
    uint32 dumpCount_ = 0;
    uint32 fileCount_ = 0;
    uint32 maxDumpsPerMinute_ = 0;
    uint32 tickRate_ = 0;
    bool bound_ = false;
};

} // namespace rocks::net
