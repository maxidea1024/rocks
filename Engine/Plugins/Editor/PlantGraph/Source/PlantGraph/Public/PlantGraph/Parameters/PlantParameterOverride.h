#pragma once

#include <AssetRuntime/Package.h>
#include <Base/Guid.h>
#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>
#include <Object/SoftObjectRef.h>
#include <PlantGraph/Parameters/PlantParameterType.h>

namespace rocks::plant {

// 그래프가 밖으로 낸 값 하나를 대신하는 값이다(Docs/Design/Foliage 21.9절).
ROCKS_STRUCT()
struct PlantParameterOverride {
    ROCKS_GENERATED_BODY()

    explicit PlantParameterOverride(Allocator& allocator) noexcept : object(allocator) {
    }

    // PlantGraphParameter::id다.
    ROCKS_PROPERTY() Guid id;
    // 이 값을 적을 때의 형식이다. 그래프의 형식이 바뀌었으면 쓰지 않는다.
    ROCKS_PROPERTY() PlantParameterType type = PlantParameterType::Number;
    ROCKS_PROPERTY(Edit, Category = "Parameter",
                   Help = "The value that replaces the default of the graph.")
    double number = 0.0;
    ROCKS_PROPERTY() SoftObjectRef<Asset> object;
};

} // namespace rocks::plant
