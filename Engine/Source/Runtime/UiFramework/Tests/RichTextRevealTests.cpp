#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Text/RichText/RichText.h>

#include "RichTextTestSupport.h"

// RichText 글자 드러내기 시험이다(Docs/Design/UiToolkit/53-Ut6Completion/53.09-Uh4Design.ko.md
// 53.9.4절 UH4c). 글자 한 byte = 폭 5(크기 10)이고 "ab<a>cd</>ef<box/>"에서 링크는 x 10–20
// (클러스터 2·3), 버튼은 x 30–40(클러스터 6)이다.

namespace rocks::ui {

namespace {

constexpr Vec2 RevealTestViewport{200, 60};
constexpr Vec2 RevealTestLinkSecondLetter{18, 5};
constexpr usize RevealTestClusters = 7;
// 글자 여섯 개의 폭이다(버튼 폭은 여백까지 버튼이 정한다).
constexpr float RevealTestLetters = 30;

// <box/>를 고정 크기 버튼으로 바꾼다(마지막 버튼을 기억한다).
class RevealBoxDecorator final : public RichTextDecorator {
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

struct RevealBench {
    SystemAllocator allocator;
    Application app{allocator};
    RichBench rich{allocator};
    SharedPtr<RevealBoxDecorator> boxes;

    bool Build() noexcept {
        auto made = SharedPtr<RevealBoxDecorator>::TryMake(allocator);
        if (!made || !rich.Make() || !rich.rich->AddDecorator(made.Value()) ||
            !rich.Set("ab<a href=\"https://example.com/\">cd</>ef<box/>")) {
            return false;
        }

        boxes = made.Value();
        app.SetRoot(rich.rich);
        return Update();
    }

    bool Update() noexcept {
        return static_cast<bool>(app.UpdatePaintCache(Geometry::Root(RevealTestViewport, {}), 1));
    }

    bool Reveal(Optional<usize> count) noexcept {
        return rich.rich->SetRevealedClusters(count) && Update();
    }

    bool Tab() noexcept {
        auto moved = app.MoveFocus(0, true, false, FocusCause::Navigation);
        return moved && moved.Value();
    }
};

} // namespace

// 아직 드러나지 않은 링크는 누를 수 없고 Tab에서 빠지며, 드러난 글자만 눌린다. 인라인 Element는
// Hidden이다가 차례가 오면 원래 보이기로 돌아온다. 크기와 접근성 글자는 처음부터 전체다.
TEST(UiFramework_RichTextRevealHidesLinksAndObjects) {
    RevealBench bench;
    REQUIRE(bench.Build());
    RichText& rich = *bench.rich.rich;
    REQUIRE(rich.ClusterCount() == RevealTestClusters && !rich.RevealedClusters());
    // 첫 측정부터 인라인 Element 폭이 들어 있다.
    const Vec2 size = rich.GetDesiredSize();
    CHECK(size.x == RevealTestLetters + bench.boxes->button->GetDesiredSize().x);
    const usize lines = rich.Label()->Layout().Lines().Size();
    String full(bench.allocator);
    REQUIRE(full.TryAssign(rich.DefaultAccessibleText().SourcePattern()));
    REQUIRE(!full.IsEmpty());

    REQUIRE(bench.Reveal(usize{0}));
    CHECK(!rich.LinkBounds(0) && !rich.ObjectBounds(0));
    CHECK(bench.boxes->button->GetVisibility() == Visibility::Hidden);
    CHECK(rich.QueryMouseCursor(RevealTestLinkSecondLetter) == input::MouseCursor::Arrow);
    CHECK(!bench.Tab());

    // 링크의 첫 글자만 나왔다: 그 글자만 눌리고 Tab으로 갈 수 있다.
    REQUIRE(bench.Reveal(3));
    const Optional<Box2<float>> link = rich.LinkBounds(0);
    REQUIRE(link);
    CHECK(link->min.x == 10 && link->max.x == 15);
    CHECK(rich.QueryMouseCursor(RevealTestLinkSecondLetter) == input::MouseCursor::Arrow);
    CHECK(rich.QueryMouseCursor({12, 5}) == input::MouseCursor::Hand);
    CHECK(bench.Tab());
    CHECK(bench.boxes->button->GetVisibility() == Visibility::Hidden);

    REQUIRE(bench.Reveal(RevealTestClusters - 1));
    CHECK(rich.QueryMouseCursor(RevealTestLinkSecondLetter) == input::MouseCursor::Hand);
    CHECK(!rich.ObjectBounds(0));
    REQUIRE(bench.Reveal(RevealTestClusters));
    REQUIRE(rich.ObjectBounds(0));
    CHECK(rich.ObjectBounds(0)->min.x == 30);
    CHECK(bench.boxes->button->GetVisibility() == Visibility::Visible);
    CHECK(rich.GetDesiredSize() == size && rich.Label()->Layout().Lines().Size() == lines);
    CHECK(rich.DefaultAccessibleText().SourcePattern() == full.View());

    REQUIRE(bench.Reveal(usize{0}));
    CHECK(rich.GetDesiredSize() == size && rich.Label()->Layout().Lines().Size() == lines);
    CHECK(rich.DefaultAccessibleText().SourcePattern() == full.View());
    CHECK(bench.boxes->button->GetVisibility() == Visibility::Hidden);
    REQUIRE(bench.Reveal({}));
    CHECK(bench.boxes->button->GetVisibility() == Visibility::Visible);
}

// 마우스가 올라간 링크를 다시 숨기면 hover를 지운다. 글자를 바꿔도 드러낸 수는 그대로다. 레이블이
// 없으면 NotReady다.
TEST(UiFramework_RichTextRevealClearsHoverAndKeepsCount) {
    RevealBench bench;
    REQUIRE(bench.Build());
    RichText& rich = *bench.rich.rich;
    REQUIRE(bench.app.RoutePointer({PointerEventType::Move, {12, 5}}));
    REQUIRE(rich.HoveredLink() == 0);
    REQUIRE(rich.SetRevealedClusters(3));
    CHECK(rich.HoveredLink() == 0);
    REQUIRE(rich.SetRevealedClusters(1));
    CHECK(rich.HoveredLink() == MaxSize);

    uint32 clicks = 0;
    rich.SetOnLinkClicked(
        RichText::LinkClickedHandler::CreateLambda([&clicks](const RichTextLink&) noexcept {
            ++clicks;
            return true;
        }));
    // 누른 링크를 숨겼다가 다시 드러내도 놓을 때 열리지 않는다.
    REQUIRE(rich.SetRevealedClusters({}));
    REQUIRE(bench.Update());
    REQUIRE(bench.app.RoutePointer({PointerEventType::Down, {12, 5}}));
    REQUIRE(bench.Reveal(1));
    REQUIRE(bench.Reveal({}));
    REQUIRE(bench.app.RoutePointer({PointerEventType::Up, {12, 5}}));
    CHECK(clicks == 0);
    REQUIRE(bench.app.RoutePointer({PointerEventType::Down, {12, 5}}));
    REQUIRE(bench.app.RoutePointer({PointerEventType::Up, {12, 5}}));
    CHECK(clicks == 1);

    REQUIRE(bench.Reveal(1));
    REQUIRE(bench.rich.Set("<a href=\"https://example.com/\">xyz</>"));
    REQUIRE(bench.Update());
    CHECK(rich.RevealedClusters() == Optional<usize>(1) && rich.ClusterCount() == 3);
    REQUIRE(rich.LinkBounds(0));
    CHECK(rich.LinkBounds(0)->max.x == 5);

    auto bare = SharedPtr<RichText>::TryMake(bench.allocator, bench.allocator, bench.rich.shaper);
    REQUIRE(bare);
    CHECK(bare.Value()->SetRevealedClusters(1).Error() == ErrorCode::NotReady);
    CHECK(bare.Value()->ClusterCount() == 0 && !bare.Value()->RevealedClusters());
}

} // namespace rocks::ui
