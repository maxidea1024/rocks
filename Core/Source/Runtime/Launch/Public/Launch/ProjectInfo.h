#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Text/StringView.h>
#include <ModuleLoader/ModuleReport.h>

// 프로젝트를 여는 앱(ApplicationDescription::opensProject — Rocks Strata)에서 Launch가 푼
// 프로젝트와 그 게임 모듈 적재 결과다(Docs/Design/RocksStrata 30.4절 6, STD120).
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
    // 이 프로젝트 Editor 빌드가 만들 게임 모듈 이름이다: 기술자 modules, 그다음 켠 프로젝트
    // 플러그인(의존 순서)의 모듈 중 이번 문맥(Editor·호스트 플랫폼·구성)에 들어가는 것. 타깃 참조
    // 없이 푼 집합이라 다시 빌드 창 표시용이다(대조는 붙이기가 한다 —
    // Docs/Design/RocksStrata 30.4절 7 ST7d3). 플러그인 해석이 실패했으면 기술자 modules만이다.
    // 프로젝트가 없으면 비었다.
    Span<const StringView> expectedModules{};
    // 붙인 프로젝트 manifest 경로다(Attached와 붙이기의 Failed에서 채운다).
    StringView manifestPath{};
    // 붙인 모듈 수다(Attached).
    usize attachedModules = 0;
    // Failed의 이유다(ModuleLoader::TryAttachManifest report 또는 모듈 없는 프로젝트의 엔진
    // 플러그인 대조 — 코드 Incompatible·단계 "Plugins").
    ModuleLoadReport report{};
};

} // namespace rocks::launch
