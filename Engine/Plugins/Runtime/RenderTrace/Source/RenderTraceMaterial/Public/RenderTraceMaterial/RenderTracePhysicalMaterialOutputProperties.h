#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>
#include <RenderTraceMaterial/RenderTracePhysicalMaterialInput.h>

namespace rocks {

// RenderTrace.PhysicalMaterialOutput 노드의 속성이다(Docs/Design/MaterialSystem 21.4절, UE
// UMaterialExpressionPhysicalMaterialOutput).
ROCKS_STRUCT()
struct RenderTracePhysicalMaterialOutputProperties {
    ROCKS_GENERATED_BODY()

    explicit RenderTracePhysicalMaterialOutputProperties(Allocator& allocator) noexcept
        : inputs(allocator) {
    }

    // 최대 material::MaxPhysicalMaterialOutputs개다. 순서가 출력 번호다.
    ROCKS_PROPERTY(Edit, Category = "Physical Material")
    Array<RenderTracePhysicalMaterialInput> inputs;
};

} // namespace rocks
