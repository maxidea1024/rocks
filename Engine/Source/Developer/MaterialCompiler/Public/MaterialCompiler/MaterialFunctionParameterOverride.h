#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Span.h>
#include <MaterialSchema/MaterialParameterMetadata.h>
#include <MaterialSchema/MaterialParameterType.h>

// 함수 인스턴스 파라미터 override 하나다(Docs/Design/MaterialSystem 12.9절 MS6c 1항, UE
// UMaterialFunctionInstance::ScalarParameterValues 등). 함수 snapshot이 부른 함수 인스턴스 사슬을
// 합친 표로 담고, 번역이 호출 스택에서 찾는다.
//
// 사용 예:
//   const MaterialFunctionParameterOverride* found =
//       FindMaterialFunctionParameterOverride(snapshot.overrides, id, callPath, type);
namespace rocks::material {

struct MaterialFunctionParameterOverride {
    // 파라미터 노드의 parameterId다.
    Guid parameterId;
    // 함수 인스턴스 기반 그래프부터 파라미터 노드 그래프까지의 함수 호출 노드 id다(바깥 → 안 —
    // 9.2절 scope 규칙, 공유 파라미터·기반 그래프의 노드는 빈다). static 종류는 비어 있으면 안쪽
    // 함수의 모든 호출에 걸린다. 표 소유자의 저장을 빌린다.
    Span<const Guid> callPath;
    MaterialParameterType type = MaterialParameterType::Scalar;
    // Scalar([0])·Vector·DoubleVector 값, StaticSwitch는 [0]이 0 또는 1, StaticComponentMask는
    // R·G·B·A가 0 또는 1이다(남는 칸 0).
    double values[MaterialParameterComponents] = {0.0, 0.0, 0.0, 0.0};
    // 에셋 override 대상의 AssetId 값이다(텍스처 세 종류와 Font. 그 밖은 null).
    Guid texture;
    // 글꼴의 페이지 번호다(Font만). 쓸 수 있는 번호인지는 그 노드를 번역할 때 본다.
    int32 fontPage = 0;
};

// 두 callPath가 같은가.
inline bool SameMaterialCallPath(Span<const Guid> left, Span<const Guid> right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        if (!(left[index] == right[index])) {
            return false;
        }
    }

    return true;
}

// 표에서 (parameterId, callPath, type) 항목이다(없으면 null — 표는 그 셋마다 유일하다).
inline const MaterialFunctionParameterOverride*
FindMaterialFunctionParameterOverride(Span<const MaterialFunctionParameterOverride> table,
                                      Guid parameterId, Span<const Guid> callPath,
                                      MaterialParameterType type) noexcept {
    for (const MaterialFunctionParameterOverride& entry : table) {
        if (entry.parameterId == parameterId && entry.type == type &&
            SameMaterialCallPath(entry.callPath, callPath)) {
            return &entry;
        }
    }

    return nullptr;
}

} // namespace rocks::material
