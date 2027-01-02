#pragma once

#include <Config/ConfigContext.h>
#include <Config/ConsoleSettings.h>
#include <NetDiagnostics/NetDiagnostics.h>
#include <NetGame/NetHostTypes.h>
#include <NetReplication/NetFilterSet.h>
#include <Object/ObjectHandle.h>

namespace rocks {
class Engine;
} // namespace rocks

namespace rocks::net {

// 마지막 알림을 이만큼 보내면 연결이 닫힌다(NetSessionClient·NetSessionServer 주석의 Close 규칙).
inline constexpr uint32 CloseSendCount = 3;

// NetHost와 그 서버·클라이언트가 함께 보는 값이다. NetHost::Initialize가 채운다.
struct NetHostShared {
    Engine* engine = nullptr;
    // 설정 문맥이 없는 엔진(시험)이면 null이다. 그러면 CVar를 읽지 않는다.
    config::ConfigContext* settings = nullptr;
    ObjectHandle instance;
    bool dedicatedServer = false;
    // 글은 serverName·buildId·stateDirectory의 것을 가리킨다.
    NetHostDesc desc;
    String serverName{NetAllocator()};
    String buildId{NetAllocator()};
    // 비었으면 desc의 기본값을 그대로 쓴다.
    String stateDirectory{NetAllocator()};
    uint32 stateDumps = 0;
    NetDiagnostics diagnostics;
    NetHostEnd lastEnd;
    bool commandsBound = false;
    NetTickStatsSource tickStats = nullptr;
    void* tickStatsContext = nullptr;
    // 게임이 더한 필터와 우선순위다. World를 넘어 남고, 복제를 열 때마다 넘긴다.
    NetFilterSet filters;
    const NetPrioritizer* prioritizer = nullptr;
    // 서버의 소켓이 죽은 오류다. 그러면 서버는 다시 듣지 않는다.
    ErrorCode serverFailure = ErrorCode::None;
    // 서버 키를 받았는지다. 듣기 시작할 때 세션으로 옮기므로 desc에는 남지 않는다.
    bool hasServerKey = false;

    // 콘솔 변수의 권한 판정에 쓰는 역할이다.
    void SetRole(config::NetworkRole role) noexcept;
    // 설정 문맥이 없으면 CVar의 기본값과 같다.
    bool AllowsUnverifiedPlayers() const noexcept;
    bool TrustsAnyKey() const noexcept;
    // 설정 문맥이 없으면 거짓이다.
    bool SkipsContentCheck() const noexcept;
    // 보낸 패킷의 캡처에 쪽지를 붙일지다(net.capture.notes). 설정 문맥이 없으면 거짓이다.
    bool WritesCaptureNotes() const noexcept;
    // 접속할 때 견주는 콘텐츠 해시다. desc.contentHash가 0이면 쿠킹 manifest의 값이고, 그것도
    // 없으면(에디터 원천, 에셋 Subsystem이 없는 엔진) 0이다. 엔진이 초기화된 뒤 부른다.
    NetSessionHash ContentHash() const noexcept;
    // 콘텐츠가 다를 때 까닭을 좁히는 값이다. 위가 manifest의 값이 아니거나 배포 빌드면 비어 있다.
    NetContentSummary ContentSummary() const noexcept;
    // 설정 문맥이 없으면 desc의 값이다.
    NetReplicationSettings Replication() const noexcept;
    uint32 StartTimeoutMs() const noexcept;
    // 배포 빌드에서는 0이 아니다.
    uint32 ServerStartTimeoutMs() const noexcept;
    // desc.stateDirectory에 새 파일을 쓴다. 이름은 때와 kind로 짓는다. path는 쓰지 못했어도 쓰려던
    // 경로다. 오류: 폴더·파일 오류(FileErrorCode), OutOfMemory.
    Result<void> TryWriteStateFile(StringView kind, StringView content, String& path) noexcept;
};

} // namespace rocks::net
