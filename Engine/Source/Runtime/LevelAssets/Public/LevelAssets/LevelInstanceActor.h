#pragma once

#include <LevelAssets/LevelAsset.h>
#include <Meta/Annotations.h>
#include <Object/SoftObjectRef.h>
#include <World/Actor.h>
#include <World/SceneComponent.h>

namespace rocks {

// 다른 레벨 하나를 자기 자리에 별도 Level로 읽는 Actor다(UE ALevelInstance의 LevelStreaming
// 동작 — Docs/Design/Prefab/34-Pf9LevelInstance.ko.md 16.42.3절 PF9b). 게임·Tryout World에서
// Component 등록 뒤 LevelInstanceSubsystem이 level을 root의 그 순간 월드 Transform으로 읽고(레벨
// Transform — 16.42.2절), 정리(등록 해제) 때 내린다. 읽은 뒤 Actor를 옮겨도 Level은 따라가지 않는다
// (UE와 같다). 편집 World에서는 읽지 않는다(표시·제자리 편집은 Strata). 결과는
// LevelInstanceSubsystem::GetState·GetLoadedLevel로 본다.
//
// 사용 예(레벨에 배치 — 편집기, 또는 게임 코드):
//   auto actor = world.SpawnActorDeferred<LevelInstanceActor>(SpawnParams::At(transform));
//   (void)world.With<LevelInstanceActor>(actor.Value(), [&](LevelInstanceActor& value) noexcept {
//       return value.level.TryAssign(houseLevelId, "");
//   });
//   (void)world.FinishSpawning(actor.Value());   // 다음 Tick에 Subsystem이 읽는다
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS(WorldOnly)
class ROCKS_LEVELASSETS_API LevelInstanceActor : public Actor {
    ROCKS_GENERATED_BODY()

public:
    explicit LevelInstanceActor(Allocator& allocator) noexcept;
    ~LevelInstanceActor() noexcept override;

    // 읽을 레벨 패키지의 대표 에셋이다(객체 경로 없음). 비면 읽지 않는다. Soft 참조라 이 레벨과
    // 함께 쿠킹되고 실행 때 따로 읽는다(16.42.3절 I9). 읽은 뒤 바꿔도 다시 읽지 않는다.
    ROCKS_PROPERTY(Edit, Category = "LevelInstance",
                   Help = "Level package loaded at this actor's transform in game worlds.")
    SoftObjectRef<LevelAsset> level;

protected:
    // 등록 뒤 읽기를 Subsystem 줄에 넣는다(UE PostRegisterAllComponents → RegisterLevelInstance).
    void OnFrameworkComponentsRegistered() noexcept final;
    // 정리 때 내리기를 Subsystem 줄에 넣는다(UE PostUnregisterAllComponents).
    void OnFrameworkComponentsUnregistering() noexcept final;

    // 레벨 Transform이 되는 root다(선언 subobject — SpawnActor가 만들고 Spawn Transform이 붙는다).
    ROCKS_PROPERTY(Subobject, Root) ObjectRef<SceneComponent> sceneRoot;
};

} // namespace rocks
