#pragma once

#include <Core/Containers/Array.h>
#include <Core/Text/StringView.h>
#include <UiCore/Element.h>
#include <UiFramework/Menus/MenuHeading.h>
#include <UiFramework/Menus/MenuRow.h>
#include <UiFramework/Text/TextLabel.h>

// self-check가 열린 메뉴에서 그린 항목을 찾는 도우미다(Docs/Design/RocksStrata 36장 36.4절 —
// 끌어 놓기 메뉴 검사·기본 조작 검사가 같이 쓴다).
namespace rocks::editor {

// self-check가 본 메뉴 항목이다(행이면 그 행과 글, 머리면 첫 글자 레이블 글 — row는 null).
struct AssetBrowserMenuProbeItem {
    StringView text;
    ui::MenuRow* row = nullptr;
    bool heading = false;
};

// root 아래 첫 글자 레이블의 글이다(없으면 빈 글).
inline StringView AssetBrowserMenuProbeFirstText(ui::Element* root) noexcept {
    if (root == nullptr) {
        return {};
    }

    if (auto* label = ui::ElementCast<ui::TextLabel>(root); label != nullptr) {
        return label->GetText();
    }

    for (usize i = 0; i < root->ChildCount(); ++i) {
        if (const StringView text = AssetBrowserMenuProbeFirstText(root->ChildAt(i));
            !text.IsEmpty()) {
            return text;
        }
    }

    return {};
}

// root 아래 메뉴 행·머리를 그린 차례(깊이 우선)로 모은다. 행 안으로는 들어가지 않는다. 할당
// 실패면 거짓이다.
inline bool CollectAssetBrowserMenuProbe(ui::Element* root,
                                         Array<AssetBrowserMenuProbeItem>& out) noexcept {
    if (root == nullptr) {
        return true;
    }

    if (auto* row = ui::ElementCast<ui::MenuRow>(root); row != nullptr) {
        return static_cast<bool>(out.TryPushBack({.text = row->LabelText(), .row = row}));
    }

    if (auto* heading = ui::ElementCast<ui::MenuHeading>(root); heading != nullptr) {
        return static_cast<bool>(out.TryPushBack(
            {.text = AssetBrowserMenuProbeFirstText(heading), .row = nullptr, .heading = true}));
    }

    for (usize i = 0; i < root->ChildCount(); ++i) {
        if (!CollectAssetBrowserMenuProbe(root->ChildAt(i), out)) {
            return false;
        }
    }

    return true;
}

} // namespace rocks::editor
