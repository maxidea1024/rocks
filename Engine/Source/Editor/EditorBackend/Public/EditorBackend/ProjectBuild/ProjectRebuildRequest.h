#pragma once

#include <Core/Containers/Span.h>
#include <Core/Diagnostics/LogCategory.h>
#include <Core/Text/StringView.h>
#include <EditorBackend/ProjectBuild/ProjectToolCommand.h>

namespace rocks::editor {

// 한 compile에 은퇴할 수 있는 stable ID 항목 수의 상한이다(Docs/Design/ScriptRuntime/
// 36-EI6f4.ko.md 32.112절 f4-D5·f4-D8 — 확인 대화상자 하나가 은퇴 하나의 범위다).
inline constexpr usize MaxRetireIdsPerCompile = 16;
// 은퇴 항목 하나(`<kind>:<manifest 키>`)의 byte 상한이다(32.119절 c1-D1).
inline constexpr usize MaxRetireIdBytes = 512;

// 프로젝트 도구 실행(다시 빌드·Sparks compile)의 입력이다(Docs/Design/RocksStrata 30.4절 7 ST7d2,
// Docs/Design/ScriptRuntime/35-EI6f.ko.md 32.93절 f-D2). 문자열은 ProjectRebuild::Start 동안만
// 읽는다.
struct ProjectRebuildRequest {
    // 빌드 도구 실행 파일과 지금 도는 SDK 뿌리다(FindSdkBuildTool).
    StringView tool;
    StringView sdkRoot;
    // 프로젝트 폴더와 이름(기술자 파일 이름 — Editor 타깃은 <이름>Editor, STD121)이다. NewProject는
    // 폴더를 보지 않는다.
    StringView projectDirectory{};
    StringView projectName;
    // 빌드 구성 이름(Debug·Development·Release — 지금 도는 Strata의 구성)이다. NewProject와
    // ProjectFiles는 보지 않는다.
    StringView configuration{};
    // 도는 명령이다(기본 다시 빌드).
    ProjectToolCommand command = ProjectToolCommand::Game;
    // NewProject의 템플릿 폴더와, 새 프로젝트 폴더가 들어갈 폴더다. 다른 명령은 보지 않는다.
    StringView templateDirectory{};
    StringView destination{};
    // 출력 줄과 시작·끝 결과를 남길 로그 카테고리다(비면 LogProjectBuild). 정적 수명이어야 한다
    // (ProjectRebuild가 다음 Start까지 쥔다).
    const LogCategory* log = nullptr;
    // 구조 출력이다(Sparks만 — `--format json`, 32.119절 c1-D2): 받은 줄을 로그에 쓰지 않고
    // listener에만 넘긴다.
    bool structuredOutput = false;
    // 은퇴할 stable ID 항목(`<kind>:<manifest 키>` — Sparks 명령만, 최대
    // MaxRetireIdsPerCompile)이다. 있으면 `--retire-ids <항목>,<항목>…`을 넘긴다.
    Span<const StringView> retireIds{};
};

} // namespace rocks::editor
