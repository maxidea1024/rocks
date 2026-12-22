#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <World/Streaming/WorldLayerEntry.h>
#include <World/Streaming/WorldLayerOperator.h>
#include <World/Streaming/WorldLayerState.h>
#include <WorldStreaming/StreamingCellInfo.h>
#include <WorldStreaming/StreamingCellTarget.h>

namespace rocks {

// 층마다 실효 상태(자기 상태와 조상 층 상태의 최솟값)를 effective에 쓴다(Docs/Design/WorldStreaming
// 4.4.4절 — UE AWorldDataLayers::ResolveEffectiveRuntimeState). states는 layers와 같은 순서의
// 지금 상태다. 오류: 크기가 다르거나 부모가 앞 원소가 아니면 InvalidArgument, 할당 실패. 실패하면
// effective의 값은 정하지 않는다.
ROCKS_WORLDSTREAMING_API Result<void>
ResolveWorldLayerStates(Span<const WorldLayerEntry> layers, Span<const WorldLayerState> states,
                        Array<WorldLayerState>& effective) noexcept;

// 층 상태만 보았을 때 cell을 어디까지 올려도 되는지다. 층이 없으면 Activated다. effective는
// ResolveWorldLayerStates의 결과이고 cell의 층 번호가 모두 그 안이어야 한다.
ROCKS_WORLDSTREAMING_API StreamingCellTarget
StreamingCellLayerTarget(const StreamingCellInfo& cell, Span<const WorldLayerState> effective,
                         WorldLayerOperator layerOperator) noexcept;

} // namespace rocks
