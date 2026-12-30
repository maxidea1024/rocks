#pragma once

#include <Base/Compiler.h>
#include <Core/Containers/Array.h>
#include <Core/Optional.h>
#include <Core/Text/String.h>
#include <Meta/Annotations.h>
#include <Object/EditChange.h>
#include <Object/InstancedStruct.h>
#include <World/Component.h>

namespace rocks::world_fixture {

// 편집 명령 시험의 struct 멤버 노출 fixture다(Docs/Design/RocksStrata/18-SelectionAndCommands/
// 18.6절 6단계 — 경로의 마디마다 노출을 본다).
ROCKS_STRUCT()
struct CommandProbeSettings {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit) int32 shown = 0;
    ROCKS_PROPERTY() int32 hidden = 0;
};

// 편집 명령 검증 fixture다(18.6절 6단계): 노출(Edit·DisplayOnly·없음), setter 없는 ReadOnly, 편집
// 위치, EnableIf, 범위, struct 멤버 노출, 타입 hook canEdit(locked면 모든 편집 거부,
// lockToolEdits면 도구 출처 편집만 거부 — EditQuery::origin, Docs/Design/RocksStrata 40.11절).
// ST4e2b2 경로 모양(배열 원소 values, 단일 값 Optional maybe, InstancedStruct payload)과 부분
// 실패(label — 시험이 대상 하나의 String만 실패 allocator로 바꾼다). 파생 다중 대상 시험을 위해
// final이 아니다(CommandProbeExtraComponent).
ROCKS_CLASS()
class CommandProbeComponent : public Component {
    ROCKS_GENERATED_BODY()

public:
    explicit CommandProbeComponent(Allocator& allocator) noexcept
        : Component(allocator), label(allocator), values(allocator) {
    }

    // 타입 hook canEdit이다(UE CanEditChange).
    bool CanEdit(const EditQuery& query) const noexcept {
        if (lockToolEdits && query.origin == EditOrigin::Tool) {
            return false;
        }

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
    ROCKS_PROPERTY(Edit) String label;
    ROCKS_PROPERTY(Edit) Array<int32> values;
    ROCKS_PROPERTY(Edit) Optional<int32> maybe;
    ROCKS_PROPERTY(Edit) InstancedStruct<> payload;

    ROCKS_NATIVE() bool locked = false;
    ROCKS_NATIVE() bool lockToolEdits = false;
};

} // namespace rocks::world_fixture
