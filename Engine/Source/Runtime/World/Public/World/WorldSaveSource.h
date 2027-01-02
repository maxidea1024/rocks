#pragma once

#include <Core/Containers/Span.h>
#include <Core/Guid.h>
#include <Core/Math/Transform.h>
#include <Core/Result.h>
#include <Meta/TypeSchema.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class ConstructionContext;
class World;

// 공개 전 Actor 하나와 World 안 Entity ID다(WorldSaveSource::ApplySavedValues).
struct StagedSavedActor {
    ObjectHandle actor;
    Guid entity;
};

// 레벨이 준 Actor가 깨어나기 전에 할 일이다(WorldSaveSource::OnActorArriving).
struct SavedActorArrival {
    // 저장된 상태에서 파괴된 Actor다. 깨우지 않고 지운다.
    bool removed = false;
    // 참이면 부모 없는 루트를 rootWorld에 둔다.
    bool placeRoot = false;
    Transform rootWorld;
    // 저장된 값이나 자리가 하나라도 있어 레벨의 처음 상태와 다르다. 레벨을 따로 로드한 클라이언트는
    // 이 Actor를 처음부터 받아야 한다(World::PlacedNetActors).
    bool restored = false;
    // removed인 Actor를 없앤 것을 클라이언트도 알아야 했다(OnActorDestroyed의 onClients).
    bool replicated = false;
};

// ChildActorComponent가 만든 Actor 하나다(Docs/Design/EngineRuntime 47.14절). ID가 부모의 ID에서
// 나와 다시 찾을 수 있는 자식만 알린다.
struct SavedChildActor {
    ObjectHandle actor;
    Guid entity;
    TypeId type;
    // 바로 위 부모의 World 안 Entity ID다.
    Guid parent;
    // 자식이 아닌 가장 바깥 부모와, 그것을 레벨이 줬는지다.
    Guid root;
    bool rootFromLevel = false;
};

// 게임이 만든 prefab 인스턴스 하나다(WorldSaveSource::OnPrefabSpawned).
struct SpawnedPrefabInstance {
    AssetId prefab;
    // SpawnPrefab이 준 인스턴스 Guid다. 같은 Guid로 다시 만들면 Actor의 Entity ID가 같다.
    Guid instance;
    Transform transform;
    // 만들 때 준 override가 있다. 저장하지 않는다.
    bool overridden = false;
    // Play 전에 맵 코드가 만들었다. 맵을 열 때마다 그 코드가 다시 만들므로 저장하지 않는다. World가
    // 채운다.
    bool byMapCode = false;
    Span<const ObjectHandle> actors;
};

// World가 부르는 저장 상태 접점이다(Docs/Design/SaveGame.ko.md 7절). 레벨을 내렸다 올리거나 저장을
// 불러올 때 레벨이 준 Actor의 값, 위치, 파괴를 되돌린다. World 모듈은 저장 형식을 모르므로 이 추상
// 클래스만 알고, 구현은 WorldSave 모듈의 WorldSaveSubsystem이다(내비게이션 접점과 같은 구조).
// 접점이 없는 World에서 World::GetSaveSource()는 nullptr이고 레벨은 늘 처음 상태로 올라온다.
//
// 부르는 순서(레벨 하나가 올라올 때):
//   1. 본문과 배치 prefab을 만들 때마다 공개 전에 ApplySavedValues
//   2. World 장부에 들어간 뒤, 깨우기 전에 Actor마다 OnActorArriving
//   3. 레벨의 배치까지 만든 뒤 OnLevelReady. 게임이 만들었던 Actor를 여기서 다시 만든다.
//   4. 게임 중에 파괴되면 OnActorDestroyed(레벨을 내리거나 World가 끝나는 파괴는 부르지 않는다)
// 주 레벨이면 1보다 먼저 OnMainLevelPreparing이 온다.
//
// 자식 Actor(ChildActorComponent)는 부모가 다시 만들므로 위의 함수를 부르지 않는다. 만들 때마다
// 공개 전에 ApplySavedChildValues, 깨우기 전에 OnChildActorArriving, 없앨 때 OnChildActorEnded를
// 부른다.
//
// 스레드: World의 게임 스레드에서만 부른다. OnLevelReady 말고는 World의 구조를 바꾸면 안 된다.
class WorldSaveSource {
public:
    // level 에셋을 주 레벨로 준비하기 시작한다. 불러온 저장에서 이 레벨의 상태를 고를 자리다.
    // 실패를 돌려주면 레벨을 준비하지 않는다.
    virtual Result<void> OnMainLevelPreparing(World& world, AssetId level) noexcept = 0;

    // 저장된 값이 하나라도 있는지다. 거짓이면 World는 ApplySavedValues를 부르지 않는다.
    virtual bool HasSavedValues() const noexcept = 0;

    // 게임이 만들었던 Actor를 다시 만드는 중인지다. 참이면 레벨이 주지 않은 Actor에도
    // ApplySavedValues와 OnActorArriving을 부른다.
    virtual bool IsRespawning() const noexcept = 0;

    // 공개 전 Actor와 그 Component에 저장된 값을 쓴다. 객체 하나의 값이 틀리면 그 객체만 그대로
    // 두고 성공이다. 실패(할당 등)를 돌려주면 그 레벨이나 prefab을 만들지 않는다.
    virtual Result<void> ApplySavedValues(ConstructionContext& transaction,
                                          Span<const StagedSavedActor> actors) noexcept = 0;

    // 레벨이 준 actor가 World에 들어왔다. IsRespawning이면 다시 만드는 Actor에도 부른다. 아직
    // 등록하지 않았고 hook도 돌지 않았다. 클래스로 다시 만드는 Actor의 결과는 보지 않는다(위치는
    // SpawnParams로 준다).
    virtual SavedActorArrival OnActorArriving(World& world, ObjectHandle actor,
                                              const Guid& entity) noexcept = 0;

    // 레벨의 본문과 배치를 모두 만들었다. 레벨 스크립트는 아직 깨어나지 않았다. Actor를 만들어도
    // 된다.
    virtual void OnLevelReady(World& world, ObjectHandle level) noexcept = 0;

    // 게임이 prefab을 만들었고 그 가운데 World와 함께 저장할 Actor(Actor::SavesWithWorld)가 있다.
    // 다시 만들 때도 부른다. OnActorArriving과 hook보다 먼저다.
    virtual void OnPrefabSpawned(World& world, const SpawnedPrefabInstance& spawned) noexcept = 0;

    // 게임이 레벨이 준 actor의 파괴를 요청했다. 값은 아직 읽을 수 있다. 깨우거나 켜다가 실패해
    // 되돌리는 파괴는 부르지 않는다. onClients는 클라이언트에도 알릴 것인지다
    // (World::TellsClientsOfDestroy). 저장했다가 SavedActorArrival::replicated로 돌려준다.
    virtual void OnActorDestroyed(World& world, ObjectHandle actor, const Guid& entity,
                                  bool onClients) noexcept = 0;

    // 공개 전 자식 Actor에 저장된 값을 쓴다. 템플릿의 값을 쓴 뒤다. 그 자식이 World에 들어오지 못할
    // 수도 있다. 실패를 돌려주면 자식을 만들지 않는다.
    virtual Result<void> ApplySavedChildValues(ConstructionContext& transaction,
                                               const SavedChildActor& child) noexcept = 0;

    // 자식 Actor가 World에 들어와 부모에 이어졌다. 아직 등록하지 않았고 hook도 돌지 않았다.
    virtual void OnChildActorArriving(World& world, const SavedChildActor& child) noexcept = 0;

    // 자식 Actor의 파괴를 요청했다. failed는 자식이나 그 위의 부모를 만들지 못해 되돌리는지다.
    // 레벨을 내리는 파괴에도 부르고, 재생성하려는 파괴와 World가 끝나는 파괴에는 부르지 않는다.
    virtual void OnChildActorEnded(const Guid& entity, bool failed) noexcept = 0;

protected:
    ~WorldSaveSource() = default;
};

} // namespace rocks
