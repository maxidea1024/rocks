// 새 지형 화면의 값으로 지형 만들기(Docs/Design/Terrain 7.9.6절).
#include "TerrainNewCreate.h"

#if ROCKS_WITH_EDITOR_DATA

#include "../Import/TerrainHeightReading.h"
#include "../TerrainEditorLog.h"
#include "TerrainToolTarget.h"
#include "TerrainToolTransaction.h"

#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Math/Rotator.h>
#include <Core/Text/String.h>
#include <EditorBackend/WorldEditing/ActorLabels.h>
#include <Object/ObjectRegistry.h>
#include <Terrain/TerrainAllocator.h>
#include <TerrainEditor/TerrainEditorWorldService.h>
#include <TerrainEditor/Tools/TerrainToolSettings.h>
#include <TerrainTools/Files/TerrainImportSizing.h>
#include <TerrainTools/World/TerrainCreate.h>
#include <World/World.h>

namespace rocks {

namespace {

constexpr StringView TerrainCreateTitle("Creating New Terrain");
constexpr StringView TerrainImportCreateTitle("Creating and Importing New Terrain");

// 머티리얼이 쓰는 칠 layer를 out에 담는다. 읽지 못하면 Warning을 남기고 비운다. 오류: 할당 실패.
Result<void> CollectCreateLayers(World& world, TerrainEditorWorldService& service,
                                 const AssetId& material,
                                 Array<TerrainCreateTargetLayer>& out) noexcept {
    NamePool* names = world.Objects().Names();
    if (material.IsNull() || names == nullptr) {
        return Result<void>::Success();
    }

    Array<Name> found(TerrainAllocator());
    if (auto collected = service.CollectMaterialLayers(material, *names, found); !collected) {
        Log::Warning(LogTerrainEditor,
                     "The paint layers of terrain material {Material} could not be read: {Error}; "
                     "the new terrain has no paint layers",
                     material, ErrorCodeName(collected.Error()));
        return Result<void>::Success();
    }

    for (const Name name : found) {
        if (auto added = out.TryPushBack({.name = name, .layerInfo = {}}); !added) {
            return added;
        }
    }

    return Result<void>::Success();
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
                                           const TerrainHeightReading* reading) noexcept {
    using Made = Result<ObjectHandle>;
    World& world = target.GetWorld();
    Array<uint16> heights(TerrainAllocator());
    if (reading != nullptr) {
        if (auto fitted = TerrainImportSizing::Fit(reading->image.heights.View(),
                                                   reading->image.size, params.sizing, heights);
            !fitted) {
            Log::Error(LogTerrainEditor,
                       "The heightmap file {File} could not be fitted to the new terrain: {Error}",
                       reading->path.View(), ErrorCodeName(fitted.Error()));
            return Made::Failure(fitted.Error());
        }
    }

    Array<TerrainCreateTargetLayer> layers(TerrainAllocator());
    if (auto collected = CollectCreateLayers(world, service, params.material, layers); !collected) {
        return Made::Failure(collected.Error());
    }

    String label(TerrainAllocator());
    if (auto named = editor::MakeUniqueActorLabel(world, BaseLabel, {}, label); !named) {
        Log::Error(LogTerrainEditor, "The new terrain could not be named: {Error}",
                   ErrorCodeName(named.Error()));
        return Made::Failure(named.Error());
    }

    params.targetLayers = layers.View();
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
