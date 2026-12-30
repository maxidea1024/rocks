#pragma once

#include <Base/Types.h>

// 다층 표면 연산 트리의 연산 하나다(Docs/Design/LayeredSurface 8.9절). 자식은 closure 번호이거나
// IrLayeredFirstOperator + 앞선 연산 번호다. 연산은 후위 순서라 자식이 늘 먼저 나온다.
//
// 사용 예(위 closure 0 아래에 closure 1):
//   IrLayeredOperator layer;
//   layer.op = IrLayeredOp::VerticalLayer;
//   layer.left = 0;
//   layer.right = 1;
//   layer.leftClosures = 0b01;
//   layer.rightClosures = 0b10;
namespace rocks::material {

inline constexpr uint32 IrMaxLayeredClosures = 8;
inline constexpr uint32 IrMaxLayeredOperators = 15;
// 자식 번호가 이 값 이상이면 연산이다.
inline constexpr uint8 IrLayeredFirstOperator = static_cast<uint8>(IrMaxLayeredClosures);

enum class IrLayeredOp : uint8 {
    // left와 right를 비율로 섞는다. 비율은 결과 slot operand<번호>다.
    HorizontalMix = 0,
    // left가 위, right가 아래다.
    VerticalLayer = 1,
    Add = 2,
    // left에 무게를 곱한다. 무게는 결과 slot operand<번호>다. right는 쓰지 않는다.
    Weight = 3
};

struct IrLayeredOperator {
    IrLayeredOp op = IrLayeredOp::Add;
    uint8 left = 0;
    uint8 right = 0;
    // 자식 아래의 closure 비트다.
    uint8 leftClosures = 0;
    uint8 rightClosures = 0;
};

} // namespace rocks::material
