#pragma once

#include <Core/Diagnostics/LogCategory.h>
#include <Core/Text/StringView.h>
#include <EditorBackend/ProjectBuild/ProjectToolCommand.h>

namespace rocks::editor {

// 프로젝트 도구 실행(다시 빌드·Sparks compile)의 입력이다(Docs/Design/RocksStrata 30.4절 7 ST7d2,
// Docs/Design/ScriptRuntime/35-EI6f.ko.md 32.93절 f-D2). 문자열은 ProjectRebuild::Start 동안만
// 읽는다.
struct ProjectRebuildRequest {
    // 빌드 도구 실행 파일과 지금 도는 SDK 뿌리다(FindSdkBuildTool).
    StringView tool;
    StringView sdkRoot;
    // 프로젝트 폴더와 이름(기술자 파일 이름 — Editor 타깃은 <이름>Editor, STD121)이다.
    StringView projectDirectory;
    StringView projectName;
    // 빌드 구성 이름(Debug·Development·Release — 지금 도는 Strata의 구성)이다.
    StringView configuration;
    // 도는 명령이다(기본 다시 빌드).
    ProjectToolCommand command = ProjectToolCommand::Game;
    // 출력 줄과 시작·끝 결과를 남길 로그 카테고리다(비면 LogProjectBuild). 정적 수명이어야 한다
    // (ProjectRebuild가 다음 Start까지 쥔다).
    const LogCategory* log = nullptr;
};

} // namespace rocks::editor
