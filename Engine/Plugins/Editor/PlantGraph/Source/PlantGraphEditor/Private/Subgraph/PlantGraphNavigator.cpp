#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "PlantGraphNavigator.h"

#include "../PlantGraphEditorLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorFramework/Shell/AssetKindRegistry.h>
#include <Object/NativeClass.h>
#include <PlantGraph/PlantGraph.generated.h>
#include <PlantGraph/PlantGraph.h>

namespace rocks::plant {

void PlantGraphNavigator::Start(editor::AssetKindRegistry& kinds, Reveal&& reveal) noexcept {
    kinds_ = &kinds;
    reveal_ = Move(reveal);
}

void PlantGraphNavigator::Stop() noexcept {
    kinds_ = nullptr;
    reveal_ = {};
}

bool PlantGraphNavigator::CanOpen(AssetId asset) const noexcept {
    return kinds_ != nullptr && !asset.IsNull() && kinds_->CanOpen(ObjectTypeIdOf<PlantGraph>());
}

void PlantGraphNavigator::Open(const PlantGraphPlace& place) const noexcept {
    if (!CanOpen(place.asset)) {
        return;
    }

    if (auto opened = kinds_->Open(ObjectTypeIdOf<PlantGraph>(), place.asset); !opened) {
        Log::Error(LogPlantGraphEditor, "The plant graph {Asset} could not be opened ({Error})",
                   place.asset, ErrorCodeName(opened.Error()));
        return;
    }

    if (place.node != Guid{} && reveal_.IsBound() && !reveal_.Execute(place)) {
        Log::Warning(LogPlantGraphEditor,
                     "The node {Node} of the plant graph {Asset} could not be shown", place.node,
                     place.asset);
    }
}

} // namespace rocks::plant

#endif // ROCKS_WITH_EDITOR_DATA
