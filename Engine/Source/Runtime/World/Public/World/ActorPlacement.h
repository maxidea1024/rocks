#pragma once

#include <Core/Math/Transform.h>
#include <Core/Text/StringView.h>
#include <Object/ObjectHandle.h>

namespace rocks {

// Actor의 배치(루트의 상대 변환, 부모, socket, 절대 플래그, 용접, 속도)가 바뀐 것을 World가
// 어디까지 적을지다(World::TrackActorTransform — Docs/Design/GameNetworking 6.29절).
enum class ActorTransformTracking : uint8 {
    None,
    // 루트 자신의 배치가 바뀐 것만 적는다. 부모가 움직인 것은 적지 않는다.
    Own,
    // 부모가 움직여 월드 자리가 바뀐 것도 적는다. 부모의 이동은 월드 자리를 읽은 뒤 한 번만
    // 적으므로, 켠 뒤와 꺼낸 뒤에는 월드 자리를 읽어야 다음 이동을 적는다.
    WithParent,
};

// World::TakeMovedActors가 주는 것이다. 지난번 뒤로 있었던 일을 모은다.
struct MovedActor {
    ObjectHandle actor{};
    // 이어지지 않은 이동(TeleportMode가 None이 아닌 것)이 있었다. 부모의 것도 든다.
    bool teleported = false;
    // Actor 자신의 배치가 바뀌었다. 거짓이면 부모만 움직였고 상대 값은 그대로다. WithParent로
    // 추적할 때만 거짓일 수 있다.
    bool ownMoved = false;
    // 이어지지 않은 이동 가운데 Actor 자신의 것이 있었다.
    bool ownTeleported = false;
    // 자리만 바뀐 것이 아닐 수 있다. 거짓이면 그동안 루트가 무엇인지, 루트의 부모와 socket, 절대
    // 플래그, 용접이 그대로이고 부모 쪽에서 다시 정하라고 한 일(MarkAttachedMoved)도 없다. 그래서
    // 붙은 곳에서 구한 것을 다시 구하지 않아도 된다. World::MarkActorMoved(handle)로 적은 것은
    // 언제나 참이다.
    bool isRelinked = false;
};

// Component 하나가 바뀐 것을 World가 어디까지 적을지다(World::TrackComponentTransform —
// Docs/Design/GameNetworking 6.35절). 뒤의 것은 앞의 것을 모두 적는다. SceneComponent가 아니면
// State까지만 뜻이 있다.
enum class ComponentTransformTracking : uint8 {
    None,
    // 켜짐, 보임, 게임에서 숨김이 바뀐 것만 적는다.
    State,
    // 자기 배치(상대 변환, 부모, socket, 절대 플래그, 용접)가 바뀐 것도 적는다. 속도는 적지 않는다.
    Own,
    // 부모가 움직여 월드 자리가 바뀐 것도 적는다. ActorTransformTracking::WithParent처럼 켠 뒤와
    // 꺼낸 뒤에 월드 자리를 읽어야 다음 이동을 적는다.
    WithParent,
};

// World::TakeMovedComponents가 주는 것이다.
struct MovedComponent {
    ObjectHandle component{};
    // component의 소유 Actor다.
    ObjectHandle actor{};
    // 지난번 뒤로 이어지지 않은 이동(TeleportMode가 None이 아닌 것)이 있었다.
    bool teleported = false;
    // MovedActor::isRelinked와 같다. 켜짐이나 보임이 바뀌었을 때도 참이다.
    bool isRelinked = false;
};

// 서버에서 받은 배치다(SceneComponent::ApplyReceivedPlacement).
struct ReceivedPlacement {
    // 붙을 component다. null이면 루트가 되고 transform은 월드 값이다.
    ObjectHandle parent{};
    StringView socket{};
    // 부모 socket 기준의 상대 값이다.
    Transform transform{};
    bool absoluteLocation = false;
    bool absoluteRotation = false;
    bool absoluteScale = false;
    // 물리 body를 부모 쪽 body에 합친다.
    bool welded = false;
    // 이어지지 않은 이동이다. 물리 body가 사이를 쓸고 가지 않는다.
    bool teleport = false;
};

} // namespace rocks
