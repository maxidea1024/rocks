#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/Name.h>
#include <MaterialCompiler/MaterialLayerOverride.h>
#include <MaterialCompiler/MaterialStaticLayerWeight.h>
#include <MaterialCompiler/MaterialStaticParameterValue.h>
#include <MaterialSchema/MaterialTraitsDesc.h>
#include <Object/ObjectHandle.h>

// static 변형 유효 입력이다(Docs/Design/MaterialSystem 12.9절 MS6b 1·3·8항 —
// ResolveMaterialStaticVariantInputs가 채운다).
//
// 사용 예:
//   MaterialStaticVariantInputs inputs(allocator);
//   translation.staticParameters = inputs.statics.View();
namespace rocks {

// static 변형의 유효 번역 입력이다(12.9절 MS6b 1·3항·8항).
struct MaterialStaticVariantInputs {
    explicit MaterialStaticVariantInputs(Allocator& allocator) noexcept
        : statics(allocator), addedVertexInputs(allocator), removedVertexInputs(allocator),
          layers(allocator), layerWeights(allocator) {
    }

    // 사슬 끝의 루트 Material이다.
    ObjectHandle root{};
    // 루트 traits에 사슬 trait override를 루트 쪽부터 덮은 값이다(루트가 엔진 기본 머티리얼이면
    // 루트 traits에서 engineDefaultMaterial만 끈 값).
    material::MaterialTraitsDesc traits{};
    // 사슬 static 값이다(잎 → 루트로 (parameterId, 종류)마다 처음 것, parameterId 순 — 루트
    // 기본값과의 비교는 쿠킹이 그래프를 모은 뒤 한다). StaticEnum은 담지 않는다.
    Array<material::MaterialStaticParameterValue> statics;
    // 이름마다 잎 쪽 처음 결정이 추가인 이름과 제거인 이름이다(루트가 엔진 기본 머티리얼이면 빈다).
    Array<Name> addedVertexInputs;
    Array<Name> removedVertexInputs;
    // 유효 레이어 스택이다(12.10절 MS7a 1·3항 — ResolveMaterialLayerStack). overridesLayers는 루트
    // 레이어 노드 기본 목록과 다른가다(같으면 번역 입력에 넘기지 않는다).
    Array<material::MaterialLayerOverride> layers;
    bool overridesLayers = false;
    // 유효 칠 layer weight다(지형 14.6.2절 — 잎에서 루트로 처음 나오는 비지 않은 목록 전체,
    // 정규형).
    Array<material::MaterialStaticLayerWeight> layerWeights;
};

} // namespace rocks
