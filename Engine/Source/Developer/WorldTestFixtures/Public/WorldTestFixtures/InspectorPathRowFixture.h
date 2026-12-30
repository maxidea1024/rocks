#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/OrderedMap.h>
#include <Core/Optional.h>
#include <Core/Text/String.h>
#include <Meta/Annotations.h>
#include <Object/InstancedStruct.h>
#include <World/Component.h>
#include <WorldTestFixtures/InspectorFixture.h>

namespace rocks::world_fixture {

// 통째로 저장되는 struct다(멤버 행은 되돌리기 단위가 아니다).
ROCKS_STRUCT(Atomic)
struct InspectorPathPair {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit) int32 left = 1;
    ROCKS_PROPERTY(Edit) int32 right = 2;
};

// 필드 경로 행이 지나는 struct다: 글자, 조건 있는 값(EnableIf·ShowIf), 보기 전용, 노출 없음, struct
// 멤버, 안쪽 배열, Optional struct.
ROCKS_STRUCT()
struct InspectorPathEntry {
    ROCKS_GENERATED_BODY()

    explicit InspectorPathEntry(Allocator& allocator) noexcept
        : label(allocator), steps(allocator) {
    }

    ROCKS_PROPERTY(Edit) String label;
    ROCKS_PROPERTY(Edit, Help = "Entry size.") float size = 1.0f;
    ROCKS_PROPERTY(Edit) bool active = true;
    ROCKS_PROPERTY(Edit, EnableIf = "active") int32 count = 0;
    ROCKS_PROPERTY(Edit, ShowIf = "active") int32 detail = 0;
    ROCKS_PROPERTY(DisplayOnly) int32 measured = 0;
    ROCKS_PROPERTY() int32 internal = 0;
    ROCKS_PROPERTY(Edit) InspectorProbeRange limits;
    ROCKS_PROPERTY(Edit) Array<InspectorProbeRange> steps;
    ROCKS_PROPERTY(Edit) Optional<InspectorProbeRange> extra;
};

// Inspector 필드 경로 행 fixture다(Docs/Design/RocksStrata 29장 ST6d 세부 9 ST6d7): struct 배열,
// 단일 struct, Atomic struct, FlattenStruct, struct Map, 고급 필드, InstancedStruct(ST6d9).
ROCKS_CLASS()
class InspectorPathProbeComponent final : public Component {
    ROCKS_GENERATED_BODY()

public:
    explicit InspectorPathProbeComponent(Allocator& allocator) noexcept
        : Component(allocator), entries(allocator), single(allocator), table(allocator) {
    }

    ROCKS_PROPERTY(Edit, Category = "Paths") Array<InspectorPathEntry> entries;
    ROCKS_PROPERTY(Edit, Category = "Paths") InspectorPathEntry single;
    ROCKS_PROPERTY(Edit, Category = "Paths") InspectorPathPair pair;
    ROCKS_PROPERTY(Edit, Category = "Paths", FlattenStruct) InspectorProbeTint tint;
    ROCKS_PROPERTY(Edit, Category = "Paths") OrderedMap<int32, InspectorProbeRange> table;
    ROCKS_PROPERTY(Edit, Category = "Paths") int32 plain = 5;
    ROCKS_PROPERTY(Edit, Category = "Paths", Advanced) int32 rare = 6;
    ROCKS_PROPERTY(Edit, Category = "Paths") InstancedStruct<> boxed;
    ROCKS_PROPERTY(DisplayOnly, Category = "Paths") InstancedStruct<> boxedShown;
};

} // namespace rocks::world_fixture
