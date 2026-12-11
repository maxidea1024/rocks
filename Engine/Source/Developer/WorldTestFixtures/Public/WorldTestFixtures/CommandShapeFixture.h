#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/OrderedMap.h>
#include <Core/Optional.h>
#include <Meta/Annotations.h>
#include <Object/ClassRef.h>
#include <Object/InstancedStruct.h>
#include <Object/ObjectRefs.h>
#include <World/Actor.h>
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

// ClassRef 후보 fixture다(29장 ST6b3d 세부 3): 추상 기반과 그 파생 셋(보통·고르기 숨김·
// Deprecated — 보통만 기본 후보다).
ROCKS_CLASS(Abstract)
struct CommandShapeKind : Object {
    ROCKS_GENERATED_BODY()
};

ROCKS_CLASS()
struct CommandShapeKindPlain final : CommandShapeKind {
    ROCKS_GENERATED_BODY()
};

ROCKS_CLASS(HiddenInPicker)
struct CommandShapeKindHidden final : CommandShapeKind {
    ROCKS_GENERATED_BODY()
};

ROCKS_CLASS(Deprecated)
struct CommandShapeKindOld final : CommandShapeKind {
    ROCKS_GENERATED_BODY()
};

// 모양 명령(SetOptional·SetInstancedType) fixture다(29장 ST6b3c 세부 2, 18.9절 ST6b3c1): 단일 값
// Optional(정수·값 0 없는 enum), 값 struct Optional, 제한 없는·Base 제한 InstancedStruct, 그 배열
// 원소·Map 값, DisplayOnly Optional(편집 거부). 형 고르기 후보(ST6b3d1): ClassRef 보통·
// AllowAbstract·NoClear, ExcludedTypes를 단 InstancedStruct. 객체 참조(ST6b3d2): Actor 참조,
// Component 약한 참조(NoClear), 이 Component 형을 뺀 약한 참조.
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
    ROCKS_PROPERTY(Edit, Category = "Kinds") ClassRef<CommandShapeKind> kind;
    ROCKS_PROPERTY(Edit, Category = "Kinds", AllowAbstract, NoClear)
    ClassRef<CommandShapeKind> anyKind;
    ROCKS_PROPERTY(Edit, Category = "Kinds",
                   ExcludedTypes = "rocks::world_fixture::CommandShapeDerived")
    InstancedStruct<CommandShapeBase> baseOnly;
    ROCKS_PROPERTY(Edit, Category = "Links") ObjectRef<Actor> target;
    ROCKS_PROPERTY(Edit, Category = "Links", NoClear) WeakObjectRef<Component> part;
    ROCKS_PROPERTY(Edit, Category = "Links",
                   ExcludedTypes = "rocks::world_fixture::CommandShapeProbeComponent")
    WeakObjectRef<Component> otherPart;
};

} // namespace rocks::world_fixture
