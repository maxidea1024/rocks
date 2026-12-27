#pragma once

#include <Core/Text/StringView.h>

#include <Platform/Win64/WindowsHeadersBegin.h>

#include <Windows.h>

#include <Platform/Win64/WindowsHeadersEnd.h>

// 지금 앞에 있는 창이 누구 것이고 사용자에게 보이는지다(Docs/Design/UiToolkit 19.2절 "창 모드").
// 배경 프로그램이 보이지 않는 창으로 앞 자리를 가져가기도 한다. 그때는 사용자가 옮겨 간 것이
// 아니므로 전체 화면 창을 내리지 않는다(DisplayFocus::Front::Hidden).
//
// 사용 예(Win64Window):
//   const Win64FrontWindow front = Win64FrontWindow::Current();
//   if (front.process != 0 && !front.IsSeen()) { /* 볼 창이 없는 프로그램이다 */ }
namespace rocks::platform {

struct Win64FrontWindow {
    // 앞에 있는 창이 없으면(OS가 바꾸는 중이거나 화면이 잠겼다) 둘 다 0이다.
    HWND window = nullptr;
    DWORD process = 0;

    static Win64FrontWindow Current() noexcept;

    // OS가 앞 창을 바꾸는 동안 잠깐 앞에 두는 창인지다(탐색기의 ForegroundStaging). 사용자가 옮긴
    // 곳은 이 다음에 앞에 나오는 창이다.
    bool IsTransition() const noexcept;

    // 앞 창이나 그 프로그램의 다른 창이 화면에 보이는지다. 최상위 창을 모두 훑으므로 앞 자리를
    // 잃은 동안에만 부른다.
    bool IsSeen() const noexcept;

    // 프로그램의 파일 이름과 창의 종류·크기를 로그에 남긴다. 읽지 못한 것은 비어 있다.
    void Report(StringView what) const noexcept;
};

} // namespace rocks::platform
