#pragma once

#include <Core/Containers/Array.h>
#include <UiCore/Element.h>

namespace rocks::ui {

class CurveSource;

// 미리보기가 원하는 크기다. 폭은 받은 만큼 쓴다.
inline constexpr Vec2 CurvePreviewDefaultSize{120.0f, 32.0f};

// 곡선 하나를 작게 보이는 요소다(Docs/Design/UiToolkit 53.12.7절 — UE SNiagaraCompactCurveView).
// 키의 시간 범위와 곡선의 값 범위에 맞춰 곡선과 키 자리를 그린다. 입력은 받지 않으므로 단추 안에
// 넣어 쓴다. 고치는 화면은 CurveView다.
//
// 소스는 빌린다. 소스를 부수기 전에 SetSource(nullptr)를 부른다. 스스로 살피지 않으므로 소스가
// 바뀌면 주인이 Refresh를 부른다.
//
// 스레드: UI 스레드 전용이다.
//
// 사용 예:
//   auto preview = SharedPtr<CurvePreview>::TryMake(allocator, allocator);
//   preview.Value()->SetSource(&source);
class ROCKS_TOOLELEMENTS_API CurvePreview final : public Element {
    ROCKS_UI_ELEMENT(CurvePreview, Element)

public:
    explicit CurvePreview(Allocator& allocator) noexcept;
    ~CurvePreview() noexcept override;

    void SetSource(CurveSource* source) noexcept;
    // 소스가 바뀌었으면 다시 그린다.
    void Refresh() noexcept;
    // 마지막 배치 때 읽은 키의 수와, 그리는 점(요소 로컬)이다.
    usize KeyCount() const noexcept;
    Span<const Vec2> Points() const noexcept;

    Vec2 ComputeDesiredSize(float) const noexcept override;
    Result<void> Arrange(const Geometry& geometry) noexcept override;
    Result<void> OnPaint(PaintList& list, int32 layer) const noexcept override;
    AccessibleRole GetAccessibleRole() const noexcept override;

private:
    Result<void> Sample() noexcept;

    Allocator& allocator_;
    CurveSource* source_ = nullptr;
    uint64 revision_ = 0;
    bool dirty_ = true;
    Vec2 size_{};
    Array<Vec2> points_;
    // 키가 놓이는 x다.
    Array<float> keys_;
};

} // namespace rocks::ui
