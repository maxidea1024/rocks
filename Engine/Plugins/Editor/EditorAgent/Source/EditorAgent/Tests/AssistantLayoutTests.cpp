#include "../Private/AssistantLayout.h"
#include "../Private/AssistantStyle.h"

#include <Base/InitializerList.h>
#include <TestSupport/Test.h>

// 창의 자리를 정하는 계산의 시험이다(Docs/Design/EditorAgent 1.13절): 낮고 좁은 창에서 뜬 것끼리
// 겹치지 않고 창 밖으로 나가지 않는지, 대화가 남는지, @ 목록이 들어갈 자리를 찾는지.

namespace rocks::editor {

namespace assistant_layout_tests_file {

constexpr float Slack = 0.6f;
constexpr float OneLine = 104.0f;
constexpr float Line = 23.5f;
constexpr float Row = 28.0f;
constexpr float RowPadding = 12.0f;

AssistantLayout::Heights Bare(float composer = OneLine) noexcept {
    AssistantLayout::Heights heights;
    heights.composer = composer;
    heights.heading = 21;
    heights.tip = 24;
    heights.mentionRow = Row;
    heights.mentionPadding = RowPadding;
    return heights;
}

float Below(const AssistantLayout& layout, const AssistantLayout::Heights& heights) noexcept {
    return layout.composerTop + heights.composer;
}

} // namespace assistant_layout_tests_file

using namespace assistant_layout_tests_file;

// 뜬 것이 무엇이든 순서대로 놓이고, 입력 칸은 다 보이고, 대화가 남는다.
TEST(AssistantLayout_KeepsEverythingInALowWindow) {
    for (const float height : {300.0f, 440.0f, 900.0f}) {
        for (const float width : {320.0f, 480.0f, 1000.0f}) {
            const Vec2 size{width, height};
            const auto columns = AssistantLayout::ReadColumns(size, false);
            for (const float floats : {0.0f, 60.0f, 200.0f, 1200.0f}) {
                const float lines = static_cast<float>(
                    AssistantLayout::InputLines(height, OneLine, Line, floats > 0));
                for (const float composer : {OneLine, OneLine + Line * (lines - 1)}) {
                    for (const bool fresh : {false, true}) {
                        for (const bool glass : {false, true}) {
                            AssistantLayout::Heights heights = Bare(composer);
                            heights.floats = floats;
                            heights.firstFloat = floats;
                            heights.fresh = fresh;
                            heights.glass = glass;
                            const AssistantLayout layout(size, columns, heights);
                            CHECK(layout.floatsTop >= AssistantStyle::TitleHeight - Slack);
                            CHECK(layout.composerTop >= layout.floatsTop + layout.floatsHeight);
                            CHECK(Below(layout, heights) <=
                                  height - AssistantStyle::ChatMargin + Slack);
                            CHECK(!layout.showsHeading ||
                                  layout.headingTop >= AssistantStyle::TitleHeight);
                            CHECK(!layout.showsTip || layout.tipTop + heights.tip <= height);
                            CHECK(layout.showsHeading || !layout.showsTip);
                            const float seen =
                                layout.chatHeight - layout.coveredTop - layout.coveredBottom;
                            CHECK(fresh || height < 440 ||
                                  seen >= AssistantLayout::LeastChat - Slack);
                        }
                    }
                }
            }
        }
    }
}

// 유리일 때 대화는 맨 위에 뜬 것의 밑으로만 지나가고, 보이는 자리는 단색과 같다.
TEST(AssistantLayout_PassesUnderTheTopmostOnly) {
    const Vec2 size{480, 900};
    const auto columns = AssistantLayout::ReadColumns(size, false);
    AssistantLayout::Heights heights = Bare();
    heights.floats = 200;
    heights.firstFloat = 120;
    const AssistantLayout solid(size, columns, heights);
    heights.glass = true;
    const AssistantLayout glass(size, columns, heights);
    const float bottom = glass.chatTop + glass.chatHeight;
    CHECK(bottom <= glass.floatsTop + 120 && bottom > glass.floatsTop);
    CHECK(glass.floatsTop == solid.floatsTop && glass.composerTop == solid.composerTop);
    CHECK(glass.coveredTop == solid.chatTop);
    CHECK(glass.chatHeight - glass.coveredTop - glass.coveredBottom == solid.chatHeight);

    heights.floats = 0;
    heights.firstFloat = 0;
    const AssistantLayout alone(size, columns, heights);
    CHECK(alone.chatTop + alone.chatHeight ==
          alone.composerTop + OneLine - AssistantStyle::ComposerRadius);
}

// 찾기 칸을 열면 대화의 자리는 그대로이고 칸이 가리는 높이만 알린다.
TEST(AssistantLayout_TellsWhatTheFindBarCovers) {
    const Vec2 size{480, 900};
    const auto columns = AssistantLayout::ReadColumns(size, false);
    AssistantLayout::Heights heights = Bare();
    const AssistantLayout closed(size, columns, heights);
    heights.find = 33;
    const AssistantLayout open(size, columns, heights);
    CHECK(closed.findRoom == 0);
    CHECK(AssistantStyle::TitleHeight + open.findRoom == open.findTop + 33);
    CHECK(open.chatTop == closed.chatTop && open.chatHeight == closed.chatHeight);
}

// 카드는 대화 칸의 60%를 넘지 않고, 낮은 창에서는 대화가 96을 가질 만큼만 받는다.
TEST(AssistantLayout_LimitsTheCard) {
    CHECK(AssistantLayout::CardRoom(2000, OneLine, 0) == (2000 - 42.0f) * 0.6f);
    const float low = AssistantLayout::CardRoom(440, OneLine, 0);
    CHECK(low == 440 - 42.0f - 96 - 9 - OneLine - 10 - 18);
    CHECK(AssistantLayout::CardRoom(440, OneLine, 50) == low - 60);
    CHECK(AssistantLayout::CardRoom(200, OneLine, 0) == 0);
    CHECK(AssistantLayout::InputLines(900, OneLine, Line, true) == 8);
    CHECK(AssistantLayout::InputLines(300, OneLine, Line, false) == 3);
    CHECK(AssistantLayout::InputLines(300, OneLine, Line, true) == 1);
}

// @ 목록은 다 들어가는 위에, 아니면 넓은 쪽에 놓이고, 자리가 없으면 줄이 0이다.
TEST(AssistantLayout_FindsRoomForTheMentions) {
    AssistantLayout::Heights heights = Bare();
    heights.mentions = 8;
    const auto columns = AssistantLayout::ReadColumns({480, 900}, false);
    const AssistantLayout roomy({480, 900}, columns, heights);
    CHECK(roomy.mentions == 8);
    CHECK(roomy.mentionsTop + RowPadding + Row * 8 == roomy.composerTop - 6);

    const AssistantLayout low({480, 330}, columns, heights);
    CHECK(low.mentions > 0 && low.mentions < 8);
    CHECK(low.mentionsTop >= AssistantStyle::TitleHeight);

    // 시작 화면은 입력 칸이 가운데라 아래가 넓을 수 있다.
    heights.fresh = true;
    heights.composer = 200;
    heights.heading = 0;
    heights.tip = 90;
    for (const float height : {300.0f, 440.0f, 700.0f, 900.0f}) {
        const AssistantLayout start({480, height}, columns, heights);
        const float end = start.mentionsTop + RowPadding + Row * static_cast<float>(start.mentions);
        const bool isAbove = end <= start.composerTop;
        CHECK(isAbove || start.mentionsTop >= start.composerTop + heights.composer);
        CHECK(start.mentions == 0 ||
              (start.mentionsTop >= AssistantStyle::TitleHeight && end <= height));
    }

    heights.composer = 220;
    const AssistantLayout none({480, 300}, columns, heights);
    CHECK(none.mentions == 0);
}

// 찾기 칸은 가장 좁은 창에서도 대화 칸을 넘지 않는다. 덮는 옆줄은 닫는 단추를 남긴다.
TEST(AssistantLayout_FitsTheNarrowestWindow) {
    for (const bool shows : {false, true}) {
        for (const float width : {320.0f, 480.0f, 637.0f, 638.0f, 1600.0f}) {
            const auto columns = AssistantLayout::ReadColumns({width, 600}, shows);
            const AssistantLayout layout({width, 600}, columns, Bare());
            CHECK(layout.findLeft >= columns.left + AssistantLayout::FindMargin);
            CHECK(layout.findLeft + layout.findWidth <= width - AssistantLayout::FindScrollBar);
            CHECK(columns.columnLeft >= columns.left);
            CHECK(columns.columnLeft + columns.column <= width);
            CHECK(columns.covers == (shows && width < 638));
            CHECK(width - columns.side >= AssistantStyle::TitleHeight);
        }
    }
}

} // namespace rocks::editor
