#pragma once

#include <Base/Types.h>
#include <MaterialCompiler/MaterialIrLayeredOperator.h>
#include <MaterialCompiler/MaterialIrValue.h>

#include "SurfaceSlab.h"

// 표면 기록 트리를 closure 여럿과 연산으로 편 결과다(Docs/Design/LayeredSurface 8.9절). 값은 IR 값
// 번호다.
//
// 사용 예:
//   SurfaceClosureTree tree;
//   auto exported = exporter.ExportClosures(surface, plan, tree);
//   for (uint32 index = 0; index < tree.closureCount; ++index) { /* tree.closures[index].slab */ }
namespace rocks::material::detail {

struct SurfaceClosure {
    SurfaceSlab slab;
    // 단순 clear coat 아래층의 world 법선이다. 없으면 slab 법선과 같다.
    IrValueId bottomNormal = NoIrValue;
    // 켜진 기능(SurfaceFeature 비트)과 층 위치다.
    uint16 features = 0;
    bool top = false;
    bool bottom = false;
};

struct SurfaceClosureTree {
    SurfaceClosure closures[IrMaxLayeredClosures];
    uint32 closureCount = 0;
    IrLayeredOperator operators[IrMaxLayeredOperators];
    // 가로 비율과 무게다. 다른 연산은 NoIrValue다.
    IrValueId operands[IrMaxLayeredOperators];
    uint32 operatorCount = 0;
};

} // namespace rocks::material::detail
