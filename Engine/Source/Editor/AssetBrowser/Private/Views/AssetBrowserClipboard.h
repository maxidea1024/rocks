#pragma once

#include <PlatformWindow/Clipboard.h>
#include <UiFramework/Application/Platform.h>

namespace rocks::editor {

// Asset Browser 글자 부품(검색 칸·이름 편집·대화상자)이 쓰는 클립보드다(OS 클립보드).
inline ui::Platform AssetBrowserClipboard() noexcept {
    return ui::Platform{.readClipboardText = &platform::ReadClipboardText,
                        .writeClipboardText = &platform::WriteClipboardText};
}

} // namespace rocks::editor
