#include <HlodBuild/CheckHlodLayerBeforeSave.h>

#include "HlodBuildLog.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Diagnostics/Log.h>
#include <Hlod/HlodLayerRules.h>
#include <HlodBuild/ReadHlodLayers.h>

namespace rocks {

Result<void> CheckHlodLayerBeforeSave(EditorPackageSet& packages, const AssetId& layer) noexcept {
    Allocator& allocator = packages.Registry().ObjectAllocator();
    HlodLayerSet layers(allocator);
    auto read = ReadHlodLayer(allocator, packages, layer, layers);
    if (!read) {
        return Result<void>::Failure(read.Error());
    }

    if (read.Value()) {
        return Result<void>::Success();
    }

    if (layers.error != ErrorCode::None) {
        Log::Warning(LogHlodBuild,
                     "The HLOD layer {Layer} uses the parent layer {Parent}, which cannot be "
                     "opened: {Error}; baking with it will fail",
                     layer.value, layers.problemLayer.value, ErrorCodeName(layers.error));
        return Result<void>::Success();
    }

    if (!(layers.problemLayer == layer)) {
        Log::Warning(LogHlodBuild,
                     "The HLOD layer {Layer} uses the parent layer {Parent}, which is not valid: "
                     "{Reason}; baking with it will fail",
                     layer.value, layers.problemLayer.value, HlodLayerProblemText(layers.problem));
        return Result<void>::Success();
    }

    Log::Error(LogHlodBuild, "InvalidHlodLayer: the HLOD layer {Layer} was not saved: {Reason}",
               layer.value, HlodLayerProblemText(layers.problem));
    return Result<void>::Failure(ErrorCode::InvalidArgument);
}

} // namespace rocks
