#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/OrderedMap.h>
#include <Core/Containers/OrderedSet.h>
#include <Core/Text/Name.h>
#include <Meta/Annotations.h>
#include <World/Component.h>

namespace rocks::world_fixture {

// 컨테이너 명령 시험의 struct 원소다(Docs/Design/RocksStrata 29장 ST6b3b 세부 2 — 새 원소는 기본
// 생성 값).
ROCKS_STRUCT()
struct CommandContainerEntry {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit) int32 weight = 1;
};

// 값 0 열거자가 없는 enum이다(새 원소는 첫 열거자 — 29장 ST6b3b 세부 2).
ROCKS_ENUM()
enum class CommandContainerMode : uint8 {
    First = 1,
    Second = 2,
};

// 컨테이너 명령(EditContainer) fixture다(29장 ST6b3b 세부 2, 18.9절 ST6b3b1): 상한 3인 단일 값
// 배열, struct 원소 배열, 값 0 열거자 없는 enum 배열, Name Set, 단일 값 Map, 값 struct Map, 정적
// 배열(구조 변경 거부), DisplayOnly 배열(편집 거부).
ROCKS_CLASS()
class CommandContainerProbeComponent final : public Component {
    ROCKS_GENERATED_BODY()

public:
    explicit CommandContainerProbeComponent(Allocator& allocator) noexcept
        : Component(allocator), numbers(allocator), entries(allocator), modes(allocator),
          labels(allocator), scores(allocator), slots(allocator), shownOnly(allocator) {
    }

    ROCKS_PROPERTY(Edit, Category = "Containers", MaxElements = 3) Array<int32> numbers;
    ROCKS_PROPERTY(Edit, Category = "Containers") Array<CommandContainerEntry> entries;
    ROCKS_PROPERTY(Edit, Category = "Containers") Array<CommandContainerMode> modes;
    ROCKS_PROPERTY(Edit, Category = "Containers") OrderedSet<Name> labels;
    ROCKS_PROPERTY(Edit, Category = "Containers") OrderedMap<Name, int32> scores;
    ROCKS_PROPERTY(Edit, Category = "Containers") OrderedMap<int32, CommandContainerEntry> slots;
    ROCKS_PROPERTY(Edit, Category = "Containers") int32 fixed[2] = { 0, 0 };
    ROCKS_PROPERTY(DisplayOnly, Category = "Containers") Array<int32> shownOnly;
};

} // namespace rocks::world_fixture
