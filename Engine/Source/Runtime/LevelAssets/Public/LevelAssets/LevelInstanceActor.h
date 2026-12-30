#pragma once

#include <LevelAssets/LevelAsset.h>
#include <LevelAssets/LevelInstanceRuntimeBehavior.h>
#include <LevelAssets/LevelInstanceSource.h>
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
// 복제(Docs/Design/GameNetworking 6.50절): 레벨에 놓인 것은 서버와 클라이언트가 각자 자기 값으로
// 읽는다. 게임이 만든 것은 SetReplicated로 켜면 클라이언트에도 생기고, 서버에 올라온 레벨(Source)을
// 받아 같은 레벨을 같은 자리에 읽는다. 켜지 않으면 서버에만 있다.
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

    // 읽을 레벨 패키지의 대표 에셋이다(객체 경로 없음). 비면 읽지 않는다. Soft 참조라
    // 실행 때 따로 읽는다(16.42.3절 I9). 읽은 뒤 바꿔도 다시 읽지 않는다.
    ROCKS_PROPERTY(Edit, Category = "LevelInstance",
                   Help = "Level package loaded at this actor's transform in game worlds.")
    SoftObjectRef<LevelAsset> level;

    // 게임에서 읽는 법이다(Docs/Design/WorldStreaming 3.8절). 이 Actor가 스트리밍 레벨에 놓였을
    // 때만 뜻이 있다: Embedded면 쿠킹이 안쪽 Actor를 바깥 셀에 나눠 담고 이 Actor는 게임에 없다(이
    // Actor를 가리키는 참조는 쿠킹 경고와 null). 게임 코드가 안쪽 Level을 통째로 다뤄야 하면
    // Standalone을 고른다.
    ROCKS_PROPERTY(Edit, Category = "LevelInstance",
                   Help =
                       "How a streaming level loads this instance. Embedded splits its actors into "
                       "the cells of the outer level. Standalone loads it as a separate level.")
    LevelInstanceRuntimeBehavior runtimeBehavior = LevelInstanceRuntimeBehavior::Embedded;

    // 서버에 올라와 있는 레벨이다. 게임이 만든 Actor만 갖고, 레벨에 놓였거나 아직 읽지 않았으면
    // instance가 빈 값이다. 클라이언트의 게임 코드가 만든 LevelInstanceActor는 그 컴퓨터에만 레벨을
    // 읽고, 복제 필드를 가진 클래스라 접속 중에 경고를 한 번 남긴다. 모두가 볼 레벨은 서버에서
    // 만들고 SetReplicated(true)를 부른다.
    const LevelInstanceSource& Source() const noexcept {
        return source_;
    }

protected:
    // 등록 뒤 읽기를 Subsystem 줄에 넣는다(UE PostRegisterAllComponents → RegisterLevelInstance).
    void OnFrameworkComponentsRegistered() noexcept final;
    // 정리 때 내리기를 Subsystem 줄에 넣는다(UE PostUnregisterAllComponents).
    void OnFrameworkComponentsUnregistering() noexcept final;

    // 레벨 Transform이 되는 root다(선언 subobject — SpawnActor가 만들고 Spawn Transform이 붙는다).
    ROCKS_PROPERTY(Subobject, Root) ObjectRef<SceneComponent> sceneRoot;

private:
    friend class LevelInstanceSubsystem;

    void SetSource(const LevelInstanceSource& source) noexcept;
    void OnSourceReplicated() noexcept;

    // LevelInstanceSubsystem이 서버에서 쓴다.
    ROCKS_PROPERTY(ReadOnly, Replicated, Transient, OnReplicated = "OnSourceReplicated",
                   Name = "source")
    LevelInstanceSource source_;
};

} // namespace rocks
