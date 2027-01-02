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
    out.capacity.patches = GrownListCapacity(capacity.patches, counters.patches,
                                             settings.maxPatches, out.dicingOverflow);
    out.capacity.microTriangles =
        GrownListCapacity(capacity.microTriangles, counters.microTriangles,
                          settings.maxMicroTriangles, out.dicingOverflow);
    return out;
}

} // namespace rocks::render
