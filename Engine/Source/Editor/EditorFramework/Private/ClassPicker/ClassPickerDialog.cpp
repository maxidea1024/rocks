// 클래스 고르기 창(Docs/Design/RocksStrata 56.4절).
#include "ClassPickerList.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Math/Vector4.h>
#include <Core/Move.h>
#include <EditorFramework/ClassPicker/ClassPickerDialog.h>
#include <EditorFramework/EditorFrameworkLog.h>
#include <Localization/Loc.h>
#include <ToolElements/Dialogs/CustomDialog.h>
#include <ToolElements/Dialogs/CustomDialogButton.h>
#include <ToolElements/Dialogs/CustomDialogButtonRole.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/SearchBox.h>
#include <UiFramework/Layout/SizeBox.h>
#include <UiFramework/Text/CommonText.h>

namespace rocks::editor {

namespace {

constexpr TextLiteral ClassPickerSelectText = Loc("EditorFramework.ClassPicker.Select", "Select");

// 단추의 차례다.
constexpr int32 ClassPickerSelectButton = 0;

// UE SClassPickerDialog의 폭과 목록의 높이 상한이다.
constexpr float ClassPickerWidth = 610.0f;
constexpr float ClassPickerHeight = 320.0f;

} // namespace

ClassPickerDialog::ClassPickerDialog(Allocator& allocator, SharedPtr<ui::TextShaper> shaper,
                                     ui::Platform platform) noexcept
    : allocator_(allocator), shaper_(Move(shaper)), platform_(platform) {
}

ClassPickerDialog::~ClassPickerDialog() = default;

Result<void> ClassPickerDialog::Open(const ui::Element& from, TypeRegistry& types, Args&& args,
                                     PickedCallback&& picked) noexcept {
    if (list_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!picked.IsBound()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Array<ClassChoice> choices(allocator_);
    if (auto collected = CollectClassChoices(types, args.base, args.filter, choices); !collected) {
        return collected;
    }

    auto content = MakeContent(Move(choices));
    if (!content) {
        return Result<void>::Failure(content.Error());
    }

    if (auto made = MakeDialog(Move(args.title), content.Value()); !made) {
        return made;
    }

    picked_ = Move(picked);
    const auto closed = [self = SharedFromThis()](int32 pressed) noexcept {
        self->Closed(pressed);
    };
    auto shown = dialog_->Show(from, ui::CustomDialog::ClosedCallback::CreateLambda(closed));
    if (!shown) {
        picked_ = {};
        return shown;
    }

    FocusSearch();
    return Result<void>::Success();
}

Result<SharedPtr<ui::Element>>
ClassPickerDialog::MakeContent(Array<ClassChoice>&& choices) noexcept {
    using Made = Result<SharedPtr<ui::Element>>;
    auto list = SharedPtr<ClassPickerList>::TryMake(allocator_, allocator_, shaper_, platform_);
    auto box = SharedPtr<ui::SizeBox>::TryMake(allocator_, allocator_);
    if (!list || !box) {
        return Made::Failure(ErrorCode::OutOfMemory);
    }

    // 닫힌 창의 내용은 다음 프레임까지 산다. 그동안 이 객체가 먼저 없어질 수 있다.
    ClassPickerList::Calls calls;
    calls.changed = Delegate<void()>::CreateLambda([weak = WeakFromThis()]() noexcept {
        if (const SharedPtr<ClassPickerDialog> self = weak.Lock()) {
            self->SelectionChanged();
        }
    });
    calls.picked = Delegate<void()>::CreateLambda([weak = WeakFromThis()]() noexcept {
        if (const SharedPtr<ClassPickerDialog> self = weak.Lock()) {
            self->Confirm();
        }
    });
    auto ready = list.Value()->Initialize(Move(choices), Move(calls));
    if (ready) {
        ready = box.Value()->SetWidthOverride(ClassPickerWidth);
    }

    if (ready) {
        ready = box.Value()->SetHeightOverride(ClassPickerHeight);
    }

    if (ready) {
        ready = box.Value()->TryAddChild(list.Value());
    }

    if (!ready) {
        return Made::Failure(ready.Error());
    }

    list_ = list.Value();
    return Made::Success(box.Value());
}

Result<void> ClassPickerDialog::MakeDialog(Text&& title,
                                           const SharedPtr<ui::Element>& content) noexcept {
    auto dialog = SharedPtr<ui::CustomDialog>::TryMake(allocator_, allocator_, shaper_);
    if (!dialog) {
        return Result<void>::Failure(dialog.Error());
    }

    ui::CustomDialogButton buttons[] = {
        {.text = Text(ClassPickerSelectText),
         .role = ui::CustomDialogButtonRole::Confirm,
         .primary = true,
         .enabled = false},
        {.text = Text(ui::CommonText::Cancel), .role = ui::CustomDialogButtonRole::Cancel}};
    // 목록이 스스로 스크롤한다.
    auto made = dialog.Value()->Initialize({.title = Move(title),
                                            .content = content,
                                            .buttons = buttons,
                                            .useScrollBox = false,
                                            .uniformButtons = true});
    if (made) {
        dialog_ = dialog.Value();
    }

    return made;
}

void ClassPickerDialog::FocusSearch() noexcept {
    ui::SearchBox* search = list_->Search();
    ui::Application* app = ui::Application::Find(*search);
    if (app == nullptr) {
        return;
    }

    if (auto focused = app->SetFocus(0, *search); !focused) {
        Log::Warning(LogEditorFramework, "The class search box could not take the focus: {Error}",
                     ErrorCodeName(focused.Error()));
    }
}

void ClassPickerDialog::SelectionChanged() noexcept {
    if (!dialog_) {
        return;
    }

    if (auto set = dialog_->SetButtonEnabled(ClassPickerSelectButton, list_->Selected() != nullptr);
        !set) {
        Log::Warning(LogEditorFramework, "The Select button could not be changed: {Error}",
                     ErrorCodeName(set.Error()));
    }
}

void ClassPickerDialog::Confirm() noexcept {
    // 닫힌 창에 늦게 온 입력이면 NotReady다. 할 일이 없다.
    if (dialog_ && dialog_->IsOpen()) {
        (void)dialog_->PressButton(ClassPickerSelectButton);
    }
}

void ClassPickerDialog::Closed(int32 pressed) noexcept {
    // 부르는 동안 이 객체가 다시 쓰이지 않게 먼저 옮긴다.
    const PickedCallback picked = Move(picked_);
    const ClassChoice* selected = list_->Selected();
    if (pressed == ClassPickerSelectButton && selected != nullptr) {
        picked.ExecuteIfBound(selected->type);
    }
}

ui::CustomDialog* ClassPickerDialog::Dialog() const noexcept {
    return dialog_.Get();
}

ClassPickerList* ClassPickerDialog::List() const noexcept {
    return list_.Get();
}

} // namespace rocks::editor
