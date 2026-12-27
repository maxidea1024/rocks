#pragma once

#include <Base/Compiler.h>
#include <Core/Result.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>

namespace rocks::editor {

// 게임 출력 폴더 이름의 호스트 철자다(Rocks.Build GameProjectLayout.HostPlatformName과 같다).
inline constexpr StringView SparksHostPlatformName = ROCKS_PLATFORM_WINDOWS ? "windows" : "macos";
// Editor 타깃 이름 접미사다(Rocks.Build GamePlanning.EditorTargetName — <이름>Editor).
inline constexpr StringView EditorTargetSuffix = "Editor";
// 게임 출력 아래 Sparks 프로그램 목록 자리다(ScriptRuntime 33장 d-D3).
inline constexpr StringView SparksProgramListPath = "Sparks/Program.sparkprogram.json";

// 프로젝트 Editor 타깃의 출력 폴더를 out에 쓴다: `<프로젝트>/out/<호스트>-<이름 소문자>editor-<구성
// 소문자>`(끝 구분자 없음). 인자와 오류는 SparksProgramFile과 같다.
ROCKS_EDITORBACKEND_API Result<void> EditorTargetOutputFolder(StringView projectDirectory,
                                                              StringView projectName,
                                                              StringView configuration,
                                                              StringBuilderBase& out) noexcept;

// 프로젝트 Editor 타깃 출력의 Sparks 프로그램 목록 경로를 out에 쓴다(Docs/Design/ScriptRuntime/
// 35-EI6f.ko.md 32.93절 f-D1): `<프로젝트>/out/<호스트>-<이름 소문자>editor-<구성 소문자>/Sparks/
// Program.sparkprogram.json`. Rocks.Build `GameProjectLayout.DefaultOutput`과 같은 규칙이고
// `sparks --target <이름>Editor`(저장 경로)와 Editor 타깃 `game` 빌드가 이 목록을 쓴다. Tryout은
// 셸이 로드한 Editor 타깃 게임 모듈과 같은 변형의 bytecode를 돌린다.
//
// 인자: projectDirectory는 프로젝트 폴더(끝 구분자는 있어도 된다), projectName은 기술자 파일
// 이름(`.rocksproject` 앞), configuration은 빌드 구성 이름(Debug·Development·Release)이다.
// 오류: 빈 인자, ASCII 밖 이름·구성(C#의 소문자 규칙과 어긋나지 않게 받지 않는다)이면
// InvalidArgument, out이 할당하지 못하면 OutOfMemory. 실패하면 out을 비운다.
//
// 사용 예(Strata Tryout 시작):
//   StringBuilder<512> program(allocator);
//   if (auto made = SparksProgramFile(projectDirectory, projectName, configuration, program);
//       !made) { ... }
ROCKS_EDITORBACKEND_API Result<void> SparksProgramFile(StringView projectDirectory,
                                                       StringView projectName,
                                                       StringView configuration,
                                                       StringBuilderBase& out) noexcept;

} // namespace rocks::editor
