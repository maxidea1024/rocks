#pragma once

#include <Base/Types.h>
#include <Core/Math/Vector2.h>

namespace rocks::editor {

// Assistant 창의 자리를 정한다(Docs/Design/EditorAgent 1.2.2, 1.12.3, 1.13절). 크기와 잰 높이만
// 받는 순수한 계산이라 창 없이 시험한다. 자리는 창의 왼쪽 위에서 잰 논리 픽셀이다.
//
// 사용 예:
//   const AssistantLayout::Columns columns = AssistantLayout::ReadColumns(size, showsChats);
//   // columns.column 폭에서 높이를 잰다.
//   const AssistantLayout layout(size, columns, heights);
struct AssistantLayout {
    // 사이와 여백이다.
    static constexpr float FloatGap = 10.0f;
    static constexpr float HeadingGap = 32.0f;
    static constexpr float TipGap = 13.0f;
    static constexpr float MentionGap = 6.0f;
    static constexpr float FindWidth = 340.0f;
    static constexpr float FindMargin = 8.0f;
    // 찾기 칸이 비켜 주는 스크롤 막대의 폭이다.
    static constexpr float FindScrollBar = 10.0f;
    // 뜬 것이 있어도 대화에 남기는 높이다.
    static constexpr float LeastChat = 96.0f;
    // 자리가 모자라도 뜬 것이 받는 높이다. 허락 카드의 단추까지 들어간다.
    static constexpr float LeastFloats = 140.0f;
    // 허락 카드가 대화 칸에서 차지하는 최대 몫이다.
    static constexpr float CardShare = 0.6f;
    // 창이 낮아도 입력 칸이 커질 수 있는 줄 수다. 위에 뜬 것이 있으면 한 줄까지 내준다.
    static constexpr usize LeastInputLines = 3;

    // 폭으로 정해지는 것이다.
    struct Columns {
        // 옆줄이 대화를 밀 자리가 없어 그 위에 겹치는지다.
        bool covers = false;
        float side = 0;
        // 대화 칸이다.
        float left = 0;
        float width = 0;
        // 글과 입력 칸의 자리다.
        float columnLeft = 0;
        float column = 0;
    };

    struct Heights {
        bool fresh = false;
        bool glass = false;
        float heading = 0;
        float tip = 0;
        float composer = 0;
        // 입력 칸 위에 뜬 것(준비 카드, 허락 카드, 대기한 말)을 모두 쌓은 높이다. 없으면 0이다.
        float floats = 0;
        // 그 가운데 맨 위의 것이다.
        float firstFloat = 0;
        // 열어 둔 찾기 칸이다. 닫혀 있으면 0이다.
        float find = 0;
        usize mentions = 0;
        float mentionRow = 0;
        float mentionPadding = 0;
    };

    static Columns ReadColumns(Vec2 size, bool showsChats) noexcept;
    // 입력 칸이 커질 수 있는 줄 수다. oneLine은 글이 한 줄일 때 입력 칸의 높이다. 위에 뜬 것이
    // 있으면 그 자리를 남긴다 — 긴 글을 쓰는 중에 허락을 물어도 대화가 보인다.
    static usize InputLines(float height, float oneLine, float line, bool hasFloats) noexcept;
    // 허락 카드가 쓸 수 있는 높이다. others는 함께 뜬 다른 것들의 높이다.
    static float CardRoom(float height, float composer, float others) noexcept;

    AssistantLayout(Vec2 size, const Columns& columns, const Heights& heights) noexcept;

    bool showsHeading = false;
    bool showsTip = false;
    float headingTop = 0;
    float tipTop = 0;
    float floatsTop = 0;
    float floatsHeight = 0;
    float composerTop = 0;
    float chatTop = 0;
    float chatHeight = 0;
    // 대화의 위와 아래에서 떠 있는 것에 가려지는 높이다.
    float coveredTop = 0;
    float coveredBottom = 0;
    float findLeft = 0;
    float findTop = 0;
    float findWidth = 0;
    // 찾기 칸이 대화의 위에서 가리는 높이다. 맨 위의 글은 그만큼 내려와 가려지지 않는다.
    float findRoom = 0;
    float mentionsTop = 0;
    // 들어가는 줄 수다. 0이면 목록을 보이지 않는다.
    usize mentions = 0;
};

} // namespace rocks::editor
