#pragma once

#include <Base/Types.h>
#include <ShaderCore/ShaderFormatTypes.h>

// 공급의 굽기 view 값이다(Docs/Design/Ignis 14.9.3절 "굽기 view").
namespace rocks::bake_material {

struct BakeSupplyView {
    // 격자 한 변의 texel 수다(1 이상 — 재질 공간은 채널 크기, 인스턴스 공간은 라이트맵 격자). 정점
    // 묶음은 이 값과 관계없이 1이다.
    uint32 gridSide = 1;
    // 번역 대상의 렌더 경로다(참이면 Deferred, 거짓이면 Forward+ — 14.9.1절 "번역 대상").
    bool deferred = true;
    // 번역 대상 형식의 기능 등급이다.
    shader::ShaderCapabilityTier capabilityTier = shader::ShaderCapabilityTier::Sm6;
};

} // namespace rocks::bake_material
