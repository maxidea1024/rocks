#pragma once

#include <Base/Compiler.h>
#include <Meta/Annotations.h>
#include <World/Actor.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Object/EditChange.h>
#endif

namespace rocks {

// Level마다 0 또는 1개 있는 레벨 스크립트 Actor다(UE ALevelScriptActor — Docs/Design/LevelScript
// 4장·11장). 레벨 연출(트리거에 들어가면 문을 연다 등)을 Sparks `class Stage1 : LevelScript`나 C++
// 파생 클래스로 쓴다. Level의 actors에 일반 Actor처럼 저장되고 Level::LevelScriptActor가 가리킨다.
//
// World가 지킨다(11.3–11.7절):
// - 편집 World의 World::SetLevelScript로만 만들고 바꾼다(되돌리기는 DestroyLevelScript·
//   RestoreLevelScript). SpawnActor·prefab spawn은 LevelScript
//   파생 클래스를 거부한다(LevelScriptSpawnRejected).
// - DestroyActor·수명 만료로 지울 수 없다(LevelScriptDestroyRejected). Level 파괴·World 종료가
//   다른 Actor보다 먼저 정리한다.
// - 레벨 편입은 그 Level의 모든 배치 Actor(펼친 prefab 포함) 뒤에 깨우고 켠다(LD8). 그래서
//   OnEnable에서 같은 Level의 배치 Actor는 이미 활성이다(저장 때 꺼진 Actor는 빼고).
// - PrimitiveComponent를 가질 수 없다(LevelScriptCollider — 트리거는 배치한 트리거 Actor의 이벤트로
//   받는다, LD9·LD18).
//
// root Component가 없어 Transform이 없다(NoDefaultRoot — 스크립트 파생도 기본 뿌리를 받지 않는다).
// 배치 목록에 나오지 않는다(NotPlaceable). 프로젝트 공통 기능은 C++ 파생을 공통 기반으로
// 둔다(LD20).
//
// 사용 예(C++ 파생):
//   ROCKS_CLASS(WorldOnly)
//   class ArenaLevelScript : public LevelScript {
//       ROCKS_GENERATED_BODY()
//   public:
//       explicit ArenaLevelScript(Allocator& allocator) noexcept : LevelScript(allocator) {}
//       void OnStart() noexcept override { /* 같은 Level 배치 Actor를 읽는다 */ }
//   };
//   auto script = world.SetLevelScript(level, ClassRef<LevelScript>::Of<ArenaLevelScript>());
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS(WorldOnly, ScriptExtensible, NotPlaceable, NoDefaultRoot,
            HideCategories = "Collision;Rendering;Actor Streaming")
class ROCKS_WORLD_API LevelScript : public Actor {
    ROCKS_GENERATED_BODY()

public:
    explicit LevelScript(Allocator& allocator) noexcept : Actor(allocator) {
        SetDefaultSpatiallyLoaded(false);
    }

    // 맵 전체 스크립트라 늘 읽는다(UE ALevelScriptActor).
    bool CanBeSpatiallyLoaded() const noexcept override {
        return false;
    }

    bool IsLevelScript() const noexcept final {
        return true;
    }

    // 물리 hook은 막는다(LD18 — LevelScript에는 충돌체가 없다. 트리거 Actor의 actorOverlapBegan
    // 등을 받는다). 파생이 재정의하면 C++ 컴파일 오류다.
    void OnHit(ObjectHandle myComponent, ObjectHandle otherActor, ObjectHandle otherComponent,
               bool selfMoved, const Vec3d& normalImpulse, const HitResult& hit) noexcept final {
        (void)myComponent;
        (void)otherActor;
        (void)otherComponent;
        (void)selfMoved;
        (void)normalImpulse;
        (void)hit;
    }

    void OnBeginOverlap(ObjectHandle otherActor) noexcept final {
        (void)otherActor;
    }

    void OnEndOverlap(ObjectHandle otherActor) noexcept final {
        (void)otherActor;
    }

#if ROCKS_WITH_EDITOR_DATA
    // 편집 가능 판정 hook이다(UE bActorLabelEditable = false — LevelScript 11.1절). 사용자·도구
    // 편집의 label만 잠근다(Outliner는 Level마다 "레벨 스크립트" 항목 하나로 보인다). 그 밖의
    // 필드와 undo·복사는 참이다. 편집 진입점이 부른다 — 직접 부를 일은 시험뿐이다. 예:
    //   bool editable = script.CanEdit(EditQuery{labelField, path, EditOrigin::User});
    bool CanEdit(const EditQuery& query) const noexcept;
#endif
};

} // namespace rocks
