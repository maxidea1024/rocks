#include <Renderer/PolyteCullCounters.h>

#include <Base/Endian.h>
#include <Shared/PolyteCullLayout.h>

#include "ListCapacity.h"

namespace rocks::render {

namespace {

namespace layout = polyte_layout;

static_assert(PolyteCullCountersWidth == layout::PolyteStateWords);

} // namespace

PolyteCullCounters DecodePolyteCullCounters(Span<const uint8> bytes) noexcept {
    const auto read = [&bytes](uint32 word) noexcept {
        return LoadLittleEndian<uint32>(bytes.Data() + usize{word} * sizeof(uint32));
    };
    PolyteCullCounters counters;
    counters.instances = read(layout::PolyteStateInstances);
    counters.postInstances = read(layout::PolyteStatePostInstances);
    counters.nodes = read(layout::PolyteStateNodes);
    counters.clusters = read(layout::PolyteStateClusters);
    counters.visible = read(layout::PolyteStateVisible);
    counters.softwareClusters = read(layout::PolyteStateSoftware);
    counters.hardwareClusters = read(layout::PolyteStateHardware);
    counters.materialClusters = read(layout::PolyteStateMaterialClusters);
    counters.patches = read(layout::PolyteStatePatches);
    counters.microTriangles = read(layout::PolyteStateMicroTriangles);
    counters.hardwareVoxels = read(layout::PolyteStateHardwareVoxels);
    counters.voxelClusters = read(layout::PolyteStateVoxelClusters);
    counters.bricks = read(layout::PolyteStateBricks);
    counters.softwareTriangles = read(layout::PolyteStateSoftwareTriangles);
    counters.hardwareTriangles = read(layout::PolyteStateHardwareTriangles);
    counters.hiddenInstances = read(layout::PolyteStateHiddenInstances);
    counters.hiddenNodes = read(layout::PolyteStateHiddenNodes);
    counters.hiddenClusters = read(layout::PolyteStateHiddenClusters);
    counters.dicingLost = read(layout::PolyteStateDicingLost);
    counters.dicedTriangles = read(layout::PolyteStateDicedTriangles);
    counters.hiddenPatches = read(layout::PolyteStateHiddenPatches);
    counters.hiddenMicroTriangles = read(layout::PolyteStateHiddenMicroTriangles);
    counters.emptyMicroTriangles = read(layout::PolyteStateEmptyMicroTriangles);
    counters.flatMicroTriangles = read(layout::PolyteStateFlatMicroTriangles);
    static_assert(sizeof(counters.patchSizes) == layout::PolytePatchSizeCount * sizeof(uint32));
    for (uint32 size = 0; size < layout::PolytePatchSizeCount; ++size) {
        counters.patchSizes[size] = read(layout::PolyteStatePatchSizes + size);
    }

    counters.queuedPatches = read(layout::PolyteStateQueuedPatches);
    counters.finishedPatches = read(layout::PolyteStateFinishedPatches);
    counters.immediateTriangles = read(layout::PolyteStateImmediateTriangles);
    counters.droppedTriangles = read(layout::PolyteStateDroppedTriangles);
    counters.unfinishedPatches = read(layout::PolyteStateUnfinishedPatches);
    return counters;
}

PolyteCullGrowth GrowPolyteCullCapacity(const PolyteCullCapacity& capacity,
                                        const PolyteCullCounters& counters,
                                        const PolyteSettings& settings) noexcept {
    PolyteCullGrowth out;
    out.capacity.nodes =
        GrownListCapacity(capacity.nodes, counters.nodes, settings.maxNodes, out.overflow);
    out.capacity.clusters = GrownListCapacity(capacity.clusters, counters.clusters,
                                              settings.maxCandidateClusters, out.overflow);
    out.capacity.visible = GrownListCapacity(capacity.visible, counters.visible,
                                             settings.maxVisibleClusters, out.overflow);
    out.capacity.material = GrownListCapacity(capacity.material, counters.materialClusters,
                                              settings.maxMaterialClusters, out.overflow);
    // 센 수는 몇 프레임 늦게 온다. 지형이 처음 보이는 프레임에 이 목록이 작으면 그동안 땅이
    // 빠지므로, 자라기를 기다리지 않는다(UE도 상한의 크기로 만든다).
    out.capacity.patches = math::Max(settings.maxPatches, 1u);
    out.capacity.microTriangles = math::Max(settings.maxMicroTriangles, 1u);
    out.dicingOverflow = counters.dicingLost != 0;
    return out;
}

} // namespace rocks::render
