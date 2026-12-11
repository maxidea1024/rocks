#pragma once

#include <Core/Text/StringView.h>

namespace rocks::editor {

// 프로젝트 Editor 타깃 다시 빌드의 입력이다(Docs/Design/RocksStrata 30.4절 7 ST7d2). 문자열은
// ProjectRebuild::Start 동안만 읽는다.
struct ProjectRebuildRequest {
    // 빌드 도구 실행 파일과 지금 도는 SDK 뿌리다(FindSdkBuildTool).
    StringView tool;
    StringView sdkRoot;
    // 프로젝트 폴더와 이름(기술자 파일 이름 — Editor 타깃은 <이름>Editor, STD121)이다.
    StringView projectDirectory;
    StringView projectName;
    // 빌드 구성 이름(Debug·Development·Release — 지금 도는 Strata의 구성)이다.
    StringView configuration;
};

} // namespace rocks::editor
