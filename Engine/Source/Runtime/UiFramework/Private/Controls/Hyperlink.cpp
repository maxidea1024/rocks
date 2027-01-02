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
#include <UiCore/WholePixels.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogHyperlink{"UiFramework.Hyperlink"};

Brush SolidBrush() noexcept {
    Brush brush;
    brush.mode = BrushMode::Image;
    return brush;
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

    if (!shaper_ || args.text.IsEmpty() || !math::IsFinite(args.fontSize) || args.fontSize < 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    font_ = args.font ? *args.font
                      : FontStyle{.size = args.fontSize > 0 ? args.fontSize : NormalFontSize};
    auto label = MakeStyledLabel(allocator_, shaper_, args.text, font_);
    if (!label) {
        return Result<void>::Failure(label.Error());
    }

    auto url = url_.TryAssign(args.url);
    if (!url) {
        return url;
    }

    label.Value()->SetVisibility(Visibility::HitTestInvisible);
    auto built = Construct({.content = label.Value(), .style = style_.button});
    if (!built) {
        return built;
    }

    label_ = label.Value();
    onNavigate_ = Move(args.onNavigate);
    return Result<void>::Success();
}

Result<void> Hyperlink::SetText(const Text& text) noexcept {
    if (!label_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (text.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return label_->BindText(text, shaper_, font_);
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
        return style_.pressed;
    }

    return IsHovered() ? style_.hovered : style_.normal;
}

Result<void> Hyperlink::SetHyperlinkStyle(const HyperlinkStyle& style) noexcept {
    auto applied = ApplyHyperlinkStyle(style);
    if (applied) {
        styleExplicit_ = true;
    }

    return applied;
}

const HyperlinkStyle& Hyperlink::GetHyperlinkStyle() const noexcept {
    return style_;
}

void Hyperlink::ApplyStyles(const UiHostServices& host) noexcept {
    Button::ApplyStyles(host);
    if (styleExplicit_) {
        return;
    }

    // 활성 집합에 키가 없으면(등록부 없음 포함) 내장 기본값이다(20.11절).
    const HyperlinkStyle* style = host.FindStyle<HyperlinkStyle>("Hyperlink");
    if (auto applied = ApplyHyperlinkStyle(style ? *style : DefaultHyperlinkStyle()); !applied) {
        Log::Warning(LogHyperlink, "The app hyperlink style is invalid: {Error}",
                     ErrorCodeName(applied.Error()));
    }
}

Result<void> Hyperlink::ApplyHyperlinkStyle(const HyperlinkStyle& style) noexcept {
    const bool valid = math::IsFinite(style.underlineThickness) && style.underlineThickness >= 0 &&
                       math::IsFinite(style.dotLength) && style.dotLength > 0 &&
                       math::IsFinite(style.dotStep) && style.dotStep >= style.dotLength;
    if (!valid) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (style_ == style) {
        return Result<void>::Success();
    }

    // 버튼 스타일(바탕·여백)은 Construct 뒤에만 바꾼다(그 전이면 Construct가 쓴다).
    if (label_) {
        if (auto set = SetStyle(style.button); !set) {
            return set;
        }
    }

    style_ = style;
    InvalidatePaint();
    return Result<void>::Success();
}

TextLabel* Hyperlink::Label() const noexcept {
    return label_.Get();
}

AccessibleRole Hyperlink::GetAccessibleRole() const noexcept {
    return AccessibleRole::Link;
}

Text Hyperlink::DefaultAccessibleText() const noexcept {
    // 묶인 문구다(질의 때 그 창의 언어로 풀린다).
    return label_ ? label_->DefaultAccessibleText() : Text();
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
    const float thickness = WholePixels(text, style_.underlineThickness);
    const float y = text.size.y - thickness;
    if (width <= 0 || y < 0) {
        return painted;
    }

    const LinearColor color =
        PaintForegroundColor(list.IsDisabled()).Resolve(list.Theme(), list.ColorContext());
    const Brush brush = SolidBrush();
    if (underline == LabelUnderline::Solid) {
        return list.TryAddBrush(text.MakeChild({width, thickness}, {1, 0, 0, 1, 0, y}, {}, {}),
                                brush, color, layer);
    }

    for (float x = 0; painted && x < width; x += style_.dotStep) {
        const float dot = math::Min(style_.dotLength, width - x);
        painted = list.TryAddBrush(text.MakeChild({dot, thickness}, {1, 0, 0, 1, x, y}, {}, {}),
                                   brush, color, layer);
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
