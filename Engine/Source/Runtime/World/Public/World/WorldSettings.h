#pragma once

#include <Base/Compiler.h>
#include <Meta/Annotations.h>
#include <Object/ClassRef.h>
#include <World/Actor.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Object/EditChange.h>
#endif

namespace rocks {

// Level마다 하나 있는 World 설정 Actor다(UE AWorldSettings — Docs/Design/WorldSettings 2장).
// 저장되는 레벨 설정(Director override·중력·KillZ·굽기 설정 등 — 3장)을 담고, 실행 상태는 담지
// 않는다(WTD6). 필드는 그 값을 읽는 단계가 더한다(WTD9 — 3장 표의 단계 칸).
//
// World가 만들고 지킨다: persistent Level에 하나를 spawn하고, 편집 World의 CreateLevel·새 레벨은
// actors 0번에 하나를 두며, 편입하는 Level에서 찾아 기록한다(2.3절). DestroyActor로 지울 수
// 없다(2.5절). 프로젝트는 파생 클래스로 필드를 더하고 설정 WorldClassesSettings로 고른다(2.6절).
// 유효 WorldSettings는 World::WorldSettingsActor로 얻는다(예약 → 주 Level → persistent Level).
//
// root Component가 없어 Transform이 없다. 배치 목록에 나오지 않는다(NotPlaceable). Inspector는
// Actor 일반 범주(Actor·Activation)를 보이지 않는다(UE hidecategories — 2.2절, 파생은
// ShowCategories로 되살린다).
//
// 사용 예(유효 것 읽기):
//   auto value = world.WithWorldSettings<MyWorldSettings>(
//       [](MyWorldSettings& settings) noexcept { return settings.killZ; });
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS(WorldOnly, ScriptExtensible, NotPlaceable, HideCategories = "Actor;Activation")
class ROCKS_WORLD_API WorldSettings : public Actor {
    ROCKS_GENERATED_BODY()

public:
    explicit WorldSettings(Allocator& allocator) noexcept : Actor(allocator) {
    }

    // 이 맵을 열 때 쓸 GameDirector 클래스다(UE DefaultGameMode — WorldSettings 3장·4.4절). 비면
    // 프로젝트 기본(GameInstanceConfig defaultDirectorType)을 쓴다. 맵을 여는 쪽 지정
    // (MapDesc::directorType)이 이 값을 덮는다(엔진 런타임 19.3절).
    //
    // World는 Gameplay를 모르므로 형은 ClassRef<Actor>다. GameDirector 파생인지는 맵 열기가
    // 검사한다 — 아니면 Error 한 줄(InvalidDirectorType) 뒤 열기가 InvalidArgument로 실패한다
    // (다음 순위로 내려가지 않는다). 예:
    //   settings.directorOverride = ClassRef<Actor>(ObjectTypeIdOf<ArenaDirector>());
    ROCKS_PROPERTY(Edit, ScriptReadOnly, Category = "Director", DisplayName = "Director Override",
                   Help = "GameDirector class used when this map is opened. Empty uses the project "
                          "default; a director type given by the caller opening the map wins.")
    ClassRef<Actor> directorOverride;

#if ROCKS_WITH_EDITOR_DATA
    // 편집 가능 판정 hook이다(Docs/Design/WorldSettings 2.2절 — UE bActorLabelEditable = false,
    // WorldSettings.cpp:152). 사용자·도구 편집의 label만 잠근다(Inspector 이름 칸·경로 쓰기 거부).
    // 그 밖의 필드와 undo·복사는 참이다. 편집 진입점(EditObjects·EditField·InteractiveEdit)이
    // 부른다 — 직접 부를 일은 시험뿐이다. 예:
    //   bool editable = settings.CanEdit(EditQuery{labelField, path, EditOrigin::User});
    bool CanEdit(const EditQuery& query) const noexcept;
#endif
};

} // namespace rocks
