#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/OrderedMap.h>
#include <Core/Optional.h>
#include <Meta/Annotations.h>
#include <Object/InstancedStruct.h>
#include <World/Component.h>

namespace rocks::world_fixture {

// Optional<값 struct> fixture다(Docs/Design/RocksStrata 29장 ST6b3c 세부 2 — set은 기본 생성 값).
ROCKS_STRUCT()
struct CommandShapeSettings {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit) int32 width = 7;
};

// 값 0 열거자가 없는 enum이다(Optional set은 첫 열거자 — EditContainer 새 원소 규칙과 같다).
ROCKS_ENUM()
enum class CommandShapeLevel : uint8 {
    Low = 1,
    High = 2,
};

// InstancedStruct<Base>의 Base다(형 바꾸기는 Base 자신이나 파생만).
ROCKS_STRUCT()
struct CommandShapeBase {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit) int32 power = 3;
};

// CommandShapeBase의 파생 struct다.
ROCKS_STRUCT()
struct CommandShapeDerived : CommandShapeBase {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit) float range = 2.0f;
};

// 모양 명령(SetOptional·SetInstancedType) fixture다(29장 ST6b3c 세부 2, 18.9절 ST6b3c1): 단일 값
// Optional(정수·값 0 없는 enum), 값 struct Optional, 제한 없는·Base 제한 InstancedStruct, 그 배열
// 원소·Map 값, DisplayOnly Optional(편집 거부).
ROCKS_CLASS()
class CommandShapeProbeComponent final : public Component {
    ROCKS_GENERATED_BODY()

public:
    explicit CommandShapeProbeComponent(Allocator& allocator) noexcept
        : Component(allocator), payloads(allocator), rows(allocator) {
    }

    ROCKS_PROPERTY(Edit, Category = "Shapes") Optional<int32> maybeCount;
    ROCKS_PROPERTY(Edit, Category = "Shapes") Optional<CommandShapeLevel> maybeLevel;
    ROCKS_PROPERTY(Edit, Category = "Shapes") Optional<CommandShapeSettings> maybeSettings;
    ROCKS_PROPERTY(Edit, Category = "Shapes") InstancedStruct<> payload;
    ROCKS_PROPERTY(Edit, Category = "Shapes") InstancedStruct<CommandShapeBase> restricted;
    ROCKS_PROPERTY(Edit, Category = "Shapes") Array<InstancedStruct<>> payloads;
    ROCKS_PROPERTY(Edit, Category = "Shapes") OrderedMap<int32, InstancedStruct<>> rows;
    ROCKS_PROPERTY(DisplayOnly, Category = "Shapes") Optional<int32> shownOnly;
};

} // namespace rocks::world_fixture
