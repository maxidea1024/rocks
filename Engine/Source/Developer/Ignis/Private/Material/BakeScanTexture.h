#pragma once

#include <Base/Guid.h>
#include <Base/Types.h>

namespace rocks::bake_material {

// 굽기가 닿는 텍스처 slot 하나다(BakeMaterialScan::textures).
struct BakeScanTexture {
    // 번역 텍스처 slot 번호다(IrModule::Textures 순).
    uint32 slot = 0;
    // 표본하는 값이 닿았다. 거짓이면 크기만 읽으므로 빌드하지 않는다.
    bool sampled = false;
    // slot을 처음 읽는 값(표본·크기)의 그래프 노드다.
    Guid node;
};

} // namespace rocks::bake_material
