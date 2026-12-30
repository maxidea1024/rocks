#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>

namespace rocks {

// 렌더러 자리가 열을 찾지 못했다는 표시다(기본값을 읽는다).
inline constexpr uint32 PlumeNoColumn = NumericLimits<uint32>::Max();

// 렌더러 자리 하나가 읽는 입자 열이다(Docs/Design/Plume/10-Renderers/
// 10.12-Pu6SpriteRenderer.ko.md 10.12.5절). column은 종류별(float·half·int32) 첫 성분 번호다.
//
// 사용 예:
//   const PlumeRendererColumn& size = layout.Column(PlumeSpriteLayoutSlot::Size);
//   if (size.Found()) { Read(size.half ? halfData : floatData, size.column); }
//
// 수명: 값 타입이다(빌리는 것이 없다).
struct PlumeRendererColumn {
    uint32 column = PlumeNoColumn;
    // 참이면 half 열(압축 속성)이다.
    bool half = false;

    bool Found() const noexcept {
        return column != PlumeNoColumn;
    }
};

} // namespace rocks
