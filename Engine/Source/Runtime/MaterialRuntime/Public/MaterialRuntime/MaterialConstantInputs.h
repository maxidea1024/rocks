#pragma once

#include <Core/Containers/Span.h>
#include <MaterialRuntime/MaterialTextureExtent.h>
#include <MaterialSchema/MaterialParameterInfo.h>

// 상수 평가의 입력이다(Docs/Design/MaterialSystem 9.4절 MS4a). 모두 빌린다(평가 동안 살아 있어야
// 한다).
namespace rocks::material {

struct MaterialConstantInputs {
    // 파라미터 값 표다(Material::parameters 순 — artifact parameters가 이 번호로 잇는다). 지금은
    // 머티리얼 기본값이고 인스턴스 override 평탄화는 MS6이 같은 순서로 준다.
    Span<const MaterialParameterInfo> parameters;
    // artifact 텍스처 slot마다 크기다(slot 순, 수가 slot 수와 같아야 한다 — 텍스처가 없는 slot은
    // {0, 0, 0}을 넣는다).
    Span<const MaterialTextureExtent> textures;
};

} // namespace rocks::material
