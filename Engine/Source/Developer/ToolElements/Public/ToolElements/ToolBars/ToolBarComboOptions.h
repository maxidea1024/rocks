#pragma once

#include <Core/Delegate.h>
#include <Localization/Text.h>
#include <UiCore/VectorImageKey.h>

namespace rocks::ui {

// 툴바 콤보의 모양이다(ToolBarBuilder::AddComboButton·AddSplitComboButton — Docs/Design/UiToolkit
// 32.4절). live로 시작하는 것과 isVisible은 툴바를 다시 짓지 않고 프레임마다 묻는다. 모두 비워도
// 된다.
struct ToolBarComboOptions {
    // 칸 글자다(liveLabel이 있으면 처음 글 — 비면 짓는 때 liveLabel에 묻는다).
    Text label{};
    // 칸 글자가 없거나 값일 때 넘침 메뉴와 낭독기에 보일 이름이다.
    Text menuLabel{};
    VectorImageKey icon{};
    Text toolTip{};
    Delegate<Text()> liveLabel{};
    Delegate<VectorImageKey()> liveIcon{};
    // 툴팁을 열 때의 상태 글이다(빈 Text면 toolTip).
    Delegate<Text()> describe{};
    Delegate<bool()> canExecute{};
    // 거짓인 동안 칸이 없고 넘침 메뉴에도 없다.
    Delegate<bool()> isVisible{};
};

} // namespace rocks::ui
