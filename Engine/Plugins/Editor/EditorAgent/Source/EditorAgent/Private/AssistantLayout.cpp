#include "AssistantLayout.h"

#include "AssistantStyle.h"

#include <Core/Math/MathUtility.h>

namespace rocks::editor {

namespace {

constexpr float Top = AssistantStyle::TitleHeight;
constexpr float Margin = AssistantStyle::ChatMargin;
// 대화와 그 아래에 뜬 것 사이다.
constexpr float ChatGap = Margin * 0.5f;

// 다 들어가는 쪽에, 둘 다 되면 입력 칸의 위에 놓는다.
void PlaceMentions(AssistantLayout& layout, float height,
                   const AssistantLayout::Heights& heights) noexcept {
    const float bottom = layout.composerTop + heights.composer;
    const float above = layout.composerTop - AssistantLayout::MentionGap - Top;
    const float below = height - bottom - AssistantLayout::MentionGap * 2;
    const auto rowsIn = [&heights](float room) noexcept {
        const float rows = heights.mentionRow > 0
                               ? math::Floor((room - heights.mentionPadding) / heights.mentionRow)
                               : 0.0f;
        const auto fits = static_cast<usize>(math::Clamp(rows, 0.0f, 1000.0f));
        return math::Min(fits, heights.mentions);
    };
    const usize over = rowsIn(above);
    const usize under = rowsIn(below);
    const bool isAbove = over >= under;
    layout.mentions = isAbove ? over : under;
    const float taken =
        heights.mentionPadding + heights.mentionRow * static_cast<float>(layout.mentions);
    layout.mentionsTop = isAbove ? layout.composerTop - AssistantLayout::MentionGap - taken
                                 : bottom + AssistantLayout::MentionGap;
}

} // namespace

AssistantLayout::Columns AssistantLayout::ReadColumns(Vec2 size, bool showsChats) noexcept {
    Columns columns;
    columns.covers =
        showsChats && size.x < AssistantStyle::SidebarWidth + AssistantStyle::MinChatWidth;
    // 옆줄이 덮어도 닫는 단추는 보여야 한다.
    columns.side = showsChats ? math::Max(0.0f, math::Min(AssistantStyle::SidebarWidth,
                                                          size.x - AssistantStyle::TitleHeight))
                              : AssistantStyle::RailWidth;
    columns.left = columns.covers ? AssistantStyle::RailWidth : columns.side;
    columns.width = math::Max(0.0f, size.x - columns.left);
    columns.column =
        math::Max(0.0f, math::Min(columns.width, AssistantStyle::MaxColumnWidth) - Margin * 2);
    // 대화의 글과 같은 자리다(AssistantTranscriptRow).
    columns.columnLeft = columns.left + math::Round((columns.width - columns.column) * 0.5f);
    return columns;
}

usize AssistantLayout::InputLines(float height, float oneLine, float line,
                                  bool hasFloats) noexcept {
    const float room = height - Top - ChatGap - Margin - LeastChat - oneLine -
                       (hasFloats ? LeastFloats + FloatGap : 0.0f);
    const float more = line > 0 && room > 0 ? math::Floor(room / line) : 0.0f;
    const usize lines =
        1 + static_cast<usize>(math::Min(more, static_cast<float>(AssistantStyle::ComposerLines)));
    return math::Clamp(lines, hasFloats ? 1 : LeastInputLines, AssistantStyle::ComposerLines);
}

float AssistantLayout::CardRoom(float height, float composer, float others) noexcept {
    const float room = height - Top - LeastChat - ChatGap - composer - FloatGap - Margin -
                       (others > 0 ? others + FloatGap : 0.0f);
    return math::Max(0.0f, math::Min(room, (height - Top) * CardShare));
}

AssistantLayout::AssistantLayout(Vec2 size, const Columns& columns,
                                 const Heights& heights) noexcept {
    const float height = size.y;
    // 입력 칸은 늘 다 보인다. 그 위의 것들이 나머지를 나눈다.
    const float above = math::Max(0.0f, height - Top - heights.composer - Margin);
    const float gap = heights.floats > 0 ? FloatGap : 0.0f;
    const float kept = heights.fresh ? Margin : LeastChat + ChatGap;
    const float most = math::Max(0.0f, above - gap - kept);
    const float least = math::Min(LeastFloats, math::Max(0.0f, above - gap));
    floatsHeight = math::Min(heights.floats, math::Max(most, least));
    const float foot = floatsHeight + gap + heights.composer;

    if (heights.fresh) {
        const float room = height - Top - Margin * 2 - foot;
        const float heading = heights.heading + HeadingGap;
        const float tip = heights.tip + TipGap;
        showsHeading = heading <= room;
        showsTip = heading + tip <= room;
        const float total = foot + (showsHeading ? heading : 0.0f) + (showsTip ? tip : 0.0f);
        const float start = Top + math::Max(Margin, (height - Top - total) * 0.5f);
        // 카드가 높으면 위 여백을 줄여서라도 입력 칸을 창 안에 둔다.
        const float latest = math::Max(Top, height - Margin - foot);
        floatsTop = math::Min(math::Round(start + (showsHeading ? heading : 0.0f)), latest);
        headingTop = floatsTop - heading;
        tipTop = floatsTop + foot + TipGap;
    } else {
        floatsTop = math::Max(Top, height - Margin - foot);
    }

    composerTop = floatsTop + floatsHeight + gap;
    const float room = math::Max(0.0f, floatsTop - Top - ChatGap);
    chatTop = Top;
    chatHeight = room;
    if (heights.glass) {
        // 맨 위에 뜬 것의 밑으로만 지나간다. 뜬 것 사이의 틈에는 글이 조각나 보인다.
        const float first =
            heights.floats > 0 ? math::Min(heights.firstFloat, floatsHeight) : heights.composer;
        const float radius =
            heights.floats > 0 ? AssistantStyle::CardRadius : AssistantStyle::ComposerRadius;
        chatTop = 0;
        chatHeight = math::Max(0.0f, floatsTop + first - radius);
        coveredTop = Top;
        coveredBottom = math::Max(0.0f, chatHeight - Top - room);
    }

    findWidth =
        math::Max(0.0f, math::Min(FindWidth, columns.width - FindMargin * 2 - FindScrollBar));
    findLeft = columns.left + columns.width - findWidth - FindMargin - FindScrollBar;
    findTop = Top + FindMargin;
    findRoom = heights.find > 0 ? FindMargin + heights.find : 0.0f;
    PlaceMentions(*this, height, heights);
}

} // namespace rocks::editor
