#pragma once

#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <WorldStreamingEditor/StreamingPartition.h>

namespace rocks::detail {

// BuildStreamingPartition 한 번의 계산이다. 안에서는 행을 StreamingDescriptorLess로 정렬한
// 자리(order)로 부르고, 밖으로 내는 번호만 입력 번호로 되돌린다.
class StreamingPartitionBuilder {
public:
    StreamingPartitionBuilder(const StreamingPartitionInput& input,
                              StreamingPartition& out) noexcept;

    Result<void> Build() noexcept;

private:
    static constexpr uint32 NoRegion = NumericLimits<uint32>::Max();

    // layerIndices_ 안의 구간이다.
    struct LayerRange {
        usize first = 0;
        usize count = 0;
    };

    struct RowFacts {
        uint16 grid = 0;
        LayerRange layers;
    };

    // 참조로 이어진 행의 묶음이거나 공간 자료 하나다.
    struct Cluster {
        // 첫 행의 자리다.
        uint32 first = 0;
        uint16 grid = 0;
        bool spatial = true;
        bool mixedSpatial = false;
        bool mixedLayers = false;
        bool mixedGrids = false;
        LayerRange layers;
        Box<double> bounds;
        StreamingCellPlacement placement;
        // 놓인 셀 번호다. PersistentCell이면 주 본문이다.
        uint32 cell = 0;
        // 공간 자료의 입력 번호다. NoRegion이면 행의 묶음이다.
        uint32 region = NoRegion;
    };

    Result<void> CheckInput() noexcept;
    Result<void> SortRows() noexcept;
    Result<void> ResolveMainGridName() noexcept;
    Result<void> ReadRows() noexcept;
    Result<uint16> FindGrid(uint32 order) noexcept;
    Result<void> ReadLayers(uint32 order, LayerRange& out) noexcept;
    Result<void> JoinReferences() noexcept;
    Result<void> BuildClusters() noexcept;
    Result<void> SettleCluster(Cluster& cluster) noexcept;
    Result<void> AddRegions() noexcept;
    Result<void> BuildCells() noexcept;
    Result<void> StartCell(const Cluster& cluster) noexcept;
    Result<void> NameCell(StreamingCellPlan& cell) noexcept;

    uint32 FindRoot(uint32 order) noexcept;
    void Join(uint32 left, uint32 right) noexcept;
    int CompareCells(const Cluster& left, const Cluster& right) const noexcept;
    Span<const uint16> LayersOf(const LayerRange& range) const noexcept;
    bool SameLayers(const LayerRange& left, const LayerRange& right) const noexcept;
    const StreamingActorDescriptor& Row(uint32 order) const noexcept;
    Result<void> AddIssue(StreamingPartitionIssueKind kind, uint32 order, AssetId layer) noexcept;
    Result<void> Reject(StreamingPartitionIssueKind kind, uint32 order) noexcept;
    Result<void> RejectRegion(StreamingPartitionIssueKind kind, uint32 region) noexcept;

    const StreamingPartitionInput& input_;
    StreamingPartition& out_;
    // 주 격자의 이름이다(비웠으면 DefaultStreamingGridName).
    Name mainName_;
    // 정렬한 자리 → 입력 번호다.
    Array<uint32> order_;
    Array<RowFacts> facts_;
    Array<uint16> layerIndices_;
    // 묶음의 부모 자리다(뿌리는 묶음에서 가장 앞 자리).
    Array<uint32> parents_;
    // 자리 → 묶음 번호다.
    Array<uint32> clusterOf_;
    Array<Cluster> clusters_;
};

} // namespace rocks::detail
