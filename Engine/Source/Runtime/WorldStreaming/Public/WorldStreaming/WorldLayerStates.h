#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <LevelAssets/WorldLayerType.h>
#include <Object/AssetId.h>
#include <World/Streaming/WorldLayerEntry.h>
#include <World/Streaming/WorldLayerOperator.h>
#include <World/Streaming/WorldLayerState.h>
#include <WorldStreaming/StreamingCellInfo.h>
#include <WorldStreaming/StreamingCellTarget.h>
#include <WorldStreaming/WorldLayerChange.h>

namespace rocks {

// 한 맵의 월드 층마다 지금 상태를 갖는다(UE AWorldDataLayers — Docs/Design/WorldStreaming 4.4.4절).
// 층의 실효 상태는 자기 상태와 조상 층 상태의 최솟값이다. 층 번호는
// WorldStreamingSettings::layers의 원소 번호다.
//
// Editor 종류의 층은 실행 중 상태가 없다. 상태를 묻거나 바꿀 수 없고, 부모 사슬에서는 없는 것처럼
// 건너뛴다.
//
// 게임 코드는 이 클래스 대신 WorldStreamingSubsystem의 SetLayerState·GetLayerState를 쓴다.
class ROCKS_WORLDSTREAMING_API WorldLayerStates {
public:
    explicit WorldLayerStates(Allocator& allocator) noexcept;

    // 층을 모두 initialState로 시작한다. types는 layers와 같은 순서의 층 종류다. 오류: 크기가
    // 다르거나 부모가 앞 원소가 아니면 InvalidArgument, 할당 실패. 실패하면 층이 없는 상태가 된다.
    Result<void> Start(Span<const WorldLayerEntry> layers,
                       Span<const WorldLayerType> types) noexcept;
    void Clear() noexcept;

    // layer의 상태를 바꾼다. recursive면 자손 층도 모두 바꾼다. 실효 상태가 바뀐 층은 TakeChange가
    // 준다. 오류(상태는 그대로다): 없는 층 NotFound, Editor 종류의 층이나 범위 밖 상태
    // InvalidArgument, 할당 실패.
    Result<void> Set(AssetId layer, WorldLayerState state, bool recursive) noexcept;

    // layer에 정한 상태와 실효 상태다. 오류: 없는 층 NotFound, Editor 종류의 층 InvalidArgument.
    Result<WorldLayerState> Get(AssetId layer) const noexcept;
    Result<WorldLayerState> GetEffective(AssetId layer) const noexcept;

    // 실행 중 상태가 있는 층의 번호다. 오류는 Get과 같다.
    Result<usize> FindRuntimeLayer(AssetId layer) const noexcept;

    // 층 번호마다의 실효 상태다. Editor 종류의 층은 부모의 실효 상태다(부모가 없으면 Activated).
    Span<const WorldLayerState> Effective() const noexcept {
        return effective_.View();
    }

    // TakeChange로 꺼낼 변화가 있는지다.
    bool HasChange() const noexcept {
        return taken_ < changes_.Size();
    }

    // 층 하나의 지금 모습이다(진단).
    struct LayerStatus {
        AssetId asset;
        WorldLayerType type = WorldLayerType::Runtime;
        // Editor 종류의 층이면 뜻이 없다.
        WorldLayerState state = WorldLayerState::Unloaded;
        WorldLayerState effective = WorldLayerState::Unloaded;
    };

    usize Count() const noexcept {
        return layers_.Size();
    }

    // index는 Count()보다 작아야 한다.
    LayerStatus Status(usize index) const noexcept;

    // 아직 꺼내지 않은 변화 가운데 가장 먼저 일어난 것을 out에 옮긴다. 없으면 거짓이다.
    bool TakeChange(WorldLayerChange& out) noexcept;

private:
    struct Layer {
        AssetId asset;
        int32 parent = NoWorldLayerParent;
        WorldLayerType type = WorldLayerType::Runtime;
        WorldLayerState state = WorldLayerState::Unloaded;
    };

    Result<void> AddLayers(Span<const WorldLayerEntry> layers,
                           Span<const WorldLayerType> types) noexcept;
    // layers_[index]의 실효 상태다. 앞 원소의 실효 상태는 이미 정해져 있어야 한다.
    WorldLayerState Resolve(usize index) const noexcept;

    Array<Layer> layers_;
    Array<WorldLayerState> effective_;
    // Set이 바꿀 자손을 표시하는 자리다.
    Array<bool> marked_;
    Array<WorldLayerChange> changes_;
    // changes_ 가운데 이미 꺼낸 수다.
    usize taken_ = 0;
};

// 층 상태만 보았을 때 cell을 어디까지 올려도 되는지다. 층이 없으면 Activated다. effective는
// WorldLayerStates::Effective()이고 cell의 층 번호가 모두 그 안이어야 한다.
ROCKS_WORLDSTREAMING_API StreamingCellTarget
StreamingCellLayerTarget(const StreamingCellInfo& cell, Span<const WorldLayerState> effective,
                         WorldLayerOperator layerOperator) noexcept;

} // namespace rocks
