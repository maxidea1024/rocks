#pragma once

#include <AssetRuntime/PerPlatformBool.h>
#include <AssetRuntime/PerPlatformFloat.h>
#include <AssetRuntime/PerPlatformInt32.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/OrderedMap.h>
#include <Core/Optional.h>
#include <Meta/Annotations.h>
#include <World/Component.h>

namespace rocks::world_fixture {

// 플랫폼별 값을 멤버로 가진 struct다(메시 LOD Screen Size와 같은 모양).
ROCKS_STRUCT()
struct InspectorPlatformEntry {
    ROCKS_GENERATED_BODY()

    explicit InspectorPlatformEntry(Allocator& allocator) noexcept : screenSize(allocator) {
    }

    ROCKS_PROPERTY(Edit) PerPlatformFloat screenSize;
};

// Inspector 플랫폼별 값 행 fixture다(Docs/Design/RocksStrata 29장 ST6d 세부 10 ST6d8): 세 타입,
// 조건 있는 값(EnableIf), 보기 전용, struct 배열의 멤버, 배열 원소, Map 값, Optional.
ROCKS_CLASS()
class InspectorPlatformProbeComponent final : public Component {
    ROCKS_GENERATED_BODY()

public:
    explicit InspectorPlatformProbeComponent(Allocator& allocator) noexcept
        : Component(allocator), scale(allocator), minLod(allocator), visible(allocator),
          gated(allocator), shown(allocator), entries(allocator), sizes(allocator),
          table(allocator) {
    }

    ROCKS_PROPERTY(Edit, Category = "Platforms", Help = "Scale help.") PerPlatformFloat scale;
    ROCKS_PROPERTY(Edit, Category = "Platforms") PerPlatformInt32 minLod;
    ROCKS_PROPERTY(Edit, Category = "Platforms") PerPlatformBool visible;
    ROCKS_PROPERTY(Edit, Category = "Platforms") bool useGate = true;
    ROCKS_PROPERTY(Edit, Category = "Platforms", EnableIf = "useGate") PerPlatformInt32 gated;
    ROCKS_PROPERTY(DisplayOnly, Category = "Platforms") PerPlatformFloat shown;
    ROCKS_PROPERTY(Edit, Category = "Platforms") Array<InspectorPlatformEntry> entries;
    ROCKS_PROPERTY(Edit, Category = "Platforms") Array<PerPlatformFloat> sizes;
    ROCKS_PROPERTY(Edit, Category = "Platforms") OrderedMap<int32, PerPlatformFloat> table;
    ROCKS_PROPERTY(Edit, Category = "Platforms") Optional<PerPlatformFloat> maybe;
};

} // namespace rocks::world_fixture
