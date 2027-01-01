#include "../Private/AssistantStyle.h"
#include "../Private/AssistantTitleBar.h"
#include "AssistantBlockScene.h"

#include <ToolElements/Controls/InlineEditableText.h>
#include <UiCore/Geometry.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Layout/Frame.h>

// 제목 줄의 시험이다(Docs/Design/EditorAgent 1.11.1절): 가운데와 왼쪽, 오른쪽 단추 피하기, 말줄임,
// 전체 폭의 선. 글자의 폭은 5다.

namespace rocks::editor {

namespace assistant_title_bar_tests_file {

struct TitleScene {
    bool Build(StringView title, float endWidth) noexcept {
        AssistantParts& parts = scene.parts;
        toggle = parts.Pad({}, {});
        end = parts.Pad({}, {});
        name = parts.Make<ui::InlineEditableText>(parts.Shaper(), parts.GetPlatform());
        bar = parts.Make<AssistantTitleBar>();
        if (!parts.IsGood()) {
            return false;
        }

        end->SetDesiredSize({endWidth, 20});
        return name->Initialize({.text = title, .fontSize = 8.0f}) &&
               bar->Build(parts, toggle, name, end);
    }

    bool Arrange(float width) noexcept {
        return bar->Prepass(1) &&
               bar->ArrangeIfNeeded(ui::Geometry::Root({width, AssistantStyle::TitleHeight}, {}));
    }

    static float Left(const ui::Element& element) noexcept {
        return element.GetGeometry().render.Apply(Vec2{}).x;
    }

    static float Right(const ui::Element& element) noexcept {
        return Left(element) + element.GetGeometry().size.x;
    }

    assistant_test::BlockScene scene;
    SharedPtr<ui::Frame> toggle;
    SharedPtr<ui::Frame> end;
    SharedPtr<ui::InlineEditableText> name;
    SharedPtr<AssistantTitleBar> bar;
};

} // namespace assistant_title_bar_tests_file

using namespace assistant_title_bar_tests_file;

TEST(AssistantTitleBar_CentersTheTitleOnTheWholeRow) {
    TitleScene scene;
    REQUIRE(scene.Build("Leopard Patrol", 0) && scene.Arrange(400));
    CHECK(TitleScene::Left(*scene.name) == 165 && TitleScene::Right(*scene.name) == 235);

    // 오른쪽에 단추가 생겨도 가운데는 그대로다.
    scene.end->SetDesiredSize({60, 20});
    REQUIRE(scene.Arrange(400));
    CHECK(TitleScene::Left(*scene.name) == 165);
    CHECK(TitleScene::Right(*scene.end) == 389);

    // 가운데에 놓으면 단추를 덮을 때만 비킨다.
    REQUIRE(scene.Arrange(200));
    CHECK(TitleScene::Right(*scene.name) <= TitleScene::Left(*scene.end) - 8);
    CHECK(TitleScene::Left(*scene.name) >= TitleScene::Right(*scene.toggle) + 8);

    // 펼친 옆줄 옆에서는 왼쪽이다.
    scene.bar->SetCentered(false);
    REQUIRE(scene.Arrange(400));
    CHECK(TitleScene::Left(*scene.name) == 52);
}

// 넘치는 제목은 두 단추 사이의 폭만 쓴다. 아주 좁아도 폭이 음수가 되지 않는다.
TEST(AssistantTitleBar_KeepsALongTitleBetweenTheButtons) {
    TitleScene scene;
    REQUIRE(scene.Build("A very long title that cannot fit in the row at all", 60));
    REQUIRE(scene.Arrange(200));
    CHECK(TitleScene::Left(*scene.name) == 47);
    CHECK(TitleScene::Right(*scene.name) == TitleScene::Left(*scene.end) - 8);
    REQUIRE(scene.Arrange(60));
    CHECK(scene.name->GetGeometry().size.x == 0);

    // 선은 마지막에 그리는 것이고 줄의 전체 폭이다.
    REQUIRE(scene.Arrange(400));
    const ui::Element& line = *scene.bar->ChildAt(scene.bar->ChildCount() - 1);
    CHECK(line.GetGeometry().size == Vec2(400, 1));
    // 바탕은 위로 넘쳐, 창의 자리가 픽셀에 맞지 않아도 뒤로 지나가는 대화가 위 끝에서 비치지
    // 않는다.
    const ui::Geometry& ground = scene.bar->ChildAt(0)->GetGeometry();
    CHECK(ground.layout.Apply({}).y < scene.bar->GetGeometry().layout.Apply({}).y);
    CHECK(ground.layout.Apply(ground.size).y ==
          scene.bar->GetGeometry().layout.Apply(scene.bar->GetGeometry().size).y);
    CHECK(line.GetGeometry().render.Apply(Vec2{}).y == AssistantStyle::TitleHeight - 1);
}

} // namespace rocks::editor
