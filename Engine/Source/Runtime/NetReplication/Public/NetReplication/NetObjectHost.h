#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <NetReplication/NetObjectId.h>
#include <NetReplication/NetObjectOrigin.h>
#include <NetReplication/NetRole.h>
#include <NetReplication/NetSchema.h>
#include <Object/ObjectHandle.h>

namespace rocks::net {

enum class NetDestroyReason : uint8 {
    Destroyed,  // 권한 쪽에서 없어졌다
    OutOfScope, // 이 연결의 범위에서 나갔다
    Reset,      // 받는 쪽이 모두 비웠다
};

struct NetSpawnRequest {
    NetObjectId id{};
    TypeId type{};
    // 이 연결이 소유한다.
    bool owned = false;
    // Controlling이나 Observing이다.
    NetRole role = NetRole::Observing;
    // 비지 않았으면 type이 아니라 이 prefab의 이 자리에서 만든다. 부르는 동안만 유효하다.
    NetObjectOrigin origin{};
};

// 받은 객체가 게임에서 어디까지 왔는지다. 통지마다 바로 앞에서 묻는다.
enum class NetObjectPhase : uint8 {
    BeforePlay, // 아직 BeginPlay 전이다
    Playing,
    Ending, // 파괴를 요청했거나 끝났거나 없다. 통지하지 않는다
};

// NetObjectHost::FinishSpawn의 결과다.
struct NetFinishResult {
    // 끝내다 실패해 host가 없앤 기본 subobject다. bit n이 Spawn의 parts[n]이고 루트(0)는 쓰지
    // 않는다.
    NetFieldMask lost{};
};

// 받은 배치로 지금 옮길 수 있는지다(6.31절). 여럿이 맞으면 Missing, Cycle, Behind, Ready의 차례로
// 정한다.
enum class NetPlacementState : uint8 {
    Ready,
    // 붙을 곳은 있지만 그 조상(붙을 곳도) 가운데 아직 옮기지 않은 것이 있다
    // (NetClientReplication::IsPlacePending).
    Behind,
    // 붙을 곳의 조상 가운데 자기가 있고, 그 사이의 것이 모두 받는 객체다.
    Cycle,
    // 붙을 곳이 이쪽에 없거나 끝나지 않았거나 없어지는 중이다.
    Missing,
};

struct NetPlacementAnswer {
    static constexpr uint32 UnknownPart = 0xFFFF'FFFF;

    NetPlacementState state = NetPlacementState::Ready;
    // 기다리는 객체다. Behind면 붙을 곳에서 위로 가며 처음 만나는 것, Cycle이면 받은 배치와 지금의
    // 부모가 다른 조상(없으면 null), Missing이면 붙을 곳의 객체다. 이쪽에 없어 모르면 null로 두고
    // NetClientReplication이 받은 참조에서 찾는다.
    NetObjectId blocker{};
    // Missing이고 blocker의 끝나지 않은 부분에 붙을 것이면 그 부분의
    // 번호다(NetClientReplication::StateOf). blocker가 끝났는지와 무관하다. 루트에 붙거나 이미 끝난
    // 부분에 붙으면 0이고, 그 부분이 이쪽에 아직 없으면 UnknownPart다. 붙을 곳이 부분은 아니지만
    // 자기 배치 부분이 있으면 그 배치 부분의 번호다.
    uint32 blockerPart = 0;
    // PartPlacementOf와 PlaceParts의 답에서, 자리를 담은 배치 부분의 번호다. blocker를 null로 둔
    // Missing이면 거기서 참조를 찾는다. Ready인데 0이면 배치가 없는 것이다. 루트의 배치면 보지
    // 않는다.
    uint32 part = 0;
    // Ready일 때만 본다. 붙을 곳에서 위로 가며 처음 만나는, 해 볼 부분 배치가 남은
    // 객체다(NetClientReplication::WantsPartPlaces). 그것을 먼저 옮겨 보고 다시 묻는다. 없으면
    // null이다.
    NetObjectId placeFirst{};
    // Ready일 때만 본다. 붙을 곳에서 위로 가며 처음 만나는, 아직 받은 자리로 옮기지 못한 부분의
    // 객체다. NetClientReplication::AwaitsPartPlaces가 거짓인 객체는 건너뛴다. 이미 답한 것이다. 새
    // 것은 옮길 수 있는 것이 다 옮겨진 뒤에 끝낸다. 없으면 null이다.
    NetObjectId partsAbove{};
};

// NetObjectHost::PlaceParts의 결과다.
struct NetPartsPlaced {
    // 옮겼거나 할 일이 없는 부분이다. 넘겨받은 것 가운데서만 켠다.
    NetFieldMask done{};
    // 남은 것 가운데 하나의 까닭이다. Cycle인 것이 있으면 그것이고, 그다음은 Missing이다. 고리는
    // 다시 옮기게 해서 풀 수 있으므로 다른 까닭에 가리지 않는다. Ready면 메모리가 없다. Behind는
    // 쓰지 않는다. 남은 것이 없으면 보지 않는다.
    NetPlacementAnswer waiting{};
    // 메모리가 없어 옮기지 못한 것이 있다. 풀릴 때까지 이 객체의 새 부분을 끝내지 않는다. 끝내면
    // 클래스의 기본 자리에 나타난다.
    bool failed = false;
};

// 레벨에 놓인 객체 하나다. 명단의 자리나 ID로 가리킨다.
struct NetPlacedObject {
    static constexpr uint32 NotInRoster = 0xFFFF'FFFF;

    uint32 level = 0; // NetClientLevels::TryAdd가 준 번호다
    uint32 member = NotInRoster;
    Guid entity{}; // member가 NotInRoster일 때만 있다
    // 권한 쪽에서 저장된 그대로다. Bind에만 있다. 그런 객체가 이쪽에서 저장된 것과 다르면 이쪽의
    // 게임 코드가 바꾼 것이고, 권한 쪽은 아무것도 보내지 않는다.
    bool asSaved = false;
};

// 받는 쪽에서 복제 객체를 만들고 없앤다(Docs/Design/GameNetworking 6.17·6.19절). 게임에서는
// World가, 시험에서는 Registry가 한다. 부르는 동안 NetClientReplication의 바꾸는 함수를 부르지
// 않는다. 읽는 함수는 불러도 된다.
//
// 저장 중이어서 고정된 객체(ObjectRegistry::PinForEncode)에도 온다. 돌려줄 오류가 없는 함수에서 그
// 때문에 바로 할 수 없는 일은 구현이 미뤘다가 스스로 끝낸다. root와 object는 게임이 이미 없앤
// 객체일 수 있다.
class NetObjectHost {
public:
    // 객체를 만들어 루트를 앞에, 기본 subobject를 권한 쪽 등록과 같은 순서로 parts에 채운다.
    // parts의 크기는 상대가 알린 수이고 같은 수를 채워야 한다. 아직 시작하지 않는다. 처음 상태를 쓴
    // 뒤 FinishSpawn이 온다. 실패하면 만든 것을 되돌린다. OutOfMemory나 Busy면 나중에
    // 다시 부르고(대개 다음 수신 단계), 다른 오류면 그 객체를 다시 시도하지 않는다.
    //
    // 출처의 에셋을 아직 읽는 중이면 NotReady다. 기한 없이 다시 부르고 오래 걸려도 알리지 않는다.
    // 출처가 없는데 NotReady면 다른 오류와 같다. 그 에셋을 쓸 수 없으면 NotFound, 에셋은 읽었지만
    // 만들지 못하면 DependencyFailed다. 둘은 객체마다 오류로 알리지 않으므로 구현이 에셋마다 한 번
    // 알리고, 다른 실패에는 쓰지 않는다.
    // 에셋은 있지만 권한 쪽의 것과 구조가 다르면 TypeMismatch다.
    //
    // 출처에 인스턴스가 있는데 그 신원을 받은 객체가 아직 쓰고 있으면 AlreadyExists다. 권한 쪽에는
    // 이미 없는 것이므로 그 파괴가 올 때까지 다시 부른다. 인스턴스가 없으면 다른 오류와 같다.
    virtual Result<void> Spawn(const NetSpawnRequest& request,
                               Span<ObjectHandle> parts) noexcept = 0;

    // 만들지 못했거나 끝내지 못한 객체를 포기했다. 다시 시도하지 않고, 그 객체에 다른 함수를 부르지
    // 않는다. type은 루트의 타입이다. 그것 없이는 접속을 이어 갈 수 없는 쪽이 적어 둔다.
    virtual void OnGivenUp(NetObjectId, TypeId type, bool owned, ErrorCode) noexcept {
        (void)type;
        (void)owned;
    }

    // 처음 상태를 다 썼다. 같은 frame에 온 다른 객체도 모두 만들어져 있다. 곧바로 Detach가 올
    // 객체면 다 쓰지 못했을 수도 있다(번호가 다시 쓰이거나 Clear를 불러 서둘러 끝낼 때).
    //
    // 오류면 구현이 그 객체를 모두 없앤 것이다. 오류의 종류와 무관하게 다시 만들지 않고, 그 객체에
    // 다른 함수를 부르지 않는다. 기본 subobject만 실패했으면 성공이고 lost로 알린다. 끝내는 동안
    // 게임이 일부러 없앤 것은 실패가 아니다. 다른 객체를 끝내는 동안 게임이 root를 먼저 없앴어도
    // 오며, 그때는 할 일이 없으므로 빈 결과로 성공한다.
    virtual Result<NetFinishResult> FinishSpawn(NetObjectId id, ObjectHandle root) noexcept = 0;

    // FinishSpawn이 오지 않은 객체에도 올 수 있다. subobject도 함께 없앤다. 번호를 받기 전에 끝난
    // 레벨의 객체면 id가 null이다(Detach도 그렇다).
    virtual void Destroy(NetObjectId id, ObjectHandle root, NetDestroyReason reason) noexcept = 0;

    // 권한 쪽이 실행 중에 더한 subobject를 만든다. 루트의 FinishSpawn 앞에 올 수도 있다. 오류의
    // 뜻은 Spawn과 같다.
    virtual Result<ObjectHandle> SpawnSubobject(NetObjectId id, ObjectHandle root,
                                                TypeId type) noexcept = 0;

    // SpawnSubobject로 만든 것에 처음 상태를 다 썼다. 루트의 FinishSpawn 뒤에 온다. 자리를 갖는
    // 것이면(HasPlace) 먼저 PartPlacementOf가 Ready였다. 루트를 끝낼 때 함께 끝난 것이면 할 일 없이
    // 성공이다. 오류면 구현이 그 subobject를 없앤 것이고 다시 만들지 않는다.
    virtual Result<void> FinishSubobject(NetObjectId id, ObjectHandle root,
                                         ObjectHandle object) noexcept = 0;

    // 권한 쪽이 subobject를 뺐다. 기본 subobject일 수도 있다.
    virtual void DestroySubobject(NetObjectId id, ObjectHandle root,
                                  ObjectHandle object) noexcept = 0;

    // 이제 이 객체의 상태가 오지 않는다. 객체는 남기고 이쪽이 관리한다(UE TornOff). 마지막 값의
    // 통지가 끝난 뒤에 온다.
    //
    // keepsParts면 실행 중에 더한 부분에 아직 돌지 않은 RPC가 남았을 수 있다. DropKeptParts가 올
    // 때까지 살려 두고, PhaseOf에도 그대로 답한다.
    virtual void Detach(NetObjectId id, ObjectHandle root, bool keepsParts) noexcept = 0;

    // Detach의 keepsParts로 살려 둔 부분을 이제 놓는다. 그사이 새 번호로 다시 받는 객체면 그 번호의
    // 부분은 남긴다. 이미 없는 객체에도 온다. 이쪽 게임이 가리키는 것은 남는다.
    virtual void DropKeptParts(ObjectHandle root) noexcept = 0;

    // 아래 셋은 레벨에 놓인 객체에만 온다(NetClientReplication::Levels). 그 객체는 이쪽이 이미 갖고
    // 있으므로 Spawn과 FinishSpawn이 오지 않는다. 그 뒤의 함수는 다른 객체와 같다.

    // 레벨에 놓인 객체의 루트다. 이쪽에서 이미 없어졌거나 그런 레벨이 없으면 null이다.
    virtual ObjectHandle FindPlaced(const NetPlacedObject& placed) const noexcept = 0;

    // 레벨에 놓인 객체를 번호에 잇고, 루트를 앞에, 기본 subobject를 권한 쪽 등록과 같은 순서로
    // parts에 채운다. 이쪽에서 이미 없어진 subobject는 null로 둔다. 게임 코드를 부르지 않는다.
    // 끊었던(Detach) 것이면 다시 받는 객체가 된다. 역할은 Observing이고 소유하지 않은 것으로 둔다.
    // 다르면 SetRole이 온다. partsHash는 ID로 가리킬 때만 있다.
    //
    // 오류: 객체가 없으면 NotFound이고 번호만 버린다. 구성이 다르면 TypeMismatch이고 연결을 닫게
    // 된다. 이미 다른 번호에 이어졌으면 AlreadyExists이고 상대의 위반이다. OutOfMemory나 Busy면
    // 나중에 다시 부른다. 실패하면 아무것도 바꾸지 않는다.
    virtual Result<void> Bind(NetObjectId id, const NetPlacedObject& placed, uint64 partsHash,
                              Span<ObjectHandle> parts) noexcept = 0;

    // Bind한 객체를 그대로 두고 번호만 푼다. 레벨을 내렸거나, 권한 쪽이 그 레벨을 닫았거나, 받는
    // 쪽을 비운 때다. 객체는 이미 없을 수 있다. 상태는 더 오지 않지만 여전히 권한 쪽의 것이다.
    // 게임 코드를 부르지 않는다.
    virtual void Unbind(NetObjectId id, ObjectHandle root) noexcept = 0;

    // 소유나 조종이 바뀌었다. 저장한 값만 바꾸고 게임 코드를 부르지 않는다. 처음 값은 Spawn에 있다.
    // FinishSpawn 앞에도 온다.
    virtual void SetRole(NetObjectId id, ObjectHandle root, NetRole role, bool owned) noexcept = 0;

    // 바뀐 소유나 조종을 게임에 알린다. 값은 SetRole에서 이미 바뀌었다. 같은 frame의 필드 통지가
    // 모두 끝난 뒤에 온다. FinishSpawn 앞의 변화는 알리지 않는다.
    virtual void OnRoleChanged(NetObjectId id, ObjectHandle root, NetRole role,
                               bool owned) noexcept = 0;

    // 아래 넷은 NetClientReplicationDesc::placementType을 정한 때에만, 그 부분이 있는 객체에 온다.

    // 받은 배치로 지금 옮길 수 있는지다. 배치 부분의 값을 다 쓴 객체에만 묻는다. FinishSpawn 앞에도
    // 온다. 그때는 Ready가 될 때까지 끝내지 않는다. 새 객체들이 서로의 부분을 거쳐 서로를 기다릴
    // 때만 하나를 먼저 끝낸다. 그것은 자리를 모르는 채 시작하고 곧 Place가 온다. 게임 코드를 부르지
    // 않는다. 답은 객체와 World가 바뀌지 않는 한 같아야 한다.
    virtual NetPlacementAnswer PlacementOf(NetObjectId id, ObjectHandle root) const noexcept = 0;

    // 끝낸 객체를 받은 자리로 옮긴다. 바로 앞의 PlacementOf가 Ready였다. 겹침 알림 같은 게임 코드를
    // 부를 수 있다. 메모리가 없으면 거짓이고 다음에 다시 온다. 다시 해도 같은 실패면 참이다.
    virtual bool Place(NetObjectId id, ObjectHandle root) noexcept = 0;

    // 끝낸 객체를 받은 자리로 아직 옮길 수 없다. 서버가 옮기는 객체로 바꾸고, 받은 값과 다른 데
    // 붙어 있으면 지금 월드 자리에 두고 뗀다. 뗐으면 참이다.
    virtual bool Hold(NetObjectId id, ObjectHandle root) noexcept = 0;

    // 붙을 곳이 끝내 오지 않는다. 받은 배치를 권한 쪽이 끝낼 때의 월드 자리로 바꾼다. 그 뒤
    // PlacementOf는 Ready여야 한다. 그 자리를 받지 못했으면 거짓이다. 끝내지 않은 객체에도 온다.
    virtual bool UseFinalPlace(NetObjectId id, ObjectHandle root) noexcept = 0;

    // 아래 넷은 NetClientReplicationDesc::partPlacementType을 정한 때에만 온다. 배치 부분은 실행
    // 중에 더한 그 타입의 부분이고, 다른 부분 하나의 자리를 담는다(6.35절).

    // 끝낸 객체의 배치 부분 가운데 parts(StateOf의 번호)를 받은 대로 옮겨 본다. 값은 이미 다
    // 썼다. 한 객체 안에서 먼저 옮길 것은 구현이 정한다. 겹침 알림 같은 게임 코드를 부를 수 있다.
    // 자리를 담은 부분이 아직 끝나지 않았어도 온다. 끝난 뒤에 모두 다시 온다. 기다리는 것은
    // 건드리지 않는다. 떼어 두는 것은 HoldParts다.
    virtual NetPartsPlaced PlaceParts(NetObjectId id, ObjectHandle root,
                                      const NetFieldMask& parts) noexcept = 0;

    // SpawnSubobject로 만든 것이 자리를 갖는 종류인지다. 만든 바로 뒤에 한 번 묻는다. 참이면 그
    // 배치 부분이 와야 끝내고, 끝내 오지 않으면 없앤다. 배치 부분 자신이면 묻지 않는다.
    virtual bool HasPlace(ObjectHandle object) const noexcept = 0;

    // object를 지금 받은 자리로 옮길 수 있는지다. 새 subobject면 Ready가 아닌 동안
    // FinishSubobject를 부르지 않는다. 배치가 없는 것은 part가 0인 Ready다. 배치 부분이면 그것이
    // 옮길 부분을 묻는 것이고, 끝낸 것이면 Cycle도 답한다. 같은 객체의 다른 부분을 기다리면
    // blocker는 자기 객체다. 게임 코드를 부르지 않는다.
    //
    // 루트의 FinishSpawn 앞에도 묻는다. 서로를 기다리는 새 객체들 가운데 하나를 먼저 시작하면
    // 풀리는지 보려는 것이다. 그때는 기본 부분도 묻고, 자기 객체의 루트에 딸린 것이면 blocker가
    // 자기이고 blockerPart가 0인 Missing이다.
    virtual NetPlacementAnswer PartPlacementOf(NetObjectId id, ObjectHandle root,
                                               ObjectHandle object) const noexcept = 0;

    // 이번에 옮기지 못한 배치 부분들이다. 끝낸 것이 받은 값과 다른 데 붙어 있고 옮길 수 있게 되지도
    // 않았으면(PartPlacementOf) 지금 월드 자리에 두고 뗀다. 하나라도 뗐으면 참이다.
    virtual bool HoldParts(NetObjectId id, ObjectHandle root,
                           const NetFieldMask& parts) noexcept = 0;

    // object의 field(FieldSchema::id)가 바뀐 것이 게임이 아니라 host가 레벨에 저장된 참조를 채운
    // 것인지다. 한 번 답하면 잊는다. 그 통지를 받은 게임이 같은 필드를 다시 쓴 것은 게임의 쓰기다.
    // 이쪽 코드의 쓰기를 알릴 때(NetClientReplicationDesc::warnClientWrites) 가린다.
    virtual bool TakeSavedReference(ObjectHandle object, const Guid& field) noexcept = 0;

    // part는 root의 부분이거나 root다. 부분은 자기가 시작했는지로 답한다.
    virtual NetObjectPhase PhaseOf(ObjectHandle root, ObjectHandle part) const noexcept = 0;

    // PhaseOf가 BeforePlay인 것이 곧 시작할 것인지다. 그동안 그 객체의 RPC는 기다린다. 꺼진 채 첫
    // 시작 처리를 지난 것은 켜질 때까지 시작하지 않으므로 거짓이고, RPC는 바로 돈다.
    virtual bool WaitsToStart(ObjectHandle root, ObjectHandle part) const noexcept = 0;

    // World가 시작했는지다. 그 전에는 아무것도 시작하지 않고 접속의 첫 상태가 아직 오는 중일 수
    // 있으므로, 오지 않은 객체를 없는 것으로 치지 않는다.
    virtual bool HasStarted() const noexcept = 0;

protected:
    ~NetObjectHost() = default;
};

} // namespace rocks::net
