#pragma once

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>
#include <Object/SoftObjectRef.h>
#include <World/Streaming/WorldLayerState.h>

namespace rocks {

// WorldLayerEntry::parent의 "부모 없음" 값이다.
inline constexpr int32 NoWorldLayerParent = -1;

// 맵이 쓰는 월드 층 하나다(UE UDataLayerInstance — Docs/Design/WorldStreaming 2.4.2절).
// WorldStreamingSettings::layers의 원소이고, 목록 번호가 층 번호다.
ROCKS_STRUCT()
struct WorldLayerEntry {
    ROCKS_GENERATED_BODY()

    explicit WorldLayerEntry(Allocator& allocator) noexcept : layer(allocator) {
    }

    // 층 에셋(WorldLayerAsset — LevelAssets 모듈)이다. World는 에셋 타입을 모르므로 형은
    // Object이고 레벨 저장이 타입을 검사한다. 런타임은 층을 id로만 다루므로 레벨과 함께 읽지
    // 않는다(Soft 의존).
    ROCKS_PROPERTY(Edit, LazyLoad, Category = "World Layers", Help = "World layer asset.")
    SoftObjectRef<Object> layer;
    // 게임을 시작할 때의 상태다.
    ROCKS_PROPERTY(Edit, Category = "World Layers",
                   Help = "State of the layer when the game starts.")
    WorldLayerState initialState = WorldLayerState::Unloaded;
    // 부모 층 번호다(이 목록의 앞 원소). 실효 상태는 부모 사슬의 최솟값이다.
    ROCKS_PROPERTY(Edit, Advanced, Category = "World Layers", Min = -1,
                   Help = "Index of the parent layer, which must come earlier in the list. -1 for "
                          "none.")
    int32 parent = NoWorldLayerParent;
    // 셀 정렬 값에 더한다(작을수록 먼저).
    ROCKS_PROPERTY(Edit, Advanced, Category = "World Layers",
                   Help = "Added to the load order of cells that hold this layer.")
    int32 priority = 0;
};

} // namespace rocks
