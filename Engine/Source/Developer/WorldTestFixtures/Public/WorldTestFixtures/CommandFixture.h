#pragma once

#include <Base/Compiler.h>
#include <Meta/Annotations.h>
#include <Object/EditChange.h>
#include <World/Component.h>

namespace rocks::world_fixture {

// 편집 명령 시험의 struct 멤버 노출 fixture다(Docs/Design/RocksStrata/18-SelectionAndCommands.ko.md
// 18.6절 6단계 — 경로의 마디마다 노출을 본다).
ROCKS_STRUCT()
struct CommandProbeSettings {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit) int32 shown = 0;
    ROCKS_PROPERTY() int32 hidden = 0;
};

// 편집 명령 검증 fixture다(18.6절 6단계): 노출(Edit·DisplayOnly·없음), setter 없는 ReadOnly, 편집
// 위치, EnableIf, 범위, struct 멤버 노출, 타입 hook canEdit(locked면 모든 편집 거부).
ROCKS_CLASS()
class CommandProbeComponent final : public Component {
    ROCKS_GENERATED_BODY()

public:
    explicit CommandProbeComponent(Allocator& allocator) noexcept : Component(allocator) {
    }

    // 타입 hook canEdit이다(UE CanEditChange).
    bool CanEdit(const EditQuery& query) const noexcept {
        (void)query;
        return !locked;
    }

    ROCKS_PROPERTY(Edit, Min = 0, Max = 100) float intensity = 1.0f;
    ROCKS_PROPERTY(Edit) int32 count = 0;
    ROCKS_PROPERTY(DisplayOnly) int32 shownOnly = 0;
    ROCKS_PROPERTY() int32 hidden = 0;
    ROCKS_PROPERTY(ReadOnly, Edit) int32 fixed = 0;
    ROCKS_PROPERTY(Edit, EditScope = "Archetype") int32 archetypeOnly = 0;
    ROCKS_PROPERTY(Edit, EditScope = "Instance") int32 instanceOnly = 0;
    ROCKS_PROPERTY(Edit) bool useLimit = false;
    ROCKS_PROPERTY(Edit, EnableIf = "useLimit") int32 limit = 10;
    ROCKS_PROPERTY(Edit) CommandProbeSettings settings;

    ROCKS_NATIVE() bool locked = false;
};

} // namespace rocks::world_fixture
