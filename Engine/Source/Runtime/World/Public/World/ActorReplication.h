#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 어느 연결이 Actor를 받는지다(Docs/Design/GameNetworking 7.1절).
ROCKS_ENUM()
enum class NetFilterKind : uint8 {
    // 접속자가 가까이 있는 연결(ActorReplication::cullDistance)과 소유한 연결이다. 루트 component가
    // 없는 Actor는 거리를 잴 수 없어 모두에게 가므로 Always로 둔다.
    Spatial,
    // 모든 연결이다.
    Always,
    // 소유한 연결뿐이다. Owner 사슬을 따라 올라가 만나는 PlayerController의 연결이다.
    OwnerOnly,
    // 게임이 정한다. 아직 없는 기능이라 그동안은 OwnerOnly와 같고 오류를 한 번 남긴다.
    Custom
};

// Actor의 복제 설정이다(Docs/Design/GameNetworking 6.1절 — UE bReplicates·bAlwaysRelevant·
// NetCullDistanceSquared·NetPriority·bReplicateMovement). 클래스의 기본값은 생성자가
// Actor::PrimaryReplication으로 정하고, 놓인 Actor의 값은 에디터에서 고친다. 실행 중에 켜고 끄는
// 것은 Actor::SetReplicated다.
//
// 거리로 거르는 규칙이다(Docs/Design/GameNetworking 7.13–7.17절).
// - 접속자의 카메라가 보는 대상과 조종하는 Pawn의 자리에서 잰다. 볼 자리는 NetHost::AddView로
//   더한다.
// - Actor의 자리는 루트의 원점이다. 루트가 큰 것(배, 건물)은 cullDistance에 그 크기를 더한다.
// - 다른 Spatial Actor의 루트 아래에 붙은 것은 함께 오고 함께 간다. 그 가운데 하나라도 소유한
//   연결에는 거리와 무관하게 모두 간다.
// - 전체를 net.interest.refine_ms(66 ms)마다 판정한다. 그 사이에 둘레를 지나가 버린 것은 가지
//   않는다. 반경 20 m인 것이 초속 100 m로 스치면 놓칠 수 있다.
// - 멀어진 것은 net.interest.leave_delay_ms(200 ms) 뒤에 없앤다.
//
// priority와 minInterval은 아직 효과가 없다. keepWhenOutOfScope는 멀어질 때와 OwnerOnly Actor의
// 소유자가 바뀔 때 쓴다.
//
// 사용 예:
//   explicit Door(Allocator& allocator) noexcept : Actor(allocator) {
//       PrimaryReplication().enabled = true;
//       PrimaryReplication().filter = NetFilterKind::Always;
//   }
ROCKS_STRUCT()
struct ActorReplication {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Replication", DisplayName = "Replicates",
                   Help = "Creates the actor on clients and keeps it up to date from the server.")
    bool enabled = false;
    ROCKS_PROPERTY(Edit, Category = "Replication", Help = "Which connections receive the actor.")
    NetFilterKind filter = NetFilterKind::Spatial;
    ROCKS_PROPERTY(Edit, Category = "Replication", Min = 0, ExclusiveMin, Units = "Centimeters",
                   Help = "Players farther away than this do not receive the actor.")
    // 0 이하거나 유한하지 않은 값을 넣으면 앞의 값을 그대로 쓰고 오류를 남긴다.
    float cullDistance = 15000.0f;
    ROCKS_PROPERTY(Edit, Advanced, Category = "Replication", Min = 0, ExclusiveMin,
                   Help = "Share of the bandwidth compared with other actors.")
    float priority = 1.0f;
    ROCKS_PROPERTY(Edit, Advanced, Category = "Replication", Min = 1,
                   Help = "Fewest server ticks between two updates of the actor.")
    uint8 minInterval = 1;
    ROCKS_PROPERTY(Edit, Category = "Replication", DisplayName = "Replicate Movement",
                   Help = "Sends the location and rotation of the actor.")
    bool replicateTransform = true;
    // 실행 중에 filter와 함께 바꿀 때는 이것을 먼저 켠다. filter가 먼저 바뀌면 범위에서 나간
    // 연결에서 이미 없어진다.
    ROCKS_PROPERTY(Edit, Advanced, Category = "Replication",
                   Help = "Keeps the actor on a client that no longer receives it.")
    bool keepWhenOutOfScope = false;
    // 한 prefab으로 함께 만든 Actor 가운데 복제하는 것이 있으면, 복제를 끈 이 Actor도 클라이언트에
    // 만든다. 처음 상태와 붙은 곳, 없어지는 것만 가고 그 뒤의 값과 이동은 가지 않는다. 서버에서만
    // 돌 Actor(소환 규칙, 판정)면 끈다. 만들 때 한 번 보므로 실행 중에 바꿔도 효과가 없다.
    ROCKS_PROPERTY(Edit, Advanced, Category = "Replication",
                   Help = "Creates the actor on clients even though it does not replicate, when it "
                          "was spawned from the same prefab as an actor that does.")
    bool createOnClients = true;

    friend constexpr bool operator==(const ActorReplication&,
                                     const ActorReplication&) noexcept = default;
};

} // namespace rocks
