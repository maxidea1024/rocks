#pragma once

#include <Core/Delegate.h>
#include <Core/Optional.h>
#include <ToolElements/PropertyGrid/PropertyGridConstants.h>

namespace rocks::ui {

// 디테일 격자 행들이 함께 쓰는 열 나눔이다(Docs/Design/UiToolkit 35.2절 — UE
// FDetailColumnSizeData). 행마다 분할 막대가 있지만 값 열 비율·오른쪽 열 폭·올린 손잡이는 여기
// 하나다. 한 행에서 끌면 값을 바꾸고 바뀜 알림(격자가 보이는 행을 다시 배치)이 간다. 저장 알림은
// 이것이 아니라 PropertyGrid의 onValueRatioChanged(끌기를 놓을 때)다.
//
// 사용 예(PropertyGrid 안):
//   columns.SetOnChanged(Delegate<void()>::CreateLambda([&rows]() noexcept {
//       for (PropertyGridPropertyRow* row : rows) { row->ColumnsChanged(); }
//   }));
//   columns.SetValueRatio(0.5f);
class ROCKS_TOOLELEMENTS_API PropertyGridColumns {
public:
    // 값 열 비율이다(이름 열 = 1 − 값). 0.05–0.95 밖·비유한은 잘라 둔다.
    float ValueRatio() const noexcept;
    void SetValueRatio(float ratio) noexcept;
    // 오른쪽 열의 최소 폭이다(기본 PropertyGridRightColumnMinWidth). 지금 폭이 좁으면 함께
    // 넓힌다. 기본보다 좁거나 유한하지 않으면 기본이다.
    float MinRightWidth() const noexcept;
    void SetMinRightWidth(float width) noexcept;
    // 오른쪽(되돌리기) 열 폭이다(MinRightWidth 이상).
    float RightWidth() const noexcept;
    void SetRightWidth(float width) noexcept;
    // 올린 손잡이(0 = 이름|값, 1 = 값|오른쪽)다.
    Optional<usize> HoveredHandle() const noexcept;
    void SetHoveredHandle(Optional<usize> handle) noexcept;
    // 바뀜 알림이다(값·폭·올림 — 다시 배치·그리기용, 격자가 묶는다).
    void SetOnChanged(Delegate<void()>&& callback) noexcept;

private:
    void Changed() noexcept;

    float valueRatio_ = PropertyGridValueColumnRatio;
    float minRightWidth_ = PropertyGridRightColumnMinWidth;
    float rightWidth_ = PropertyGridRightColumnMinWidth;
    Optional<usize> hovered_{};
    Delegate<void()> changed_;
};

} // namespace rocks::ui
