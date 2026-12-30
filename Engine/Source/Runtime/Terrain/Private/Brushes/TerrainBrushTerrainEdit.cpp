// 스크립트 brush의 지형을 바꾼 뒤 edit layer 맞추기(Docs/Design/Terrain 18.9절, 18.10절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../TerrainLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Text/StringView.h>
#include <Meta/GeneratedType.h>
#include <Meta/TypeSchema.h>
#include <Object/EditChange.h>
#include <Terrain/Actors/Terrain.generated.h>
#include <Terrain/Actors/Terrain.h>
#include <Terrain/Brushes/TerrainBrush.generated.h>
#include <Terrain/Brushes/TerrainBrush.h>
#include <Terrain/EditLayers/TerrainEditLayer.generated.h>
#include <Terrain/EditLayers/TerrainEditLayer.h>
#include <Terrain/TerrainAllocator.h>
#include <World/EntityRef.h>
#include <World/World.h>

namespace rocks {

namespace {

struct BrushBindingFieldIds {
    Guid terrain;
    Guid editLayer;
};

const BrushBindingFieldIds& BrushBindingFields() noexcept {
    static const BrushBindingFieldIds Ids = []() noexcept {
        BrushBindingFieldIds found;
        for (const FieldSchema& field : GeneratedType<TerrainBrush>::Schema().fields) {
            const Span<const char> own = EffectiveToolName(field);
            const StringView name(own.Data(), own.Size());
            found.terrain = name == StringView("terrain") ? field.id : found.terrain;
            found.editLayer = name == StringView("editLayer") ? field.id : found.editLayer;
        }

        return found;
    }();
    return Ids;
}

// 지형 owner에서 brush를 받는 layer 가운데 preferred가 있으면 그것, 없으면 첫 것이다. 받는 layer가
// 없으면 0이다. owner가 지형의 주인이 아니면 TypeMismatch다.
Result<Guid> BrushLayerToFollow(World& world, ObjectHandle owner, const Guid& preferred) noexcept {
    Guid first{};
    bool keepsPreferred = false;
    auto read = world.With<Terrain>(owner, [&](Terrain& terrain) noexcept -> Result<void> {
        for (usize index = 0; index < terrain.editLayers.Size(); ++index) {
            auto known = world.With<TerrainEditLayer>(
                terrain.editLayers[index], [&](TerrainEditLayer& layer) noexcept {
                    if (layer.SupportsScriptBrushes()) {
                        keepsPreferred = keepsPreferred || layer.guid == preferred;
                        first = first == Guid{} ? layer.guid : first;
                    }
                });
            if (!known) {
                return known;
            }
        }

        return Result<void>::Success();
    });
    if (!read) {
        return Result<Guid>::Failure(read.Error());
    }

    return Result<Guid>::Success(keepsPreferred ? preferred : first);
}

} // namespace

Result<void> TerrainBrush::CollectEditCompanions(EditCompanions& out) const noexcept {
    const EditChange& change = out.Change();
    const BrushBindingFieldIds& ids = BrushBindingFields();
    return change.origin == EditOrigin::User && change.memberField == ids.terrain
               ? out.Add(ids.editLayer)
               : Result<void>::Success();
}

void TerrainBrush::AfterEdit(const EditChange& change) noexcept {
    if (change.origin != EditOrigin::User || !change.changed || change.cancelled ||
        change.memberField != BrushBindingFields().terrain) {
        return;
    }

    if (terrain_.IsNull()) {
        editLayer_ = Guid{};
        OnBrushValueAssigned();
        return;
    }

    // World 밖의 객체(클래스 기본값)는 지형을 찾을 수 없다.
    if (!HasWorld()) {
        return;
    }

    World& world = GetWorld();
    auto level = world.GetActorLevel(Handle());
    auto ref = terrain_.ToRef(TerrainAllocator());
    if (!level || !ref) {
        Log::Warning(terrain::LogTerrain,
                     "The terrain brush keeps its edit layer: its terrain could not be read: "
                     "{Error}",
                     ErrorCodeName(!level ? level.Error() : ref.Error()));
        return;
    }

    // 로드되지 않은 레벨의 지형이면 layer를 알 수 없다. 로드된 뒤의 검사가 본다.
    const ObjectHandle owner = world.Resolve(ref.Value(), level.Value());
    if (owner.IsNull()) {
        return;
    }

    auto layer = BrushLayerToFollow(world, owner, editLayer_);
    if (!layer) {
        Log::Warning(terrain::LogTerrain,
                     "The terrain brush keeps its edit layer: the edit layers of its terrain "
                     "could not be read: {Error}",
                     ErrorCodeName(layer.Error()));
        return;
    }

    editLayer_ = layer.Value();
    OnBrushValueAssigned();
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
