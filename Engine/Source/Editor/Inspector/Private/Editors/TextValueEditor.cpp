#include "DefaultValueEditors.h"
#include "InspectorTextOptions.h"

#include <ToolElements/PropertyGrid/PropertyGridItem.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <UiFramework/Controls/TextCommitReason.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Popups/TextToolTip.h>

// Text 값 칸이다(Docs/Design/Localization 6.4절 "LZ5c1 구현 규칙" — UE
// STextPropertyEditableTextBox: 원문 글자 상자 + 고급 메뉴 단추).
namespace rocks::editor {

namespace {

// Text 칸 줄의 자식 순서다(글자 상자, 메뉴 단추 — 지어진 뒤 바뀌지 않는다).
constexpr usize TextBoxChild = 0;
constexpr usize TextOptionsChild = 1;

// 칸이 함께 쥐는 상태다. shown은 상자에 마지막으로 보인 원문이다 — 그대로 초점을 잃으면 쓰지
// 않는다(다른 대상 값을 빈 글자로 덮지 않는다 — 글자 상자 칸과 같다).
struct TextCellEdit {
    TextCellEdit(Allocator& allocator, SharedPtr<InspectorTextMenu> state) noexcept
        : menu(Move(state)), shown(allocator) {
    }

    SharedPtr<InspectorTextMenu> menu;
    String shown;
    WeakPtr<ui::EditableTextBox> box;
    WeakPtr<InspectorTextOptions> options;
    SharedPtr<ui::TextShaper> shaper;
    Allocator* allocator = nullptr;

    // 상자 글자·힌트·읽기 전용·툴팁·오류 표시를 지금 상태로 맞춘다.
    Result<void> Show(ui::EditableTextBox& target) noexcept {
        if (auto assigned = shown.TryAssign(menu->Source()); !assigned) {
            return assigned;
        }

        auto set = target.Editor().SetText(shown.View());
        if (set) {
            set = target.Editor().SetHintText(
                menu->IsUndetermined() ? Text(InspectorMultipleValuesText) : Text{});
        }

        if (set) {
            target.Editor().SetReadOnly(!menu->CanEditSource());
            set = target.SetError(menu->Error());
        }

        if (set) {
            auto tip = menu->ToolTip();
            set = tip ? ui::SetTextToolTip(target, *allocator, shaper, tip.Value())
                      : Result<void>::Failure(tip.Error());
        }

        return set;
    }

    // 동작(확정·메뉴) 뒤 상자·단추를 맞춘다. 오류가 있으면 상자는 오류만 보이고 입력한 글자를
    // 그대로 둔다(고칠 수 있게 — UE SetTextError). 없으면 다시 읽은 값으로 다시 보인다(초점이
    // 남은 상자는 원본의 다시 보이기가 넘긴다).
    void Changed() noexcept {
        if (const SharedPtr<ui::EditableTextBox> target = box.Lock()) {
            auto set = menu->Error().IsValid() ? target->SetError(menu->Error()) : Show(*target);
            if (!set) {
                WarnHandleError(menu->Handle(), "show the new value of", set.Error());
            }
        }

        if (const SharedPtr<InspectorTextOptions> button = options.Lock()) {
            if (auto set = button->Refresh(); !set) {
                WarnHandleError(menu->Handle(), "show the text settings of", set.Error());
            }
        }
    }

    void Committed(StringView text, ui::TextCommitReason reason) noexcept {
        // Esc(되돌림)와 처음 글자 그대로 잃은 초점은 쓰지 않는다.
        if (reason == ui::TextCommitReason::Cleared ||
            (reason == ui::TextCommitReason::FocusLost && text == shown.View())) {
            return;
        }

        // 서식 오류·거부는 Changed가 상자에 보인다(InvalidArgument는 서식 오류 — 이미 보였다).
        if (auto set = menu->Commit(text); !set && set.Error() != ErrorCode::InvalidArgument) {
            WarnHandleError(menu->Handle(), "edit", set.Error());
        }
    }
};

} // namespace

Result<InspectorValueCell> MakeTextValue(const InspectorValueArgs& args) noexcept {
    if (args.handle.Type().kind != ValueKind::Text) {
        return Result<InspectorValueCell>::Failure(ErrorCode::TypeMismatch);
    }

    auto state = SharedPtr<InspectorTextMenu>::TryMake(args.allocator, args.allocator, args.handle,
                                                       args.item.readOnly);
    if (!state) {
        return Result<InspectorValueCell>::Failure(state.Error());
    }

    // 읽지 못한 행은 모든 동작이 꺼진 빈 칸이다(다시 보이기가 다시 읽는다).
    if (auto read = state.Value()->Refresh(); !read) {
        WarnHandleError(args.handle, "read", read.Error());
    }

    auto edit = SharedPtr<TextCellEdit>::TryMake(args.allocator, args.allocator, state.Value());
    auto box = SharedPtr<ui::EditableTextBox>::TryMake(args.allocator, args.allocator,
                                                       args.ui.shaper, args.ui.platform, false);
    auto row = SharedPtr<ui::HorizontalStack>::TryMake(args.allocator, args.allocator);
    auto options = SharedPtr<InspectorTextOptions>::TryMake(args.allocator, args.allocator,
                                                            state.Value(), args.ui.shaper,
                                                            args.ui.platform, args.ui.fontSize);
    if (!edit || !box || !row || !options) {
        return Result<InspectorValueCell>::Failure(ErrorCode::OutOfMemory);
    }

    const SharedPtr<TextCellEdit> shared = edit.Value();
    shared->allocator = &args.allocator;
    shared->box = WeakPtr<ui::EditableTextBox>(box.Value());
    shared->options = WeakPtr<InspectorTextOptions>(options.Value());
    shared->shaper = args.ui.shaper;
    // 상태는 칸을 약하게 가리킨다(칸이 상태를 쥔다 — 순환 금지).
    const WeakPtr<TextCellEdit> weakEdit(shared);
    state.Value()->SetOnChanged(Delegate<void()>::CreateLambda([weakEdit]() noexcept {
        if (const SharedPtr<TextCellEdit> edit = weakEdit.Lock()) {
            edit->Changed();
        }
    }));
    auto built = box.Value()->Initialize({}, args.ui.fontSize);
    if (built) {
        built = shared->Show(*box.Value());
    }

    if (built) {
        built = options.Value()->Initialize();
    }

    if (!built) {
        return Result<InspectorValueCell>::Failure(built.Error());
    }

    box.Value()->Editor().SetOnTextCommitted(
        Delegate<void(StringView, ui::TextCommitReason)>::CreateLambda(
            [shared](StringView text, ui::TextCommitReason reason) noexcept {
                shared->Committed(text, reason);
            }));
    ui::HorizontalStack& line = *row.Value();
    built = line.TryAddChild(box.Value());
    if (built) {
        built = line.SetSlotLayout(*box.Value(), ui::StackSlot{.rule = ui::StackSizeRule::Fill});
    }

    if (built) {
        built = line.TryAddChild(options.Value());
    }

    if (built) {
        built = line.SetSlotBefore(*options.Value(), InspectorValueButtonGap);
    }

    if (!built) {
        return Result<InspectorValueCell>::Failure(built.Error());
    }

    // 다시 보이기는 행 읽기 전용 여부와 대상 값을 다시 읽고 상자·단추를 맞춘다(오류 표시는
    // 지운다). 읽지 못하면 동작이 꺼진 빈 칸을 보이고 그 오류를 돌려준다.
    const auto sync = [shared](ui::Element& element, const InspectorValueArgs& args) noexcept {
        auto* shown = ui::ElementCast<ui::HorizontalStack>(&element);
        if (shown == nullptr || shown->ChildCount() <= TextOptionsChild) {
            return Result<void>::Failure(ErrorCode::TypeMismatch);
        }

        auto* target = ui::ElementCast<ui::EditableTextBox>(shown->ChildAt(TextBoxChild));
        auto* button = ui::ElementCast<InspectorTextOptions>(shown->ChildAt(TextOptionsChild));
        if (target == nullptr || button == nullptr) {
            return Result<void>::Failure(ErrorCode::TypeMismatch);
        }

        shared->menu->SetReadOnly(args.item.readOnly);
        Result<void> read = shared->menu->Refresh();
        if (auto showed = shared->Show(*target); !showed) {
            return showed;
        }

        if (auto refreshed = button->Refresh(); !refreshed) {
            return refreshed;
        }

        return read;
    };
    return Result<InspectorValueCell>::Success(
        InspectorValueCell{.element = row.Value(), .sync = InspectorValueSync::CreateLambda(sync)});
}

} // namespace rocks::editor
