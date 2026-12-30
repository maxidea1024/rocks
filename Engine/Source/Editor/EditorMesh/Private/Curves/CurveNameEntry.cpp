#include "CurveNameEntry.h"

#include "../EditorMeshLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Application/UiTimer.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::editor {

namespace curve_name_entry_file {

namespace {

constexpr float EntryWidth = 180.0f;

void WarnEntry(ErrorCode error) noexcept {
    Log::Warning(LogEditorMesh, "The box of a new curve name could not take the focus: {Error}",
                 ErrorCodeName(error));
}

} // namespace

} // namespace curve_name_entry_file

using namespace curve_name_entry_file;

CurveNameEntry::CurveNameEntry(Allocator& allocator) noexcept
    : Element(allocator), allocator_(allocator) {
}

CurveNameEntry::~CurveNameEntry() noexcept {
    if (box_) {
        box_->Editor().SetOnTextChanged({});
        box_->Editor().SetOnTextCommitted({});
    }
}

Result<void> CurveNameEntry::Initialize(Args&& args) noexcept {
    if (box_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!args.shaper || !args.check.IsBound() || !args.entered.IsBound()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto box = SharedPtr<ui::EditableTextBox>::TryMake(allocator_, allocator_, args.shaper,
                                                       args.platform, false);
    if (!box) {
        return Result<void>::Failure(box.Error());
    }

    auto ready = box.Value()->Initialize({}, ui::NormalFontSize);
    if (ready) {
        ready = TryAddChild(box.Value());
    }

    if (!ready) {
        return ready;
    }

    args_ = Move(args);
    box_ = Move(box.Value());
    box_->Editor().SetOnTextChanged(Delegate<void(StringView)>::CreateLambda(
        [this](StringView text) noexcept { (void)Check(text.TrimAscii()); }));
    box_->Editor().SetOnTextCommitted(Delegate<void(StringView, ui::TextCommitReason)>::CreateRaw(
        this, &CurveNameEntry::HandleCommitted));
    return Result<void>::Success();
}

bool CurveNameEntry::Check(StringView text) noexcept {
    const Text problem = text.IsEmpty() ? Text() : args_.check.Execute(text);
    if (auto shown = box_->SetError(problem); !shown) {
        Log::Warning(LogEditorMesh, "A curve name error could not be shown: {Error}",
                     ErrorCodeName(shown.Error()));
    }

    return problem.IsEmpty();
}

void CurveNameEntry::HandleCommitted(StringView text, ui::TextCommitReason reason) noexcept {
    if (reason != ui::TextCommitReason::Enter || !Check(text.TrimAscii())) {
        return;
    }

    // 받는 쪽이 메뉴를 닫으면 이 칸과 글이 없어진다. 부른 뒤에는 아무것도 만지지 않는다.
    const SharedPtr<ui::EditableTextBox> held = box_;
    const Delegate<void(StringView)> entered = Move(args_.entered);
    entered.ExecuteIfBound(text.TrimAscii());
}

ui::EditableTextBox* CurveNameEntry::Box() const noexcept {
    return box_.Get();
}

void CurveNameEntry::RequestFocus() noexcept {
    ui::Application* const app = ui::Application::Find(*this);
    if (focusRequested_ || app == nullptr) {
        return;
    }

    // 배치하는 동안에는 초점을 옮길 수 없으므로 다음 프레임에 옮긴다.
    focusRequested_ = true;
    auto timer = app->StartFrameTimer(
        box_, Delegate<void(double)>::CreateLambda([this](double) noexcept { FocusBox(); }));
    if (!timer) {
        WarnEntry(timer.Error());
        return;
    }

    focusTimer_ = Move(timer.Value());
}

void CurveNameEntry::FocusBox() noexcept {
    // 한 번만 돈다(Application이 실행 중인 타이머를 쥔다).
    focusTimer_.Reset();
    if (ui::Application* const app = ui::Application::Find(*this); app != nullptr) {
        if (auto focused = app->SetFocus(app->LastInputUser(), *box_); !focused) {
            WarnEntry(focused.Error());
        }
    }
}

Vec2 CurveNameEntry::ComputeDesiredSize(float) const noexcept {
    return box_ ? Vec2{EntryWidth, box_->GetDesiredSize().y} : Vec2{};
}

Result<void> CurveNameEntry::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!box_) {
        return Result<void>::Success();
    }

    RequestFocus();
    return box_->ArrangeIfNeeded(geometry.MakeChild(geometry.size, {1, 0, 0, 1, 0, 0}, {}, {}));
}

} // namespace rocks::editor
