#pragma once

#include <Base/Types.h>
#include <Core/Math/Vector2.h>
#include <World/Debug/DebugTextBatch.h>

namespace rocks::ui {

struct DebugTextView;

// 화면 줄의 왼쪽 위를 차례로 정한다(Docs/Design/GameplayDebugger 2.2절). 줄마다 Next를 부르고, 그
// 줄의 높이를 안 뒤에 Advance를 부른다. 보이지 않는 줄도 부른다.
//
// 단의 묶음은 쪽 안에 놓인다. 쪽의 폭은 화면 절반의 배수이고 마지막 단의 시작보다 넓다. 화면
// 아래로 넘친 줄은 다음 쪽의 같은 단으로 간다. 그래서 넘친 줄이 옆 단과 겹치지 않는다.
//
// 사용 예:
//   DebugLineLayout layout(view, batch, lineHeight);
//   for (const DebugTextLine& line : batch.Lines()) {
//       const DebugLineLayout::Place place = layout.Next(line);
//       ... place.visible이면 놓는다 ...
//       layout.Advance(height);
//   }
class DebugLineLayout {
public:
    struct Place {
        // 줄의 왼쪽 위와 바탕의 폭이다(픽셀).
        Vec2 position{};
        float width = 0.0f;
        // 화면 안에서 시작한다.
        bool visible = false;
    };

    // view와 batch는 이 객체가 사는 동안 그대로다. lineHeight는 한 줄의 높이다(픽셀). 다음 줄이
    // 화면 아래로 넘치는지 볼 때 쓴다.
    DebugLineLayout(const DebugTextView& view, const DebugTextBatch& batch,
                    float lineHeight) noexcept;

    Place Next(const DebugTextLine& line) noexcept;
    void Advance(float height) noexcept;

private:
    // 줄이 놓이는 자리다. shift는 쪽이 오른쪽으로 옮겨 간 거리다.
    struct Cursor {
        float shift = 0.0f;
        float y = 0.0f;
    };

    // 줄의 단이 앞줄과 다르면 옮긴다.
    void Enter(usize column) noexcept;
    // 지금 단의 왼쪽과 오른쪽, 쪽의 폭을 정한다.
    void MeasureColumn() noexcept;
    bool Overflows(float y) const noexcept;

    const DebugTextView& view_;
    const DebugTextBatch& batch_;
    float lineHeight_ = 0.0f;
    // 화면 줄이 처음 시작하는 높이다.
    float top_ = 0.0f;
    Cursor cursor_;
    usize column_ = DebugTextNoColumn;
    usize group_ = 0;
    // 단을 처음 시작한 높이다. 다음 쪽은 여기서 시작한다. 그 위에는 단 밖의 줄이 있다.
    float pageTop_ = 0.0f;
    bool hasPage_ = false;
    // 지금 묶음의 시작과, 가장 멀리 간 단의 끝이다.
    Cursor groupStart_;
    Cursor groupEnd_;
    // 첫 쪽에서 잰 지금 단의 왼쪽과 오른쪽이다(픽셀).
    float left_ = 0.0f;
    float right_ = 0.0f;
    float pageWidth_ = 0.0f;
};

} // namespace rocks::ui
