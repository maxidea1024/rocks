#pragma once

#include <Core/Text/String.h>
#include <Meta/Annotations.h>

namespace rocks {

// 게임플레이 기본 클래스 설정이다(Docs/Design/EngineRuntime 40장 ERD132 — UE Project Settings >
// Engine > General Settings > Default Classes의 `LocalPlayerClassName`). Engine branch 설정
// struct라 값은 프로젝트 층(`<Project>/Config/Engine.json5`)에 저장된다. Gameplay 모듈 진입점의
// RegisterSettings가 등록하고 BuildGameStartConfig가 읽는다.
//
// 클래스 칸은 타입 도구 이름 또는 TypeId 텍스트 문자열이다(UE FSoftClassPath처럼 이름으로 저장 —
// 설정을 읽을 때는 게임 모듈 클래스가 없다). Engine 시작 때 GameInstanceClient가 엔진
// TypeRegistry로 해석하고(ERD133), 해석하지 못하면 시작이 실패한다(ERD134). 빈 문자열은 기본
// 클래스(LocalPlayer)다.
//
// 사용 예:
//   GameplayClassesSettings classes(allocator);
//   classes.localPlayerClass = String("ArenaLocalPlayer", allocator);
ROCKS_STRUCT(Settings(Branch = "Engine", Section = "DefaultClasses"),
             DisplayName = "Default Classes", Help = "Default gameplay classes of the project.")
struct GameplayClassesSettings {
    ROCKS_GENERATED_BODY()

    explicit GameplayClassesSettings(Allocator& allocator) noexcept
        : localPlayerClass(allocator), defaultLevelScriptClass(allocator) {
    }

    // 게임이 만드는 LocalPlayer 클래스다(타입 도구 이름 또는 TypeId 텍스트 — 비면 LocalPlayer).
    ROCKS_PROPERTY(Edit, Category = "Default Classes", DisplayName = "Local Player Class",
                   Help = "Sets the class to use for local players, which can be overridden to "
                          "store game-specific information for a local player. Type tool "
                          "name or TypeId.")
    String localPlayerClass;

    // 에디터가 새 레벨 스크립트 파일에 쓰는 기반 클래스다(타입 도구 이름 또는 TypeId 텍스트 — 비면
    // LevelScript, Docs/Design/LevelScript LD20, UE LevelScriptActorClassName). 게임은 읽지 않는다.
    // 게임 빌드에도 두는 까닭은 같은 Engine 설정 파일을 읽을 때 UnknownProperty가 나지 않게 하려는
    // 것이다.
    ROCKS_PROPERTY(Edit, Category = "Default Classes", DisplayName = "Default Level Script Class",
                   Help = "Sets the base class of new level scripts, which can be overridden to "
                          "share game-specific behavior between levels. Type tool name or TypeId.")
    String defaultLevelScriptClass;
};

} // namespace rocks
