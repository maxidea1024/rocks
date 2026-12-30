#pragma once

#include <Base/Types.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class World;

// World가 Actor 관찰자에게 알리는 일이다(World::AddActorObserver — Docs/Design/EngineRuntime
// 44.13절). 편집 World처럼 Actor가 시작하지 않는 World에서는 아무 알림도 오지 않는다.
//
// "알리는 Actor"는 Starting이나 Placed를 보낸 Actor와, 명단이 있는 Level에 놓였고 그 뒤에 복제를 켠
// Actor다(World::IsActorAnnounced).
enum class ActorNoticeKind : uint8 {
    // 레벨에 복제를 켠 채 놓인 Actor를 World에 넣고 묶음의 간선을 고친 뒤다. 저장한 자리와 파괴를
    // 반영하거나 hook을 부르기 전이라, 디스크에서 읽은 그대로의 값을 볼 마지막 때다(저장한 필드
    // 값은 이미 쓰였다). 레벨 listener의 LevelChange::Adopted보다도 앞이다. 받은 쪽은 읽기만 한다.
    // 레벨을 넣고 없애는 것은 Busy다. 명단을 적는 World(World::SetKeepsPlacedNetActors)에서
    // Actor마다 한 번 오고, 다시 만든 Actor(재생성)에는 오지 않는다. Starting은 그 뒤에 따로 온다.
    // 이때부터 아래의 변화도 알린다.
    Placed,
    // Actor가 시작하기 직전이다. Actor와 그 Component의 OnStart보다 앞이라, 여기서 등록한 관찰자는
    // OnStart가 쓴 값을 모두 본다. Actor마다 한 번이다. 꺼진 Actor는 켜질 때까지 시작하지 않지만
    // 이 알림은 받고, 켜져서 정말 시작할 때 다시 받지 않는다.
    Starting,
    // Actor가 Playing이 된 직후다(OnStart와 초기 겹침 뒤 — UE APawn::OnPawnBeginPlay의 자리).
    Started,
    // 알리는 Actor를 정리하기 직전이다(정리 hook 앞 — UE AActor::OnEndPlay의 자리). 정말
    // 시작했는지는 따지지 않는다. 객체가 World API 밖에서 이미 파괴됐을 수 있으므로 actor는
    // handle로만 쓴다. Actor의 Component도 모두 함께 없어지며, 그 하나하나의
    // ComponentRemoving은 따로 오지 않는다.
    Ending,
    // Ending을 알린 Actor의 정리 hook(OnDisable, OnDestroy)이 모두 돈 뒤다. Component를 놓고 기록을
    // 지우기 앞이라 아직 Actor를 읽을 수 있다. Ending과 언제나 짝이다. hook이 Actor의 기록까지
    // 없애도 오고, 그때는 actor로 찾을 수 있는 것이 없다. 둘 사이의 변화는 알리지 않는다.
    Ended,
    // 알리는 Actor의 소유자(Actor::Owner)가 바뀌었다. 새 값은 Actor에서 읽는다.
    OwnerChanged,
    // 알리는 Actor에 더한 Component의 등록과 OnAwake가 끝났다. 그 OnAwake가 더한
    // Component의 알림이 먼저 온다.
    ComponentAdded,
    // 알리는 Actor에서 Component 하나를 정리하기 직전이다(정리 hook 앞). 객체가 World API
    // 밖에서 이미 파괴됐을 수 있으므로 component는 handle로만 쓴다. ComponentAdded가 오지 않은
    // Component(등록에 실패했거나 끝내지 않은 것)에도 온다.
    ComponentRemoving,
    // 알리는 Actor의 복제 설정(Actor::Replication)이 바뀌었거나, Actor::SetReplicated가
    // 끝낸 복제를 다시 켰다. 지금 복제해야 하는지는 World::WantsActorReplication으로 묻는다.
    ReplicationChanged,
    // Actor::SetReplicationFilterData가 이미 있던 값을 다시 정했다. 필터가 보는 게임의 자료가
    // 바뀌었으므로 다시 물어야 한다. 값이 바뀌었으면 ReplicationChanged만 온다.
    ReplicationFilterRepeated,
    // 알리는 Actor의 복제를 게임이 끝냈다(Actor::StopReplication).
    ReplicationStopped,
    // 알리는 Actor와 함께 복제할 객체를 목록에 넣었다(Actor::AddReplicatedSubobject).
    SubobjectAdded,
    // 그 객체를 목록에서 뺐다. 객체가 이미 없을 수 있으므로 object는 handle로만 쓴다.
    SubobjectRemoved,
    // 알리는 Actor의 Component가 복제 설정(Component::SetReplicated,
    // SceneComponent::SetReplicateTransform)을 바꿨다. OnAwake가 끝난 Component만이다. 그 전에
    // 바꾼 것은 ComponentAdded에서 읽는다. OnEnable이나 스크립트의 Awake·Enable에서 바꾸면
    // ComponentAdded보다 먼저 온다.
    ComponentReplicationChanged,
    // Starting을 보낸 Actor의 루트가 다른 부모에 붙었거나 부모에서 떨어졌다(UE
    // GEngine->OnLevelActorAttached·OnLevelActorDetached). 같은 부모의 다른 socket으로 옮긴 것은
    // 오지 않는다. 새 부모는 읽을 수 있지만 위치는 아직 앞 부모 기준일 수 있다. 부모가 없어져
    // 떨어진 것도 온다. 루트를 바꿔(Actor::SetRootComponent) 부모가 달라진 것도 온다.
    AttachmentChanged,
    // Starting을 보낸 Actor의 편집 이름이 Actor::SetLabel로 바뀌었다(UE
    // FCoreDelegates::OnActorLabelChanged). 에디터 데이터가 있는 빌드에만 온다.
    LabelChanged,
};

struct ActorNotice {
    ActorNoticeKind kind = ActorNoticeKind::Starting;
    ObjectHandle actor;
    // ComponentAdded·ComponentRemoving·ComponentReplicationChanged의 Component, SubobjectAdded·
    // SubobjectRemoved의 객체다(그 밖에는 null).
    ObjectHandle object;
    // ReplicationStopped에서 클라이언트가 Actor를 갖고 있는지다. 거짓이면 클라이언트도 지운다.
    bool keepOnClients = false;
};

// context는 등록할 때 넘긴 값이다. 관찰자는 Actor를 읽고 관찰자를 더하거나 뺄 수 있다. World 구조는
// 바꾸지 않는다(Spawn·Destroy·Component 추가 금지 — 계약). 알릴 일도 만들지 않는다(소유자, 복제
// 설정, 함께 복제할 객체). 만들면 뒤의 관찰자는 그 알림을 지금 알림보다 먼저 받는다.
using ActorObserver = void (*)(void* context, World& world, const ActorNotice& notice) noexcept;

} // namespace rocks
