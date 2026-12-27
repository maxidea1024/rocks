#pragma once

#include <Base/Guid.h>
#include <Base/Types.h>
#include <MaterialSchema/MaterialParameterType.h>
#include <MaterialSchema/ParameterKey.h>

// 번역 입력의 static 파라미터 값 하나다(Docs/Design/MaterialSystem 6.10절 MS2c2, 9.5·9.6절).
// 인스턴스 사슬을 평탄화한 값이고(쿠킹 MS3이 만든다) 목록에 없는 파라미터는 노드 기본값이다(UE
// StaticParameters 정확 일치 — HLSLMaterialTranslator.cpp:8947–8991).
//
// 사용 예:
//   const MaterialStaticParameterValue values[] = {
//       {switchId, MaterialStaticParameterKind::Bool, true, {}, ParameterScopeKind::Global,
//       Guid{}},
//   };
//   input.staticParameters = values;
namespace rocks::material {

// static 값 종류다(StaticBool·StaticSwitch 파라미터는 Bool, StaticComponentMask 파라미터는
// ComponentMask).
enum class MaterialStaticParameterKind : uint8 {
    Bool = 0,
    ComponentMask = 1
};

struct MaterialStaticParameterValue {
    // 파라미터 노드의 parameterId다.
    Guid parameterId;
    MaterialStaticParameterKind kind = MaterialStaticParameterKind::Bool;
    // Bool 값이다(ComponentMask면 쓰지 않는다).
    bool value = false;
    // ComponentMask의 R·G·B·A 선택이다(Bool이면 쓰지 않는다).
    bool mask[4] = {false, false, false, false};
    // 파라미터 scope다(12.10절 MS7a0 — UE ParameterInfo association): Layer·LayerBlend는 그 layer의
    // 레이어 안 노드에만 맞고, Global·FunctionCall은 레이어 밖 노드에(모든 호출 위치) 맞는다.
    ParameterScopeKind scope = ParameterScopeKind::Global;
    // Layer·LayerBlend의 layerId다(그 밖은 null).
    Guid layer{};
};

// 값이 셰이더를 바꾸는 종류인가. 이런 파라미터의 override는 함수 호출 위치를 가리지 않는다.
inline bool IsStaticParameterType(MaterialParameterType type) noexcept {
    return type == MaterialParameterType::StaticSwitch ||
           type == MaterialParameterType::StaticComponentMask ||
           type == MaterialParameterType::StaticEnum;
}

// 값이 레이어 scope인가(Layer·LayerBlend).
inline bool IsLayerStaticScope(ParameterScopeKind scope) noexcept {
    return scope == ParameterScopeKind::Layer || scope == ParameterScopeKind::LayerBlend;
}

// 두 값이 같은 키인가(parameterId·종류, 레이어 scope면 그 scope와 layer까지 — 12.10절 MS7a0).
inline bool SameStaticParameterKey(const MaterialStaticParameterValue& left,
                                   const MaterialStaticParameterValue& right) noexcept {
    if (!(left.parameterId == right.parameterId) || left.kind != right.kind ||
        IsLayerStaticScope(left.scope) != IsLayerStaticScope(right.scope)) {
        return false;
    }

    return !IsLayerStaticScope(left.scope) ||
           (left.scope == right.scope && left.layer == right.layer);
}

} // namespace rocks::material
