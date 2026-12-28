#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Text/StringView.h>
#include <Localization/Text.h>

namespace rocks::editor {

class EditorNotifications;
struct ButtonPressResult;

// 실패하거나 거부된 버튼 누르기를 알린다(Docs/Design/ScriptRuntime/55-EI13.ko.md b3-D7): Warning
// 로그를 남기고, notifications가 있으면 셸 알림도 띄운다. label은 보이는 버튼 글, title은 로그에
// 적는 원문이다. 알림을 만들지 못해도 로그는 남는다.
void NotifyFailedButton(Allocator& allocator, EditorNotifications* notifications, const Text& label,
                        StringView title, const ButtonPressResult& pressed) noexcept;

} // namespace rocks::editor
