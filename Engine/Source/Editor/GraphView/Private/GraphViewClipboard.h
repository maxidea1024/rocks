#pragma once

#include <PlatformWindow/Clipboard.h>
#include <UiFramework/Application/Platform.h>

namespace rocks::editor {

// 그래프 화면 글 칸(노드 생성 메뉴 검색 상자·핀 값 편집기)의 OS clipboard다(캔버스가 한 번 만들어
// 나눠 준다).
inline ui::Platform GraphViewClipboard() noexcept {
    return ui::Platform{.readClipboardText = &platform::ReadClipboardText,
                        .writeClipboardText = &platform::WriteClipboardText};
}

} // namespace rocks::editor
