#pragma once

#include <Base/Compiler.h>
#include <Core/Text/StringView.h>
#include <Material/MaterialInstance.h>

// static 변형 규칙이다(Docs/Design/MaterialSystem 12.11절 MS7c, UE UMaterialInstance::
// InitStaticPermutation — MaterialInstance.cpp:2422 "Parent && (HasStaticParameters() ||
// HasOverridenBaseProperties())"). 판정은 인스턴스 자기 데이터만 본다. 그래서 저장 때 색인 태그로
// 남길 수 있고 사용 대상 유도가 변형 아래로 내려가지 않으며, 쿠킹 판정(IsMaterialStaticVariant)·
// 런타임 경고(ResolveMaterialInstanceParameters)가 같은 함수를 쓴다. UE와 다른 점(12.11절 MS7c):
// UE HasOverridenBaseProperties(MI:5170–5191)는 trait를 부모의 유효 값과 비교하고 루트가 엔진 특수
// 머티리얼이면 세지 않으며, 편집기는 부모와 같은 레이어 스택을 버린다(MI:4616–4629). Rocks는
// override가 있으면 값과 루트에 상관없이 변형이다(부모 값에 기대면 태그가 부모 변경에 낡는다).
//
// 사용 예:
//   if (HasMaterialStaticVariantOverrides(instance)) { sink.Add(MaterialStaticVariantTagKey, "1");
//   }
namespace rocks {

// 변형 인스턴스 색인 태그 키·값이다(MaterialInstance 태그 hook이 남기고 사용 대상 유도가 읽는다).
inline constexpr StringView MaterialStaticVariantTagKey = "Material.StaticVariant";
inline constexpr StringView MaterialStaticVariantTagValue = "1";

// 부모가 있고 자기 static 값(스위치·component mask·enum·칠 layer weight)·변형
// trait(HasStaticPermutationOverrides)· 레이어 스택 override 가운데 하나라도 있는가다.
inline bool HasMaterialStaticVariantOverrides(const MaterialInstance& instance) noexcept {
    if (instance.parent.Handle().IsNull()) {
        return false;
    }

#if ROCKS_WITH_EDITOR_DATA
    if (instance.overridesLayerStack) {
        return true;
    }
#endif

    return !instance.staticSwitchOverrides.IsEmpty() ||
           !instance.staticComponentMaskOverrides.IsEmpty() ||
           !instance.staticEnumOverrides.IsEmpty() || !instance.staticLayerWeights.IsEmpty() ||
           instance.traitOverrides.HasStaticPermutationOverrides();
}

} // namespace rocks
