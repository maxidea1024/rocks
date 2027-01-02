#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <Meta/Annotations.h>
#include <Object/SoftObjectRef.h>
#include <PlantGraph/Distribution/PlantConditionValues.h>

namespace rocks::plant {

// 놓을 메시 하나다(Docs/Design/Foliage 17.11절 — UE FPVFoliageInfo). 메시의 +Z가 뻗는 쪽이고 +Y가
// 앞면이다.
ROCKS_STRUCT()
struct ROCKS_PLANTGRAPH_API PlantPaletteEntry {
    ROCKS_GENERATED_BODY()

    explicit PlantPaletteEntry(Allocator& allocator) noexcept : mesh(allocator) {
    }

    // other의 값을 모두 복사한다. 오류: 할당 실패.
    Result<void> TryCopyFrom(const PlantPaletteEntry& other) noexcept;

    // 리플렉션 검증 hook이다. 오류: 비유한 값이나 범위를 벗어난 값 InvalidArgument.
    static Result<void> Validate(const PlantPaletteEntry& settings) noexcept;

    ROCKS_PROPERTY(Edit, Category = "Foliage", Help = "Keeps the places of this entry empty.")
    bool isMask = false;
    ROCKS_PROPERTY(
        Edit, Category = "Foliage", EnableIf = "!isMask",
        Help =
            "Leaf or twig with leaves. Its +Z points away from the branch and its +Y is the face.")
    SoftObjectRef<StaticMesh> mesh;
    ROCKS_PROPERTY(Edit, Category = "Foliage",
                   Help = "Places this entry is made for. A distributor uses the conditions that "
                          "are active in it.")
    PlantConditionValues conditions;
};

} // namespace rocks::plant
