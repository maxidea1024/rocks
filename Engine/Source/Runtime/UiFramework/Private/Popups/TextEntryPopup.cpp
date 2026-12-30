#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <UiCore/PaintList.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/UiHostServices.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <UiFramework/Popups/TextEntryPopup.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogTextEntryPopup{"UiFramework.TextEntryPopup"};

} // namespace

TextEntryPopup::TextEntryPopup(Allocator& allocator, SharedPtr<TextShaper> shaper,
                               Platform platform) noexcept
    : Element(allocator), allocator_(allocator), shaper_(Move(shaper)), platform_(platform),
      style_(DefaultMenuStyle()) {
}

TextEntryPopup::~TextEntryPopup() noexcept = default;

Result<void> TextEntryPopup::Initialize(Args&& args) noexcept {
    if (initialized_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!shaper_ || !math::IsFinite(args.fontSize) || args.fontSize <= 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto label = SharedPtr<TextLabel>::TryMake(allocator_, allocator_);
    auto box =
        SharedPtr<EditableTextBox>::TryMake(allocator_, allocator_, shaper_, platform_, false);
    if (!label || !box) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    auto ready = BindPlainLabel(*label.Value(), shaper_, BlankIfEmpty(args.label), args.fontSize);
    if (ready) {
        ready = box.Value()->Initialize(args.text, args.fontSize);
    }

    if (ready && !args.hint.IsEmpty()) {
        ready = box.Value()->Editor().SetHintText(args.hint);
    }

    if (ready) {
        ready = TryAddChild(label.Value());
    }

    if (ready) {
        ready = TryAddChild(box.Value());
    }

    if (!ready) {
        return ready;
    }

    label_ = label.Value();
    box_ = box.Value();
    verify_ = Move(args.verify);
    committed_ = Move(args.onCommitted);
    EditableText& editor = box_->Editor();
    // 첫 Esc가 메뉴 층으로 가 바로 취소되게 되돌리기를 끈다(UE SEditableTextBox 기본과 같다).
    editor.SetRevertTextOnEscape(false);
    editor.SetOnTextCommitted(Delegate<void(StringView, TextCommitReason)>::CreateLambda(
        [this](StringView text, TextCommitReason reason) noexcept {
            HandleCommitted(text, reason == TextCommitReason::Enter);
        }));
    // 글자를 고치면 검사를 다시 한다(UE OnVerifyTextChanged — 오류가 바로 사라지거나 생긴다).
    editor.SetOnTextChanged(
        Delegate<void(StringView)>::CreateLambda([this](StringView text) noexcept {
            ShowError(verify_.IsBound() ? verify_.Execute(text) : Text());
        }));
    initialized_ = true;
    InvalidateLayout();
    return Result<void>::Success();
}

EditableTextBox* TextEntryPopup::Box() const noexcept {
    return box_.Get();
}

const Text& TextEntryPopup::ErrorText() const noexcept {
    return error_;
}

void TextEntryPopup::HandleCommitted(StringView text, bool enter) noexcept {
    if (!enter) {
        return;
    }

    Text problem = verify_.IsBound() ? verify_.Execute(text) : Text();
    const bool rejected = !problem.IsEmpty();
    ShowError(Move(problem));
    if (rejected) {
        return;
    }

    // 확정 콜백이 anchor를 닫아 이 팝업을 놓아도 함수가 끝날 때까지 살려 둔다.
    const SharedPtr<Element> keep = Parent() ? Parent()->FindChild(this) : SharedPtr<Element>{};
    committed_.ExecuteIfBound(text);
}

void TextEntryPopup::ShowError(Text message) noexcept {
    // 같은 문구(둘 다 없음이거나 Text::IsIdentical)면 상자를 건드리지 않는다. 빈 Text는 지우기다.
    if (!box_ || (message.IsEmpty() && error_.IsEmpty()) || message.IsIdentical(error_)) {
        return;
    }

    // 상자가 받아들였을 때만 바꾼다 — 실패하면 다음에 같은 문구로 다시 시도한다.
    if (auto shown = box_->SetError(message); !shown) {
        Log::Warning(LogTextEntryPopup, "The text entry error could not be shown ({Error})",
                     ErrorCodeName(shown.Error()));
        return;
    }

    error_ = Move(message);
}

void TextEntryPopup::ApplyStyles(const UiHostServices& host) noexcept {
    const MenuStyle* style = host.FindStyle<MenuStyle>(MenuStyleName);
    const MenuStyle& next = style ? *style : DefaultMenuStyle();
    if (!(next == style_)) {
        style_ = next;
        InvalidatePaint();
    }

    const float padding = host.Metric(TextEntryPopupPaddingMetric);
    const float labelGap = host.Metric(TextEntryPopupLabelGapMetric);
    if (padding != padding_ || labelGap != labelGap_) {
        padding_ = padding;
        labelGap_ = labelGap;
        InvalidateLayout();
    }
}

Vec2 TextEntryPopup::ComputeDesiredSize(float) const noexcept {
    if (!initialized_) {
        return {};
    }

    const Vec2 label = label_->GetDesiredSize();
    const Vec2 box = box_->GetDesiredSize();
    const float width = math::Max(label.x, math::Max(box.x, TextEntryPopupMinBoxWidth));
    return {width + padding_ * 2, label.y + labelGap_ + box.y + padding_ * 2};
}

Result<void> TextEntryPopup::Arrange(const Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!initialized_) {
        return Result<void>::Success();
    }

    const Vec2 label = label_->GetDesiredSize();
    const float width = math::Max(0.0f, geometry.size.x - padding_ * 2);
    auto arranged = label_->ArrangeIfNeeded(
        geometry.MakeChild({width, label.y}, {1, 0, 0, 1, padding_, padding_}, {}, {}));
    if (arranged) {
        const float boxY = padding_ + label.y + labelGap_;
        arranged = box_->ArrangeIfNeeded(geometry.MakeChild({width, box_->GetDesiredSize().y},
                                                            {1, 0, 0, 1, padding_, boxY}, {}, {}));
    }

    return arranged;
}

Result<void> TextEntryPopup::OnPaint(PaintList& list, int32 layer) const noexcept {
    // 메뉴와 같은 바탕·외곽선이다(UE "PopupText.Background").
    const StyleBrush* const brushes[] = {&style_.background, &style_.outline};
    for (const StyleBrush* brush : brushes) {
        if (brush->mode == BrushMode::None) {
            continue;
        }

        auto painted =
            list.TryAddBrush(GetGeometry(), brush->Resolve(list.Theme(), list.ColorContext()),
                             LinearColor{1, 1, 1, 1}, layer);
        if (!painted) {
            return painted;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::ui
