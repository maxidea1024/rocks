#include <UiFramework/Text/PlainLabel.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <UiCore/LinkService.h>
#include <UiCore/PaintList.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/UiHostServices.h>
#include <UiFramework/Controls/Hyperlink.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogHyperlink{"UiFramework.Hyperlink"};

Brush SolidBrush() noexcept {
    Brush brush;
    brush.mode = BrushMode::Image;
    return brush;
}

// UE "Hyperlink" 버튼 스타일: 바탕 없음, 여백 0, 전경은 상속(UseForeground) — ButtonStyle 기본값과
// 같다.
ButtonStyle HyperlinkButtonStyle() noexcept {
    return ButtonStyle{};
}

} // namespace

Hyperlink::Hyperlink(Allocator& allocator, SharedPtr<TextShaper> shaper) noexcept
    : Button(allocator), allocator_(allocator), shaper_(Move(shaper)), url_(allocator) {
    SetCursorOverride(input::MouseCursor::Hand);
}

Hyperlink::~Hyperlink() noexcept = default;

Result<void> Hyperlink::Initialize(Args&& args) noexcept {
    if (label_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!shaper_ || !math::IsFinite(args.fontSize) || args.fontSize < 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    fontSize_ = args.fontSize > 0 ? args.fontSize : NormalFontSize;
    auto label = MakePlainLabel(allocator_, *shaper_, args.text, fontSize_);
    if (!label) {
        return Result<void>::Failure(label.Error());
    }

    auto url = url_.TryAssign(args.url);
    if (!url) {
        return url;
    }

    label.Value()->SetVisibility(Visibility::HitTestInvisible);
    auto built = Construct({.content = label.Value(), .style = HyperlinkButtonStyle()});
    if (!built) {
        return built;
    }

    label_ = label.Value();
    onNavigate_ = Move(args.onNavigate);
    return Result<void>::Success();
}

Result<void> Hyperlink::SetText(StringView text) noexcept {
    if (!label_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    return ShapePlainLabel(allocator_, *shaper_, *label_, text, fontSize_);
}

StringView Hyperlink::GetText() const noexcept {
    return label_ ? label_->GetText() : StringView{};
}

Result<void> Hyperlink::SetUrl(StringView url) noexcept {
    return url_.TryAssign(url);
}

StringView Hyperlink::Url() const noexcept {
    return url_.View();
}

void Hyperlink::SetOnNavigate(Delegate<void()>&& callback) noexcept {
    onNavigate_ = Move(callback);
}

LabelUnderline Hyperlink::CurrentUnderline() const noexcept {
    if (IsPressed()) {
        return LabelUnderline::None;
    }

    return IsHovered() ? LabelUnderline::Solid : LabelUnderline::Dotted;
}

TextLabel* Hyperlink::Label() const noexcept {
    return label_.Get();
}

AccessibleRole Hyperlink::GetAccessibleRole() const noexcept {
    return AccessibleRole::Link;
}

StringView Hyperlink::DefaultAccessibleText() const noexcept {
    return GetText();
}

Result<void> Hyperlink::OnPaint(PaintList& list, int32 layer) const noexcept {
    auto painted = Button::OnPaint(list, layer);
    const LabelUnderline underline = CurrentUnderline();
    if (!painted || !label_ || underline == LabelUnderline::None) {
        return painted;
    }

    // 밑줄은 글자 레이블 아래 끝에 그린다(UE 밑줄 brush는 버튼 아래 3/16 테두리).
    const Geometry& text = label_->GetGeometry();
    const float width = text.size.x;
    const float y = text.size.y - HyperlinkUnderlineThickness;
    if (width <= 0 || y < 0) {
        return painted;
    }

    const LinearColor color =
        PaintForegroundColor(list.IsDisabled()).Resolve(list.Theme(), list.ColorContext());
    const Brush brush = SolidBrush();
    if (underline == LabelUnderline::Solid) {
        return list.TryAddBrush(
            text.MakeChild({width, HyperlinkUnderlineThickness}, {1, 0, 0, 1, 0, y}, {}, {}), brush,
            color, layer);
    }

    for (float x = 0; painted && x < width; x += HyperlinkDotStep) {
        const float dot = math::Min(HyperlinkDotLength, width - x);
        painted = list.TryAddBrush(
            text.MakeChild({dot, HyperlinkUnderlineThickness}, {1, 0, 0, 1, x, y}, {}, {}), brush,
            color, layer);
    }

    return painted;
}

void Hyperlink::OnActivated() noexcept {
    Button::OnActivated();
    if (onNavigate_) {
        onNavigate_.Execute();
        return;
    }

    if (url_.IsEmpty()) {
        Log::Warning(LogHyperlink, "The hyperlink '{Text}' has no navigate callback or URL",
                     GetText());
        return;
    }

    const UiHostServices* host = FindUiHostServices();
    LinkService* service = host ? host->Link().Get() : nullptr;
    if (!service) {
        Log::Warning(LogHyperlink, "No link service is attached; the link {Url} was not opened",
                     url_.View());
        return;
    }

    if (auto opened = service->OpenLink(url_.View()); !opened) {
        Log::Warning(LogHyperlink, "The hyperlink {Url} could not be opened: {Error}", url_.View(),
                     ErrorCodeName(opened.Error()));
    }
}

} // namespace rocks::ui
