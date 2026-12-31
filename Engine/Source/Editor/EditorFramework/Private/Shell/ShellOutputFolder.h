#pragma once

#include <Core/Result.h>
#include <Core/Text/StringView.h>

namespace rocks::editor {

// 사람 없는 실행(self-test, 스냅샷)이 파일을 두는 자리다(현재 폴더 기준 — Docs/Design/RocksStrata
// 16.15절). 여러 self-test를 함께 돌리면 저마다 다른 폴더를 쓴다. 셸을 조립하기 전에 한 번 정하고
// 그 뒤에는 읽기만 한다. UI 스레드에서만 쓴다.
//
// 사용 예:
//   if (!SetShellOutputFolder("Saved/RocksStrata-2")) { … }
//   assets.Open(SelfTestProjectFolder());
inline constexpr StringView DefaultShellOutputFolder = "Saved/RocksStrata";

// 폴더를 정한다. 비면 DefaultShellOutputFolder다. 만들지는 않는다. 오류: 너무 길면
// InvalidArgument(앞의 자리가 남는다).
Result<void> SetShellOutputFolder(StringView folder) noexcept;

// 스냅샷과 캡처 파일의 자리다.
StringView ShellOutputFolder() noexcept;
// self-test 프로젝트의 자리다(23-AssetImport.ko.md STD58).
StringView SelfTestProjectFolder() noexcept;
StringView SelfTestContentFolder() noexcept;
// Projects와 홈 검사의 최근 목록 폴더와 없는 프로젝트의 자리다(self-test 프로젝트 안 — 실행마다
// 지워진다).
StringView SelfTestRecentFolder() noexcept;
StringView SelfTestMissingProjectFolder() noexcept;

} // namespace rocks::editor
