#pragma once

#include <AbilityCues/CueViewer.h>
#include <AbilityCues/CueViewerSource.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>
#include <Tags/TagRequirements.h>

namespace rocks {

// 연출을 낼 조건이다(UE FGameplayCueNotify_SpawnCondition — Docs/Design/Abilities 8.4절). 모두
// 맞아야 낸다. 처음 값은 늘 낸다.
//
// 예(맞은 것이 살일 때만, 반의 확률로): chance = 0.5, allowedSurfaces = [1]
ROCKS_STRUCT()
struct CueCondition {
    ROCKS_GENERATED_BODY()

    explicit CueCondition(Allocator& allocator) noexcept
        : allowedSurfaces(allocator), rejectedSurfaces(allocator), targetTags(allocator) {
    }

    ROCKS_PROPERTY(Edit, Category = "Condition") CueViewer viewer = CueViewer::Everyone;
    ROCKS_PROPERTY(Edit, Category = "Condition")
    CueViewerSource viewerSource = CueViewerSource::Instigator;
    // 낼 확률이다.
    ROCKS_PROPERTY(Edit, Category = "Condition", Min = 0, Max = 1) float chance = 1.0f;
    // 맞은 표면의 종류다(PhysicalMaterial::surfaceType). 비면 모든 표면이다. 맞은 표면을 모르면
    // 0(Default)으로 본다.
    ROCKS_PROPERTY(Edit, Category = "Condition", Max = 62) Array<uint8> allowedSurfaces;
    // 이 표면이면 내지 않는다. allowedSurfaces에 있어도 그렇다.
    ROCKS_PROPERTY(Edit, Category = "Condition", Max = 62) Array<uint8> rejectedSurfaces;
    // 대상이 갖출 태그다. 재생할 때의 태그를 본다.
    ROCKS_PROPERTY(Edit, Category = "Condition") tags::TagRequirements targetTags;
};

} // namespace rocks
