#pragma once

#include <Object/AssetId.h>
#include <World/Streaming/WorldLayerState.h>

namespace rocks {

class WorldStreamingSubsystem;

// 월드 층 하나의 실효 상태가 바뀌었다는 알림이다.
struct WorldLayerChange {
    AssetId layer;
    WorldLayerState previous = WorldLayerState::Unloaded;
    WorldLayerState current = WorldLayerState::Unloaded;
};

// 층 실효 상태의 변화를 받는 함수다(WorldStreamingSubsystem::AddLayerListener).
using WorldLayerListener = void (*)(void* owner, WorldStreamingSubsystem& streaming,
                                    const WorldLayerChange& change) noexcept;

} // namespace rocks
