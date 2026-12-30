#include <Renderer/PolyteCullCounters.h>

#include <Base/Endian.h>
#include <Core/Math/MathUtility.h>
#include <Shared/PolyteCullLayout.h>

namespace rocks::render {

namespace {

namespace layout = polyte_layout;

static_assert(PolyteCullCountersWidth == layout::PolyteStateWords);

// 담을 항목 수에 맞춘 용량이다. 상한보다 크면 full을 세운다.
uint32 GrownPolyteCapacity(uint32 capacity, uint32 wanted, uint32 limit, bool& full) noexcept {
    uint64 grown = math::Max(capacity, 1u);
    while (grown < wanted) {
        grown *= 2;
    }

    full = full || wanted > limit;
    return static_cast<uint32>(math::Min(grown, uint64{math::Max(limit, 1u)}));
}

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
    return counters;
}

PolyteCullGrowth GrowPolyteCullCapacity(const PolyteCullCapacity& capacity,
                                        const PolyteCullCounters& counters,
                                        const PolyteSettings& settings) noexcept {
    PolyteCullGrowth out;
    out.capacity.nodes =
        GrownPolyteCapacity(capacity.nodes, counters.nodes, settings.maxNodes, out.overflow);
    out.capacity.clusters = GrownPolyteCapacity(capacity.clusters, counters.clusters,
                                                settings.maxCandidateClusters, out.overflow);
    out.capacity.visible = GrownPolyteCapacity(capacity.visible, counters.visible,
                                               settings.maxVisibleClusters, out.overflow);
    out.capacity.material = GrownPolyteCapacity(capacity.material, counters.materialClusters,
                                                settings.maxMaterialClusters, out.overflow);
    out.capacity.patches =
        GrownPolyteCapacity(capacity.patches, counters.patches, settings.maxPatches, out.overflow);
    out.capacity.microTriangles = GrownPolyteCapacity(
        capacity.microTriangles, counters.microTriangles, settings.maxMicroTriangles, out.overflow);
    return out;
}

} // namespace rocks::render
