#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>

namespace rocks::editor {

// self-test 프로젝트 이름(기술자 SelfTestProject.rocksproject)이다.
inline constexpr StringView SelfTestProjectName = "SelfTestProject";
// SelfTestMissingProjectFolder()의 프로젝트 이름이다.
inline constexpr StringView SelfTestMissingProjectName = "MissingProject";

// 앞 실행의 self-test 프로젝트를 지우고 새로 만든다(STD58 — 최소 SelfTestProject.rocksproject와 빈
// Content). 만든 자리는 SelfTestProjectFolder()(ShellOutputFolder.h)다. 실패마다 Error 로그를
// 남기고 그 오류(지우기· 디렉터리 만들기·파일 쓰기의 IO 오류, 할당 실패)를 돌려준다 — 호출자는 엔진
// 전용으로 물러나지 않는다.
//
// 사용 예:
//   if (!PrepareSelfTestProject(allocator)) { return ExitCode(ShellExit::ProjectOpenFailed); }
//   (void)assets.Open(SelfTestProjectFolder());
Result<void> PrepareSelfTestProject(Allocator& allocator) noexcept;

} // namespace rocks::editor
