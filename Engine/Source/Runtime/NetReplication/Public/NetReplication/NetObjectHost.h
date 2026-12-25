#pragma once

#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <NetReplication/NetObjectId.h>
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
    virtual Result<void> Spawn(const NetSpawnRequest& request,
                               Span<ObjectHandle> parts) noexcept = 0;

    // 처음 상태를 다 썼다. 같은 frame에 온 다른 객체도 모두 만들어져 있다. 곧바로 Detach가 올
    // 객체면 다 쓰지 못했을 수도 있다(번호가 다시 쓰이거나 Clear를 불러 서둘러 끝낼 때).
    //
    // 오류면 구현이 그 객체를 모두 없앤 것이다. 오류의 종류와 무관하게 다시 만들지 않고, 그 객체에
    // 다른 함수를 부르지 않는다. 기본 subobject만 실패했으면 성공이고 lost로 알린다. 끝내는 동안
    // 게임이 일부러 없앤 것은 실패가 아니다. 다른 객체를 끝내는 동안 게임이 root를 먼저 없앴어도
    // 오며, 그때는 할 일이 없으므로 빈 결과로 성공한다.
    virtual Result<NetFinishResult> FinishSpawn(NetObjectId id, ObjectHandle root) noexcept = 0;

    // FinishSpawn이 오지 않은 객체에도 올 수 있다. subobject도 함께 없앤다.
    virtual void Destroy(NetObjectId id, ObjectHandle root, NetDestroyReason reason) noexcept = 0;

    // 권한 쪽이 실행 중에 더한 subobject를 만든다. 루트의 FinishSpawn 앞에 올 수도 있다. 오류의
    // 뜻은 Spawn과 같다.
    virtual Result<ObjectHandle> SpawnSubobject(NetObjectId id, ObjectHandle root,
                                                TypeId type) noexcept = 0;

    // SpawnSubobject로 만든 것에 처음 상태를 다 썼다. 루트의 FinishSpawn 뒤에 온다. 루트를 끝낼 때
    // 함께 끝난 것이면 할 일 없이 성공이다. 오류면 구현이 그 subobject를 없앤 것이고 다시 만들지
    // 않는다.
    virtual Result<void> FinishSubobject(NetObjectId id, ObjectHandle root,
                                         ObjectHandle object) noexcept = 0;

    // 권한 쪽이 subobject를 뺐다. 기본 subobject일 수도 있다.
    virtual void DestroySubobject(NetObjectId id, ObjectHandle root,
                                  ObjectHandle object) noexcept = 0;

    // 이제 이 객체의 상태가 오지 않는다. 객체는 남기고 이쪽이 관리한다(UE TornOff). 마지막 값의
    // 통지가 끝난 뒤에 온다.
    virtual void Detach(NetObjectId id, ObjectHandle root) noexcept = 0;

    // 소유나 조종이 바뀌었다. 저장한 값만 바꾸고 게임 코드를 부르지 않는다. 처음 값은 Spawn에 있다.
    // FinishSpawn 앞에도 온다.
    virtual void SetRole(NetObjectId id, ObjectHandle root, NetRole role, bool owned) noexcept = 0;

    // 바뀐 소유나 조종을 게임에 알린다. 값은 SetRole에서 이미 바뀌었다. 같은 frame의 필드 통지가
    // 모두 끝난 뒤에 온다. FinishSpawn 앞의 변화는 알리지 않는다.
    virtual void OnRoleChanged(NetObjectId id, ObjectHandle root, NetRole role,
                               bool owned) noexcept = 0;

    // part는 root의 부분이거나 root다. 부분은 자기가 시작했는지로 답한다.
    virtual NetObjectPhase PhaseOf(ObjectHandle root, ObjectHandle part) const noexcept = 0;

protected:
    ~NetObjectHost() = default;
};

} // namespace rocks::net
