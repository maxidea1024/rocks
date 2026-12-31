#pragma once

#include <Base/Types.h>

namespace rocks {

// Sprite 머티리얼 덮어쓰기 항목이 머티리얼 매개변수에 넣는 값의 종류다(Docs/Design/Plume/
// 10-Renderers/10.18-Pu6cRenderData.ko.md 10.18.6절 — UE ProcessMaterialParameterBindings
// NR:509–596).
// - Scalar: float 하나(머티리얼 Scalar·DynamicBool 매개변수).
// - Vector: 성분 넷(vec2·vec3 binding은 빈 성분이 1 — 머티리얼 Vector·DoubleVector 매개변수).
// - Position: 위치 binding이다. LWC tile을 더한 월드 위치(w 1)로 Vector 매개변수에 넣는다.
// - Texture: 텍스처 에셋이다(머티리얼 Texture 매개변수).
enum class PlumeSpriteMaterialValueKind : uint8 {
    Scalar,
    Vector,
    Position,
    Texture
};

} // namespace rocks
