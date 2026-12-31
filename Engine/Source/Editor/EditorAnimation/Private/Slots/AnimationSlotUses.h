#pragma once

#include "AnimationSlotUse.h"

#include <AnimationTools/AnimationSlotChange.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Object/AssetId.h>

namespace rocks::editor {

// 슬롯 그룹을 고치기 전에 확인할 것이다(FindAnimationSlotUses). 에셋의 순서는 정해져 있지 않다.
struct AnimationSlotUses {
    explicit AnimationSlotUses(Allocator& allocator) noexcept
        : changes(allocator), users(allocator), splitCompositions(allocator),
          uncheckedAssets(allocator), levels(allocator), prefabs(allocator) {
    }

    // 없어지거나 그룹이 달라지는 슬롯이다. 비어 있으면 나머지도 비어 있다.
    Array<AnimationSlotChange> changes;
    // 없어지는 슬롯을 쓰는 컴포지션과 그래프다.
    Array<AnimationSlotUse> users;
    // 트랙의 슬롯이 한 그룹에 있다가 갈리는 컴포지션이다. 갈리면 재생할 수 없다.
    Array<AssetId> splitCompositions;
    // 쓰는지 알 수 없는 컴포지션과 그래프다. 그룹만 달라지면 그래프는 넣지 않는다.
    Array<AssetId> uncheckedAssets;
    // 없어지는 슬롯과 이름이 같은 슬롯 레이어를 저장한 레벨과 prefab이다. 어느 스켈레톤의 것인지는
    // 모른다. 기준 prefab에서 물려받기만 한 것은 넣지 않는다.
    Array<AssetId> levels;
    Array<AssetId> prefabs;
    // 없어지는 슬롯이 있을 때, 슬롯 레이어를 확인할 수 없는 레벨과 prefab의 수다.
    usize uncheckedLevels = 0;
    usize uncheckedPrefabs = 0;
    // 읽을 수 없어 무슨 에셋인지도 모르는 파일의 수다.
    usize uncheckedFiles = 0;
};

} // namespace rocks::editor
