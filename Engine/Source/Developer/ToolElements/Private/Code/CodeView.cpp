#include "CodeDiagnostics.h"
#include "CodeLineLabels.h"
#include "CodeLineWidths.h"

#include <ToolElements/Code/CodeView.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/TextInputService.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Application/UiTimer.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

// 준비·설정·배치다(Docs/Design/UiToolkit 53.13.4절). 편집·입력·그리기·IME는 CodeViewEdit·Input·
// Paint·Composition.cpp에 있다.
namespace rocks::ui {

namespace {

constexpr LogCategory LogCodeView{"ToolElements.Code"};
constexpr StringView CodeDigits = "0123456789";
// 줄 번호 칸은 적어도 이 자릿수만큼 넓다.
constexpr usize MinLineNumberDigits = 3;

usize DigitCount(usize value) noexcept {
    usize digits = 1;
    while (value >= 10) {
        value /= 10;
        ++digits;
    }

    return digits;
}

} // namespace

CodeView::CodeView(Allocator& allocator, SharedPtr<TextShaper> shaper, Platform platform) noexcept
    : Element(allocator), allocator_(allocator), shaper_(Move(shaper)), platform_(platform),
      document_(allocator), highlighter_(allocator, document_), search_(allocator, document_),
      hovered_(allocator), style_(DefaultCodeEditorStyle()), contextMenu_(allocator),
      preview_(allocator) {
    SetClipToBounds(true);
    contextMenu_.SetHandlers(
        {.state = Delegate<EditContextMenu::State()>::CreateRaw(this, &CodeView::MenuState),
         .run = Delegate<void(EditMenuCommand)>::CreateRaw(this, &CodeView::RunMenuCommand),
         .closed = Delegate<void()>::CreateRaw(this, &CodeView::OnContextMenuClosed),
         .extend = Delegate<void(MenuBuilder&)>::CreateRaw(this, &CodeView::ExtendMenu)});
}

CodeView::~CodeView() noexcept {
    contextMenu_.Disconnect();
    // 서비스가 남은 기록을 이 문맥에 적용하지 않게 조합을 먼저 버린 뒤 끈다(19.2절).
    if (auto service = Move(textInput_)) {
        composing_ = false;
        service->CancelComposition(*this);
        service->Deactivate(*this);
    }
}

Result<void> CodeView::Initialize(const Args& args) noexcept {
    if (labels_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!shaper_ || !math::IsFinite(args.fontSize) || args.fontSize < 0 || args.indent.width == 0 ||
        args.indent.width > CodeMaxTabWidth) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto labels = UniquePtr<CodeLineLabels>::TryMake(allocator_, allocator_, document_,
                                                     highlighter_, style_, shaper_);
    auto widths = UniquePtr<CodeLineWidths>::TryMake(allocator_, allocator_, document_);
    auto digits = SharedPtr<TextLabel>::TryMake(allocator_, allocator_);
    if (!labels || !widths || !digits) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    if (auto set = highlighter_.SetTokenizer(args.tokenizer); !set) {
        return set;
    }

    widths.Value()->SetTabWidth(args.indent.width);
    fontSize_ = args.fontSize > 0 ? args.fontSize : CodeDefaultFontSize;
    indent_ = args.indent;
    showLineNumbers_ = args.showLineNumbers;
    readOnly_ = args.readOnly;
    labels_ = Move(labels.Value());
    widths_ = Move(widths.Value());
    digits_ = Move(digits.Value());
    document_.SetOnChanged(
        Delegate<void(const CodeChange&)>::CreateRaw(this, &CodeView::OnDocumentChanged));
    InvalidateLayout();
    return Result<void>::Success();
}

const CodeDocument& CodeView::Document() const noexcept {
    return document_;
}

Result<void> CodeView::SetText(StringView text) noexcept {
    if (!labels_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    AbandonComposition();
    if (auto set = document_.SetText(text); !set) {
        return set;
    }

    scrollTop_ = 0;
    scrollLeft_ = 0;
    SetSelectionTo({}, focused_);
    return Result<void>::Success();
}

Result<void> CodeView::SetTextInPlace(StringView text) noexcept {
    if (!labels_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    AbandonComposition();
    if (auto set = document_.SetText(text); !set) {
        return set;
    }

    // 스크롤 범위는 다음 배치가 새 글에 맞춘다.
    goalX_.Reset();
    SetSelectionTo(selection_, false);
    followCaret_ = false;
    return Result<void>::Success();
}

void CodeView::MarkSaved() noexcept {
    document_.MarkSaved();
}

const CodeSelection& CodeView::Selection() const noexcept {
    return selection_;
}

void CodeView::Select(const CodeSelection& selection) noexcept {
    if (!labels_) {
        return;
    }

    AbandonComposition();
    document_.BreakMerge();
    goalX_.Reset();
    SetSelectionTo(selection, true);
    centerCaret_ = true;
}

Result<void> CodeView::SetTokenizer(SharedPtr<const CodeTokenizer> tokenizer) noexcept {
    if (!labels_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    auto set = highlighter_.SetTokenizer(Move(tokenizer));
    if (set) {
        labels_->Recolor();
        Refresh();
    }

    return set;
}

void CodeView::SetReadOnly(bool readOnly) noexcept {
    if (readOnly_ == readOnly) {
        return;
    }

    AbandonComposition();
    readOnly_ = readOnly;
    // IME 허용이 바뀌었다(19.2절).
    if (textInput_) {
        textInput_->Activate(*this);
    }

    InvalidatePaint();
    NotifySearchChanged();
}

void CodeView::SetShowLineNumbers(bool show) noexcept {
    if (showLineNumbers_ != show) {
        showLineNumbers_ = show;
        Refresh();
    }
}

Result<void> CodeView::SetFontSize(float size) noexcept {
    if (!math::IsFinite(size) || size <= 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (fontSize_ != size) {
        // 스크롤 자리는 새 줄 높이를 잰 뒤 옮긴다(UpdateMetrics).
        fontSize_ = size;
        goalX_.Reset();
        Refresh();
    }

    return Result<void>::Success();
}

float CodeView::FontSize() const noexcept {
    return fontSize_;
}

Result<void> CodeView::SetStyle(const CodeEditorStyle& style) noexcept {
    if (!IsValidCodeEditorStyle(style)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    styleExplicit_ = true;
    UseStyle(style);
    return Result<void>::Success();
}

void CodeView::UseStyle(const CodeEditorStyle& style) noexcept {
    if (style_ == style) {
        return;
    }

    style_ = style;
    if (labels_) {
        labels_->Recolor();
    }

    Refresh();
}

const CodeEditorStyle& CodeView::Style() const noexcept {
    return style_;
}

void CodeView::ApplyStyles(const UiHostServices& host) noexcept {
    if (!styleExplicit_) {
        const CodeEditorStyle* style = host.FindStyle<CodeEditorStyle>(CodeEditorStyleName);
        UseStyle(style ? *style : DefaultCodeEditorStyle());
    }
}

void CodeView::ApplyTextContext(const UiHostServices& host) noexcept {
    Element::ApplyTextContext(host);
    // 글꼴 언어가 바뀌었으면 배치가 다시 재고 셰이핑한다(Docs/Design/Localization 9.3절 LZ3f4).
    if (shaper_ && shaper_->ShapingGeneration() != measuredGeneration_) {
        Refresh();
    }
}

double CodeView::ScrollTop() const noexcept {
    return scrollTop_;
}

float CodeView::ScrollLeft() const noexcept {
    return scrollLeft_;
}

double CodeView::ContentHeight() const noexcept {
    return static_cast<double>(document_.LineCount()) * lineHeight_;
}

float CodeView::ContentWidth() const noexcept {
    return contentWidth_;
}

Vec2 CodeView::ViewSize() const noexcept {
    return viewSize_;
}

void CodeView::SetScrollTop(double top) noexcept {
    if (!math::IsFinite(top)) {
        return;
    }

    const double before = scrollTop_;
    scrollTop_ = top;
    ClampScroll();
    if (scrollTop_ != before) {
        Refresh();
    }
}

void CodeView::SetScrollLeft(float left) noexcept {
    if (!math::IsFinite(left)) {
        return;
    }

    const float before = scrollLeft_;
    scrollLeft_ = left;
    ClampScroll();
    if (scrollLeft_ != before) {
        Refresh();
    }
}

float CodeView::LineHeight() const noexcept {
    return lineHeight_;
}

float CodeView::GutterWidth() const noexcept {
    float width = diagnostics_ ? style_.gutterGap + CodeMarkerSize.x : 0;
    if (showLineNumbers_) {
        const usize digits = math::Max(MinLineNumberDigits, DigitCount(document_.LineCount()));
        width += (diagnostics_ ? style_.textGap : style_.gutterGap) +
                 static_cast<float>(digits) * cellWidth_;
    }

    return width > 0 ? width + style_.gutterGap : 0;
}

Optional<Box2<float>> CodeView::LineNumberBox(usize line) const noexcept {
    if (!showLineNumbers_ || line >= document_.LineCount() || !IsLineVisible(line)) {
        return {};
    }

    const float right = GutterWidth() - style_.gutterGap;
    const float width = static_cast<float>(DigitCount(line + 1)) * cellWidth_;
    const float top = LineTop(line);
    return Box2<float>{{right - width, top}, {right, top + lineHeight_}};
}

Optional<Box2<float>> CodeView::CaretBox() const noexcept {
    const CodePosition caret = CaretPosition();
    const CodeLineLabel* item = labels_ ? labels_->Find(caret.line) : nullptr;
    if (!item) {
        return {};
    }

    const float x = TextLeft() - scrollLeft_ + item->XOf(caret.column);
    const float top = LineTop(caret.line);
    return Box2<float>{{x, top}, {x + CaretWidthFor(lineHeight_), top + lineHeight_}};
}

CodePosition CodeView::PositionAt(Vec2 local) noexcept {
    if (!labels_ || lineHeight_ <= 0) {
        return {};
    }

    const double row = math::Floor((static_cast<double>(local.y) + scrollTop_) / lineHeight_);
    const usize last = document_.LineCount() - 1;
    const usize line = row <= 0                           ? 0
                       : row >= static_cast<double>(last) ? last
                                                          : static_cast<usize>(row);
    const CodeLineLabel* item = LineLabel(line);
    return {line, item ? item->ColumnAt(local.x - TextLeft() + scrollLeft_) : 0};
}

bool CodeView::IsFocused() const noexcept {
    return focused_;
}

bool CodeView::IsContextMenuOpen() const noexcept {
    return contextMenu_.IsOpen();
}

void CodeView::SetOnTextChanged(Delegate<void()>&& callback) noexcept {
    textChanged_ = Move(callback);
}

void CodeView::SetOnTextCommitted(Delegate<void(TextCommitReason)>&& callback) noexcept {
    committed_ = Move(callback);
}

void CodeView::SetOnApply(Delegate<void()>&& callback) noexcept {
    apply_ = Move(callback);
}

void CodeView::SetOnFontSizeChanged(Delegate<void(float)>&& callback) noexcept {
    fontSizeChanged_ = Move(callback);
}

void CodeView::OnDocumentChanged(const CodeChange& change) noexcept {
    highlighter_.OnChanged(change);
    widths_->OnChanged(change);
    labels_->OnChanged(change);
    search_.OnChanged(change);
    widestShown_ = 0;
    if (diagnostics_) {
        UpdateHover({});
        // 조합이 잠시 치우고 되돌리는 것은 편집이 아니다. 진단은 자리만 가린다.
        if (!movingHeldLines_) {
            diagnostics_->OnChanged(change);
        }
    }

    Refresh();
}

void CodeView::Refresh() noexcept {
    InvalidateArrangement();
    InvalidatePaint();
}

SharedPtr<Element> CodeView::SelfRef() const noexcept {
    if (Parent()) {
        return Parent()->FindChild(this);
    }

    Application* app = Application::Find(*this);
    return app && app->GetRoot().Get() == this ? app->GetRoot() : SharedPtr<Element>{};
}

Result<void> CodeView::UpdateMetrics() noexcept {
    const uint64 generation = shaper_->ShapingGeneration();
    if (measuredSize_ == fontSize_ && measuredGeneration_ == generation) {
        return Result<void>::Success();
    }

    const FontStyle font{.typeface = Typeface::Mono, .size = fontSize_};
    if (auto shaped = shaper_->ShapeStyled(*digits_, CodeDigits, font); !shaped) {
        return shaped;
    }

    const auto clusters = digits_->ShapedClusters();
    if (clusters.Size() != CodeDigits.ByteCount() || !(clusters[0].advance > 0) ||
        !(digits_->LineHeight() > 0)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    measuredSize_ = fontSize_;
    measuredGeneration_ = generation;
    if (lineHeight_ > 0) {
        // 맨 위 줄과 왼쪽 칸이 그대로 있게 옮긴다. 글꼴은 픽셀 크기로 반올림되므로 크기의 비율이
        // 아니라 잰 줄 높이로 옮겨야 큰 문서에서 어긋나지 않는다.
        scrollTop_ = scrollTop_ / lineHeight_ * digits_->LineHeight();
        scrollLeft_ = scrollLeft_ / cellWidth_ * clusters[0].advance;
    }

    lineHeight_ = digits_->LineHeight();
    cellWidth_ = clusters[0].advance;
    widestShown_ = 0;
    labels_->SetFont(fontSize_, lineHeight_, indent_.width);
    return Result<void>::Success();
}

bool CodeView::AdvanceHighlight() noexcept {
    if (auto updated = highlighter_.Update(); !updated) {
        Log::Warning(LogCodeView, "The syntax colors could not be updated: {Error}",
                     ErrorCodeName(updated.Error()));
        return false;
    }

    return highlighter_.IsPending();
}

void CodeView::UpdateHighlight() noexcept {
    if (highlightTimer_ || !highlighter_.IsPending() || !AdvanceHighlight()) {
        return;
    }

    // 남은 것은 프레임마다 한 몫씩 한다. 숨은 편집기는 배치하지 않으므로 타이머가 직접 끝까지 한다.
    Application* app = Application::Find(*this);
    const SharedPtr<Element> self = SelfRef();
    if (app && self) {
        auto timer = app->StartFrameTimer(
            self, Delegate<void(double)>::CreateLambda([this](double) noexcept {
                Refresh();
                if (!AdvanceHighlight()) {
                    highlightTimer_.Reset();
                }
            }));
        if (timer) {
            highlightTimer_ = Move(timer.Value());
            return;
        }
    }

    // 프레임을 돌릴 곳이 없으면 여기서 끝낸다.
    while (highlighter_.IsPending() && highlighter_.Update()) {
    }
}

float CodeView::TextLeft() const noexcept {
    return GutterWidth() + style_.textGap;
}

float CodeView::LineTop(usize line) const noexcept {
    return static_cast<float>(static_cast<double>(line) * lineHeight_ - scrollTop_);
}

bool CodeView::IsLineVisible(usize line) const noexcept {
    const float top = LineTop(line);
    return top + lineHeight_ > 0 && top < viewSize_.y;
}

CodePosition CodeView::CaretPosition() const noexcept {
    return composing_ ? CodePosition{previewLine_, previewCaret_} : selection_.caret;
}

void CodeView::ClampScroll() noexcept {
    scrollTop_ = math::Clamp(scrollTop_, 0.0,
                             math::Max(0.0, ContentHeight() - static_cast<double>(viewSize_.y)));
    scrollLeft_ = math::Clamp(scrollLeft_, 0.0f, math::Max(0.0f, contentWidth_ - viewSize_.x));
}

void CodeView::FollowCaret() noexcept {
    followCaret_ = false;
    const CodePosition caret = CaretPosition();
    const double top = static_cast<double>(caret.line) * lineHeight_;
    const double height = math::Min(static_cast<double>(viewSize_.y), double{lineHeight_});
    if (centerCaret_ && (top < scrollTop_ || top + height > scrollTop_ + viewSize_.y)) {
        scrollTop_ = top - (static_cast<double>(viewSize_.y) - height) / 2;
    } else if (top < scrollTop_) {
        scrollTop_ = top;
    } else if (top + height > scrollTop_ + viewSize_.y) {
        scrollTop_ = top + height - viewSize_.y;
    }

    if (const CodeLineLabel* item = labels_->Ensure(caret.line)) {
        const float width = CaretWidthFor(lineHeight_);
        const auto reveal = [&](usize column) noexcept {
            const float x = item->XOf(column);
            if (x < scrollLeft_) {
                scrollLeft_ = x;
            } else if (x + width > scrollLeft_ + viewSize_.x) {
                scrollLeft_ = x + width - viewSize_.x;
            }
        };
        // 고른 글의 처음도 함께 보이게 한다. 다 들어가지 않으면 caret 쪽을 보인다.
        if (centerCaret_ && selection_.anchor.line == caret.line) {
            reveal(selection_.anchor.column);
        }

        reveal(caret.column);
        contentWidth_ = math::Max(contentWidth_, item->Width() + width);
    }

    centerCaret_ = false;
}

const CodeLineLabel* CodeView::LineLabel(usize line) noexcept {
    return labels_ && UpdateMetrics() ? labels_->Ensure(line) : nullptr;
}

usize CodeView::FirstVisibleLine() const noexcept {
    return static_cast<usize>(math::Floor(scrollTop_ / lineHeight_));
}

usize CodeView::VisibleLineEnd() const noexcept {
    return math::Min(static_cast<usize>(math::Ceil((scrollTop_ + viewSize_.y) / lineHeight_)),
                     document_.LineCount());
}

void CodeView::ShapeVisibleLines() noexcept {
    labels_->BeginUse();
    for (usize line = FirstVisibleLine(); line < VisibleLineEnd(); ++line) {
        (void)labels_->Ensure(line);
    }

    (void)labels_->Ensure(CaretPosition().line);
    labels_->EndUse();
}

Result<void> CodeView::PlaceLines() noexcept {
    const float left = TextLeft() - scrollLeft_;
    for (const auto& item : labels_->Items()) {
        if (!item->used || item->stale) {
            continue;
        }

        const Vec2 size = item->label->ComputeDesiredSize(1);
        auto placed = item->label->Arrange(
            GetGeometry().MakeChild(size, {1, 0, 0, 1, left, LineTop(item->line)}, {}, {}));
        if (!placed) {
            return placed;
        }
    }

    return Result<void>::Success();
}

Result<void> CodeView::Arrange(const Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!labels_) {
        return Result<void>::Success();
    }

    if (auto measured = UpdateMetrics(); !measured) {
        return measured;
    }

    if (auto counted = widths_->Update(); !counted) {
        return counted;
    }

    if (auto found = search_.Update(); !found) {
        return found;
    }

    UpdateHighlight();
    viewSize_ = {math::Max(1.0f, geometry.size.x - TextLeft()), math::Max(1.0f, geometry.size.y)};
    // 칸 수로 어림한 폭이다. 실제로 셰이핑한 줄이 더 넓으면 그 폭을 쓴다.
    const float caretWidth = CaretWidthFor(lineHeight_);
    contentWidth_ = static_cast<float>(widths_->Longest()) * cellWidth_ + caretWidth;
    // 화면을 벗어난 줄의 폭도 기억한다. 잊으면 세로로 스크롤할 때 가로 범위가 흔들린다.
    widestShown_ = math::Max(widestShown_, labels_->Widest());
    contentWidth_ = math::Max(contentWidth_, widestShown_ + caretWidth);
    followedCaret_ = followCaret_;
    if (followCaret_) {
        FollowCaret();
    }

    ClampScroll();
    ShapeVisibleLines();
    widestShown_ = math::Max(widestShown_, labels_->Widest());
    contentWidth_ = math::Max(contentWidth_, widestShown_ + caretWidth);
    if (auto placed = PlaceLines(); !placed) {
        return placed;
    }

    if (hoverPoint_) {
        // 스크롤로 포인터 아래의 진단이 바뀌었을 수 있다. 뒤따르는 포인터 갱신이 새 툴팁을 본다.
        UpdateHover(hoverPoint_);
    }

    if (auto placed = contextMenu_.Arrange(*this); !placed) {
        return placed;
    }

    if (textInput_) {
        // 글자 자리가 정해졌다. 후보 창을 caret으로 옮긴다.
        textInput_->NotifyLayoutChanged(*this);
    }

    return Result<void>::Success();
}

void CodeView::FollowCaretAgain() noexcept {
    if (followedCaret_) {
        followCaret_ = true;
    }
}

Vec2 CodeView::ComputeDesiredSize(float) const noexcept {
    return CodeViewDefaultSize;
}

} // namespace rocks::ui
