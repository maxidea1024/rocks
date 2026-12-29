#include "SkeletonBlendHeader.h"

#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Localization/Loc.h>
#include <ToolElements/Controls/InlineEditableText.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::editor {

namespace skeleton_blend_header_file {

namespace {

constexpr TextLiteral NoProfileText = Loc("SkeletonTree.BlendProfile.None", "NoBlend");
constexpr TextLiteral NameHint = Loc("SkeletonTree.BlendProfile.NameHint", "Profile Name");

} // namespace

} // namespace skeleton_blend_header_file

using namespace skeleton_blend_header_file;

SkeletonBlendHeader::SkeletonBlendHeader(Allocator& allocator) noexcept
    : Element(allocator), allocator_(allocator) {
}

SkeletonBlendHeader::~SkeletonBlendHeader() noexcept {
    Cancel();
}

Result<void> SkeletonBlendHeader::Initialize(Args&& args) noexcept {
    if (editor_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!args.shaper || !args.onVerify.IsBound() || !args.onCommitted.IsBound()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    args_ = Move(args);
    auto empty = SharedPtr<ui::TextLabel>::TryMake(allocator_, allocator_);
    auto editor = SharedPtr<ui::InlineEditableText>::TryMake(allocator_, allocator_, args_.shaper,
                                                             args_.platform);
    if (!empty || !editor) {
        return Result<void>::Failure(!empty ? empty.Error() : editor.Error());
    }

    auto ready =
        ui::BindPlainLabel(*empty.Value(), args_.shaper, Text(NoProfileText), ui::NormalFontSize);
    if (ready) {
        ready = editor.Value()->Initialize(
            {.hint = Text(NameHint),
             .fontSize = ui::NormalFontSize,
             .readOnly = true,
             .onVerifyTextChanged = Delegate<bool(StringView, Text&)>::CreateLambda(
                 [this](StringView text, Text& error) noexcept {
                     return args_.onVerify.Execute(text, error);
                 }),
             .onTextCommitted = Delegate<void(StringView, ui::TextCommitReason)>::CreateLambda(
                 [this](StringView text, ui::TextCommitReason) noexcept {
                     // 취소는 원래 글로 온다.
                     if (text != editor_->GetText()) {
                         args_.onCommitted.Execute(text);
                     }
                 }),
             .onEnterEditingMode =
                 Delegate<void()>::CreateLambda([this]() noexcept { SyncParts(true); }),
             .onExitEditingMode =
                 Delegate<void()>::CreateLambda([this]() noexcept { SyncParts(false); })});
    }

    // 열이 좁으면 긴 이름을 줄여 보인다. 전체 이름은 열 메뉴에 있다.
    if (ready) {
        ready = ui::EnableEllipsis(*empty.Value(), allocator_, args_.shaper, ui::NormalFontSize);
    }

    if (ready) {
        ready = ui::EnableEllipsis(*editor.Value()->Label(), allocator_, args_.shaper,
                                   ui::NormalFontSize);
    }

    if (ready) {
        ready = TryAddChild(empty.Value());
    }

    if (ready) {
        ready = TryAddChild(editor.Value());
    }

    if (!ready) {
        return ready;
    }

    empty_ = Move(empty.Value());
    editor_ = Move(editor.Value());
    editor_->SetClipping(ui::ElementClipping::OnDemand);
    SyncParts(false);
    return Result<void>::Success();
}

Result<void> SkeletonBlendHeader::Show(StringView name, bool editable) noexcept {
    if (!editor_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    Cancel();
    auto shown = editor_->SetText(name);
    editor_->SetReadOnly(!editable);
    SyncParts(false);
    return shown;
}

void SkeletonBlendHeader::Cancel() noexcept {
    if (editor_) {
        editor_->CancelPendingEnter();
        editor_->CancelEditMode();
    }
}

bool SkeletonBlendHeader::IsEditing() const noexcept {
    return editor_ && editor_->IsInEditMode();
}

void SkeletonBlendHeader::SyncParts(bool editing) noexcept {
    const bool named = editing || !editor_->GetText().IsEmpty();
    editor_->SetVisibility(named ? ui::Visibility::Visible : ui::Visibility::Collapsed);
    empty_->SetVisibility(named ? ui::Visibility::Collapsed : ui::Visibility::HitTestInvisible);
    InvalidateLayout();
}

ui::InlineEditableText* SkeletonBlendHeader::Editor() const noexcept {
    return editor_.Get();
}

ui::TextLabel* SkeletonBlendHeader::EmptyLabel() const noexcept {
    return empty_.Get();
}

Vec2 SkeletonBlendHeader::ComputeDesiredSize(float) const noexcept {
    if (!editor_) {
        return {};
    }

    return editor_->GetVisibility() == ui::Visibility::Collapsed ? empty_->GetDesiredSize()
                                                                 : editor_->GetDesiredSize();
}

Result<void> SkeletonBlendHeader::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!editor_) {
        return Result<void>::Success();
    }

    ui::Element& shown = editor_->GetVisibility() == ui::Visibility::Collapsed
                             ? static_cast<ui::Element&>(*empty_)
                             : static_cast<ui::Element&>(*editor_);
    const float height = math::Min(shown.GetDesiredSize().y, geometry.size.y);
    return shown.ArrangeIfNeeded(geometry.MakeChild(
        {geometry.size.x, height}, {1, 0, 0, 1, 0, (geometry.size.y - height) * 0.5f}, {}, {}));
}

} // namespace rocks::editor
