#pragma once

#include <Core/Delegate.h>
#include <Localization/Text.h>
#include <ToolElements/Dialogs/CustomDialogButtonRole.h>

namespace rocks::ui {

// 단추 없이(창 X·Escape·Close) 닫힌 대화상자의 결과다(UE INDEX_NONE — Docs/Design/UiToolkit 41.3절
// a3b).
inline constexpr int32 CustomDialogClosed = -1;

// 대화상자 단추 하나다(UE SCustomDialog::FButton — Docs/Design/UiToolkit 41.3절 a3b).
//
// 사용 예:
//   CustomDialogButton buttons[] = {
//       {.text = Loc("Asset.Save", "Save"), .role = CustomDialogButtonRole::Confirm,
//        .primary = true},
//       {.text = Loc("Asset.Cancel", "Cancel"), .role = CustomDialogButtonRole::Cancel}};
struct CustomDialogButton {
    Text text{};
    // 비면 툴팁이 없다.
    Text toolTip{};
    // 누르면 부른다(autoClose면 창을 닫은 뒤 — UE OnHotkeyPressed 순서).
    Delegate<void()> onClicked{};
    CustomDialogButtonRole role = CustomDialogButtonRole::Custom;
    // 강조 단추다(UE SetPrimary — PrimaryButtonStyle).
    bool primary = false;
    // 열 때 초점을 받는다(UE SetFocus — 여럿이면 마지막).
    bool focus = false;
    bool enabled = true;
};

} // namespace rocks::ui
