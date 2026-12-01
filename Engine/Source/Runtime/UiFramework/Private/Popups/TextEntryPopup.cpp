#include <Core/Math/MathUtility.h>
#include <UiCore/PaintList.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/UiHostServices.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <UiFramework/Popups/TextEntryPopup.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::ui {

namespace {

constexpr StringView EntryMenuStyleKey = "Menu";

} // namespace

TextEntryPopup::TextEntryPopup(Allocator& allocator, SharedPtr<TextShaper> shaper,
                               Platform platform) noexcept
    : Element(allocator), allocator_(allocator), shaper_(Move(shaper)), platform_(platform),
      style_(DefaultMenuStyle()), error_(allocator) {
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
    auto labelText = Text::Invariant(allocator_, args.label);
    if (!label || !box || !labelText) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    auto ready = shaper_->Shape(*label.Value(), labelText.Value(), args.fontSize);
    if (ready) {
        ready = box.Value()->Initialize(args.text, args.fontSize);
    }

    if (ready && !args.hint.IsEmpty()) {
        auto hint = Text::Invariant(allocator_, args.hint);
        ready = hint ? box.Value()->Editor().SetHintText(hint.Value())
                     : Result<void>::Failure(hint.Error());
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
            ShowError(verify_.IsBound() ? verify_.Execute(text) : StringView{});
        }));
    initialized_ = true;
    InvalidateLayout();
    return Result<void>::Success();
}

EditableTextBox* TextEntryPopup::Box() const noexcept {
    return box_.Get();
}

StringView TextEntryPopup::ErrorText() const noexcept {
    return error_.View();
}

void TextEntryPopup::HandleCommitted(StringView text, bool enter) noexcept {
    if (!enter) {
        return;
    }

    const StringView problem = verify_.IsBound() ? verify_.Execute(text) : StringView{};
    ShowError(problem);
    if (!problem.IsEmpty()) {
        return;
    }

    // 확정 콜백이 anchor를 닫아 이 팝업을 놓아도 함수가 끝날 때까지 살려 둔다.
    const SharedPtr<Element> keep = Parent() ? Parent()->FindChild(this) : SharedPtr<Element>{};
    committed_.ExecuteIfBound(text);
}

void TextEntryPopup::ShowError(StringView message) noexcept {
    if (message == error_.View() || !box_) {
        return;
    }

    if (!error_.TryAssign(message)) {
        error_.Clear();
    }

    auto text = Text::Invariant(allocator_, error_.View());
    if (text) {
        (void)box_->SetError(text.Value());
    }
}

void TextEntryPopup::ApplyStyles(const UiHostServices& host) noexcept {
    const MenuStyle* style = host.FindStyle<MenuStyle>(EntryMenuStyleKey);
    const MenuStyle& next = style ? *style : DefaultMenuStyle();
    if (!(next == style_)) {
        style_ = next;
        InvalidatePaint();
    }
}

Vec2 TextEntryPopup::ComputeDesiredSize(float) const noexcept {
    if (!initialized_) {
        return {};
    }

    const Vec2 label = label_->GetDesiredSize();
    const Vec2 box = box_->GetDesiredSize();
    const float width = math::Max(label.x, math::Max(box.x, TextEntryPopupMinBoxWidth));
    return {width + TextEntryPopupPadding * 2,
            label.y + TextEntryPopupLabelGap + box.y + TextEntryPopupPadding * 2};
}

Result<void> TextEntryPopup::Arrange(const Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!initialized_) {
        return Result<void>::Success();
    }

    const Vec2 label = label_->GetDesiredSize();
    const float width = math::Max(0.0f, geometry.size.x - TextEntryPopupPadding * 2);
    auto arranged = label_->ArrangeIfNeeded(geometry.MakeChild(
        {width, label.y}, {1, 0, 0, 1, TextEntryPopupPadding, TextEntryPopupPadding}, {}, {}));
    if (arranged) {
        const float boxY = TextEntryPopupPadding + label.y + TextEntryPopupLabelGap;
        arranged = box_->ArrangeIfNeeded(geometry.MakeChild(
            {width, box_->GetDesiredSize().y}, {1, 0, 0, 1, TextEntryPopupPadding, boxY}, {}, {}));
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
