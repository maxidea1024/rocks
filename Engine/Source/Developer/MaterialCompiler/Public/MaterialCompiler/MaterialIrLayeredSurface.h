#pragma once

#include <Base/Types.h>
#include <MaterialCompiler/MaterialIrLayeredOperator.h>

// closure 여럿으로 내보낸 표면의 모양이다(Docs/Design/LayeredSurface 8.9절). closure 값은 모듈 결과
// (IrEntry::LayeredSurface)에 있고 여기에는 컴파일할 때 정해지는 것만 있다. closureCount가 0이면
// 내보내지 않았다(표면 하나를 base pass가 바꾼다).
//
// 사용 예(생성 원문):
//   const IrLayeredSurface& layered = module.LayeredSurface();
//   if (layered.closureCount != 0) { /* MATERIAL_LAYERED_* 정의와 함수 */ }
namespace rocks::material {

struct IrLayeredSurface {
    uint8 closureCount = 0;
    // 화소당 단어 수 상한이다.
    uint8 words = 0;
    // 복합 배치를 쓸 수 있는가다. 아니면 closure 하나이고 무게가 늘 1이다.
    bool complex = false;
    // 맨 위·맨 아래 closure 비트다.
    uint8 topClosures = 0;
    uint8 bottomClosures = 0;
    // 글린트(LayeredSurface 12.2절)가 있을 수 있는 closure 비트다.
    uint8 glintClosures = 0;
    // specular profile(LayeredSurface 12.3절)이 있을 수 있는 closure 비트다.
    uint8 specularProfileClosures = 0;
    // 공유 기저 수와, 접선이 있는 기저의 비트다.
    uint8 basisCount = 0;
    uint8 basisTangents = 0;
    // closure마다의 기저 번호다.
    uint8 basisOf[IrMaxLayeredClosures] = {};
    // closure 조명이 쓰는 shading model 비트다(셰이더가 닿지 않는 갈래를 컴파일하지 않는다).
    uint32 shadingModels = 0;
    uint8 operatorCount = 0;
    IrLayeredOperator operators[IrMaxLayeredOperators] = {};
};

} // namespace rocks::material
