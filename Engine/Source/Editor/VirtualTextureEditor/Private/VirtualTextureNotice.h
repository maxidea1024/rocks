#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Localization/Text.h>

namespace rocks::editor {

class EditorNotifications;

// 버튼이 하지 못한 일을 편집기의 알림 하나로 띄우고 같은 글을 Warning 로그로 남긴다
// (Docs/Design/VirtualTexture 9.1.1절). hasLogDetails면 로그를 여는 링크를 단다. 로그에 더 자세한
// 줄이 있을 때 쓴다. message가 무효면 아무것도 하지 않는다.
//
// 스레드: UI 스레드 전용이다.
void ShowVirtualTextureNotice(EditorNotifications& notifications, Text&& message,
                              bool hasLogDetails) noexcept;

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
