#pragma once

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Meta/Annotations.h>
#include <PlantGraph/Subgraph/PlantPinType.h>

namespace rocks::plant {

// Graph Input과 Graph Output 노드의 설정이다(Docs/Design/Foliage 21.10절). 이 그래프를 다른
// 그래프에 넣으면 노드 하나가 Subgraph 노드의 핀 하나가 된다.
ROCKS_STRUCT()
struct ROCKS_PLANTGRAPH_API PlantGraphPinSettings {
    ROCKS_GENERATED_BODY()

    explicit PlantGraphPinSettings(Allocator& allocator) noexcept : name(allocator) {
    }

    // other의 값을 모두 복사한다. 오류: 할당 실패.
    Result<void> TryCopyFrom(const PlantGraphPinSettings& other) noexcept;

    // 리플렉션 검증 hook이다. 늘 성공한다.
    static Result<void> Validate(const PlantGraphPinSettings& settings) noexcept;

    ROCKS_PROPERTY(Edit, Category = "Pin",
                   Help = "The name of the pin on the Subgraph nodes that use this graph.")
    String name;
    ROCKS_PROPERTY(Edit, Category = "Pin", Help = "What the pin carries.")
    PlantPinType type = PlantPinType::Skeleton;
    ROCKS_PROPERTY(Edit, Category = "Pin",
                   Help = "Pins with lower numbers come first on the Subgraph nodes.")
    int32 sortPriority = 0;
};

} // namespace rocks::plant
