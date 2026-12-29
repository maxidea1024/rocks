#pragma once

#include "AnimationBlendEditsTestBench.h"

#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>
#include <Inspector/InspectorView.h>
#include <ToolElements/PropertyGrid/PropertyGrid.h>
#include <ToolElements/PropertyGrid/PropertyGridItem.h>
#include <ToolElements/PropertyGrid/PropertyGridSource.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/CheckBox.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <UiFramework/Controls/NumericEntryBox.h>
#include <UiFramework/Controls/SpinBox.h>
#include <UiFramework/Controls/TextComboBox.h>
#include <UiFramework/Text/TextLabel.h>

// 진짜 속성 화면의 행을 찾고 칸을 누르는 도우미다. 블렌드와 애니메이션 그래프의 Details 시험이 함께
// 쓴다.
namespace rocks::editor::inspector_rows_test_support {

using animation_blend_edits_test_support::ShowsAs;

// root 아래(자기 포함)의 number번째 T다. 없으면 null이다.
template <class T>
T* FindPart(ui::Element* root, uint32& number) noexcept {
    if (root == nullptr) {
        return nullptr;
    }

    if (T* const self = ui::ElementCast<T>(root); self != nullptr && number-- == 0) {
        return self;
    }

    for (usize index = 0; index < root->ChildCount(); ++index) {
        if (T* const found = FindPart<T>(root->ChildAt(index), number)) {
            return found;
        }
    }

    return nullptr;
}

template <class T>
T* Part(ui::Element* root, uint32 number = 0) noexcept {
    return FindPart<T>(root, number);
}

template <class T>
T* Part(const SharedPtr<ui::Element>& root, uint32 number = 0) noexcept {
    return FindPart<T>(root.Get(), number);
}

inline bool HasText(ui::Element* root, StringView text) noexcept {
    for (uint32 number = 0;; ++number) {
        ui::TextLabel* const label = Part<ui::TextLabel>(root, number);
        if (label == nullptr || ShowsAs(label->BoundText(), text)) {
            return label != nullptr;
        }
    }
}

inline bool TipShows(ui::Element* element, StringView text) noexcept {
    if (element == nullptr || !element->HasToolTip()) {
        return false;
    }

    auto tip = element->MakeToolTip();
    return tip && HasText(tip.Value().Get(), text);
}

// 화면처럼 부모가 꺼졌으면 자식도 꺼진 것이다.
inline bool IsUsable(const ui::Element& element) noexcept {
    for (const ui::Element* at = &element; at != nullptr; at = at->Parent()) {
        if (!at->IsEnabled()) {
            return false;
        }
    }

    return true;
}

// 화면처럼 부르는 동안 element를 쥔다. 누른 단추가 메뉴를 닫으면 그 단추도 사라진다.
inline bool Perform(ui::Element& element, ui::AccessibleAction action,
                    const ui::AccessibleArgument& argument) noexcept {
    const SharedPtr<ui::Element> held = element.Parent() != nullptr
                                            ? element.Parent()->FindChild(&element)
                                            : SharedPtr<ui::Element>();
    return IsUsable(element) && element.PerformAccessibleAction(action, argument);
}

// 꺼진 단추는 눌리지 않는다. 눌렀으면 참이다.
inline bool Press(ui::Button* button) noexcept {
    return button != nullptr && Perform(*button, ui::AccessibleAction::Invoke, {});
}

inline bool Press(ui::CheckBox* box) noexcept {
    return box != nullptr && Perform(*box, ui::AccessibleAction::Toggle, {});
}

// Enter로 확정한 것과 같다. 끌 수 없는 칸(노드의 핀 값)에는 글자로 넣는다.
inline bool Enter(ui::Element* root, double value, uint32 number = 0) noexcept {
    ui::NumericEntryBox* const box = Part<ui::NumericEntryBox>(root, number);
    if (box == nullptr) {
        return false;
    }

    if (box->Spin() != nullptr) {
        return Perform(*box->Spin(), ui::AccessibleAction::SetNumber, {.number = value});
    }

    char storage[64];
    FixedStringBuilder text{Span<char>(storage)};
    return box->TextBox() != nullptr && text.TryAppendFormat("{}", value) &&
           Perform(box->TextBox()->Editor(), ui::AccessibleAction::SetText, {.text = text.View()});
}

// 숫자 칸이 보이는 값이다. 빈 칸이면 비어 있다.
inline Optional<double> Number(ui::Element* root, uint32 number = 0) noexcept {
    const ui::NumericEntryBox* const box = Part<ui::NumericEntryBox>(root, number);
    return box != nullptr ? box->Value() : Optional<double>();
}

inline bool IsChecked(ui::Element* root) noexcept {
    const ui::CheckBox* const box = Part<ui::CheckBox>(root);
    return box != nullptr && box->GetState() == ui::CheckState::Checked;
}

// 보기의 행을 이름과 꼬리표로 찾는다. view를 만든 뒤에 쓴다.
//
// 사용 예:
//   const uint64 row = rows.Row("Axis Settings", "max");
//   const SharedPtr<ui::Element> cell = rows.Cell(row);
struct InspectorRows {
    explicit InspectorRows(Allocator& memory) noexcept : allocator(memory) {
    }

    ui::PropertyGridSource& Source() const noexcept {
        return view->Grid()->Source();
    }

    // parent 아래에서 persistId가 "/tag"로 끝나거나 tag인 항목이다. 깊이 우선이고 없으면 0이다.
    uint64 FindBelow(uint64 parent, StringView tag) const noexcept {
        for (uint32 index = 0; index < Source().ChildCount(parent); ++index) {
            const uint64 key = Source().ChildKey(parent, index);
            if (IsTagged(key, tag)) {
                return key;
            }

            if (const uint64 found = FindBelow(key, tag); found != 0) {
                return found;
            }
        }

        return 0;
    }

    bool IsTagged(uint64 key, StringView tag) const noexcept {
        ui::PropertyGridItem item;
        if (!Source().Describe(key, item) || item.persistId.ByteCount() < tag.ByteCount()) {
            return false;
        }

        const usize start = item.persistId.ByteCount() - tag.ByteCount();
        return item.persistId.SliceBytes(start, tag.ByteCount()) == tag &&
               (start == 0 || item.persistId.Data()[start - 1] == '/');
    }

    // 맨 위 묶음 name이다.
    uint64 Category(StringView name) const noexcept {
        for (uint32 index = 0; index < Source().RootCount(); ++index) {
            if (IsTagged(Source().RootKey(index), name)) {
                return Source().RootKey(index);
            }
        }

        return 0;
    }

    // name 묶음 아래의 tag 행이다. 묶음 안의 행은 "묶음/행"으로 찾는다.
    uint64 Row(StringView name, StringView tag) const noexcept {
        const uint64 category = Category(name);
        return category != 0 ? FindBelow(category, tag) : 0;
    }

    // 화면이 행을 묶을 때처럼 칸을 새로 만든다.
    SharedPtr<ui::Element> Cell(uint64 key) noexcept {
        ui::PropertyGridItem item;
        if (key == 0 || !Source().Describe(key, item)) {
            return {};
        }

        auto made = Source().MakeValueElement(item, allocator);
        return made ? made.Value() : SharedPtr<ui::Element>();
    }

    SharedPtr<ui::Element> WholeRow(uint64 key) noexcept {
        ui::PropertyGridItem item;
        if (key == 0 || !Source().Describe(key, item)) {
            return {};
        }

        auto made = Source().MakeWholeRowElement(item, allocator);
        return made ? made.Value() : SharedPtr<ui::Element>();
    }

    bool IsNamed(uint64 key, StringView text) const noexcept {
        ui::PropertyGridItem item;
        return key != 0 && Source().Describe(key, item) && ShowsAs(item.displayName.text, text);
    }

    // 되돌리기 화살표가 보이는지다.
    bool CanReset(uint64 key) const noexcept {
        ui::PropertyGridItem item;
        return key != 0 && Source().Describe(key, item) && item.customResetVisible;
    }

    Allocator& allocator;
    SharedPtr<InspectorView> view;
};

} // namespace rocks::editor::inspector_rows_test_support
