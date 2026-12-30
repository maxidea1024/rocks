#pragma once

#include "ShellPixelChecks.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/StringView.h>

namespace rocks::ui {

class UiWindow;
class UiWindowSet;

} // namespace rocks::ui

namespace rocks::editor {

// 셸 self-test·스냅샷의 창 캡처 도우미다(Docs/Design/RocksStrata 16.14절 — 셸 self-test와 홈 창
// self-test 43.4.1절 8이 함께 쓴다). UI 스레드에서만 쓴다.

// 스냅샷·캡처 파일 자리다(현재 폴더 기준 — UiDemo Saved/UiDemo와 같은 자리).
inline constexpr StringView ShellSnapshotDirectory = "Saved/RocksStrata";
// 셸을 그리는 프레임 수다(배치·표면 기록이 자리 잡을 만큼).
inline constexpr uint32 ShellCheckFrames = 3;
// 캡처가 NotReady(아이콘 atlas가 비워졌거나 크기 조절이 아직 반영되지 않음)면 한 프레임 더 그리고
// 다시 찍는 횟수다.
inline constexpr uint32 MaxCaptureAttempts = 3;

// 캡처한 창이다(RGBA 위에서 아래, 4 byte/픽셀, sRGB).
struct ShellImage {
    explicit ShellImage(Allocator& allocator) noexcept : rgba(allocator) {
    }

    ShellImageView View() const noexcept {
        return {rgba.View(), width, height};
    }

    Array<uint8> rgba;
    uint32 width = 0;
    uint32 height = 0;
};

// 셸 프레임을 ShellCheckFrames번 돌려 미룬 일(창 빼기·다시 짓기·레이아웃)을 반영한다. 프레임이
// 실패하면 Error 로그와 거짓이다. 바뀐 것이 없어 다시 그린 창이 없어도 참이다 — 한 번도 그리지
// 않은 창은 CaptureShellWindow가 잡고, 조작 뒤 내용이 그려졌는지는 캡처의 픽셀 표본이 본다.
bool DrawShellFrames(ui::UiWindowSet& windows) noexcept;

// window를 image에 캡처한다. NotReady면 한 프레임 더 그리고 다시 찍는다(MaxCaptureAttempts까지).
// 실패는 Error 로그와 거짓이다.
bool CaptureShellWindow(ui::UiWindowSet& windows, ui::UiWindow& window, ShellImage& image) noexcept;

// 캡처를 ShellSnapshotDirectory/fileName에 PPM으로 쓴다(원자 교체 — 실패해도 이전 파일이 반쯤
// 잘린 채 남지 않는다). 실패는 Error 로그와 거짓이다.
bool WriteShellCapture(Allocator& allocator, const ShellImage& image, StringView fileName) noexcept;

} // namespace rocks::editor
