#include "../Text/DottedLine.h"
#include "../Text/WordAt.h"

#include <UiFramework/Controls/EditableText.h>

#include <Core/Assert.h>
#include <Core/Diagnostics/Log.h>
#include <Localization/Loc.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Application/UiTimer.h>

#include <UiCore/InputMetrics.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/TextInputPositions.h>
#include <UiFramework/Popups/MenuAnchor.h>

namespace rocks::ui {

namespace {

usize SmallerOffset(usize a, usize b) noexcept {
    return a < b ? a : b;
}

// 되돌리기 기록 상한이다(UE EditableTextDefs::MaxUndoLevels — TextEditHelper.h 15행).
constexpr usize MaxUndoSteps = 99;
// caret 폭은 줄 높이의 이 비율을 [최소, 최대] px로 자른 값이다(UE CaretWidthPercent·
// FTextEditHelper::CalculateCaretWidth — TextEditHelper.cpp 15–19행).
constexpr float CaretWidthPercent = 0.08f;
constexpr float MinCaretWidth = 1.0f;
constexpr float MaxCaretWidth = 2.0f;
// 조합 밑줄 두께(px)다(UE CompositionBackground "Old/HyperlinkDotted" — 22.12절, 점선 무늬는
// PaintDottedLine).
constexpr float CompositionUnderlineThickness = 1.0f;
// caret 깜박임(UE EditableTextDefs — TextEditHelper.h 20–24행): 상호작용 뒤 이 시간(초)은 늘
// 보이고, 그 뒤는 초당 이 횟수로 켜짐·꺼짐을 되풀이한다(SlateEditableTextTypes.cpp 127–130행).
constexpr double CaretBlinkPauseTime = 0.1;
constexpr double BlinksPerSecond = 1.0;
// 깜박임 사각파가 바뀌는 자리다: 상호작용 뒤 0.25주기에 처음 꺼지고, 그 뒤 반주기마다 바뀐다
// (cos(2πt) 부호 — 22.5절).
constexpr double CaretBlinkFirstEdge = 0.25 / BlinksPerSecond;
constexpr double CaretBlinkHalfPeriod = 0.5 / BlinksPerSecond;
// 프레임 시각이 경계를 확실히 넘은 뒤 깨도록 더하는 여유(초)다.
constexpr double CaretBlinkEdgeSlack = 0.001;
constexpr LogCategory LogEditableText{"UiFramework.EditableText"};
// 포인터 누름 횟수다(두 번 = 단어, 세 번 이상 = 줄).
constexpr uint8 WordClickCount = 2;
constexpr uint8 LineClickCount = 3;
// 글자로 넣지 않는 제어 문자: U+0000–U+001F와 DEL(U+007F)이다.
constexpr uint32 FirstPrintableCodePoint = 0x20;
constexpr uint32 DeleteCodePoint = 0x7F;

// 위가 top인 줄의 높이다(caret 위치는 그 줄 위다). 줄이 없으면(빈 배치) emptyHeight다.
float EditableLineHeightAt(const text::TextLayoutModel& layout, float top,
                           float emptyHeight) noexcept {
    for (const text::TextLine& line : layout.Lines()) {
        if (line.y == top) {
            return line.height;
        }
    }

    return emptyHeight;
}

// key가 [first, last] 안인지다(Key 값 순서 — InputTypes.h 열거 순서가 이어진 구간만 쓴다).
bool KeyInRange(input::Key key, input::Key first, input::Key last) noexcept {
    return static_cast<uint8>(key) >= static_cast<uint8>(first) &&
           static_cast<uint8>(key) <= static_cast<uint8>(last);
}

// 수식키 없이(Shift는 괜찮다) 누르면 뒤따라 Text 사건으로 글자를 만드는 키다 — 글자·숫자·
// 공백·구두점·숫자 패드 글자(UE FKeyEvent::GetCharacter가 0이 아닌 키). Tab·Enter·Escape는
// 제 처리가 있어 넣지 않는다.
bool KeyTypesText(input::Key key) noexcept {
    using input::Key;
    return KeyInRange(key, Key::A, Key::Z) || KeyInRange(key, Key::Digit0, Key::Digit9) ||
           key == Key::Space || KeyInRange(key, Key::Minus, Key::Grave) ||
           KeyInRange(key, Key::Numpad0, Key::NumpadDecimal);
}

// [begin, end)에 강제 줄바꿈이 있는지다(조합은 한 hard line 안에서만 밑줄을 긋는다 — UE).
bool EditableRangeCrossesHardLine(StringView text, usize begin, usize end) noexcept {
    for (usize index = begin; index < end && index < text.ByteCount(); ++index) {
        if (text.Data()[index] == '\n') {
            return true;
        }
    }

    return false;
}

} // namespace

EditableText::EditableText(Allocator& allocator, SharedPtr<TextShaper> shaper, Platform platform,
                           bool multiline) noexcept
    : Element(allocator), allocator_(allocator), undo_(allocator), redo_(allocator),
      shaper_(Move(shaper)), text_(allocator), focusText_(allocator), platform_(platform),
      preview_(allocator), multiline_(multiline) {
    SetClipToBounds(true);
}

EditableText::~EditableText() noexcept {
    // 열린 문맥 메뉴를 닫고 메뉴 생성기·통지가 사라진 편집기를 부르지 않게 한다(엔진 정리).
    if (contextAnchor_) {
        contextAnchor_->DisconnectMenu();
    }

    // 서비스가 남은 기록을 이 문맥에 적용하지 않게 조합을 먼저 버린 뒤 끈다(19.2절).
    if (auto service = Move(textInput_)) {
        composing_ = false;
        service->CancelComposition(*this);
        service->Deactivate(*this);
    }
}

Result<void> EditableText::Initialize(StringView text, float size) noexcept {
    if (label_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!math::IsFinite(size) || size <= 0 ||
        (!multiline_ && (text.Contains("\n") || text.Contains("\r")))) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto& allocator = allocator_;
    auto child = SharedPtr<TextLabel>::TryMake(allocator, allocator);
    if (!child) {
        return Result<void>::Failure(child.Error());
    }

    label_ = Move(child.Value());
    auto added = TryAddChild(label_);
    if (!added) {
        return added;
    }

    auto shaped = Shape(text, size, password_);
    if (shaped) {
        shaped = text_.TryAssign(text);
    }

    if (shaped) {
        MoveCaret(text.ByteCount(), false);
        // caret은 끝에 두되, 초점을 받기 전에는 글자 앞을 보인다(22.7a절).
        followCaret_ = focused_;
    }

    // Initialize 전에 정한 힌트를 만든다.
    if (shaped && hintText_.IsValid()) {
        auto hint = AddHint(hintText_, fontSize_);
        if (!hint) {
            return Result<void>::Failure(hint.Error());
        }

        PublishHint(Move(hint.Value()));
    }

    return shaped;
}

Result<void> EditableText::SetText(StringView text) noexcept {
    if (!multiline_ && (text.Contains("\n") || text.Contains("\r"))) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (text == text_.View()) {
        return Result<void>::Success();
    }

    String copy(allocator_);
    auto assigned = copy.TryAssign(text);
    if (assigned) {
        assigned = ExchangeText(copy);
    }

    if (assigned) {
        ClearHistory();
        // 초점 없는 상자는 caret을 따라가지 않고 글자 앞을 보인다(UE SetEditableText — 22.7a절).
        if (!focused_) {
            followCaret_ = false;
            scroll_ = {};
        }
    }

    return assigned;
}

StringView EditableText::GetText() const noexcept {
    return text_.View();
}

Result<void> EditableText::ExchangeText(String& next) noexcept {
    if (label_) {
        auto shaped = Shape(next.View(), fontSize_, password_);
        if (!shaped) {
            return shaped;
        }
    }

    text_.Swap(next);
    if (label_) {
        MoveCaret(text_.ByteCount(), false);
    }

    return Result<void>::Success();
}

Result<void> EditableText::SetPassword(bool password) noexcept {
    if (password == password_) {
        return Result<void>::Success();
    }

    if (label_) {
        auto shaped = Shape(text_.View(), fontSize_, password);
        if (!shaped) {
            return shaped;
        }

        MoveCaret(text_.ByteCount(), false);
        followCaret_ = focused_;
        ClearHistory();
    }

    password_ = password;
    // 비밀번호 입력란은 IME를 끈다(19.2절).
    if (textInput_) {
        textInput_->Activate(*this);
    }

    return Result<void>::Success();
}

bool EditableText::IsPassword() const noexcept {
    return password_;
}

void EditableText::SetReadOnly(bool readOnly) noexcept {
    if (readOnly) {
        CancelComposition();
    }

    if (readOnly_ != readOnly) {
        readOnly_ = readOnly;
        // IME 허용이 바뀌었다(읽기 전용은 IME를 끈다 — 19.2절).
        if (textInput_) {
            textInput_->Activate(*this);
        }

        NotifyStateChanged();
    }
}

void EditableText::SetSelectAllTextWhenFocused(bool enabled) noexcept {
    selectAllOnFocus_ = enabled;
}

void EditableText::SetSelectAllTextOnCommit(bool enabled) noexcept {
    selectAllOnCommit_ = enabled;
}

void EditableText::SetRevertTextOnEscape(bool enabled) noexcept {
    if (revertOnEscape_ != enabled) {
        revertOnEscape_ = enabled;
        RememberFocusText();
    }
}

bool EditableText::IsMultiline() const noexcept {
    return multiline_;
}

bool EditableText::IsFocused() const noexcept {
    return focused_;
}

Result<void> EditableText::SetContentPadding(Vec4 padding) noexcept {
    if (!padding.IsFinite() || padding.x < 0 || padding.y < 0 || padding.z < 0 || padding.w < 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (padding_ != padding) {
        padding_ = padding;
        InvalidateLayout();
    }

    return Result<void>::Success();
}

Vec4 EditableText::ContentPadding() const noexcept {
    return padding_;
}

Result<void> EditableText::SetStyle(const EditableTextStyle& style) noexcept {
    auto applied = ApplyStyle(style);
    if (applied) {
        styleExplicit_ = true;
    }

    return applied;
}

const EditableTextStyle& EditableText::GetStyle() const noexcept {
    return style_;
}

void EditableText::ApplyStyles(const UiHostServices& host) noexcept {
    if (!styleExplicit_) {
        // 활성 집합에 키가 없으면(등록부 없음 포함) 내장 기본값으로 돌린다(20.11절).
        const EditableTextStyle* style = host.FindStyle<EditableTextStyle>("NormalEditableText");
        (void)ApplyStyle(style ? *style : DefaultEditableTextStyle());
    }
}

Result<void> EditableText::ApplyStyle(const EditableTextStyle& style) noexcept {
    if (!math::IsFinite(style.hintOpacity) || style.hintOpacity < 0 || style.hintOpacity > 1) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (style_ != style) {
        style_ = style;
        if (hint_) {
            (void)hint_->SetRenderOpacity(style_.hintOpacity);
        }

        InvalidatePaint();
    }

    return Result<void>::Success();
}

void EditableText::SetOnStateChanged(Delegate<void()>&& callback) noexcept {
    stateChanged_ = Move(callback);
}

void EditableText::NotifyStateChanged() noexcept {
    stateChanged_.ExecuteIfBound();
}

void EditableText::SetOnTextChanged(Delegate<void(StringView)>&& callback) noexcept {
    changed_ = Move(callback);
}

void EditableText::SetOnKeyPreview(Delegate<KeyReply(const KeyEvent&)>&& preview) noexcept {
    keyPreview_ = Move(preview);
}

void EditableText::SetOnTextCommitted(
    Delegate<void(StringView, TextCommitReason)>&& callback) noexcept {
    committed_ = Move(callback);
}

void EditableText::NotifyChanged(StringView text) noexcept {
    changed_.ExecuteIfBound(text);
}

void EditableText::Commit(TextCommitReason reason) noexcept {
    if (!committed_.IsBound()) {
        return;
    }

    // 수신자가 SetText를 불러도 전달한 문자열을 계속 읽을 수 있게 보존한다.
    auto snapshot = text_.TryClone(allocator_);
    if (snapshot) {
        committed_.ExecuteIfBound(snapshot.Value().View(), reason);
    }
}

Result<void> EditableText::Shape(StringView text, float size, bool password) noexcept {
    // 확정 글자로 셰이핑한다. 조합 중이면 앱이 글자를 바꾼 것이다(바인딩·되돌리기 — 19.2절).
    AbandonComposition();
    return ShapeText(text, size, password);
}

void EditableText::AbandonComposition() noexcept {
    if (!composing_) {
        return;
    }

    composing_ = false;
    preview_.Clear();
    anchor_ = preCompositionAnchor_;
    caret_ = preCompositionCaret_;
    if (textInput_) {
        textInput_->CancelComposition(*this);
    }
}

Result<void> EditableText::ShapeLabel(StringView text, float size, bool password) noexcept {
    if (!text.IsEmpty() && !shaper_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (text.IsEmpty()) {
        // 빈 줄도 글꼴의 줄 높이다(글자가 있을 때와 caret 높이·자리가 같다 — 22.5절).
        auto empty = label_->SetShapedText({}, {}, {}, EmptyLineHeight(size), false);
        if (!empty) {
            return empty;
        }
    } else if (password) {
        auto masked = ShapePassword(text, size);
        if (!masked) {
            return masked;
        }
    } else {
        Text value = Text::FromValue(text);

        auto shaped = shaper_->Shape(*label_, value, size);
        if (!shaped) {
            return shaped;
        }
    }

    shapedGeneration_ = shaper_ ? shaper_->ShapingGeneration() : 0;
    return Result<void>::Success();
}

void EditableText::ApplyTextContext(const UiHostServices& host) noexcept {
    Element::ApplyTextContext(host);
    if (!shaper_ || !label_ || shaper_->ShapingGeneration() == shapedGeneration_) {
        return;
    }

    // 글꼴 언어가 바뀌었다(9.3절 LZ3f4) — 빈 줄 높이는 새 글꼴로 다시 재고, 보이는 글자를 새
    // 글리프로 다시 셰이핑한다. 실패하면 이전 글리프를 두고 세대도 그대로라 다음 문구 적용 때
    // 다시 시도한다.
    emptyLineHeight_ = 0;
    const StringView shown = composing_ ? preview_.View() : text_.View();
    if (auto reshaped = ShapeLabel(shown, fontSize_, password_); !reshaped) {
        Log::Error(LogEditableText,
                   "The edited text could not be shaped in the new font language: {Error}",
                   ErrorCodeName(reshaped.Error()));
        return;
    }

    InvalidateLayout();
    InvalidatePaint();
}

Result<void> EditableText::ShapeText(StringView text, float size, bool password) noexcept {
    if (auto shaped = ShapeLabel(text, size, password); !shaped) {
        return shaped;
    }

    if (password) {
        focusText_.Clear();
        canRevert_ = false;
    }

    if (hint_) {
        hint_->SetVisibility(text.IsEmpty() ? Visibility::HitTestInvisible : Visibility::Collapsed);
    }

    fontSize_ = size;
    // 글자가 바뀌었다 — 다음 배치에서 caret을 보이게 한다(UE는 편집마다 PositionToScrollIntoView).
    // 초점 없는 상자는 다시 셰이핑해도 글자 앞을 보인다(22.7a절).
    if (focused_) {
        followCaret_ = true;
    }

    InvalidateLayout();
    InvalidatePaint();
    return Result<void>::Success();
}

Result<void> EditableText::ShapePassword(StringView text, float size) noexcept {
    // 실제 비밀번호를 셰이퍼에 전달하지 않는다. 가림 글리프 하나를 셰이핑하고
    // 원문 UTF-8 경계에 대응시켜 마우스 선택과 삭제가 같은 위치를 사용하게 한다.
    auto& allocator = allocator_;
    TextLabel bullet(allocator);
    Text value = Invariant("•");

    auto shaped = shaper_->Shape(bullet, value, size);
    if (!shaped) {
        return shaped;
    }

    if (bullet.ShapedClusters().Size() != 1) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto points = text.TryCodePoints();
    if (!points) {
        return Result<void>::Failure(points.Error());
    }

    Array<text::TextCluster> clusters(allocator);
    Array<LabelGlyph> glyphs(allocator);
    for (auto it = points.Value().begin(); it != points.Value().end();) {
        const bool newline = *it == '\n';
        ++it;
        auto cluster = bullet.ShapedClusters()[0];
        cluster.byteEnd = static_cast<usize>(it.Position() - text.Data());
        cluster.hardBreak = newline;
        if (newline) {
            cluster.advance = 0;
        } else {
            for (auto glyph : bullet.ShapedGlyphs()) {
                glyph.clusterIndex = clusters.Size();
                auto added = glyphs.TryPushBack(glyph);
                if (!added) {
                    return added;
                }
            }
        }

        auto added = clusters.TryPushBack(cluster);
        if (!added) {
            return added;
        }
    }

    return label_->SetShapedText(text, clusters.View(), glyphs.View(), bullet.LineHeight(), false);
}

TextLabel& EditableText::Label() const noexcept {
    ROCKS_ASSERT(label_);
    return *label_;
}

Vec2 EditableText::ComputeDesiredSize(float) const noexcept {
    const Vec2 inset{padding_.x + padding_.z, padding_.y + padding_.w};
    // Initialize 전에는 빈 편집기다.
    if (!label_) {
        return {inset.x, fontSize_ + inset.y};
    }

    Vec2 text = label_->GetDesiredSize();
    if (hint_ && label_->GetText().IsEmpty()) {
        text.x = math::Max(text.x, hint_->GetDesiredSize().x);
        text.y = math::Max(text.y, hint_->GetDesiredSize().y);
    }

    // caret 폭만큼 오른쪽을 더 둔다(UE가 caret 폭을 여백에 더한다 — SlateEditableTextLayout.cpp
    // 3717–3718행).
    return {text.x + CaretWidth() + inset.x, math::Max(fontSize_, text.y) + inset.y};
}

float EditableText::CaretWidth() const noexcept {
    // 줄 높이 기준이다(여러 줄의 전체 높이가 아니다 — UE는 글꼴 최대 글자 높이).
    const float line = label_ && label_->LineHeight() > 0 ? label_->LineHeight() : fontSize_;
    return math::Clamp(CaretWidthPercent * line, MinCaretWidth, MaxCaretWidth);
}

void EditableText::RequestCaretInView() noexcept {
    followCaret_ = true;
    InvalidateArrangement();
}

void EditableText::ClampScroll() noexcept {
    scroll_.x = math::Clamp(scroll_.x, 0.0f, math::Max(0.0f, contentSize_.x - viewSize_.x));
    scroll_.y = math::Clamp(scroll_.y, 0.0f, math::Max(0.0f, contentSize_.y - viewSize_.y));
}

float EditableText::MeasureContentHeight(float width) noexcept {
    if (!label_) {
        return 0.0f;
    }

    // Arrange와 같은 글자 폭으로 줄을 나눈다.
    (void)label_->MeasureForWidth(math::Max(1.0f, width - padding_.x - padding_.z));
    return label_->Layout().DesiredSize().y;
}

float EditableText::ScrollOffset() const noexcept {
    return scroll_.y;
}

float EditableText::ContentHeight() const noexcept {
    return contentSize_.y;
}

float EditableText::ViewHeight() const noexcept {
    return viewSize_.y;
}

void EditableText::SetScrollOffset(float offset) noexcept {
    if (!math::IsFinite(offset)) {
        return;
    }

    const float clamped = math::Clamp(offset, 0.0f, math::Max(0.0f, contentSize_.y - viewSize_.y));
    if (clamped != scroll_.y) {
        scroll_.y = clamped;
        // 글자 위치만 바뀐다 — 다시 배치한다(배치 무효화가 상자까지 올라가 막대도 맞춘다).
        InvalidateArrangement();
    }
}

Geometry EditableText::ClipGeometry() const noexcept {
    const Geometry& geometry = GetGeometry();
    const Vec2 area{math::Max(0.0f, geometry.size.x - padding_.x - padding_.z),
                    math::Max(0.0f, geometry.size.y - padding_.y - padding_.w)};
    return geometry.MakeChild(area, {1, 0, 0, 1, padding_.x, padding_.y}, {}, {});
}

Result<void> EditableText::Arrange(const Geometry& geometry) noexcept {
    if (!label_) {
        SetGeometry(geometry);
        return Result<void>::Success();
    }

    const float width = math::Max(1.0f, geometry.size.x - padding_.x - padding_.z);
    const float height = math::Max(1.0f, geometry.size.y - padding_.y - padding_.w);
    SetGeometry(geometry);
    const Vec2 area{width, height};
    if (hint_ && label_->GetText().IsEmpty()) {
        auto placed = label_->CopyParagraphTo(*hint_);
        if (placed) {
            placed = hint_->ArrangeIfNeeded(
                GetGeometry().MakeChild(area, {1, 0, 0, 1, padding_.x, padding_.y}, {}, {}));
        }

        if (!placed) {
            return placed;
        }
    }

    auto wrapped = label_->ArrangeForWidth(area.x);
    if (!wrapped) {
        return wrapped;
    }

    // 스크롤 내용 폭은 줄 끝 공백까지 모두 든 그리기 폭이다(UE TextLayout GetSize = DrawWidth —
    // SlateEditableTextLayout.cpp 3636행). 걸친 공백 뒤 caret도 스크롤로 보인다.
    const Vec2 laid{label_->Layout().DrawWidth(), label_->Layout().DesiredSize().y};
    const float caretWidth = CaretWidth();
    contentSize_ = {laid.x + caretWidth, laid.y};
    viewSize_ = area;
    if (followCaret_) {
        // UE PositionToScrollIntoView(SlateEditableTextLayout.cpp 3596–3631행): 가로는 caret
        // 사각형, 세로는 caret 줄 전체를 보이게 한다. 줄이 보이는 높이보다 크면 줄 위를 맞춘다.
        followCaret_ = false;
        const auto pos = label_->CaretPosition(caret_, false);
        if (pos) {
            const Vec2 at = pos.Value();
            const float line = math::Min(area.y, label_->LineHeight());
            if (at.x < scroll_.x) {
                scroll_.x = at.x;
            } else if (at.x + caretWidth > scroll_.x + area.x) {
                scroll_.x = at.x + caretWidth - area.x;
            }

            if (at.y < scroll_.y) {
                scroll_.y = at.y;
            } else if (at.y + line > scroll_.y + area.y) {
                scroll_.y = at.y + line - area.y;
            }
        }
    }

    ClampScroll();

    const AffineTransform2D offset{1, 0, 0, 1, padding_.x - scroll_.x, padding_.y - scroll_.y};
    auto arranged = label_->ArrangeIfNeeded(GetGeometry().MakeChild(area, offset, {}, {}));
    if (arranged && contextAnchor_ && contextAnchor_->Parent() == this) {
        // 메뉴 왼쪽 위가 연 자리다(UE PushMenu 커서 자리 — 22.7a절).
        arranged = contextAnchor_->ArrangeIfNeeded(
            GetGeometry().MakeChild({}, {1, 0, 0, 1, 0, 0}, {}, {}));
    }

    if (arranged && textInput_) {
        // 글자 위치가 정해졌다 — 후보 창을 caret으로 옮긴다.
        textInput_->NotifyLayoutChanged(*this);
    }

    return arranged;
}

const StyleBrush* EditableText::FocusOutlineBrush() const noexcept {
    return nullptr;
}

bool EditableText::SupportsKeyboardFocus() const noexcept {
    return true;
}

void EditableText::OnFocusReceived(uint32 user) noexcept {
    // 문맥 메뉴에서 돌아오는 초점이다 — 초점을 잃은 적이 없는 것처럼 둔다(UE HandleFocusReceived
    // ActiveContextMenu 검사, 22.7a절).
    if (contextMenuOpen_ && focused_) {
        return;
    }

    focused_ = true;
    focusUser_ = user;
    // 초점 동안 caret이 깜박인다 — MarkInteraction이 다음 깜박임 경계의 타이머를 둔다(22.5절).
    MarkInteraction();
    RememberFocusText();
    if (selectAllOnFocus_) {
        keepPointerSelection_ = dragging_;
        SelectAllText();
        // 초점 받음의 전체 선택은 스크롤하지 않는다(UE HandleFocusReceived 912–917행 — 22.7a절).
        followCaret_ = false;
    } else {
        // 초점 없이 바뀐 글자는 앞을 보였다 — 이제 타자할 caret 자리를 보인다(22.7a절).
        RequestCaretInView();
    }

    textInput_ = FindTextInputService();
    if (textInput_) {
        textInput_->Activate(*this);
    }

    chord_ = {};
    InvalidatePaint();
    NotifyStateChanged();
}

void EditableText::OnFocusLost(uint32 user) noexcept {
    // 초점이 문맥 메뉴로 갔다 — 확정·선택 해제·IME 끄기를 하지 않는다(UE HandleFocusLost
    // 934–937행). 메뉴가 닫힐 때 초점이 돌아오지 않았으면 그때 처리한다(OnContextMenuOpenChanged).
    if (contextMenuOpen_) {
        return;
    }

    HandleFocusLost(user);
}

void EditableText::OnFocusHolderEnabledChanged(uint32 user, bool enabled) noexcept {
    if (!focused_ || user != focusUser_) {
        return;
    }

    // 비활성 입력란은 값을 바꾸지 않는다 — 조합을 버리고 IME를 끈다(20.5절). 초점은 쥔 채라 확정
    // (Commit)은 하지 않는다. 다시 활성이 되면 IME를 켠다.
    if (!enabled) {
        CancelComposition();
        if (auto service = Move(textInput_)) {
            service->Deactivate(*this);
        }

        return;
    }

    if (!textInput_) {
        textInput_ = FindTextInputService();
        if (textInput_) {
            textInput_->Activate(*this);
        }
    }
}

void EditableText::CommitCompositionForPointer() noexcept {
    // 서비스를 쥐고 Deactivate·Activate한다 — Deactivate가 OS 조합을 완료하고(CPS_COMPLETE) 확정을
    // 적용한다(19.2절). 한국어에서 취소하면 쓰던 음절이 사라지므로 확정이다.
    if (const SharedPtr<TextInputService> service = textInput_) {
        service->Deactivate(*this);
        service->Activate(*this);
    }

    // 서비스가 확정하지 못했으면 미리보기를 그대로 확정한다(19.2절 Deactivate 규칙).
    EndComposition();
}

void EditableText::HandleFocusLost(uint32 user) noexcept {
    if (!focused_ || user != focusUser_) {
        return;
    }

    focused_ = false;
    SetVolatile(false);
    blinkTimer_.Reset();
    dragUnit_ = SelectionUnit::Cluster;
    canRevert_ = false;
    focusText_.Clear();
    keepPointerSelection_ = false;
    chord_ = {};
    dragging_ = false;
    InvalidatePaint();
    NotifyStateChanged();
    // 서비스가 만들던 글자를 확정해 넣은 뒤 끈다(19.2절). Commit(FocusLost)이 그 글자를 본다.
    if (auto service = Move(textInput_)) {
        service->Deactivate(*this);
    }

    EndComposition();
    Commit(TextCommitReason::FocusLost);
}

void EditableText::MoveCaret(usize pos, bool extend) noexcept {
    if (!label_) {
        return;
    }

    // caret을 옮기는 일(타자·이동·포인터·선택)은 상호작용이다 — 깜박임을 처음부터 센다(22.5절).
    MarkInteraction();
    // 다음 배치에서 caret을 보이게 한다(22.7절 — 같은 자리여도 UE처럼 다시 본다).
    RequestCaretInView();

    // 새로 삽입한 코드 포인트가 다음 문자와 한 클러스터로 결합하는 경우 그 끝에 둔다.
    if (pos != 0 && pos < label_->GetText().ByteCount()) {
        for (const auto& cluster : label_->ShapedClusters()) {
            if (cluster.byteEnd >= pos) {
                pos = cluster.byteEnd;
                break;
            }
        }
    }

    if (caret_ != pos || (!extend && anchor_ != pos)) {
        caret_ = pos;
        if (!extend) {
            anchor_ = pos;
        }

        InvalidateArrangement();
        InvalidatePaint();
    }
}

usize EditableText::Adjacent(bool forward) const noexcept {
    return AdjacentFrom(caret_, forward);
}

usize EditableText::AdjacentFrom(usize pos, bool forward) const noexcept {
    usize previous = 0;
    for (const auto& cluster : label_->ShapedClusters()) {
        if (forward && cluster.byteEnd > pos) {
            return cluster.byteEnd;
        }

        if (!forward && cluster.byteEnd >= pos) {
            return previous;
        }

        previous = cluster.byteEnd;
    }

    return previous;
}

usize EditableText::WordStop(bool forward) const noexcept {
    const StringView text = text_.View();
    const usize length = text.ByteCount();
    const auto lineStart = [&](usize pos) noexcept {
        return pos == 0 || text.Data()[pos - 1] == '\n';
    };
    const auto lineEnd = [&](usize pos) noexcept {
        return pos >= length || text.Data()[pos] == '\n';
    };
    if (password_) {
        // UE: 비밀번호면 단어 경계 대신 줄 처음·끝(SlateEditableTextLayout.cpp 1176–1180행).
        usize pos = caret_;
        while (forward ? !lineEnd(pos) : !lineStart(pos)) {
            pos = forward ? pos + 1 : pos - 1;
        }

        return pos;
    }

    Array<usize> breaks(allocator_);
    const bool words = shaper_ && shaper_->FindWordBoundaries(text, breaks) && !breaks.IsEmpty();
    usize pos = AdjacentFrom(caret_, forward);
    for (;;) {
        if (lineStart(pos) || lineEnd(pos)) {
            return pos;
        }

        usize begin = 0;
        usize end = 0;
        if (!words || (WordAt(breaks.View(), pos, begin, end) && begin == pos)) {
            return pos;
        }

        const usize next = AdjacentFrom(pos, forward);
        if (next == pos) {
            return pos;
        }

        pos = next;
    }
}

void EditableText::Replace(usize begin, usize end, StringView insertion) noexcept {
    if (readOnly_ || (begin == end && insertion.IsEmpty())) {
        return;
    }

    const StringView before = text_.View();
    auto left = before.TryLeftBytes(begin);
    auto right = before.TryMidBytes(end);
    if (!left || !right) {
        return;
    }

    StringBuilder<> result(allocator_);
    if (!result.TryAppend(left.Value()) || !result.TryAppend(insertion)) {
        return;
    }

    const usize pos = result.View().ByteCount();
    if (!result.TryAppend(right.Value())) {
        return;
    }

    auto& allocator = allocator_;
    String next(allocator);
    if (!next.TryAssign(result.View()) ||
        (!password_ && !undo_.TryEnsureCapacity(undo_.Size() + 1))) {
        return;
    }

    const usize previousAnchor = anchor_;
    const usize previousCaret = caret_;
    if (!ExchangeText(next)) {
        return;
    }

    if (!password_) {
        if (undo_.Size() == MaxUndoSteps) {
            (void)undo_.TryRemoveAt(0);
        }

        (void)undo_.TryPushBack({Move(next), previousAnchor, previousCaret});
        redo_.Reset();
    }

    MoveCaret(pos, false);
    // 문자열은 콜백에서 다시 편집될 수 있다. 이 호출이 소유한 스냅샷을 전달한다.
    NotifyChanged(result.View());
}

void EditableText::CancelComposition() noexcept {
    if (composing_) {
        AbandonComposition();
        (void)ShapeText(text_.View(), fontSize_, password_);
    }
}

Result<void> EditableText::AppendInsertion(StringView text, StringBuilder<>& out) const noexcept {
    // 클립보드·IME의 CRLF·CR을 내부 LF로 맞춘다. 한 줄 입력에서는 줄 경계가 공백이 된다.
    auto points = text.TryCodePoints();
    if (!points) {
        return Result<void>::Failure(points.Error());
    }

    bool carriageReturn = false;
    for (auto point : points.Value()) {
        if (point == '\n' && carriageReturn) {
            carriageReturn = false;
            continue;
        }

        carriageReturn = point == '\r';
        if (carriageReturn || point == '\n') {
            point = multiline_ ? '\n' : ' ';
        }

        auto appended = out.TryAppendCodePoint(point);
        if (!appended) {
            return appended;
        }
    }

    return Result<void>::Success();
}

void EditableText::Paste(usize begin, usize end, StringView text) noexcept {
    StringBuilder<> clean(allocator_);
    if (!text.IsEmpty() && AppendInsertion(text, clean)) {
        Replace(begin, end, clean.View());
    }
}

usize EditableText::ByteOffset(uint32 index) const noexcept {
    return text_input::ToByteOffset(label_->GetText(), index);
}

bool EditableText::IsReadOnly() const noexcept {
    return readOnly_;
}

bool EditableText::AllowsInputMethod() const noexcept {
    return !readOnly_ && !password_;
}

bool EditableText::IsComposing() const noexcept {
    return composing_;
}

uint32 EditableText::GetTextLength() const noexcept {
    return label_ ? text_input::Utf16Length(label_->GetText()) : 0;
}

void EditableText::GetSelection(uint32& begin, uint32& length) const noexcept {
    if (!label_) {
        begin = 0;
        length = 0;
        return;
    }

    const StringView text = label_->GetText();
    const uint32 first = text_input::ToUtf16Index(text, anchor_ < caret_ ? anchor_ : caret_);
    const uint32 last = text_input::ToUtf16Index(text, anchor_ < caret_ ? caret_ : anchor_);
    begin = first;
    length = last - first;
}

void EditableText::SetSelection(uint32 begin, uint32 length) noexcept {
    const usize first = ByteOffset(begin);
    const usize last = ByteOffset(begin + length);
    MoveCaret(first, false);
    MoveCaret(last, true);
}

Result<void> EditableText::GetText(uint32 begin, uint32 length,
                                   Array<char16_t>& out) const noexcept {
    // 범위 밖은 InvalidArgument다(TextInputContext 계약 — TSF 거울이 길이를 믿고 읽는다).
    const uint64 end = static_cast<uint64>(begin) + length;
    if (end > GetTextLength()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (!label_) {
        return Result<void>::Success();
    }

    const StringView text = label_->GetText();
    const usize first = ByteOffset(begin);
    const usize last = ByteOffset(begin + length);
    return text_input::AppendUtf16(text.SliceBytes(first, last - first), out);
}

void EditableText::SetText(uint32 begin, uint32 length, Span<const char16_t> text) noexcept {
    const usize first = ByteOffset(begin);
    const usize last = ByteOffset(begin + length);
    StringBuilder<> utf8(allocator_);
    StringBuilder<> insertion(allocator_);
    if (!text_input::AppendUtf8(text, utf8) || !AppendInsertion(utf8.View(), insertion)) {
        return;
    }

    if (!composing_) {
        // 조합 밖의 바꾸기(TSF 재변환 등)는 편집 하나다.
        Replace(first, last, insertion.View());
        return;
    }

    // 미리보기 층만 바꾼다(위젯 글자·이력·변경 알림 없음 — 19.2절).
    const StringView current = preview_.View();
    StringBuilder<> next(allocator_);
    if (!next.TryAppend(current.SliceBytes(0, first)) || !next.TryAppend(insertion.View()) ||
        !next.TryAppend(current.SliceBytes(last, current.ByteCount() - last)) ||
        !preview_.TryAssign(next.View())) {
        return;
    }

    if (ShapeText(preview_.View(), fontSize_, password_)) {
        const usize end = preview_.ByteCount();
        anchor_ = SmallerOffset(anchor_, end);
        caret_ = SmallerOffset(caret_, end);
        InvalidateArrangement();
    }
}

Optional<uint32> EditableText::GetCharacterIndexFromPoint(Vec2 window) const noexcept {
    AffineTransform2D inverse;
    if (!label_->GetGeometry().render.TryInverse(inverse)) {
        return {};
    }

    return text_input::ToUtf16Index(label_->GetText(), label_->HitText(inverse.Apply(window)));
}

bool EditableText::GetTextBounds(uint32 begin, uint32 length, Box2<float>& window) const noexcept {
    const auto first = label_->CaretPosition(ByteOffset(begin), false);
    // 비지 않은 범위의 끝 caret은 앞 줄 쪽이다(soft line 끝에서 끝나는 범위가 다음 줄로 넘어가
    // 여러 줄로 보이지 않게 — UE GetLocationAt(End, false)는 다음 줄 시작으로 본다, 20.12절).
    const auto last = label_->CaretPosition(ByteOffset(begin + length), length != 0);
    if (!first || !last) {
        return false;
    }

    // UE FTextInputMethodContext::GetTextBounds(SlateEditableTextLayout.cpp 4201–4211행): 한 줄이면
    // 두 caret 사이, 여러 줄이면 x는 0부터 글의 그린 폭(UE GetDrawSize().X = DrawWidth)이다. 세로는
    // 시작 줄 위부터 끝 줄 아래까지다(UE 식은 한 줄 위로 어긋나 후보 창이 조합 글자를 덮는다 —
    // 20.12절 의도한 차이).
    const Vec2 head = first.Value();
    const Vec2 tail = last.Value();
    const float top = math::Min(head.y, tail.y);
    const float bottomTop = math::Max(head.y, tail.y);
    const float bottom =
        bottomTop + EditableLineHeightAt(label_->Layout(), bottomTop, label_->LineHeight());
    const bool singleLine = head.y == tail.y;
    const Vec2 low{singleLine ? math::Min(head.x, tail.x) : 0.0f, top};
    const Vec2 high{singleLine ? math::Max(head.x, tail.x) : label_->Layout().DrawWidth(), bottom};
    const auto& render = label_->GetGeometry().render;
    const Vec2 a = render.Apply(low);
    const Vec2 b = render.Apply(high);
    window = {{math::Min(a.x, b.x), math::Min(a.y, b.y)},
              {math::Max(a.x, b.x), math::Max(a.y, b.y)}};
    return true;
}

bool EditableText::GetScreenBounds(Box2<float>& window) const noexcept {
    const auto& geometry = GetGeometry();
    const Vec2 a = geometry.render.Apply({0, 0});
    const Vec2 b = geometry.render.Apply(geometry.size);
    window = {{math::Min(a.x, b.x), math::Min(a.y, b.y)},
              {math::Max(a.x, b.x), math::Max(a.y, b.y)}};
    return true;
}

void EditableText::BeginComposition() noexcept {
    if (composing_ || !preview_.TryAssign(label_->GetText())) {
        return;
    }

    composing_ = true;
    preCompositionAnchor_ = anchor_;
    preCompositionCaret_ = caret_;
    compositionBegin_ = compositionEnd_ = anchor_ < caret_ ? anchor_ : caret_;
}

void EditableText::UpdateCompositionRange(uint32 begin, uint32 length) noexcept {
    compositionBegin_ = ByteOffset(begin);
    compositionEnd_ = ByteOffset(begin + length);
    InvalidatePaint();
}

void EditableText::EndComposition() noexcept {
    if (!composing_) {
        return;
    }

    // 미리보기를 한 번 확정한다: 글자 교체, 편집 이력 하나(조합 전 선택), 변경 알림 한 번.
    composing_ = false;
    const usize anchor = anchor_;
    const usize caret = caret_;
    if (readOnly_ || preview_.View() == text_.View()) {
        (void)ShapeText(text_.View(), fontSize_, password_);
        const usize end = text_.ByteCount();
        MoveCaret(SmallerOffset(anchor, end), false);
        MoveCaret(SmallerOffset(caret, end), true);
        preview_.Clear();
        return;
    }

    auto& allocator = allocator_;
    String next(allocator);
    auto snapshot = preview_.TryClone(allocator);
    if (!snapshot || !next.TryAssign(preview_.View()) ||
        (!password_ && !undo_.TryEnsureCapacity(undo_.Size() + 1)) || !ExchangeText(next)) {
        // 확정하지 못했다(메모리 부족) — 조합 전 글자로 돌린다.
        (void)ShapeText(text_.View(), fontSize_, password_);
        MoveCaret(SmallerOffset(preCompositionCaret_, text_.ByteCount()), false);
        preview_.Clear();
        return;
    }

    if (!password_) {
        if (undo_.Size() == MaxUndoSteps) {
            (void)undo_.TryRemoveAt(0);
        }

        // ExchangeText가 바꾼 뒤 next는 조합 전 글자다.
        (void)undo_.TryPushBack({Move(next), preCompositionAnchor_, preCompositionCaret_});
        redo_.Reset();
    }

    preview_.Clear();
    MoveCaret(anchor, false);
    MoveCaret(caret, true);
    NotifyChanged(snapshot.Value().View());
}

void EditableText::ClearHistory() noexcept {
    undo_.Reset();
    redo_.Reset();
}

void EditableText::RestoreHistory(bool redo) noexcept {
    auto& from = redo ? redo_ : undo_;
    auto& to = redo ? undo_ : redo_;
    if (readOnly_ || password_ || from.IsEmpty() || !to.TryEnsureCapacity(to.Size() + 1)) {
        return;
    }

    const usize previousAnchor = anchor_;
    const usize previousCaret = caret_;
    auto& state = from[from.Size() - 1];
    auto snapshot = state.text.TryClone(allocator_);
    if (!snapshot || !ExchangeText(state.text)) {
        return;
    }

    MoveCaret(state.anchor, false);
    MoveCaret(state.caret, true);
    (void)to.TryPushBack({Move(state.text), previousAnchor, previousCaret});
    (void)from.TryPopBack();
    NotifyChanged(snapshot.Value().View());
}

bool EditableText::OnPreviewKeyChord(uint32 user, const input::InputEvent&,
                                     KeyChord chord) noexcept {
    if (focused_ && focusUser_ == user) {
        chord_ = chord;
    }

    return false;
}

KeyReply EditableText::OnKeyEvent(const KeyEvent& key) noexcept {
    const uint32 user = key.user;
    const input::InputEvent& event = key.input;
    if (!focused_ || focusUser_ != user) {
        return Element::OnKeyEvent(key);
    }

    const usize begin = anchor_ < caret_ ? anchor_ : caret_;
    const usize end = anchor_ < caret_ ? caret_ : anchor_;
    if (composing_) {
        // 조합 중의 방향키·삭제·Enter는 IME가 처리한다. 확정은 텍스트 입력 문맥으로 온다.
        return KeyReply::Handled();
    }

    // 키 가로채기는 조합 밖에서만 본다(조합 키는 IME 몫이다).
    if (keyPreview_) {
        if (const KeyReply previewed = keyPreview_.Execute(key); previewed.IsHandled()) {
            return previewed;
        }
    }

    if (event.type == input::InputEventType::Text) {
        // 플랫폼은 Enter·Backspace의 제어 문자도 보낼 수 있다. 편집 명령은 KeyDown에서만 처리한다.
        if (event.codePoint >= FirstPrintableCodePoint && event.codePoint != DeleteCodePoint) {
            StringBuilder<> value(allocator_);
            if (value.TryAppendCodePoint(event.codePoint)) {
                Replace(begin, end, value.View());
            }
        }

        return KeyReply::Handled();
    }

    using input::Key;
    if (event.type != input::InputEventType::KeyDown) {
        return Element::OnKeyEvent(key);
    }

    const bool extend = chord_.shift;
    const bool command = (chord_.control || chord_.super) && !chord_.alt;
    if (!chord_.control && !chord_.super && !chord_.alt && KeyTypesText(event.key)) {
        // 곧 Text 사건으로 글자가 들어온다 — 누름을 삼켜 위 요소의 키 바인딩(viewport W·E·R,
        // Outliner 명령)이 받지 않게 한다(UE FSlateEditableTextLayout::HandleKeyDown 끝 "Absorb
        // this event so it is not bubbled").
        return KeyReply::Handled();
    }

    switch (event.key) {
    case Key::C:
    case Key::X:
    case Key::V: {
        if (!command) {
            return Element::OnKeyEvent(key);
        }

        if (event.key == Key::V) {
            PasteClipboard();
        } else {
            CopySelection(event.key == Key::X);
        }

        break;
    }
    case Key::F10:
        // Shift+F10은 caret 자리에 문맥 메뉴를 연다(Windows 관례 — 22.7a절).
        if (!chord_.shift || command || chord_.alt) {
            return Element::OnKeyEvent(key);
        }

        if (label_) {
            const auto at = label_->CaretPosition(caret_, false);
            const Vec2 point = at ? at.Value() : Vec2{};
            (void)OpenContextMenu({padding_.x - scroll_.x + point.x,
                                   padding_.y - scroll_.y + point.y + label_->LineHeight()},
                                  FocusCause::Navigation);
        }

        break;
    case Key::Z:
    case Key::Y:
        if (!command) {
            return Element::OnKeyEvent(key);
        }

        RestoreHistory(event.key == Key::Y || extend);
        break;
    case Key::A:
        if (!command) {
            return Element::OnKeyEvent(key);
        }

        SelectAllText();
        break;
    case Key::Left:
    case Key::Right: {
        const bool forward = event.key == Key::Right;
        // Ctrl(macOS Cmd)이면 단어 단위다(UE ECursorMoveGranularity::Word — 1067·1087행).
        if (command) {
            MoveCaret(WordStop(forward), extend);
        } else {
            MoveCaret(!extend && begin != end ? (forward ? end : begin) : Adjacent(forward),
                      extend);
        }

        break;
    }
    case Key::Home:
    case Key::End:
    case Key::Up:
    case Key::Down: {
        auto pos = label_->CaretPosition(caret_, false);
        if (!pos) {
            return KeyReply::Handled();
        }

        Vec2 point = pos.Value();
        if (event.key == Key::Up || event.key == Key::Down) {
            if (!multiline_) {
                return Element::OnKeyEvent(key);
            }

            point.y += (event.key == Key::Up ? -0.5f : 1.5f) * label_->LineStride();
        } else {
            point.x = event.key == Key::Home ? -1.0f : NumericLimits<float>::Max();
            point.y += 0.5f * label_->LineStride();
        }

        MoveCaret(label_->HitText(point), extend);
        break;
    }
    case Key::Backspace:
        // 선택이 없으면 Ctrl은 앞 단어까지, 아니면 앞 클러스터를 지운다(UE 1240–1255행).
        Replace(begin == end ? (command ? WordStop(false) : Adjacent(false)) : begin, end, {});
        break;
    case Key::Delete:
        Replace(begin, begin == end ? (command ? WordStop(true) : Adjacent(true)) : end, {});
        break;
    case Key::Escape:
        return KeyReply::FromHandled(RevertToFocusText());
    case Key::Enter:
    case Key::NumpadEnter:
        if (multiline_) {
            Replace(begin, end, "\n");
        } else if (!event.repeat) {
            RememberFocusText();
            if (selectAllOnCommit_) {
                SelectAllText();
            }

            Commit(TextCommitReason::Enter);
        }
        break;
    default:
        return Element::OnKeyEvent(key);
    }

    return KeyReply::Handled();
}

usize EditableText::PointerOffset(Vec2 point) const noexcept {
    AffineTransform2D inverse;
    return label_->GetGeometry().render.TryInverse(inverse) ? label_->HitText(inverse.Apply(point))
                                                            : caret_;
}

PointerReply EditableText::OnPointerEvent(const PointerEvent& event) noexcept {
    // 조합 중 누름은 조합을 확정한 뒤 평소대로 처리한다(UE MoveCursor 2386–2395행 — 22.12절).
    if (composing_ && event.type == PointerEventType::Down) {
        CommitCompositionForPointer();
    }

    if ((event.source == PointerSource::Mouse && event.button == input::MouseButton::Right &&
         event.type != PointerEventType::Wheel) ||
        (rightPressed_ && event.pointerId == rightPointer_ && event.userId == rightUser_)) {
        return OnRightPointer(event);
    }

    if (event.type == PointerEventType::Wheel) {
        // 여러 줄이 넘칠 때만 세로로 옮긴다. 끝이라 못 옮기면 바깥 스크롤로 넘긴다(UE
        // SMultiLineEditableText::OnMouseWheel 862–884행). 조합 중에도 스크롤은 된다.
        if (!multiline_ || !math::IsFinite(event.wheel) || !label_) {
            return {};
        }

        const float before = scroll_.y;
        SetScrollOffset(scroll_.y - event.wheel * WheelScrollStep);
        return {.handled = scroll_.y != before};
    }

    if (composing_) {
        return {.handled = true};
    }

    if (event.type == PointerEventType::Down && !dragging_ &&
        (event.source != PointerSource::Mouse || event.button == input::MouseButton::Left)) {
        pointerAnchor_ = PointerOffset(event.position);
        keepPointerSelection_ = false;
        dragUnit_ = event.clickCount >= LineClickCount   ? SelectionUnit::Line
                    : event.clickCount == WordClickCount ? SelectionUnit::Word
                                                         : SelectionUnit::Cluster;
        usize begin = pointerAnchor_;
        usize end = pointerAnchor_;
        if (dragUnit_ != SelectionUnit::Cluster && UnitAt(pointerAnchor_, dragUnit_, begin, end)) {
            // 단어·줄을 고른다(UE SelectWordAt — 끝에 caret). 끌면 그 단위로 넓힌다.
            unitBegin_ = begin;
            unitEnd_ = end;
            MoveCaret(begin, false);
            MoveCaret(end, true);
        } else {
            dragUnit_ = SelectionUnit::Cluster;
            MoveCaret(pointerAnchor_, false);
        }

        dragging_ = true;
        dragSource_ = event.source;
        dragPointer_ = event.pointerId;
        dragUser_ = event.userId;
        return {.handled = true, .capture = true};
    }

    if (dragging_ && dragSource_ == event.source && dragPointer_ == event.pointerId &&
        dragUser_ == event.userId) {
        if ((event.type == PointerEventType::Move || event.type == PointerEventType::Up) &&
            dragUnit_ != SelectionUnit::Cluster) {
            usize begin = 0;
            usize end = 0;
            if (UnitAt(PointerOffset(event.position), dragUnit_, begin, end)) {
                ExtendUnitSelection(begin, end);
            }
        } else if (event.type == PointerEventType::Move || event.type == PointerEventType::Up) {
            const usize offset = PointerOffset(event.position);
            if (!keepPointerSelection_ || offset != pointerAnchor_) {
                if (keepPointerSelection_) {
                    MoveCaret(pointerAnchor_, false);
                    keepPointerSelection_ = false;
                }

                MoveCaret(offset, true);
            }
        }

        if (event.type == PointerEventType::Up || event.type == PointerEventType::Cancel) {
            dragging_ = false;
            dragUnit_ = SelectionUnit::Cluster;
            return {.handled = true, .releaseCapture = true};
        }

        return {.handled = true};
    }

    return {};
}

bool EditableText::UnitAt(usize offset, SelectionUnit unit, usize& begin,
                          usize& end) const noexcept {
    const StringView text = text_.View();
    const usize length = text.ByteCount();
    if (unit == SelectionUnit::Cluster || offset > length) {
        return false;
    }

    // 비밀번호는 가린 글자의 단어 길이를 드러내지 않도록 단어도 전체다(22.4절).
    if (unit == SelectionUnit::Line || password_) {
        if (password_ || !multiline_) {
            begin = 0;
            end = length;
            return true;
        }

        // 논리 줄(줄바꿈 사이)이다. 줄바꿈 자체는 넣지 않는다.
        begin = offset;
        while (begin > 0 && text.Data()[begin - 1] != '\n') {
            --begin;
        }

        end = offset;
        while (end < length && text.Data()[end] != '\n') {
            ++end;
        }

        return true;
    }

    Array<usize> breaks(allocator_);
    if (!shaper_ || !shaper_->FindWordBoundaries(text, breaks) || breaks.IsEmpty()) {
        return false;
    }

    return WordAt(breaks.View(), offset, begin, end);
}

bool EditableText::WordAt(Span<const usize> breaks, usize offset, usize& begin,
                          usize& end) const noexcept {
    return FindWordAt(text_.View(), breaks, offset, begin, end);
}

void EditableText::ExtendUnitSelection(usize begin, usize end) noexcept {
    // 처음 고른 단위보다 앞이면 처음 단위의 끝에서 앞으로, 아니면 처음 단위의 시작에서 뒤로 넓힌다.
    if (begin < unitBegin_) {
        MoveCaret(unitEnd_, false);
        MoveCaret(begin, true);
    } else {
        MoveCaret(unitBegin_, false);
        MoveCaret(end > unitEnd_ ? end : unitEnd_, true);
    }
}

void EditableText::MarkInteraction() noexcept {
    lastInteraction_ = FindFrameTime().current;
    InvalidatePaint();
    if (focused_) {
        ScheduleCaretBlink();
    }
}

void EditableText::ScheduleCaretBlink() noexcept {
    if (!focused_) {
        blinkTimer_.Reset();
        return;
    }

    Application* app = Application::Find(*this);
    // 타이머 주인 참조다(루트면 Application이 쥔 루트 참조).
    SharedPtr<Element> self = Parent() ? Parent()->FindChild(this) : SharedPtr<Element>{};
    if (!self && app && app->GetRoot().Get() == this) {
        self = app->GetRoot();
    }

    if (!app || !self) {
        // Application 타이머가 없는 트리다 — 매 프레임 다시 기록한다(그 호스트가 프레임을 돌린다).
        blinkTimer_.Reset();
        SetVolatile(true);
        return;
    }

    // 다음 경계까지다(UE는 0.5초 active timer — 상호작용과 어긋나 최대 반주기 늦게 보인다. Rocks는
    // 경계에 맞춰 깬다, 22.5절).
    const double elapsed = math::Max(0.0, FindFrameTime().current - lastInteraction_);
    double edge = CaretBlinkFirstEdge;
    if (elapsed >= edge) {
        edge += CaretBlinkHalfPeriod * (math::Floor((elapsed - edge) / CaretBlinkHalfPeriod) + 1);
    }

    const double delay = edge - elapsed + CaretBlinkEdgeSlack;
    if (blinkTimer_ && app->RescheduleTimer(*blinkTimer_, delay)) {
        SetVolatile(false);
        return;
    }

    auto timer = app->StartTimer(self, delay, Delegate<void()>::CreateLambda([this]() noexcept {
                                     InvalidatePaint();
                                     ScheduleCaretBlink();
                                 }));
    if (!timer) {
        Log::Warning(LogEditableText,
                     "The caret blink timer could not start ({Error}); repainting every frame",
                     ErrorCodeName(timer.Error()));
        blinkTimer_.Reset();
        SetVolatile(true);
        return;
    }

    blinkTimer_ = Move(timer.Value());
    SetVolatile(false);
}

float EditableText::EmptyLineHeight(float size) noexcept {
    if (!shaper_) {
        return size;
    }

    if (emptyLineSize_ == size && emptyLineHeight_ > 0) {
        return emptyLineHeight_;
    }

    // 실패도 기억한다 — 같은 크기로 프레임마다 다시 재고 경고를 되풀이하지 않는다(글꼴 크기를
    // 바꾸면 다시 잰다).
    auto measured = shaper_->MeasureLineHeight(allocator_, size);
    emptyLineSize_ = size;
    if (!measured) {
        Log::Warning(LogEditableText,
                     "The empty line height could not be measured ({Error}); using the font size",
                     ErrorCodeName(measured.Error()));
        emptyLineHeight_ = size;
        return size;
    }

    emptyLineHeight_ = measured.Value();
    return emptyLineHeight_;
}

bool EditableText::IsCaretVisible() const noexcept {
    // UE: 상호작용 뒤 CaretBlinkPauseTime은 늘 보이고, 그 뒤는 RoundToFloat(MakePulsatingValue(t,
    // BlinksPerSecond))가 1일 때만 보인다 — 0.5 + 0.5·sin(π/2 + 2π·t·BlinksPerSecond)를 반올림한
    // 켜짐·꺼짐 사각파다.
    const double elapsed = FindFrameTime().current - lastInteraction_;
    if (!(elapsed >= 0) || elapsed < CaretBlinkPauseTime) {
        return true;
    }

    const double phase =
        math::Pi<double> * 0.5 + 2.0 * math::Pi<double> * elapsed * BlinksPerSecond;
    const double pulse = 0.5 + 0.5 * math::Sin(phase);
    return math::Floor(pulse + 0.5) >= 1.0;
}

void EditableText::OnPointerCaptureLost(PointerSource source, uint32 user,
                                        uint32 pointer) noexcept {
    if (source == dragSource_ && user == dragUser_ && pointer == dragPointer_) {
        dragging_ = false;
    }

    // 오른쪽 누름을 잃으면 메뉴를 열지 않는다(놓기가 오지 않는다). 소프트웨어 커서도 지운다.
    if (rightPressed_ && source == PointerSource::Mouse && user == rightUser_ &&
        pointer == rightPointer_) {
        if (rightScrolling_) {
            InvalidatePaint();
        }

        rightPressed_ = false;
        rightScrolling_ = false;
        rightTravel_ = 0;
    }
}

Result<void> EditableText::OnPaint(PaintList& list, int32 layer) const noexcept {
    if (!focused_ || (!composing_ && caret_ == anchor_)) {
        return Result<void>::Success();
    }

    // 조합 중에는 조합 범위에 밑줄, 아니면 선택 영역을 칠한다.
    const usize begin = composing_ ? compositionBegin_ : (caret_ < anchor_ ? caret_ : anchor_);
    const usize end = composing_ ? compositionEnd_ : (anchor_ > caret_ ? anchor_ : caret_);
    // 조합 밑줄은 조합이 한 hard line 안이고 caret이 조합 범위 안(양 끝 포함)일 때만 긋는다(UE
    // SlateEditableTextLayout.cpp 2788–2797행). soft wrap으로 나뉜 줄마다 아래에서 긋는다.
    if (composing_ && (begin >= end || caret_ < begin || caret_ > end ||
                       EditableRangeCrossesHardLine(label_->GetText(), begin, end))) {
        return Result<void>::Success();
    }

    // 선택 바탕은 스타일 selection(UE SelectionBackgroundColor), 조합 밑줄은 스타일
    // composition이다.
    const LinearColor color = (composing_ ? style_.composition : style_.selection)
                                  .Resolve(list.Theme(), list.ColorContext());
    const auto& layout = label_->Layout();
    for (const auto& line : layout.Lines()) {
        for (usize i = 0; i < line.visualCount; ++i) {
            const auto& visual = layout.VisualClusters()[line.firstVisual + i];
            const auto cluster = label_->ShapedClusters()[visual.logicalIndex];
            if (begin >= cluster.byteEnd || cluster.byteEnd > end || visual.advance <= 0) {
                continue;
            }

            if (!composing_) {
                const auto box = label_->GetGeometry().MakeChild(
                    {visual.advance, line.height}, {1, 0, 0, 1, visual.x, line.y}, {}, {});
                auto added = list.TryAddBox({box, color, layer});
                if (!added) {
                    return added;
                }

                continue;
            }

            // 조합 점선이다(공용 1 px 점선 — 27.7절과 같은 무늬). 무늬 위상은 줄 왼쪽 끝 기준이라
            // 클러스터 경계에서 끊기지 않는다.
            const float thickness = CompositionUnderlineThickness;
            const float y = line.y + label_->LineHeight() - thickness;
            auto added = PaintDottedLine(list, label_->GetGeometry(), visual.x,
                                         visual.x + visual.advance, y, thickness, 0, color, layer);
            if (!added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> EditableText::OnPaintOverlay(PaintList& list, int32 layer) const noexcept {
    // 오른쪽 끌기 스크롤 중이면 소프트웨어 커서(잡은 손)를 그 자리 가운데에 그린다(UE
    // SMultiLineEditableText OnPaint "SoftwareCursor_Grab" — 23.5절). 진짜 커서는 숨어 있다.
    if (rightScrolling_) {
        const Vec2 size = icons::Icon16;
        const auto cursor = GetGeometry().MakeChild(
            size,
            {1, 0, 0, 1, softwareCursor_.x - size.x * 0.5f, softwareCursor_.y - size.y * 0.5f}, {},
            {});
        const StyleBrush grab = StyleBrush::SvgForeground(icons::CursorGrab, size);
        auto painted = list.TryAddBrush(cursor, grab.Resolve(list.Theme(), list.ColorContext()),
                                        LinearColor{1, 1, 1, 1}, layer);
        if (!painted) {
            return painted;
        }
    }

    // 문맥 메뉴가 열린 동안은 caret을 그리지 않는다(초점이 메뉴에 있다 — 22.7a절).
    if (!focused_ || contextMenuOpen_ || !IsCaretVisible()) {
        return Result<void>::Success();
    }

    const auto pos = label_->CaretPosition(caret_, false);
    const auto point = pos ? pos.Value() : Vec2{};
    const float height = label_->LineHeight();
    const float width = CaretWidth();
    const auto caret =
        label_->GetGeometry().MakeChild({width, height}, {1, 0, 0, 1, point.x, point.y}, {}, {});
    return list.TryAddBox({caret, style_.caret.Resolve(list.Theme(), list.ColorContext()), layer});
}

} // namespace rocks::ui
