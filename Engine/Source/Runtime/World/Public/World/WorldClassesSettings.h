#pragma once

#include <Core/Text/String.h>
#include <Meta/Annotations.h>

namespace rocks {

// World 기본 클래스 설정이다(Docs/Design/WorldSettings 2.6절 — UE Project Settings > Engine >
// General Settings > Default Classes의 `WorldSettingsClassName`). Engine branch 설정 struct라 값은
// 프로젝트 층(`<Project>/Config/Engine.json5`)에 저장된다. World 모듈 진입점의 RegisterSettings가
// 등록하고 Engine이 시작 때 읽는다.
//
// 클래스 칸은 타입 도구 이름 또는 TypeId 텍스트 문자열이다(설정을 읽을 때는 게임 모듈 클래스가
// 없다 — ERD133). Engine 시작 때 엔진 TypeRegistry로 WorldSettings 파생 클래스로 해석하고,
// 해석하지 못하면(미등록 NotFound, 이름 형식·클래스 아님·파생 아님·추상 InvalidArgument) 시작이
// 실패한다(ERD134 — 기본 클래스로 대신하지 않는다). 빈 문자열은 WorldSettings다.
//
// 사용 예:
//   WorldClassesSettings classes(allocator);
//   classes.worldSettingsClass = String("ArenaWorldSettings", allocator);
ROCKS_STRUCT(Settings(Branch = "Engine", Section = "WorldClasses"), DisplayName = "World Classes",
             Help = "Default world classes of the project.")
struct WorldClassesSettings {
    ROCKS_GENERATED_BODY()

    explicit WorldClassesSettings(Allocator& allocator) noexcept : worldSettingsClass(allocator) {
    }

    // Level마다 만드는 WorldSettings 클래스다(타입 도구 이름 또는 TypeId 텍스트 — 비면
    // WorldSettings).
    ROCKS_PROPERTY(Edit, Category = "Default Classes", DisplayName = "World Settings Class",
                   Help = "Sets the class to use for the world settings of every level, which "
                          "can be overridden to add project-specific level settings. Type tool "
                          "name or TypeId.")
    String worldSettingsClass;
};

} // namespace rocks
