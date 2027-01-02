#pragma once

#include <AssetRuntime/Package.h>
#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>
#include <Meta/Annotations.h>
#include <Object/SoftObjectRef.h>
#include <PlantGraph/Parameters/PlantParameterTarget.h>
#include <PlantGraph/Parameters/PlantParameterType.h>

namespace rocks::plant {

// 식물 그래프가 밖으로 낸 값 하나다(Docs/Design/Foliage 21.9절). 계산하기 전에 targets의 모든
// 필드에 들어간다.
ROCKS_STRUCT()
struct PlantGraphParameter {
    ROCKS_GENERATED_BODY()

    explicit PlantGraphParameter(Allocator& allocator) noexcept
        : name(allocator), group(allocator), tooltip(allocator), object(allocator),
          targets(allocator) {
    }

    // 이름을 바꿔도 같다. 인스턴스의 값이 이것으로 따라온다.
    ROCKS_PROPERTY() Guid id;
    // 보이는 이름이다. 한 그래프 안에서 겹치지 않는다.
    ROCKS_PROPERTY(Edit, Category = "Parameter", Help = "The name that is shown in the instances.")
    String name;
    ROCKS_PROPERTY(Edit, Category = "Parameter",
                   Help = "Parameters with the same group are shown together.")
    String group;
    ROCKS_PROPERTY(Edit, Category = "Parameter", Help = "What the parameter changes.")
    String tooltip;
    ROCKS_PROPERTY() PlantParameterType type = PlantParameterType::Number;
    // 기본값이다. Toggle은 0이 아니면 켠 것이고, Mesh와 Material은 object를 쓴다.
    ROCKS_PROPERTY(Edit, Category = "Parameter",
                   Help = "The value that is used when an instance sets none.")
    double number = 0.0;
    ROCKS_PROPERTY(Edit, Category = "Parameter",
                   Help = "The asset that is used when an instance sets none.")
    SoftObjectRef<Asset> object;
    // Number와 Integer의 범위다.
    ROCKS_PROPERTY(Edit, Category = "Parameter", Help = "The smallest value of the parameter.")
    double minimum = 0.0;
    ROCKS_PROPERTY(Edit, Category = "Parameter", Help = "The largest value of the parameter.")
    double maximum = 1.0;
    ROCKS_PROPERTY(Edit, Category = "Parameter", FixedSize) Array<PlantParameterTarget> targets;
};

} // namespace rocks::plant
