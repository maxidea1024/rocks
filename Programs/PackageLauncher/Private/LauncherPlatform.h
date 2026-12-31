#pragma once

#include <Core/Text/StringView.h>

// 이 실행 파일이 직접 부르는 Windows 기능이다(Docs/Design/PackageLauncher.ko.md 3절). 문자열은 모두
// UTF-8이고 부르는 동안만 읽는다.
namespace rocks::launcher {

// 경로의 UTF-16 길이(NUL 제외)다. 바꿀 수 없으면 0이다.
usize WidePathUnits(StringView path) noexcept;

// 이 실행 파일이 이미 돌고 있는지 보고, 아니면 돌고 있다고 표시한다. 표시는 프로세스가 끝날 때
// 사라진다. 같은 파일인지는 볼륨 번호와 파일 번호로 가른다. 가를 수 없으면 false다.
bool IsAlreadyRunning(StringView executablePath) noexcept;

// 띄운 게임의 프로세스 번호를 두 번째 실행이 찾을 수 있게 적고, 게임이 앞으로 나올 수 있게 한다.
void AnnounceGame(uint32 processId) noexcept;

// 먼저 돌던 실행이 띄운 게임의 창을 앞으로 가져온다. IsAlreadyRunning이 true를 준 뒤에만 부른다.
// 창이 아직 없으면 false다.
bool ShowRunningGame() noexcept;

// 앞 로그를 previousPath로 옮기고 path를 새로 열어 이 프로세스의 표준 출력으로 건다. 자식이 그것을
// 물려받는다. 옮길 수 없으면 앞 로그 뒤에 이어 쓴다. 열 수 없으면 false이고 표준 출력은 그대로다.
bool RedirectOutput(StringView path, StringView previousPath) noexcept;

// 알림 상자를 띄우고 닫힐 때까지 기다린다.
void ShowNotice(StringView title, StringView text) noexcept;

} // namespace rocks::launcher
