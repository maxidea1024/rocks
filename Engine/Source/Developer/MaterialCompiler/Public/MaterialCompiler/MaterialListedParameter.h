#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>
#include <MaterialCompiler/MaterialFunctionParameterOverride.h>
#include <MaterialCompiler/MaterialIrParameterOrigin.h>
#include <MaterialSchema/MaterialParameterType.h>
#include <NodeGraph/GraphDocument.h>

// 머티리얼에 있는 파라미터 하나다(Docs/Design/MaterialEditor 15.4절 — ListMaterialParameters가
// 만든다). 인스턴스 편집기가 줄 하나로 보인다.
namespace rocks::material {

struct MaterialListedParameter {
    explicit MaterialListedParameter(Allocator& allocator) noexcept
        : origin(allocator), calls(allocator) {
    }

    MaterialListedParameter(MaterialListedParameter&&) noexcept = default;
    MaterialListedParameter& operator=(MaterialListedParameter&&) noexcept = default;
    MaterialListedParameter(const MaterialListedParameter&) = delete;
    MaterialListedParameter& operator=(const MaterialListedParameter&) = delete;

    // 출처다. 번역이 그 파라미터를 읽을 때 남기는 출처와 같으므로 쿠킹한 표와 같은 키가 된다.
    // static 파라미터는 호출 위치를 가리지 않으므로(레이어만 가린다) callPath가 빈다.
    IrParameterOrigin origin;
    MaterialParameterType type = MaterialParameterType::Scalar;
    // 파라미터 노드다. 번역 입력의 문서나 원본 공급의 snapshot 문서 안을 가리킨다.
    const nodegraph::GraphNode* node = nullptr;
    // 함수 인스턴스가 이 파라미터의 기본값을 덮었으면 그 값이다. 원본 공급의 표를 가리킨다.
    const MaterialFunctionParameterOverride* functionOverride = nullptr;
    // 파라미터가 든 함수까지 부른 함수의 이름이다(바깥 → 안). 주 그래프의 파라미터는 빈다.
    Array<String> calls;
    // 지금 static 값과 레이어로 만든 결과에 닿는가다.
    bool reachesResult = false;
};

} // namespace rocks::material
