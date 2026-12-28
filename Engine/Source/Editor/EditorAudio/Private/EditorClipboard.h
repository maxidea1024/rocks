#pragma once

#include <PlatformWindow/Clipboard.h>
#include <UiFramework/Application/Platform.h>

namespace rocks::editor {

// 글자 칸이 쓰는 운영체제 클립보드다. 이 모듈의 창이 함께 쓴다.
inline ui::Platform EditorClipboardPlatform() noexcept {
    return {.readClipboardText = &platform::ReadClipboardText,
            .writeClipboardText = &platform::WriteClipboardText};
}

} // namespace rocks::editor
