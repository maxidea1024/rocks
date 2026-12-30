#pragma once

// Sandbox 패드 설정이다(Docs/Design/UiToolkit/51-Ut5Completion/51.10-Ug6Design.ko.md UG6a 1항 —
// 게임 스레드 값: 설정 화면 SandboxPadSettingsScreen이 쓰고 pawn이 읽는다, 저장하지 않는다).
//
// 사용 예(pawn 시선 입력):
//   const double sign = PadSettings().invertLook ? -1.0 : 1.0;
namespace sandbox {

struct SandboxPadSettings {
    // 오른쪽 스틱 상하 시선을 뒤집는다(UE Lyra "Invert Vertical Axis").
    bool invertLook = false;
};

// 프로세스의 패드 설정이다(게임 스레드에서만 읽고 쓴다).
SandboxPadSettings& PadSettings() noexcept;

} // namespace sandbox
