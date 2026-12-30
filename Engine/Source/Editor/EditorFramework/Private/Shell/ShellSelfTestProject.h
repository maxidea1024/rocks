#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>

namespace rocks::editor {

// self-test 프로젝트 자리다(현재 폴더 기준 — 스냅샷 Saved/RocksStrata와 같은 자리, Docs/Design/
// RocksStrata 23-AssetImport.ko.md STD58).
inline constexpr StringView SelfTestProjectDirectory = "Saved/RocksStrata/SelfTestProject";
// self-test 프로젝트 이름(기술자 SelfTestProject.rocksproject)이다.
inline constexpr StringView SelfTestProjectName = "SelfTestProject";
// Projects·홈 검사의 최근 목록 폴더와 없는 프로젝트 자리·이름이다(self-test 프로젝트 안 — 실행마다
// 지워진다).
inline constexpr StringView SelfTestRecentDirectory = "Saved/RocksStrata/SelfTestProject/Recent";
inline constexpr StringView SelfTestMissingProjectDirectory =
    "Saved/RocksStrata/SelfTestProject/MissingProject";
inline constexpr StringView SelfTestMissingProjectName = "MissingProject";

// 앞 실행의 self-test 프로젝트를 지우고 새로 만든다(STD58 — 최소 SelfTestProject.rocksproject와 빈
// Content). 만든 자리는 SelfTestProjectDirectory다. 실패마다 Error 로그를 남기고 그 오류(지우기·
// 디렉터리 만들기·파일 쓰기의 IO 오류, 할당 실패)를 돌려준다 — 호출자는 엔진 전용으로 물러나지
// 않는다.
//
// 사용 예:
//   if (!PrepareSelfTestProject(allocator)) { return ExitCode(ShellExit::ProjectOpenFailed); }
//   (void)assets.Open(SelfTestProjectDirectory);
Result<void> PrepareSelfTestProject(Allocator& allocator) noexcept;

} // namespace rocks::editor
