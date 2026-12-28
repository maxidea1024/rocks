// 새 지형 화면의 값으로 지형 만들기(Docs/Design/Terrain 7.9.6절).
#include "TerrainNewCreate.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Import/TerrainSampleReading.h"
#include "../TerrainEditorLog.h"
#include "TerrainNewCreateInput.h"
#include "TerrainNewCreateLayer.h"
#include "TerrainToolTarget.h"
#include "TerrainToolTransaction.h"

#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Math/Rotator.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <EditorBackend/WorldEditing/ActorLabels.h>
#include <Terrain/Layers/TerrainPaintLayerBlend.h>
#include <Terrain/TerrainAllocator.h>
#include <TerrainEditor/TerrainEditorWorldService.h>
#include <TerrainEditor/Tools/TerrainToolSettings.h>
#include <TerrainTools/Files/TerrainImportSizing.h>
#include <TerrainTools/Files/TerrainLayeredWeightResolve.h>
#include <TerrainTools/Files/TerrainLayeredWeights.h>
#include <TerrainTools/Files/TerrainSampleImage.h>
#include <TerrainTools/World/TerrainCreate.h>
#include <TerrainTools/World/TerrainCreateTargetLayer.h>
#include <World/World.h>

namespace rocks {

namespace {

constexpr StringView TerrainCreateTitle("Creating New Terrain");
constexpr StringView TerrainImportCreateTitle("Creating and Importing New Terrain");

// 새 지형에 넣을 칠 layer다. layers의 weight는 fitted의 것이다.
struct CreateLayers {
    Array<Array<uint8>> fitted{TerrainAllocator()};
    Array<TerrainCreateTargetLayer> layers{TerrainAllocator()};
};

Result<void> ResolveCreateWeights(TerrainEditorWorldService& service,
                                  Span<TerrainCreateTargetLayer> layers,
                                  Span<Array<uint8>> fitted) noexcept {
    Array<TerrainLayeredWeights> resolved(TerrainAllocator());
    usize next = 0;
    for (const TerrainCreateTargetLayer& layer : layers) {
        if (layer.weights.IsEmpty()) {
            continue;
        }

        TerrainPaintLayerBlend blend;
        if (auto found = service.PaintLayers().Find(layer.layerInfo, blend); !found) {
            Log::Error(LogTerrainEditor, "The layer info {Asset} could not be read: {Error}",
                       layer.layerInfo, ErrorCodeName(found.Error()));
            return found;
        }

        // fitted는 weight가 있는 layer와 차례가 같다.
        if (auto added = resolved.TryPushBack(
                {.values = Span<uint8>(fitted[next].Data(), fitted[next].Size()),
                 .isBlended = blend.blendMethod != TerrainLayerBlendMethod::None});
            !added) {
            return added;
        }

        ++next;
    }

    return ResolveLayeredWeights(resolved.View());
}

// input의 칠 layer를 sizing의 크기에 맞춰 out에 담는다.
Result<void> MakeCreateLayers(TerrainEditorWorldService& service, const TerrainSizing& sizing,
                              const TerrainNewCreateInput& input, CreateLayers& out) noexcept {
    auto made = out.layers.TryReserve(input.layers.Size());
    if (made) {
        made = out.fitted.TryReserve(input.layers.Size());
    }

    if (!made) {
        return made;
    }

    for (const TerrainNewCreateLayer& layer : input.layers) {
        TerrainCreateTargetLayer target{.name = layer.name, .layerInfo = layer.layerInfo};
        if (layer.weights != nullptr) {
            Array<uint8> values(TerrainAllocator());
            auto fitted = TerrainImportSizing::Fit(layer.weights->values.View(),
                                                   layer.weights->size, sizing, values);
            if (!fitted) {
                return fitted;
            }

            // 옮겨도 값의 자리는 그대로다. 둘 다 자리를 확보했다.
            (void)out.fitted.TryPushBack(Move(values));
            target.weights = out.fitted[out.fitted.Size() - 1].View();
        }

        (void)out.layers.TryPushBack(target);
    }

    return input.alphamapType == TerrainAlphamapType::Layered
               ? ResolveCreateWeights(
                     service, Span<TerrainCreateTargetLayer>(out.layers.Data(), out.layers.Size()),
                     Span<Array<uint8>>(out.fitted.Data(), out.fitted.Size()))
               : Result<void>::Success();
}

} // namespace

TerrainCreateParams TerrainNewCreate::MakeParams(const TerrainToolSettings& settings) noexcept {
    TerrainCreateParams params;
    params.sizing = settings.Sizing();
    params.location = settings.location;
    params.rotation = Rotator<double>(0.0, settings.rotation, 0.0).ToQuaternion();
    params.scale = settings.scale;
    params.material = settings.material.asset;
    return params;
}

Result<ObjectHandle> TerrainNewCreate::Run(TerrainToolTarget& target,
                                           TerrainEditorWorldService& service,
                                           TerrainCreateParams params,
                                           const TerrainNewCreateInput& input) noexcept {
    using Made = Result<ObjectHandle>;
    World& world = target.GetWorld();
    const TerrainHeightReading* reading = input.heights;
    Array<uint16> heights(TerrainAllocator());
    if (reading != nullptr) {
        if (auto fitted = TerrainImportSizing::Fit(reading->image.values.View(),
                                                   reading->image.size, params.sizing, heights);
            !fitted) {
            Log::Error(LogTerrainEditor,
                       "The heightmap file {File} could not be fitted to the new terrain: {Error}",
                       reading->path.View(), ErrorCodeName(fitted.Error()));
            return Made::Failure(fitted.Error());
        }
    }

    CreateLayers layers;
    if (auto made = MakeCreateLayers(service, params.sizing, input, layers); !made) {
        Log::Error(LogTerrainEditor,
                   "The paint layers of the new terrain could not be prepared: {Error}",
                   ErrorCodeName(made.Error()));
        return Made::Failure(made.Error());
    }

    String label(TerrainAllocator());
    if (auto named = editor::MakeUniqueActorLabel(world, BaseLabel, {}, label); !named) {
        Log::Error(LogTerrainEditor, "The new terrain could not be named: {Error}",
                   ErrorCodeName(named.Error()));
        return Made::Failure(named.Error());
    }

    params.targetLayers = layers.layers.View();
    params.label = label.View();
    TerrainToolTransaction transaction(target, reading != nullptr ? TerrainImportCreateTitle
                                                                  : TerrainCreateTitle);
    ObjectHandle terrain{};
    auto created = transaction.Run(TerrainToolTransaction::Edit::CreateLambda(
        [&](TerrainChangeSink& sink) noexcept -> Result<void> {
            auto made = CreateTerrain(world, params, heights.View(), sink);
            if (!made) {
                return Result<void>::Failure(made.Error());
            }

            terrain = made.Value();
            return Result<void>::Success();
        }));
    if (!created) {
        transaction.Cancel();
        return Made::Failure(created.Error());
    }

    transaction.Close();
    return Made::Success(terrain);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
