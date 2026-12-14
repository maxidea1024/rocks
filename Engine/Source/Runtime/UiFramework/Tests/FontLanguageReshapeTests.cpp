#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiCore/TextInputService.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiFramework/Controls/SearchBox.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

#include "RichTextTestSupport.h"
#include "TextContextTestSupport.h"

// 묶지 않은 셰이핑 자리가 글꼴 언어(셰이퍼 세대)를 따른다(Docs/Design/Localization 9.3절 LZ3f4):
// TextLabel::ShapeValue의 건너뛰기·다시 셰이핑, 공유 말줄임 표지(MakeEllipsisMarker), 편집
// 텍스트(글자·가림 글자·빈 줄·조합 미리보기), 검색 상자 결과 글자.

namespace rocks::ui {

namespace font_language_reshape_tests_file {

namespace {

constexpr float ReshapeTestFontSize = 10.0f;
constexpr Vec2 ReshapeTestViewport{400, 200};
// 말줄임 시험의 좁은 창이다(레이블 글자 10자 × 5 px보다 좁다).
constexpr Vec2 ReshapeTestNarrowViewport{40, 200};
constexpr uint32 ReshapeTestUser = 0;

Geometry ReshapeViewport() noexcept {
    return Geometry::Root(ReshapeTestViewport, {});
}

// 첫 글자(클러스터)의 폭이다(없으면 0).
float FirstAdvance(const TextLabel& label) noexcept {
    return label.ShapedClusters().IsEmpty() ? 0.0f : label.ShapedClusters()[0].advance;
}

// 시험 셰이퍼의 기본·바뀐 글꼴에서 한 글자 폭이다.
constexpr float DefaultAdvance(float size) noexcept {
    return size * DefaultTestAdvanceScale;
}

constexpr float SwitchedAdvance(float size) noexcept {
    return size * SwitchedTestAdvanceScale;
}

// 조합을 받아 주기만 하는 입력 서비스다(조합 미리보기 상태를 만든다).
class ReshapeTestTextInput final : public TextInputService {
public:
    void Activate(TextInputContext& context) noexcept override {
        active = &context;
    }

    void Deactivate(TextInputContext& context) noexcept override {
        active = active == &context ? nullptr : active;
    }

    void CancelComposition(TextInputContext&) noexcept override {
    }

    void NotifyLayoutChanged(TextInputContext&) noexcept override {
    }

    void Process(uint32) noexcept override {
    }

    TextInputContext* active = nullptr;
};

// root 아래에서 글자가 text인 레이블을 찾는다(없으면 null).
const TextLabel* FindLabel(const Element& root, StringView text) noexcept {
    const auto* label = ElementCast<TextLabel>(&root);
    if (label && label->GetText() == text) {
        return label;
    }

    for (usize i = 0; i < root.ChildCount(); ++i) {
        if (const TextLabel* found = FindLabel(*root.ChildAt(i), text)) {
            return found;
        }
    }

    return nullptr;
}

} // namespace

// 같은 shaper·크기·글자·세대면 건너뛰고, 어느 하나가 바뀌면 다시 셰이핑한다. 다른 경로로 글자를
// 바꾸면 기억이 지워지고, 묶인 레이블은 풀리며, 실패는 기억하지 않는다.
TEST(UiFramework_ShapeValueReshapesOnlyWhenNeeded) {
    SystemAllocator allocator;
    auto shaper = SharedPtr<RichTestShaper>::TryMake(allocator, allocator);
    auto other = SharedPtr<RichTestShaper>::TryMake(allocator, allocator);
    REQUIRE(shaper && other);
    RichTestShaper& fonts = *shaper.Value();
    TextLabel label(allocator);
    const float size = ReshapeTestFontSize;
    REQUIRE(label.ShapeValue(fonts, "12 ms", size));
    CHECK(label.GetText() == "12 ms" && fonts.shapeCalls == 1);
    CHECK(FirstAdvance(label) == DefaultAdvance(size));
    REQUIRE(label.ShapeValue(fonts, "12 ms", size));
    CHECK(fonts.shapeCalls == 1);

    // 글자·크기가 바뀌면 다시 셰이핑한다.
    REQUIRE(label.ShapeValue(fonts, "13 ms", size));
    CHECK(label.GetText() == "13 ms" && fonts.shapeCalls == 2);
    REQUIRE(label.ShapeValue(fonts, "13 ms", size * 2));
    CHECK(fonts.shapeCalls == 3 && FirstAdvance(label) == DefaultAdvance(size * 2));

    // 글꼴 언어가 바뀌면(세대) 같은 글자도 새 글리프로 다시 셰이핑하고, 그 뒤는 다시 건너뛴다.
    ++fonts.generation;
    fonts.advanceScale = SwitchedTestAdvanceScale;
    REQUIRE(label.ShapeValue(fonts, "13 ms", size * 2));
    CHECK(fonts.shapeCalls == 4 && FirstAdvance(label) == SwitchedAdvance(size * 2));
    REQUIRE(label.ShapeValue(fonts, "13 ms", size * 2));
    CHECK(fonts.shapeCalls == 4);

    // 다른 셰이퍼는 같은 글자여도 다시 셰이핑한다.
    REQUIRE(label.ShapeValue(*other.Value(), "13 ms", size * 2));
    CHECK(other.Value()->shapeCalls == 1 && FirstAdvance(label) == DefaultAdvance(size * 2));

    // 다른 경로(셰이퍼 직접)로 글자를 바꾸면 기억이 지워진다 — 같은 값이어도 다시 셰이핑한다.
    REQUIRE(other.Value()->Shape(label, Text::FromValue("13 ms"), size * 2));
    CHECK(other.Value()->shapeCalls == 2);
    REQUIRE(label.ShapeValue(*other.Value(), "13 ms", size * 2));
    CHECK(other.Value()->shapeCalls == 3);

    // 묶인 레이블에 부르면 묶음이 풀린다(SetShapedText와 같다).
    REQUIRE(label.BindText(Text::FromValue("bound"), shaper.Value(), FontStyle{.size = size}));
    CHECK(label.IsTextBound());
    const uint32 bound = fonts.shapeCalls;
    REQUIRE(label.ShapeValue(fonts, "bound", size));
    CHECK(!label.IsTextBound() && fonts.shapeCalls == bound + 1);

    // 실패는 기억하지 않는다 — 다음 호출이 다시 셰이핑한다.
    fonts.failAfterShaping = 1;
    CHECK(label.ShapeValue(fonts, "14 ms", size).Error() == ErrorCode::OutOfMemory);
    CHECK(fonts.shapeCalls == bound + 2);
    REQUIRE(label.ShapeValue(fonts, "14 ms", size));
    CHECK(label.GetText() == "14 ms" && fonts.shapeCalls == bound + 3);
    REQUIRE(label.ShapeValue(fonts, "14 ms", size));
    CHECK(fonts.shapeCalls == bound + 3);
}

// 말줄임 표지는 "…"에 묶인 트리 밖 레이블이다. 표지를 쓰는 레이블이 글꼴 언어가 바뀐 다음
// 측정에서 다시 풀어, 여러 레이블이 공유해도 한 번만 새 글리프로 다시 셰이핑한다.
TEST(UiFramework_EllipsisMarkerFollowsTheFontLanguage) {
    // 공급자는 Application보다 오래 산다(먼저 선언).
    SystemAllocator providerAllocator;
    SwitchingTextContextProvider provider(providerAllocator);
    SystemAllocator allocator;
    auto shaper = SharedPtr<RichTestShaper>::TryMake(allocator, allocator);
    auto stack = SharedPtr<VerticalStack>::TryMake(allocator, allocator);
    REQUIRE(shaper && stack);
    const float size = ReshapeTestFontSize;
    CHECK(MakeEllipsisMarker(allocator, {}, size).Error() == ErrorCode::InvalidArgument);
    CHECK(MakeEllipsisMarker(allocator, shaper.Value(), 0).Error() == ErrorCode::InvalidArgument);
    auto marker = MakeEllipsisMarker(allocator, shaper.Value(), size);
    REQUIRE(marker);
    TextLabel& dots = *marker.Value();
    CHECK(dots.IsTextBound() && dots.GetText() == "…");
    CHECK(FirstAdvance(dots) == DefaultAdvance(size));

    auto first = MakePlainLabel(allocator, shaper.Value(), Text::FromValue("First line"), size);
    auto second = MakePlainLabel(allocator, shaper.Value(), Text::FromValue("Second line"), size);
    REQUIRE(first && second);
    for (const SharedPtr<TextLabel>& label : {first.Value(), second.Value()}) {
        label->SetEllipsisMarker(marker.Value());
        label->SetOverflow(TextOverflow::End);
        REQUIRE(label->SetFullTextToolTip(true));
        REQUIRE(stack.Value()->TryAddChild(label));
    }

    // 좁은 창이라 두 레이블 모두 말줄임 상태다(기본·바뀐 글꼴 모두 넘친다).
    const Geometry narrow = Geometry::Root(ReshapeTestNarrowViewport, {});
    Application app(allocator);
    app.SetTextContextProvider(&provider);
    app.SetRoot(stack.Value());
    REQUIRE(app.PrepareLayout(narrow, 1));
    CHECK(first.Value()->IsTruncated() && second.Value()->IsTruncated());
    const uint32 before = shaper.Value()->shapeCalls;

    // 표지 한 번 + 묶인 레이블 둘이다.
    SwitchTestFontLanguage(app, *shaper.Value());
    REQUIRE(app.PrepareLayout(narrow, 1));
    CHECK(shaper.Value()->shapeCalls == before + 3);
    CHECK(dots.GetText() == "…" && FirstAdvance(dots) == SwitchedAdvance(size));
    CHECK(FirstAdvance(*first.Value()) == SwitchedAdvance(size));
    CHECK(first.Value()->IsTruncated() && second.Value()->IsTruncated());

    // 세대가 그대로면 다음 문구 적용도 아무것도 다시 셰이핑하지 않는다(공유 표지도 풀지 않는다).
    app.InvalidateTextShaping();
    REQUIRE(app.PrepareLayout(narrow, 1));
    CHECK(shaper.Value()->shapeCalls == before + 3);

    // 묶인 레이블의 전체 글자 툴팁은 같은 문구로 묶은 복사본이다(열린 채 언어가 바뀌어도 따른다).
    auto tip = first.Value()->MakeToolTip();
    REQUIRE(tip && tip.Value()->ChildCount() == 1);
    const auto* copy = ElementCast<TextLabel>(tip.Value()->ChildAt(0));
    REQUIRE(copy);
    CHECK(copy->IsTextBound() && copy->GetText() == "First line");
    app.Shutdown();
}

// 편집 텍스트는 글꼴 언어가 바뀌면 보이는 글자(글자·가림 글자·조합 미리보기)를 새 글리프로 다시
// 셰이핑하고 빈 줄 높이를 다시 잰다. 글자·선택·조합 상태는 그대로이고, 세대가 그대로면 다시
// 셰이핑하지 않는다.
TEST(UiFramework_EditableTextFollowsTheFontLanguage) {
    SystemAllocator providerAllocator;
    SwitchingTextContextProvider provider(providerAllocator);
    SystemAllocator allocator;
    auto shaper = SharedPtr<RichTestShaper>::TryMake(allocator, allocator);
    auto stack = SharedPtr<VerticalStack>::TryMake(allocator, allocator);
    auto service = SharedPtr<ReshapeTestTextInput>::TryMake(allocator);
    REQUIRE(shaper && stack && service);
    const auto make = [&]() noexcept {
        auto made = SharedPtr<EditableText>::TryMake(allocator, allocator, shaper.Value(),
                                                     Platform{}, false);
        return made ? made.Value() : SharedPtr<EditableText>{};
    };

    SharedPtr<EditableText> plain = make();
    SharedPtr<EditableText> secret = make();
    SharedPtr<EditableText> empty = make();
    SharedPtr<EditableText> composing = make();
    REQUIRE(plain && secret && empty && composing);
    const float size = ReshapeTestFontSize;
    REQUIRE(plain->Initialize("abc", size));
    REQUIRE(secret->SetPassword(true));
    REQUIRE(secret->Initialize("pw", size));
    REQUIRE(empty->Initialize("", size));
    REQUIRE(composing->Initialize("ab", size));
    for (const SharedPtr<EditableText>& editor : {plain, secret, empty, composing}) {
        REQUIRE(stack.Value()->TryAddChild(editor));
    }

    Application app(allocator);
    app.SetTextContextProvider(&provider);
    REQUIRE(app.SetTextInputService(service.Value()));
    app.SetRoot(stack.Value());
    REQUIRE(app.PrepareLayout(ReshapeViewport(), 1));
    // 끝에 "xy"를 조합한다(미리보기 — 위젯 글자는 그대로).
    REQUIRE(app.SetFocus(ReshapeTestUser, *composing));
    REQUIRE(service.Value()->active == composing.Get());
    composing->MoveCaret(2, false);
    const char16_t preview[] = {u'x', u'y'};
    composing->BeginComposition();
    composing->SetText(2, 0, preview);
    REQUIRE(composing->IsComposing() && composing->Label().GetText() == "abxy");
    plain->MoveCaret(1, false);
    REQUIRE(app.PrepareLayout(ReshapeViewport(), 1));
    CHECK(FirstAdvance(plain->Label()) == DefaultAdvance(size));
    CHECK(FirstAdvance(secret->Label()) == DefaultAdvance(size));
    CHECK(empty->Label().LineHeight() == size * DefaultTestLineHeightScale);

    SwitchTestFontLanguage(app, *shaper.Value());
    REQUIRE(app.PrepareLayout(ReshapeViewport(), 1));
    CHECK(plain->GetText() == "abc" && plain->Label().GetText() == "abc");
    CHECK(FirstAdvance(plain->Label()) == SwitchedAdvance(size));
    uint32 begin = 0;
    uint32 length = 0;
    plain->GetSelection(begin, length);
    CHECK(begin == 1 && length == 0);
    // 가림 글자는 원문 경계마다 하나다(원문은 셰이퍼에 가지 않는다).
    CHECK(secret->GetText() == "pw" && secret->Label().ShapedClusters().Size() == 2);
    CHECK(FirstAdvance(secret->Label()) == SwitchedAdvance(size));
    CHECK(empty->Label().LineHeight() == size * SwitchedTestLineHeightScale);
    CHECK(composing->IsComposing() && composing->GetText() == "ab");
    CHECK(composing->Label().GetText() == "abxy");
    CHECK(FirstAdvance(composing->Label()) == SwitchedAdvance(size));

    const uint32 after = shaper.Value()->shapeCalls;
    app.InvalidateTextShaping();
    REQUIRE(app.PrepareLayout(ReshapeViewport(), 1));
    CHECK(shaper.Value()->shapeCalls == after);
    app.Shutdown();
}

// 검색 상자의 결과 글자("2 / 5")는 값이지만 묶여 있어 글꼴 언어가 바뀌면 스스로 다시 셰이핑한다.
TEST(UiFramework_SearchBoxResultFollowsTheFontLanguage) {
    SystemAllocator providerAllocator;
    SwitchingTextContextProvider provider(providerAllocator);
    SystemAllocator allocator;
    auto shaper = SharedPtr<RichTestShaper>::TryMake(allocator, allocator);
    REQUIRE(shaper);
    auto made = SharedPtr<SearchBox>::TryMake(allocator, allocator, shaper.Value(), Platform{});
    REQUIRE(made);
    SearchBox& search = *made.Value();
    REQUIRE(search.Initialize({.fontSize = ReshapeTestFontSize}));
    search.SetSearchResult(SearchResultInfo{2, 5});
    Application app(allocator);
    app.SetTextContextProvider(&provider);
    app.SetRoot(made.Value());
    REQUIRE(app.PrepareLayout(ReshapeViewport(), 1));
    const TextLabel* result = FindLabel(search, "2 / 5");
    REQUIRE(result);
    CHECK(result->IsTextBound());
    CHECK(FirstAdvance(*result) == DefaultAdvance(ReshapeTestFontSize));

    SwitchTestFontLanguage(app, *shaper.Value());
    REQUIRE(app.PrepareLayout(ReshapeViewport(), 1));
    CHECK(result->GetText() == "2 / 5");
    CHECK(FirstAdvance(*result) == SwitchedAdvance(ReshapeTestFontSize));
    app.Shutdown();
}

} // namespace font_language_reshape_tests_file

} // namespace rocks::ui
