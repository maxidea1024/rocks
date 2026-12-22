#pragma once

#include <Base/Compiler.h>
#include <Base/Types.h>

// 조건 시뮬레이터를 빌드에 넣는지다. 배포용 클라이언트에는 넣지 않는다(치트로 쓰인다). 배포용 전용
// 서버에는 넣고, 서버는 --allow-net-sim 인자가 있을 때만 켠다.
#if ROCKS_BUILD_RELEASE && ROCKS_WITH_CLIENT_CODE
#define ROCKS_WITH_NET_SIMULATION 0
#else
#define ROCKS_WITH_NET_SIMULATION 1
#endif

namespace rocks::net {

enum class NetSimulationDirection : uint8 {
    Both,
    Incoming,
    Outgoing,
};

// 흉내 낼 망 조건이다(Docs/Design/GameNetworking 10.9절). 기본값은 아무것도 하지 않는다. 비율은
// 0–100이고 범위 밖은 자른다. 지연은 한쪽 방향의 값이므로 Both면 왕복 시간이 두 배만큼 는다.
//
// 사용 예:
//   NetSimulationConditions conditions = NetSimulationPresetConditions(NetSimulationPreset::Poor);
//   conditions.lossPercent = 5.0F;
//   socket.Simulator()->SetConditions(conditions);
struct NetSimulationConditions {
    float lossPercent = 0.0F;
    // 손실이 이어지는 평균 길이다. 손실률은 그대로이고 몰리는 정도만 바뀐다. 1 이하면 패킷마다
    // 독립이다.
    float lossBurst = 1.0F;
    // 한 시간까지다. 넘으면 자른다(jitterMs도 같다).
    float delayMs = 0.0F;
    // 지연이 delayMs ± jitterMs 안에서 흔들린다. 이것만으로는 순서가 바뀌지 않는다. 앞
    // 패킷을 앞지르지 않게 미루므로, 패킷이 촘촘할수록 평균 지연이 delayMs + jitterMs에 가까워진다.
    float jitterMs = 0.0F;
    // 뽑힌 패킷을 20–60 ms 더 붙잡아 뒤 패킷이 먼저 나가게 한다.
    float reorderPercent = 0.0F;
    float duplicatePercent = 0.0F;
    // bit 하나를 뒤집는다.
    float corruptPercent = 0.0F;
    // 방향마다의 byte/s 상한이다. 넘치면 버린다. 0이면 제한이 없다.
    uint32 rateLimitBytesPerSecond = 0;
    // 모든 패킷을 버린다(경로가 끊긴 상황).
    bool blocked = false;
    NetSimulationDirection direction = NetSimulationDirection::Both;

    friend bool operator==(const NetSimulationConditions&,
                           const NetSimulationConditions&) noexcept = default;
};

enum class NetSimulationPreset : uint8 {
    None,
    Good,     // 20 ± 2 ms
    Average,  // 60 ± 10 ms, 손실 1%
    Poor,     // 120 ± 30 ms, 손실 3%, 둘씩
    Mobile,   // 90 ± 40 ms, 손실 2%, 넷씩, 순서 바뀜 1%
    Terrible, // 250 ± 80 ms, 손실 10%, 넷씩, 중복 1%
};

inline constexpr uint8 NetSimulationPresetCount = 6;

// 콘솔에 쓰는 이름이다("None", "Good" …). 모르는 값은 "Unknown"이다.
ROCKS_NETSOCKET_API const char* NetSimulationPresetName(NetSimulationPreset preset) noexcept;

ROCKS_NETSOCKET_API NetSimulationConditions
NetSimulationPresetConditions(NetSimulationPreset preset) noexcept;

} // namespace rocks::net
