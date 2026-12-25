#pragma once

#include <Base/Types.h>
#include <Core/Math/Vector2.h>
#include <World/Debug/DebugTextBatch.h>

namespace rocks::ui {

struct DebugTextView;

// 화면 줄의 왼쪽 위를 차례로 정한다(Docs/Design/GameplayDebugger 2.2절). 줄마다 Next를 부르고, 그
// 줄의 높이를 안 뒤에 Advance를 부른다. 보이지 않는 줄도 부른다.
//
// 사용 예:
//   DebugLineLayout layout(view, batch);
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

    // view와 batch는 이 객체가 사는 동안 그대로다.
    DebugLineLayout(const DebugTextView& view, const DebugTextBatch& batch) noexcept;

    Place Next(const DebugTextLine& line) noexcept;
    void Advance(float height) noexcept;

private:
    // 줄의 단이 앞줄과 다르면 옮긴다.
    void Enter(usize column) noexcept;
    // 지금 단의 왼쪽과 오른쪽이다(픽셀). 넘쳐서 옮긴 만큼은 넣지 않는다.
    float ColumnLeft() const noexcept;
    float ColumnRight() const noexcept;

    const DebugTextView& view_;
    const DebugTextBatch& batch_;
    float y_ = 0.0f;
    usize column_ = DebugTextNoColumn;
    usize group_ = 0;
    // 지금 묶음의 시작과 가장 긴 단의 아래다.
    float groupTop_ = 0.0f;
    float groupBottom_ = 0.0f;
    // 화면 아래로 넘쳐 오른쪽으로 옮긴 거리다.
    float overflow_ = 0.0f;
};

} // namespace rocks::ui
