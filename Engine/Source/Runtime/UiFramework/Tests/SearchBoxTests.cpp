#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiCore/ManualClock.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <UiFramework/Controls/SearchBox.h>
#include <UiFramework/Layout/AnchorCanvas.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

// 검색 상자 시험이다(Docs/Design/UiToolkit 26.6절 — UE SSearchBox): 돋보기·X 전환, 초점 중 늦춘
// 바뀜(수동 시계 0.24 → 없음, 0.25 → 한 번), 확정이 대기 바뀜을 먼저, X는 비우고 바로 알림·초점
// 상자로, 초점 없는 바뀜은 바로, 결과 이동 표시·콜백.

namespace rocks::ui {

namespace {

// 코드 포인트마다 8 px 폭 클러스터 하나다.
class SearchTestShaper final : public TextShaper {
public:
    explicit SearchTestShaper(Allocator& allocator) noexcept : allocator_(allocator) {
    }

    Result<void> Shape(TextLabel& label, const Text& text, float size) noexcept override {
        TextPersistentView view;
        auto got = text.TryGetPersistentForm(view);
        if (!got) {
            return got;
        }

        Array<text::TextCluster> clusters(allocator_);
        auto points = view.source.TryCodePoints();
        if (!points) {
            return Result<void>::Failure(points.Error());
        }

        usize index = 0;
        for (char32_t point : points.Value()) {
            (void)point;
            auto offset = view.source.TryByteOffsetOfCodePoint(++index);
            if (!offset) {
                return Result<void>::Failure(offset.Error());
            }

            auto added = clusters.TryPushBack({.byteEnd = offset.Value(), .advance = 8.0f});
            if (!added) {
                return added;
            }
        }

        return label.SetShapedText(view.source, clusters.View(), {}, size, false);
    }

private:
    Allocator& allocator_;
};

constexpr float SearchTestFontSize = 10.0f;
constexpr Vec2 SearchTestWindow{300, 60};

} // namespace

TEST(UiFramework_SearchBoxDelaysChangesTogglesClearAndReportsResults) {
    SystemAllocator allocator;
    ManualClock clock;
    Application app(allocator);
    app.SetClock(clock.Function());
    auto shaper = SharedPtr<SearchTestShaper>::TryMake(allocator, allocator);
    auto canvas = SharedPtr<AnchorCanvas>::TryMake(allocator, allocator);
    REQUIRE(shaper && canvas);
    auto made = SharedPtr<SearchBox>::TryMake(allocator, allocator, shaper.Value(), Platform{});
    REQUIRE(made);
    SearchBox& search = *made.Value();
    String lastChange(allocator);
    int changes = 0;
    int commits = 0;
    bool searchedNext = false;
    REQUIRE(search.Initialize(
        {.fontSize = SearchTestFontSize,
         .onTextChanged = Delegate<void(StringView)>::CreateLambda([&](StringView text) noexcept {
             ++changes;
             (void)lastChange.TryAssign(text);
         }),
         .onTextCommitted = Delegate<void(StringView, TextCommitReason)>::CreateLambda(
             [&](StringView, TextCommitReason) noexcept { ++commits; }),
         .onSearch = Delegate<void(bool)>::CreateLambda(
             [&](bool next) noexcept { searchedNext = next; })}));
    REQUIRE(
        canvas.Value()->TryAddSlot(made.Value(), {.offset = {10, 10, 200, 24}, .alignment = {}}));
    app.SetRoot(canvas.Value());
    const auto frame = [&](double seconds) noexcept {
        clock.Advance(seconds);
        app.BeginFrame();
        (void)app.PrepareLayout(Geometry::Root(SearchTestWindow, {}), 1);
    };
    frame(0);
    // 비었으면 돋보기, X는 없다.
    CHECK(search.ClearButton()->GetVisibility() == Visibility::Collapsed);
    // 초점 중 입력은 0.25초 늦춘다.
    REQUIRE(app.SetFocus(0, search.Box()->Editor(), FocusCause::Pointer));
    (void)app.RouteKey(0, input::InputEvent::Text('a'));
    (void)app.RouteKey(0, input::InputEvent::Text('b'));
    CHECK(changes == 0 && search.HasPendingChange());
    CHECK(search.ClearButton()->GetVisibility() == Visibility::Visible);
    frame(0.24);
    CHECK(changes == 0);
    frame(0.02);
    CHECK(changes == 1 && lastChange.View() == "ab" && !search.HasPendingChange());
    // 확정은 대기 바뀜을 먼저 알린다.
    (void)app.RouteKey(0, input::InputEvent::Text('c'));
    CHECK(changes == 1);
    (void)app.RouteKey(0, input::InputEvent::KeyDown(input::Key::Enter));
    CHECK(changes == 2 && lastChange.View() == "abc" && commits == 1);
    // 앱이 다른 글을 넣으면 기다리던 바뀜은 버린다. 같은 글이면 그대로 기다린다.
    (void)app.RouteKey(0, input::InputEvent::Text('d'));
    REQUIRE(search.HasPendingChange() && search.SetText("abcd"));
    CHECK(search.HasPendingChange());
    REQUIRE(search.SetText("abc"));
    CHECK(!search.HasPendingChange());
    frame(1.0);
    CHECK(changes == 2);
    // X는 비우고 바로 알린다(확정은 아니다), 초점은 상자로.
    frame(0);
    const Geometry& clear = search.ClearButton()->GetGeometry();
    // 돋보기·X는 상자 왼쪽 끝 + 4이고, 글자는 아이콘 뒤에 상자 글자 여백만큼 떨어진다(26.6절 —
    // UE SSearchBox, 글자 시작 4 + 14 + 8).
    const float boxLeft = search.GetGeometry().render.Apply({}).x;
    // 지우기 단추는 그 여백까지 덮는다(UE ContentPadding(ImagePadding)).
    CHECK(clear.render.Apply({}).x == boxLeft);
    CHECK(clear.size.x == DefaultSearchBoxStyle().imagePadding.x + SearchBoxIconSize);
    CHECK(search.Box()->GetStyle().padding.x == DefaultSearchBoxStyle().imagePadding.x +
                                                    SearchBoxIconSize +
                                                    DefaultSearchBoxStyle().textBox.padding.x);
    CHECK(DefaultSearchBoxStyle().textBox.padding.x > 0.0f);
    const Vec2 at = clear.render.Apply(clear.size * 0.5f);
    (void)app.RoutePointer({.type = PointerEventType::Down, .position = at});
    (void)app.RoutePointer({.type = PointerEventType::Up, .position = at});
    // 단추가 초점을 받아 상자가 먼저 확정한다(UE IsFocusable(true)).
    CHECK(changes == 3 && lastChange.View().IsEmpty() && commits == 2);
    CHECK(search.GetText().IsEmpty());
    CHECK(app.GetFocus(0).Get() == &search.Box()->Editor());
    // 앱이 글을 넣으면 늦춘 알림은 버린다(지운 글이 뒤늦게 되살아나지 않는다).
    (void)app.RouteKey(0, input::InputEvent::Text('q'));
    REQUIRE(search.HasPendingChange());
    REQUIRE(search.SetText({}));
    CHECK(!search.HasPendingChange());
    frame(0.3);
    CHECK(changes == 3 && search.GetText().IsEmpty());
    // 초점 없는 바뀜은 바로다.
    REQUIRE(app.SetFocus(0, {}));
    REQUIRE(search.SetText("x"));
    CHECK(changes == 3);
    // 결과 정보가 있으면 이동 버튼이 보이고 다음을 알린다.
    CHECK(search.ResultButton(true)->GetVisibility() == Visibility::Collapsed);
    search.SetSearchResult(SearchResultInfo{2, 5});
    frame(0);
    REQUIRE(search.ResultButton(true)->GetVisibility() == Visibility::Visible);
    // 결과 칸은 왼쪽 앞이다: 결과 글자 → 위 → 아래(단추 칸 4 + 5 + 14 + 5) → X → 글자(UE 왼쪽
    // 정렬).
    const float previousX = search.ResultButton(false)->GetGeometry().render.Apply({}).x;
    const float nextX = search.ResultButton(true)->GetGeometry().render.Apply({}).x;
    const float clearX = search.ClearButton()->GetGeometry().render.Apply({}).x;
    CHECK(previousX - boxLeft > 0.0f);
    CHECK(nextX - previousX == DefaultSearchBoxStyle().imagePadding.x +
                                   2 * SearchResultButtonPadding + SearchBoxIconSize);
    CHECK(clearX - nextX ==
          SearchBoxIconSize + SearchResultButtonPadding);
    CHECK(search.Box()->GetStyle().padding.x ==
          clearX - boxLeft + DefaultSearchBoxStyle().imagePadding.x + SearchBoxIconSize +
              DefaultSearchBoxStyle().textBox.padding.x);
    CHECK(search.Box()->GetStyle().padding.z ==
          DefaultSearchBoxStyle().textBox.padding.z + SearchBoxTrailingSpace);
    // 찾는 중 표시는 맨 앞에 서고 나머지를 그 폭만큼 민다. 끄면 제자리다.
    const float textStart = search.Box()->GetStyle().padding.x;
    search.SetSearching(true);
    frame(0);
    CHECK(search.IsSearching());
    CHECK(search.Box()->GetStyle().padding.x ==
          textStart + 2 * SearchBoxBusyRadius + SearchBoxBusyTrailingSpace);
    search.SetSearching(false);
    frame(0);
    CHECK(!search.IsSearching() && search.Box()->GetStyle().padding.x == textStart);
    const Geometry& next = search.ResultButton(true)->GetGeometry();
    const Vec2 nextAt = next.render.Apply(next.size * 0.5f);
    (void)app.RoutePointer({.type = PointerEventType::Down, .position = nextAt});
    (void)app.RoutePointer({.type = PointerEventType::Up, .position = nextAt});
    CHECK(searchedNext);
    // Esc는 초점을 받을 때의 글자로 되돌린다(UE RevertTextOnEscape).
    REQUIRE(app.SetFocus(0, search.Box()->Editor(), FocusCause::Pointer));
    search.Box()->Editor().SelectAllText();
    REQUIRE(app.RouteKey(0, input::InputEvent::Text('y')));
    CHECK(search.Box()->Editor().GetText() == "y");
    REQUIRE(app.RouteKey(0, input::InputEvent::KeyDown(input::Key::Escape)));
    CHECK(search.GetText() == "x");
    REQUIRE(app.SetFocus(0, {}));
    // X는 누른 사용자에게 초점을 준다(Button::ActivatingUser — 다른 사용자 초점은 그대로).
    frame(0);
    const Geometry& clearAgain = search.ClearButton()->GetGeometry();
    const Vec2 clearAt = clearAgain.render.Apply(clearAgain.size * 0.5f);
    REQUIRE(app.RoutePointer({.type = PointerEventType::Down, .position = clearAt, .userId = 1}));
    REQUIRE(app.RoutePointer({.type = PointerEventType::Up, .position = clearAt, .userId = 1}));
    CHECK(search.GetText().IsEmpty() && search.ClearButton()->ActivatingUser() == 1);
    CHECK(app.GetFocus(1).Get() == &search.Box()->Editor() && !app.GetFocus(0));
    // 검색 상자 자신에 준 초점은 안쪽 편집기로 넘어간다(UE SSearchBox — 서랍이 검색 칸에 초점을
    // 준다).
    REQUIRE(app.SetFocus(0, made.Value(), FocusCause::Direct));
    CHECK(app.GetFocus(0).Get() == &search.Box()->Editor());
    app.Shutdown();
}

// 이 칸만의 모양은 테마를 다시 읽어도 남고, 돋보기와 글자가 새 여백을 따른다.
TEST(UiFramework_SearchBoxKeepsItsOwnStyle) {
    SystemAllocator allocator;
    Application app(allocator);
    auto shaper = SharedPtr<SearchTestShaper>::TryMake(allocator, allocator);
    auto canvas = SharedPtr<AnchorCanvas>::TryMake(allocator, allocator);
    REQUIRE(shaper && canvas);
    auto made = SharedPtr<SearchBox>::TryMake(allocator, allocator, shaper.Value(), Platform{});
    REQUIRE(made);
    SearchBox& search = *made.Value();
    SearchBoxStyle style = DefaultSearchBoxStyle();
    CHECK(search.SetStyle(style).Error() == ErrorCode::NotReady);
    REQUIRE(search.Initialize({.fontSize = SearchTestFontSize}));
    style.imagePadding.x = -1;
    CHECK(search.SetStyle(style).Error() == ErrorCode::InvalidArgument);
    CHECK(search.GetStyle().imagePadding.x >= 0);
    style.imagePadding.x = DefaultSearchBoxStyle().imagePadding.x + 6;
    REQUIRE(search.SetStyle(style));
    const float textStart = search.Box()->GetStyle().padding.x;
    REQUIRE(
        canvas.Value()->TryAddSlot(made.Value(), {.offset = {10, 10, 200, 24}, .alignment = {}}));
    app.SetRoot(canvas.Value());
    app.BeginFrame();
    REQUIRE(app.PrepareLayout(Geometry::Root(SearchTestWindow, {}), 1));
    CHECK(search.GetStyle() == style);
    CHECK(search.Box()->GetStyle().padding.x == textStart);
    CHECK(textStart == style.imagePadding.x + SearchBoxIconSize + style.textBox.padding.x);
    app.Shutdown();
}

} // namespace rocks::ui
