#pragma once

#include <Base/Types.h>
#include <Core/Math/Vector4.h>
#include <Core/Text/Name.h>
#include <EnginePlume/PlumeSpriteMaterialValueKind.h>
#include <Object/ObjectHandle.h>

namespace rocks {

// Sprite 렌더러의 머티리얼 덮어쓰기 항목 하나다(Docs/Design/Plume/10-Renderers/
// 10.18-Pu6cRenderData.ko.md 10.18.6절 "PU6c4 구현 모양"). 실행 설정이 UE와 같은 차례(binding →
// scalar → vector → texture)로 늘어놓는다. 같은 매개변수가 또 나오면 나중 항목이 이긴다.
// - parameter: 머티리얼 매개변수 이름.
// - kind: 넣는 값의 종류.
// - bound: binding 항목인가. 참이면 read가 리더 원소 번호다(Texture면 objects 리더, 아니면 values
//   리더 — PlumeRendererMaterialSettings). 거짓이면 value·texture가 저장 값이다.
// - value: 상수 Scalar(x)·Vector 값.
// - texture: 상수 Texture 값(에셋 Registry handle — 비면 덮지 않는다).
//
// 사용 예:
//   for (const PlumeSpriteMaterialEntry& entry : sprite.material.entries) {
//       if (!entry.bound && entry.kind == PlumeSpriteMaterialValueKind::Scalar) { ... entry.value.x
//       ... }
//   }
//
// 수명: 값 타입이다.
struct PlumeSpriteMaterialEntry {
    Name parameter;
    PlumeSpriteMaterialValueKind kind = PlumeSpriteMaterialValueKind::Scalar;
    bool bound = false;
    uint32 read = 0;
    Vec4 value{};
    ObjectHandle texture;
};

} // namespace rocks
