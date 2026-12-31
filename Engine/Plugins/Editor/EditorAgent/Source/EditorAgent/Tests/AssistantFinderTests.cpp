#include "../Private/AssistantFinder.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiCore/Geometry.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Text/RichText/RichText.h>
#include <UiFramework/Text/TextShaper.h>

// 대화 안 찾기의 시험이다(Docs/Design/EditorAgent 1.2.4절): 여러 글에서 찾기, 접힌 것 빼기, 앞뒤로
// 가기, 글이 늘어난 뒤 고른 것 지키기, 처음 고를 자리, 그만두기.

namespace rocks::editor {

namespace {

// 한 byte가 폭 5, 한 줄이 높이 10이다.
class FinderShaper final : public ui::TextShaper {
public:
    explicit FinderShaper(Allocator& allocator) noexcept : allocator_(allocator) {
    }

    Result<void> Shape(ui::TextLabel& label, const Text& text, float) noexcept override {
        TextPersistentView view;
        auto form = text.TryGetPersistentForm(view);
        return form ? Letters(label, view.source) : Move(form);
    }

    Result<void> ShapeStyled(ui::TextLabel& label, StringView resolved,
                             const ui::FontStyle&) noexcept override {
        return Letters(label, resolved);
    }

    Result<void> ShapeRuns(Allocator&, ui::TextLabel& label, StringView plain,
                           Span<const ui::TextShapeRun>,
                           const ui::ParagraphShapeOptions&) noexcept override {
        return Letters(label, plain);
    }

private:
    Result<void> Letters(ui::TextLabel& label, StringView text) noexcept {
        Array<text::TextCluster> clusters(allocator_);
        for (usize byte = 0; byte < text.ByteCount(); ++byte) {
            if (auto added =
                    clusters.TryPushBack({.byteEnd = byte + 1, .advance = 5, .breakAfter = true});
                !added) {
                return added;
            }
        }

        return label.SetShapedText(text, clusters.View(), {}, 10.0f, false, {}, 8.0f);
    }

    Allocator& allocator_;
};

struct FinderScene {
    SystemAllocator allocator;
    SharedPtr<FinderShaper> shaper;
    SharedPtr<ui::VerticalStack> list;
    AssistantFinder finder{allocator};

    bool Make() noexcept {
        auto madeShaper = SharedPtr<FinderShaper>::TryMake(allocator, allocator);
        auto madeList = SharedPtr<ui::VerticalStack>::TryMake(allocator, allocator);
        if (!madeShaper || !madeList) {
            return false;
        }

        shaper = madeShaper.Value();
        list = madeList.Value();
        return true;
    }

    SharedPtr<ui::RichText> Add(StringView text) noexcept {
        auto made = SharedPtr<ui::RichText>::TryMake(allocator, allocator, shaper);
        if (!made || !made.Value()->Initialize({.font = {.size = 8.0f}}) ||
            !Say(*made.Value(), text) || !list->TryAddSlot(made.Value(), ui::StackSlot{})) {
            return {};
        }

        made.Value()->SetSelectable(true);
        return made.Value();
    }

    static bool Say(ui::RichText& rich, StringView text) noexcept {
        const Text said = Text::FromValue(text);
        return said.IsValid() && rich.SetText(said);
    }

    bool Layout() noexcept {
        return list->Prepass(1) && list->Arrange(ui::Geometry::Root({200, 200}, {}));
    }

    bool Shows(uint32 current, uint32 total) const noexcept {
        const Optional<ui::SearchResultInfo> result = finder.Result();
        return result && result->current == current && result->total == total;
    }
};

bool HasSelection(const ui::RichText& rich) noexcept {
    usize begin = 0;
    usize end = 0;
    rich.GetSelection(begin, end);
    return begin != end;
}

usize Painted(const ui::RichText& rich) noexcept {
    usize painted = 0;
    for (const ui::LabelDecoration& decoration : rich.Label()->Decorations()) {
        painted += decoration.highlight.HasValue() ? 1 : 0;
    }

    return painted;
}

} // namespace

// 대소문자를 가리지 않고 모두 찾아 칠한다. 끝에서는 처음으로 간다.
TEST(AssistantFinder_FindsEverywhereAndWraps) {
    FinderScene scene;
    REQUIRE(scene.Make());
    const SharedPtr<ui::RichText> first = scene.Add("Light and light");
    const SharedPtr<ui::RichText> second = scene.Add("a LIGHT");
    REQUIRE(first && second && scene.Layout());
    CHECK(!scene.finder.Result());

    scene.finder.SetText("light");
    scene.finder.Update(*scene.list, 0.0f);
    CHECK(scene.Shows(1, 3));
    CHECK(Painted(*first) == 10 && Painted(*second) == 5);
    CHECK(scene.finder.Step(true) && scene.Shows(2, 3));
    CHECK(HasSelection(*first) && !HasSelection(*second));
    CHECK(scene.finder.Step(true) && scene.Shows(3, 3));
    CHECK(!HasSelection(*first) && HasSelection(*second));
    CHECK(scene.finder.Step(true) && scene.Shows(1, 3));
    CHECK(scene.finder.Step(false) && scene.Shows(3, 3));

    scene.finder.SetText("");
    scene.finder.Update(*scene.list, 0.0f);
    CHECK(!scene.finder.Result());
    CHECK(Painted(*first) == 0 && Painted(*second) == 0);
    CHECK(!HasSelection(*first) && !HasSelection(*second));
}

// 접힌 것은 찾지 않는다. 없으면 0개이고 갈 곳이 없다.
TEST(AssistantFinder_SkipsCollapsedText) {
    FinderScene scene;
    REQUIRE(scene.Make());
    const SharedPtr<ui::RichText> hidden = scene.Add("door");
    REQUIRE(hidden && scene.Add("window"));
    hidden->SetVisibility(ui::Visibility::Collapsed);
    REQUIRE(scene.Layout());
    scene.finder.SetText("door");
    scene.finder.Update(*scene.list, 0.0f);
    CHECK(scene.Shows(0, 0));
    CHECK(!scene.finder.Step(true) && !scene.finder.CurrentBounds());

    hidden->SetVisibility(ui::Visibility::Visible);
    REQUIRE(scene.Layout());
    scene.finder.Update(*scene.list, 0.0f);
    CHECK(scene.Shows(1, 1) && scene.finder.CurrentBounds());
}

// 보던 자리 위의 것은 건너뛴다. 아래에 없으면 마지막 것이다.
TEST(AssistantFinder_StartsWhereTheUserLooks) {
    FinderScene scene;
    REQUIRE(scene.Make());
    REQUIRE(scene.Add("key") && scene.Add("key") && scene.Add("none") && scene.Layout());
    scene.finder.SetText("key");
    scene.finder.Update(*scene.list, 12.0f);
    CHECK(scene.Shows(2, 2));

    scene.finder.SetText("ke");
    scene.finder.Update(*scene.list, 150.0f);
    CHECK(scene.Shows(2, 2));
}

// 글이 더 와도 고른 것은 그대로다. 사용자가 그 뒤에 고른 글도 풀지 않는다.
TEST(AssistantFinder_KeepsThePickWhileTextArrives) {
    FinderScene scene;
    REQUIRE(scene.Make());
    const SharedPtr<ui::RichText> first = scene.Add("red red");
    const SharedPtr<ui::RichText> last = scene.Add("blue");
    REQUIRE(first && last && scene.Layout());
    scene.finder.SetText("red");
    scene.finder.Update(*scene.list, 0.0f);
    REQUIRE(scene.finder.Step(true) && scene.Shows(2, 2));

    REQUIRE(scene.Say(*last, "blue red") && scene.Layout());
    REQUIRE(first->Select(0, 1));
    scene.finder.Update(*scene.list, 0.0f);
    CHECK(scene.Shows(2, 3));
    CHECK(Painted(*last) == 3);
    usize begin = 0;
    usize end = 0;
    first->GetSelection(begin, end);
    CHECK(begin == 0 && end == 1);

    // 고른 글이 없어지면 마지막 것을 고른다.
    REQUIRE(scene.Say(*first, "none") && scene.Layout());
    scene.finder.Update(*scene.list, 0.0f);
    CHECK(scene.Shows(1, 1) && HasSelection(*last));
}

} // namespace rocks::editor
