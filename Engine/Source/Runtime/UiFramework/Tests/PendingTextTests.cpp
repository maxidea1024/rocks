#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include <UiCore/PaintList.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

#include "BasicsBench.h"
#include "TextContextTestSupport.h"

// 글꼴 에셋을 아직 읽는 중인 글자다(Docs/Design/UiToolkit 53.21.4절). 셰이퍼가 SetPendingText로
// 답한 동안 레이블·편집 칸·리치 텍스트가 원문은 지키고 자리는 비우는지, 준비되면 스스로 다시
// 셰이핑하는지 본다.

namespace rocks::ui::pending_text_tests {

constexpr float PendingFontSize = 10.0f;
// 시험 셰이퍼의 글자 폭과 줄 높이다.
constexpr float PendingAdvance = PendingFontSize * DefaultTestAdvanceScale;
constexpr float PendingLineHeight = PendingFontSize * DefaultTestLineHeightScale;
constexpr uint32 PendingUser = 0;
// 작은 문자열 저장소를 넘겨 할당이 일어나는 글이다.
constexpr StringView LongText = "A sentence that is long enough to need its own allocation.";

// 할당을 하나씩 실패시켜 볼 때의 상한이다(이보다 많이 할당하지 않는다).
constexpr uint64 MaxFailedAttempts = 200;

// 요소 하나와 글꼴 준비를 바꾸는 셰이퍼다. 공급자는 Application보다 오래 산다.
struct PendingBench {
    SystemAllocator providerAllocator;
    SwitchingTextContextProvider provider{providerAllocator};
    BasicsBench basics;

    PendingBench() noexcept {
        basics.shaper = MakeShaper(basics.allocator);
        basics.app.SetTextContextProvider(&provider);
    }

    // 단언이 중간에 돌아가도 앱이 공급자보다 먼저 정리된다.
    ~PendingBench() noexcept {
        basics.app.Shutdown();
    }

    Allocator& Memory() noexcept {
        return basics.allocator;
    }

    RichTestShaper& Fonts() noexcept {
        return *basics.shaper;
    }

    bool SetReady(bool ready) noexcept {
        SetTestFontReady(basics.app, *basics.shaper, ready);
        return basics.Frame();
    }
};

// 편집 칸 하나와 초점이다.
struct PendingEditBench : PendingBench {
    SharedPtr<EditableText> editor;

    bool Build(StringView text, bool ready, bool multiline = false, bool password = false,
               bool focus = true) noexcept {
        if (!basics.shaper) {
            return false;
        }

        Fonts().pending = !ready;
        auto made = SharedPtr<EditableText>::TryMake(Memory(), Memory(), basics.shaper, Platform{},
                                                     multiline);
        if (!made || !made.Value()->SetPassword(password) ||
            !made.Value()->Initialize(text, FontStyle{.size = PendingFontSize})) {
            return false;
        }

        editor = made.Value();
        return basics.Make(editor) && (!focus || basics.app.SetFocus(PendingUser, *editor)) &&
               basics.Frame();
    }

    void Type(uint32 codePoint) noexcept {
        (void)editor->SendKey(PendingUser, input::InputEvent::Text(codePoint));
    }

    KeyReply Press(input::Key key, KeyChord chord = {}) noexcept {
        return editor->SendKey(PendingUser, input::InputEvent::KeyDown(key), chord);
    }

    bool Selects(uint32 begin, uint32 length) const noexcept {
        uint32 selectedBegin = 0;
        uint32 selectedLength = 0;
        editor->GetSelection(selectedBegin, selectedLength);
        return selectedBegin == begin && selectedLength == length;
    }

    // 초점 있는 칸이 덧그리는 상자의 수다(caret).
    usize OverlayBoxes() noexcept {
        PaintList list(Memory());
        return editor->OnPaintOverlay(list, 0) ? list.Boxes().Size() : MaxSize;
    }
};

// <box/>를 고정 크기 버튼으로 바꾼다(마지막 버튼을 기억한다).
class PendingBoxDecorator final : public RichTextDecorator {
public:
    bool Supports(const RichTextTagView& tag) const noexcept override {
        return tag.Name() == "box";
    }

    Result<RichTextDecoration> Decorate(Allocator& allocator, const RichTextTagView&,
                                        const FontStyle&) noexcept override {
        auto made = SharedPtr<Button>::TryMake(allocator, allocator);
        if (!made) {
            return Result<RichTextDecoration>::Failure(made.Error());
        }

        button = made.Value();
        button->SetDesiredSize({10, 10});
        RichTextDecoration decoration;
        decoration.object = true;
        decoration.element = button;
        decoration.baselineOffset = 0.0f;
        return Result<RichTextDecoration>::Success(Move(decoration));
    }

    SharedPtr<Button> button;
};

struct PendingRichBench : PendingBench {
    SharedPtr<RichText> rich;
    SharedPtr<PendingBoxDecorator> boxes;

    bool Build(StringView markup, bool ready) noexcept {
        if (!basics.shaper) {
            return false;
        }

        Fonts().pending = !ready;
        auto made = SharedPtr<RichText>::TryMake(Memory(), Memory(), basics.shaper);
        auto decorator = SharedPtr<PendingBoxDecorator>::TryMake(Memory());
        if (!made || !decorator || !made.Value()->Initialize({.font = {.size = PendingFontSize}}) ||
            !made.Value()->AddDecorator(decorator.Value())) {
            return false;
        }

        rich = made.Value();
        boxes = decorator.Value();
        return (markup.IsEmpty() || rich->SetText(Text::FromValue(markup))) && basics.Make(rich) &&
               basics.Frame();
    }
};

// 원문은 남고 모양은 모두 비며, 다음 SetShapedText가 상태를 푼다.
TEST(UiFramework_PendingLabelKeepsItsTextAndTakesNoRoom) {
    SystemAllocator allocator;
    const SharedPtr<RichTestShaper> shaper = MakeShaper(allocator);
    REQUIRE(shaper);
    TextLabel label(allocator);
    CHECK(!label.IsTextPending());
    REQUIRE(label.ShapeValue(*shaper, "abc", PendingFontSize));
    REQUIRE(label.SetSelectionRange(0, 2, ColorRef::Specified({0, 0, 1, 1}), 1));
    CHECK(label.ShapedClusters().Size() == 3);

    REQUIRE(label.SetPendingText("새 글"));
    CHECK(label.IsTextPending() && label.GetText() == "새 글");
    CHECK(label.ShapedClusters().IsEmpty() && label.LineHeight() == 0);
    CHECK(label.ComputeDesiredSize(1) == Vec2(0, 0));
    CHECK(label.DefaultAccessibleText().SourcePattern() == "새 글");
    REQUIRE(label.Prepass(1));
    REQUIRE(label.Arrange(Geometry::Root({100, 100}, {})));
    CHECK(!label.IsTruncated() && !label.IsElided());
    CHECK(!label.CaretPosition(0, false));
    PaintList list(allocator);
    REQUIRE(label.OnPaint(list, 0));
    CHECK(list.Boxes().IsEmpty());

    // 잘못된 UTF-8은 거부하고 앞 상태를 둔다.
    const char broken[] = {static_cast<char>(0xC3)};
    CHECK(label.SetPendingText(StringView(broken, 1)).Error() == ErrorCode::InvalidArgument);
    CHECK(label.IsTextPending() && label.GetText() == "새 글");

    REQUIRE(label.ShapeValue(*shaper, "새 글", PendingFontSize));
    CHECK(!label.IsTextPending() && label.ShapedClusters().Size() == 3);
    CHECK(label.ComputeDesiredSize(1) == Vec2(3 * PendingAdvance, PendingLineHeight));
}

// 할당에 실패하면 보이던 글자가 그대로다.
TEST(UiFramework_PendingLabelSurvivesAllocationFailure) {
    SystemAllocator system;
    test::NFailAllocator allocator(system);
    const SharedPtr<RichTestShaper> shaper = MakeShaper(system);
    REQUIRE(shaper);
    TextLabel label(allocator);
    REQUIRE(label.ShapeValue(*shaper, "abc", PendingFontSize));
    allocator.FailOnAttempt(1);
    CHECK(label.SetPendingText(LongText).Error() == ErrorCode::OutOfMemory);
    allocator.DisableFailure();
    CHECK(!label.IsTextPending() && label.GetText() == "abc");
    CHECK(label.ShapedClusters().Size() == 3 && label.LineHeight() == PendingLineHeight);
    REQUIRE(label.SetPendingText(LongText));
    CHECK(label.IsTextPending() && label.GetText() == LongText);
}

// 셰이퍼가 준비 중이라 답해도 묶음은 남아, 세대가 오르면 스스로 셰이핑한다. 값 글자(ShapeValue)는
// 부른 쪽이 다시 부를 때 세대를 본다.
TEST(UiFramework_PendingLabelReshapesWhenTheFontArrives) {
    PendingBench bench;
    REQUIRE(bench.basics.shaper);
    bench.Fonts().pending = true;
    auto made = MakePlainLabel(bench.Memory(), bench.basics.shaper, Text::FromValue("abc"),
                               PendingFontSize);
    REQUIRE(made);
    TextLabel& label = *made.Value();
    REQUIRE(bench.basics.Make(made.Value()));
    CHECK(label.IsTextBound() && label.IsTextPending() && label.GetText() == "abc");
    CHECK(label.GetDesiredSize() == Vec2(0, 0));

    // 세대가 그대로면 프레임이 지나도 다시 셰이핑하지 않는다.
    const uint32 asked = bench.Fonts().shapeCalls;
    REQUIRE(bench.basics.Frame());
    CHECK(bench.Fonts().shapeCalls == asked);

    REQUIRE(bench.SetReady(true));
    CHECK(label.IsTextBound() && !label.IsTextPending());
    CHECK(label.GetDesiredSize() == Vec2(3 * PendingAdvance, PendingLineHeight));
    // 에셋이 바뀌어 다시 읽는 동안에도 같다.
    REQUIRE(bench.SetReady(false));
    CHECK(label.IsTextBound() && label.IsTextPending());
    CHECK(label.GetDesiredSize() == Vec2(0, 0));

    // 묶음 밖에서 부른 SetPendingText는 SetShapedText처럼 묶음을 푼다.
    REQUIRE(label.SetPendingText("other"));
    CHECK(!label.IsTextBound());

    TextLabel value(bench.Memory());
    REQUIRE(value.ShapeValue(bench.Fonts(), "12", PendingFontSize));
    const uint32 calls = bench.Fonts().shapeCalls;
    REQUIRE(value.ShapeValue(bench.Fonts(), "12", PendingFontSize));
    CHECK(value.IsTextPending() && bench.Fonts().shapeCalls == calls);
    REQUIRE(bench.SetReady(true));
    REQUIRE(value.ShapeValue(bench.Fonts(), "12", PendingFontSize));
    CHECK(!value.IsTextPending() && value.ShapedClusters().Size() == 2);
}

// 빈 줄은 글꼴의 높이만 갖는다. 준비 중이면 빈 글자로 기다리고(오류가 아니다), 글꼴 에셋을 모르는
// 셰이퍼는 거부한다.
TEST(UiFramework_ShaperMakesAnEmptyLine) {
    SystemAllocator allocator;
    const SharedPtr<RichTestShaper> shaper = MakeShaper(allocator);
    REQUIRE(shaper);
    const FontStyle font{.size = PendingFontSize};
    shaper->pending = true;
    TextLabel empty(allocator);
    REQUIRE(shaper->ShapeEmptyLine(allocator, empty, font));
    CHECK(empty.IsTextPending() && empty.GetText().IsEmpty() && empty.LineHeight() == 0);
    shaper->pending = false;
    REQUIRE(shaper->ShapeEmptyLine(allocator, empty, font));
    CHECK(!empty.IsTextPending() && empty.GetText().IsEmpty());
    CHECK(empty.LineHeight() == PendingLineHeight && empty.ShapedClusters().IsEmpty());
    // 잴 수 없는 글꼴이면 앞 줄이 남는다.
    CHECK(!shaper->ShapeEmptyLine(allocator, empty, FontStyle{.size = 0}));
    CHECK(empty.LineHeight() == PendingLineHeight);

    // Shape만 있는 셰이퍼다.
    class PlainShaper final : public TextShaper {
    public:
        Result<void> Shape(TextLabel& label, const Text&, float size) noexcept override {
            return label.SetShapedText({}, {}, {}, size, false);
        }
    };

    PlainShaper plain;
    TextLabel label(allocator);
    const FontStyle asset{.size = PendingFontSize, .font = UiAssetKey{Guid{1, 2}}};
    CHECK(plain.ShapeStyled(label, "a", asset).Error() == ErrorCode::Unsupported);
    const TextShapeRun run[] = {{.byteEnd = 1, .font = asset}};
    CHECK(plain.ShapeRuns(allocator, label, "a", run, {.defaultFont = font}).Error() ==
          ErrorCode::Unsupported);
    CHECK(plain.ShapeStyled(label, "a", font));
}

// 표지만 늦게 준비되면 그동안은 자르기만 하고, 준비되면 표지를 나눠 쓰는 레이블이 모두 줄어든다.
// 레이블은 묶지 않아 글꼴 세대로 스스로 다시 배치하지 않는다.
TEST(UiFramework_ElisionWaitsForAPendingMarker) {
    PendingBench bench;
    REQUIRE(bench.basics.shaper);
    bench.Fonts().pending = true;
    auto marker = MakeEllipsisMarker(bench.Memory(), bench.basics.shaper,
                                     FontStyle{.size = PendingFontSize, .outline = {.size = 1}});
    REQUIRE(marker);
    CHECK(marker.Value()->IsTextPending() && !marker.Value()->GetOutline().IsVisible());

    // 100 px 창보다 넓은 레이블 둘이다.
    bench.Fonts().pending = false;
    auto stack = SharedPtr<VerticalStack>::TryMake(bench.Memory(), bench.Memory());
    auto first = SharedPtr<TextLabel>::TryMake(bench.Memory(), bench.Memory());
    auto second = SharedPtr<TextLabel>::TryMake(bench.Memory(), bench.Memory());
    REQUIRE(stack && first && second);
    for (const SharedPtr<TextLabel>& label : {first.Value(), second.Value()}) {
        REQUIRE(label->ShapeValue(bench.Fonts(), LongText, PendingFontSize));
        label->SetEllipsisMarker(marker.Value());
        label->SetOverflow(TextOverflow::End);
        REQUIRE(stack.Value()->TryAddChild(label));
    }

    REQUIRE(bench.basics.Make(stack.Value()));
    CHECK(first.Value()->IsTruncated() && !first.Value()->IsElided());
    CHECK(second.Value()->IsTruncated() && !second.Value()->IsElided());

    REQUIRE(bench.SetReady(true));
    CHECK(!marker.Value()->IsTextPending());
    CHECK(first.Value()->IsElided() && second.Value()->IsElided());
}

// 글자 자리를 몰라도 되는 편집은 그대로 되고, 알아야 하는 키와 누름은 아무것도 바꾸지 않는다.
TEST(UiFramework_PendingEditableTextTakesInputWithoutPlaces) {
    PendingEditBench bench;
    REQUIRE(bench.Build("ab", false));
    EditableText& editor = *bench.editor;
    CHECK(editor.IsTextPending() && editor.GetText() == "ab");
    editor.MoveCaret(2, false);
    bench.Type('c');
    CHECK(editor.GetText() == "abc" && editor.IsTextPending() && bench.Selects(3, 0));

    using input::Key;
    const KeyChord control{.control = true};
    for (const Key key :
         {Key::Left, Key::Right, Key::Home, Key::End, Key::Backspace, Key::Delete}) {
        editor.MoveCaret(1, false);
        CHECK(bench.Press(key).IsHandled());
        CHECK(bench.Press(key, control).IsHandled());
        CHECK(editor.GetText() == "abc" && bench.Selects(1, 0));
    }

    // 한 줄 칸의 위아래 키는 준비된 때처럼 바깥으로 넘긴다.
    CHECK(bench.Press(Key::Up).Navigation() == FocusDirection::Up &&
          bench.Press(Key::Down).Navigation() == FocusDirection::Down);

    // 누름은 초점만 받고 caret을 옮기지 않는다.
    const Vec2 right{90, 5};
    REQUIRE(bench.basics.Pointer(PointerEventType::Down, right));
    REQUIRE(bench.basics.Pointer(PointerEventType::Move, {1, 5}));
    REQUIRE(bench.basics.Pointer(PointerEventType::Up, {1, 5}));
    CHECK(editor.IsFocused() && bench.Selects(1, 0));

    // 고른 글은 지우고 되돌릴 수 있다.
    CHECK(bench.Press(Key::A, control).IsHandled() && bench.Selects(0, 3));
    CHECK(bench.Press(Key::Backspace).IsHandled());
    CHECK(editor.GetText().IsEmpty() && editor.IsTextPending());
    CHECK(bench.Press(Key::Z, control).IsHandled());
    CHECK(editor.GetText() == "abc" && editor.IsTextPending());

    // caret은 자리를 알게 된 뒤에 그린다.
    REQUIRE(bench.basics.Frame());
    CHECK(bench.OverlayBoxes() == 0);
    REQUIRE(bench.SetReady(true));
    CHECK(!editor.IsTextPending() && editor.Label().ShapedClusters().Size() == 3);
    CHECK(bench.OverlayBoxes() == 1);
    editor.MoveCaret(3, false);
    CHECK(bench.Press(Key::Left).IsHandled() && bench.Selects(2, 0));
    CHECK(bench.Press(Key::Backspace).IsHandled() && editor.GetText() == "ac");
}

// 가림 글자와 빈 칸도 기다린다.
TEST(UiFramework_PendingEditableTextCoversPasswordsAndEmptyFields) {
    PendingEditBench secret;
    REQUIRE(secret.Build("pw", false, false, true));
    CHECK(secret.editor->IsTextPending());
    secret.editor->MoveCaret(2, false);
    secret.Type('d');
    CHECK(secret.editor->GetText() == "pwd" && secret.editor->IsTextPending());
    // 원문은 셰이퍼에 가지 않는다.
    CHECK(secret.Fonts().last.View() == "•");
    REQUIRE(secret.SetReady(true));
    CHECK(!secret.editor->IsTextPending());
    CHECK(secret.editor->Label().ShapedClusters().Size() == 3);
    CHECK(secret.Fonts().last.View() == "•");

    PendingEditBench empty;
    REQUIRE(empty.Build("", false));
    CHECK(empty.editor->IsTextPending() && empty.editor->Label().LineHeight() == 0);
    // 높이는 글꼴 크기로 두어 칸이 사라지지 않는다.
    CHECK(empty.editor->GetDesiredSize().y == PendingFontSize);
    REQUIRE(empty.SetReady(true));
    CHECK(!empty.editor->IsTextPending());
    CHECK(empty.editor->Label().LineHeight() == PendingLineHeight);

    // 준비된 칸을 비워도 되고, 다시 기다리는 동안 비워도 된다.
    REQUIRE(empty.editor->SetText("ab"));
    REQUIRE(empty.SetReady(false));
    REQUIRE(empty.editor->SetText(""));
    CHECK(empty.editor->IsTextPending());
    REQUIRE(empty.SetReady(true));
    CHECK(empty.editor->Label().LineHeight() == PendingLineHeight);
}

// 기다리는 동안 정한 선택은 준비된 뒤 클러스터 경계로 옮긴다(한 묶음의 가운데에 서지 않는다).
TEST(UiFramework_PendingEditableTextSnapsToClustersWhenReady) {
    PendingEditBench bench;
    REQUIRE(bench.Build("abcdef", false));
    bench.Fonts().clusterPoints = 2;
    bench.editor->MoveCaret(1, false);
    bench.editor->MoveCaret(3, true);
    CHECK(bench.Selects(1, 2));
    REQUIRE(bench.SetReady(true));
    REQUIRE(bench.editor->Label().ShapedClusters().Size() == 3);
    CHECK(bench.Selects(2, 2));

    // 글꼴을 바꿔 곧바로 준비될 때도 같다.
    REQUIRE(bench.SetReady(false));
    bench.editor->MoveCaret(5, false);
    CHECK(bench.Selects(5, 0));
    bench.Fonts().pending = false;
    REQUIRE(bench.editor->SetFont({.size = 2 * PendingFontSize}));
    CHECK(!bench.editor->IsTextPending() && bench.Selects(6, 0));
}

// 내용 크기를 모르는 동안 스크롤을 앞으로 되돌리지 않는다.
TEST(UiFramework_PendingEditableTextKeepsItsScroll) {
    PendingEditBench bench;
    REQUIRE(bench.Build("line", true, true, false, false));
    EditableText& editor = *bench.editor;
    constexpr float Scrolled = 40;
    // 시험 셰이퍼는 줄을 나누지 않으므로 글자를 키운다. 내용이 창보다 Scrolled 넘게 높다.
    REQUIRE(editor.SetFontSize(2 * EditorBasicsViewport.y));
    REQUIRE(bench.basics.Frame());
    REQUIRE(editor.ContentHeight() > editor.ViewHeight() + Scrolled);
    editor.SetScrollOffset(Scrolled);
    REQUIRE(bench.basics.Frame());
    REQUIRE(editor.ScrollOffset() == Scrolled);
    REQUIRE(bench.SetReady(false));
    CHECK(editor.IsTextPending() && editor.ScrollOffset() == Scrolled);
    editor.SetScrollOffset(0);
    CHECK(editor.ScrollOffset() == Scrolled);
    REQUIRE(bench.SetReady(true));
    CHECK(editor.ScrollOffset() == Scrolled);
}

// 조합 창은 글자 영역의 왼쪽 위에 두고, 조합한 글자는 확정된다. 한 줄 칸의 글은 세로 가운데에
// 있고, 줄 높이를 아직 모르면 글자 크기로 잰다.
TEST(UiFramework_PendingEditableTextComposes) {
    PendingEditBench bench;
    REQUIRE(bench.Build("ab", false));
    EditableText& editor = *bench.editor;
    REQUIRE(editor.SetContentPadding({3, 4, 0, 0}));
    REQUIRE(bench.basics.Frame());
    Box2<float> bounds;
    REQUIRE(editor.GetTextBounds(1, 1, bounds));
    const float spare = editor.GetGeometry().size.y - 4 - PendingFontSize;
    REQUIRE(spare > 0);
    const Vec2 corner = editor.GetGeometry().render.Apply({3, 4 + spare * 0.5f});
    CHECK(bounds.min == corner && bounds.max == corner + Vec2(0, PendingFontSize));
    CHECK(!editor.GetCharacterIndexFromPoint(corner));

    editor.MoveCaret(2, false);
    const char16_t typed[] = {u'x', u'y'};
    editor.BeginComposition();
    editor.SetText(2, 0, typed);
    CHECK(editor.IsComposing() && editor.Label().GetText() == "abxy" && editor.IsTextPending());
    // 조합하는 동안 준비되면 미리보기를 셰이핑하고 조합은 이어진다.
    REQUIRE(bench.SetReady(true));
    CHECK(editor.IsComposing() && editor.Label().ShapedClusters().Size() == 4);
    editor.EndComposition();
    CHECK(editor.GetText() == "abxy");
}

// 판독기는 기다리는 동안에도 글과 줄바꿈을 읽고, 자리는 모두 같은 한 점이다.
TEST(UiFramework_PendingEditableTextIsStillReadable) {
    PendingEditBench bench;
    REQUIRE(bench.Build("가\nb", false, true));
    AccessibleTextContent content(bench.Memory());
    auto written = bench.editor->GetAccessibleTextContent(content);
    REQUIRE(written && written.Value());
    REQUIRE(content.text.Size() == 3 && content.characters.Size() == 3);
    CHECK(content.text[0] == u'가' && content.text[1] == u'\n' && content.text[2] == u'b');
    REQUIRE(content.lines.Size() == 2);
    CHECK(content.lines[0].begin == 0 && content.lines[1].begin == 2);
    CHECK(content.lines[0].top == content.lines[1].bottom);
    for (const AccessibleTextCharacter& character : content.characters) {
        CHECK(character.left == content.characters[0].left);
        CHECK(character.right == content.characters[0].left);
    }

    // 고르기는 되고, 보이게 하기는 아무것도 바꾸지 않는다.
    REQUIRE(bench.basics.app.PerformAccessibleAction(bench.editor, AccessibleAction::SelectText,
                                                     {.span = {.begin = 1, .end = 3}}));
    CHECK(bench.Selects(1, 2));
    CHECK(bench.basics.app.PerformAccessibleAction(bench.editor, AccessibleAction::RevealText,
                                                   {.span = {.begin = 2, .end = 3}}));
    CHECK(bench.editor->ScrollOffset() == 0);
}

// 글꼴을 바꾸는 값의 검사와, 레이블에 따로 준 외곽선이 크기 변경 뒤에도 남는 것이다.
TEST(UiFramework_EditableTextSetFontChecksAndKeepsTheOutline) {
    PendingEditBench bench;
    REQUIRE(bench.Build("ab", true));
    EditableText& editor = *bench.editor;
    const FontStyle before = editor.Font();
    CHECK(editor.SetFont({.size = 0}).Error() == ErrorCode::InvalidArgument);
    CHECK(editor.SetFont({.size = 10, .outline = {.size = -1}}).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(editor.Font() == before);

    const FontOutline own{.size = 2};
    REQUIRE(editor.Label().SetOutline(own));
    REQUIRE(editor.SetFontSize(20));
    CHECK(editor.FontSize() == 20 && editor.Label().GetOutline() == own);
    const FontOutline fromFont{.size = 1};
    REQUIRE(editor.SetFont({.size = 20, .outline = fromFont}));
    CHECK(editor.Label().GetOutline() == fromFont);

    // 셰이핑에 실패하면 앞 글꼴과 외곽선이 남는다.
    bench.Fonts().failAfterShaping = 1;
    CHECK(editor.SetFont({.size = 30, .outline = own}).Error() == ErrorCode::OutOfMemory);
    CHECK(editor.FontSize() == 20 && editor.Font().outline == fromFont);
    CHECK(editor.Label().GetOutline() == fromFont);
}

// 인라인 객체는 자리가 없는 동안 숨고, 준비되면 글자와 함께 놓인다. 평문은 처음부터 있다.
TEST(UiFramework_PendingRichTextHidesInlineObjects) {
    PendingRichBench bench;
    REQUIRE(bench.Build("ab<box/>c", false));
    RichText& rich = *bench.rich;
    CHECK(rich.IsTextPending() && rich.ClusterCount() == 0 && rich.ObjectCount() == 1);
    CHECK(rich.GetPlainText() == "ab\xEF\xBF\xBC"
                                 "c");
    CHECK(!rich.ObjectBounds(0));
    CHECK(bench.boxes->button->GetGeometry().size == Vec2(0, 0));
    CHECK(rich.GetDesiredSize() == Vec2(0, 0));

    REQUIRE(bench.SetReady(true));
    REQUIRE(bench.basics.Frame());
    CHECK(!rich.IsTextPending() && rich.ClusterCount() == 4);
    REQUIRE(rich.ObjectBounds(0));
    CHECK(rich.ObjectBounds(0)->min.x == 2 * PendingAdvance);
    // 버튼의 여백까지 든 크기다.
    const Vec2 boxSize = bench.boxes->button->GetDesiredSize();
    CHECK(boxSize.x >= 10 && boxSize.y >= 10);
    CHECK(bench.boxes->button->GetGeometry().size == boxSize);

    REQUIRE(bench.SetReady(false));
    REQUIRE(bench.basics.Frame());
    CHECK(rich.IsTextPending() && !rich.ObjectBounds(0));
    CHECK(bench.boxes->button->GetGeometry().size == Vec2(0, 0));
}

// 글자가 없는 문단은 줄 높이를 기다린다. SetText를 부른 적이 없어도 준비되면 높이를 얻는다.
TEST(UiFramework_PendingRichTextMeasuresAnEmptyParagraphLater) {
    PendingRichBench bench;
    REQUIRE(bench.Build("", false));
    CHECK(bench.rich->IsTextPending() && bench.rich->GetDesiredSize().y == 0);
    REQUIRE(bench.SetReady(true));
    CHECK(!bench.rich->IsTextPending());
    CHECK(bench.rich->GetDesiredSize().y == PendingLineHeight);

    REQUIRE(bench.rich->SetText(Text::FromValue("a")));
    REQUIRE(bench.SetReady(false));
    REQUIRE(bench.rich->SetText(Text::FromValue("")));
    REQUIRE(bench.basics.Frame());
    CHECK(bench.rich->IsTextPending());
    REQUIRE(bench.SetReady(true));
    CHECK(bench.rich->GetDesiredSize().y == PendingLineHeight);
}

// 준비된 글꼴로 다시 만들다 실패하면 기다리던 상태로 돌아가고, 다음 문구 적용이 다시 한다.
TEST(UiFramework_PendingRichTextRetriesAfterAFailure) {
    PendingRichBench bench;
    REQUIRE(bench.Build("ab<box/>", false));
    bench.Fonts().failAfterShaping = 1;
    REQUIRE(bench.SetReady(true));
    CHECK(bench.rich->IsTextPending() && !bench.rich->ObjectBounds(0));
    CHECK(bench.rich->Label()->GetText() == bench.rich->GetPlainText());
    CHECK(bench.Fonts().reshapeRequests == 1);

    bench.basics.app.InvalidateTextShaping();
    REQUIRE(bench.basics.Frame());
    REQUIRE(bench.basics.Frame());
    CHECK(!bench.rich->IsTextPending() && bench.rich->ObjectBounds(0));

    // 준비 중에 켠 말줄임은 준비된 뒤 줄어든다.
    REQUIRE(bench.SetReady(false));
    REQUIRE(bench.rich->SetText(Text::FromValue(LongText)));
    REQUIRE(bench.rich->SetOverflow(TextOverflow::End));
    REQUIRE(bench.basics.Frame());
    CHECK(!bench.rich->Label()->IsElided());
    REQUIRE(bench.SetReady(true));
    REQUIRE(bench.basics.Frame());
    CHECK(bench.rich->Label()->IsElided());

    // 글자가 보이는 문단의 실패는 다시 하기를 부탁하지 않는다(앞 글자가 남는다).
    bench.Fonts().failAfterShaping = 1;
    CHECK(!bench.rich->SetText(Text::FromValue("cd")));
    CHECK(bench.Fonts().reshapeRequests == 1);
}

// 글자를 정한 적이 없는 문단도 준비된 뒤 글꼴이 바뀌면 줄 높이를 다시 잰다.
TEST(UiFramework_EmptyRichTextFollowsItsFont) {
    PendingRichBench bench;
    REQUIRE(bench.Build("", true));
    CHECK(bench.rich->GetDesiredSize().y == PendingLineHeight);
    SwitchTestFontLanguage(bench.basics.app, bench.Fonts());
    REQUIRE(bench.basics.Frame());
    CHECK(bench.rich->GetDesiredSize().y == PendingFontSize * SwitchedTestLineHeightScale);
}

// 글꼴은 준비됐는데 셰이퍼 밖의 할당(가림 글자)이 실패하면, 기다리던 칸은 다시 하기를 부탁한다.
TEST(UiFramework_PendingEditableTextRetriesAfterAFailureOutsideTheShaper) {
    SystemAllocator system;
    test::NFailAllocator allocator(system);
    PendingBench bench;
    REQUIRE(bench.basics.shaper);
    bench.Fonts().pending = true;
    auto made =
        SharedPtr<EditableText>::TryMake(system, allocator, bench.basics.shaper, Platform{}, false);
    REQUIRE(made && made.Value()->SetPassword(true));
    EditableText& editor = *made.Value();
    REQUIRE(editor.Initialize(LongText, FontStyle{.size = PendingFontSize}));
    REQUIRE(bench.basics.Make(made.Value()) && bench.basics.Frame());
    REQUIRE(editor.IsTextPending() && bench.Fonts().reshapeRequests == 0);

    // 셰이퍼는 할당기가 따로라 한 번도 실패하지 않는다. 첫 할당부터 하나씩 실패시킨다.
    uint32 failures = 0;
    bool ready = false;
    for (uint64 attempt = 1; !ready && attempt < MaxFailedAttempts; ++attempt) {
        const uint32 asked = bench.Fonts().reshapeRequests;
        allocator.FailOnAttempt(attempt);
        // 셰이핑을 마친 뒤의 할당(배치·그리기)이 실패하면 프레임은 실패해도 된다.
        (void)bench.SetReady(true);
        allocator.DisableFailure();
        ready = !editor.IsTextPending();
        CHECK(ready || bench.Fonts().reshapeRequests == asked + 1);
        failures += ready ? 0 : 1;
    }

    CHECK(ready && failures > 0);
    CHECK(editor.Label().ShapedClusters().Size() == LongText.ByteCount());
}

} // namespace rocks::ui::pending_text_tests
