#pragma once

#include <Base/Types.h>
#include <Core/Text/StringView.h>
#include <ModuleLoader/ModuleReport.h>

// 프로젝트를 여는 앱(ApplicationDescription::opensProject — Rocks Strata)에서 Launch가 푼 프로젝트와
// 그 게임 모듈 적재 결과다(Docs/Design/RocksStrata 30.4절 6, STD120).
namespace rocks::launch {

// 프로젝트 모듈 적재 상태다.
enum class ProjectModulesState : uint8 {
    // 프로젝트가 없다(위치 인자 없음 또는 opensProject가 아닌 앱).
    None,
    // 프로젝트 manifest를 로더 표에 붙였다(게임 모듈이 단계에 따라 시작한다).
    Attached,
    // 기술자와 켠 프로젝트 플러그인에 모듈이 없어 manifest가 필요 없다(켠 엔진 플러그인은 실행 파일
    // manifest plugins에 있다).
    NoCodeModules,
    // 붙이지 못했거나 플러그인이 빌드와 다르다(report에 이유 — 플러그인 대조는 단계 "Plugins",
    // Docs/Design/RocksStrata 30.4절 5 ST7b2d). 로더 표는 엔진 모듈만이다.
    Failed,
};

// 진단용 열거자 이름이다(예: Failed → "Failed"). 반환 문자열은 정적 수명이다.
ROCKS_LAUNCH_API const char* ProjectModulesStateName(ProjectModulesState state) noexcept;

// ApplicationContext::Project()가 돌려주는 값이다. 문자열은 본문이 돌아갈 때까지 유효하다.
struct ProjectInfo {
    // 프로젝트 폴더(구분자 '/', 끝 '/' 없음)와 이름(기술자 파일 이름에서 확장자를 뺀 것)이다.
    // 프로젝트가 없으면 빈 값이다.
    StringView directory{};
    StringView name{};
    ProjectModulesState modules = ProjectModulesState::None;
    // 붙인 프로젝트 manifest 경로다(Attached와 붙이기의 Failed에서 채운다).
    StringView manifestPath{};
    // 붙인 모듈 수다(Attached).
    usize attachedModules = 0;
    // Failed의 이유다(ModuleLoader::TryAttachManifest report 또는 모듈 없는 프로젝트의 엔진 플러그인
    // 대조 — 코드 Incompatible·단계 "Plugins").
    ModuleLoadReport report{};
};

} // namespace rocks::launch
