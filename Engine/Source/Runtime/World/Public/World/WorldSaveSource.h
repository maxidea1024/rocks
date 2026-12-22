#pragma once

#include <Core/Containers/Span.h>
#include <Core/Guid.h>
#include <Core/Math/Transform.h>
#include <Core/Result.h>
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
};

// World가 부르는 저장 상태 접점이다(Docs/Design/SaveGame.ko.md 7절). 레벨을 내렸다 올리거나 저장을
// 불러올 때 레벨이 준 Actor의 값, 위치, 파괴를 되돌린다. World 모듈은 저장 형식을 모르므로 이 추상
// 클래스만 알고, 구현은 WorldSave 모듈의 WorldSaveSubsystem이다(내비게이션 접점과 같은 구조).
// 접점이 없는 World에서 World::GetSaveSource()는 nullptr이고 레벨은 늘 처음 상태로 올라온다.
//
// 부르는 순서(레벨 하나가 올라올 때):
//   1. 본문과 배치 prefab을 만들 때마다 공개 전에 ApplySavedValues
//   2. World 장부에 들어간 뒤, 깨우기 전에 Actor마다 OnActorArriving
//   3. 게임 중에 파괴되면 OnActorDestroyed(레벨을 내리거나 World가 끝나는 파괴는 부르지 않는다)
//
// 스레드: World의 게임 스레드에서만 부른다. 이 함수들 안에서 World의 구조를 바꾸면 안 된다.
class WorldSaveSource {
public:
    // 저장된 값이 하나라도 있는지다. 거짓이면 World는 ApplySavedValues를 부르지 않는다.
    virtual bool HasSavedValues() const noexcept = 0;

    // 공개 전 Actor와 그 Component에 저장된 값을 쓴다. 객체 하나의 값이 틀리면 그 객체만 그대로
    // 두고 성공이다. 실패(할당 등)를 돌려주면 그 레벨이나 prefab을 만들지 않는다.
    virtual Result<void> ApplySavedValues(ConstructionContext& transaction,
                                          Span<const StagedSavedActor> actors) noexcept = 0;

    // 레벨이 준 actor가 World에 들어왔다. 아직 등록하지 않았고 hook도 돌지 않았다.
    virtual SavedActorArrival OnActorArriving(World& world, ObjectHandle actor,
                                              const Guid& entity) noexcept = 0;

    // 레벨이 준 actor의 파괴가 요청됐다(EndPlayReason::Destroyed). 값은 아직 읽을 수 있다.
    virtual void OnActorDestroyed(World& world, ObjectHandle actor,
                                  const Guid& entity) noexcept = 0;

protected:
    ~WorldSaveSource() = default;
};

} // namespace rocks
