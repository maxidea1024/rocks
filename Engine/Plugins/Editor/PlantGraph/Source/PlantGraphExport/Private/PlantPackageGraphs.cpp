#include "PlantAssetAccess.h"

#include <PlantGraph/PlantGraph.generated.h>
#include <PlantGraphExport/PlantPackageGraphs.h>

namespace rocks::plant {

Result<void> PlantPackageGraphs::Read(const SoftObjectRef<PlantGraph>& graph,
                                      const Reader& reader) noexcept {
    auto object = OpenPlantAsset(packages_, graph);
    if (!object) {
        return Result<void>::Failure(object.Error());
    }

    if (const EditorPackageInfo* const info = packages_.Find(graph.asset); info != nullptr) {
        const PlantPackageState state = PlantPackageState::Of(*info);
        bool isKnown = false;
        for (PlantPackageState& used : used_) {
            if (used.asset == state.asset) {
                used = state;
                isKnown = true;
            }
        }

        if (!isKnown) {
            if (auto added = used_.TryPushBack(state); !added) {
                return added;
            }
        }
    }

    return ReadPlantAsset<PlantGraph>(packages_.Registry(), packages_.Access(), object.Value(),
                                      [&reader](const PlantGraph& value) noexcept {
                                          return reader.Execute(value.document,
                                                                value.parameters.View());
                                      });
}

bool PlantPackageGraphs::DropChanged() noexcept {
    const usize before = used_.Size();
    for (usize at = used_.Size(); at > 0; --at) {
        if (!used_[at - 1].IsCurrent(packages_)) {
            (void)used_.TryRemoveAt(at - 1);
        }
    }

    return used_.Size() != before;
}

} // namespace rocks::plant
