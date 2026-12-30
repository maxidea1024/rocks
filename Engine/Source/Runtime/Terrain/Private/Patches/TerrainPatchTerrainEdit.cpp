// 패치의 지형을 바꾼 뒤 edit layer 맞추기(Docs/Design/Terrain 15.11절 — UE
// ULandscapePatchComponent::SetLandscape).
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
#include <Terrain/EditLayers/TerrainEditLayer.generated.h>
#include <Terrain/EditLayers/TerrainEditLayer.h>
#include <Terrain/EditLayers/TerrainPatchLayer.generated.h>
#include <Terrain/EditLayers/TerrainPatchLayer.h>
#include <Terrain/Patches/TerrainPatchComponent.generated.h>
#include <Terrain/Patches/TerrainPatchComponent.h>
#include <Terrain/TerrainAllocator.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <World/EntityRef.h>
#include <World/World.h>

namespace rocks {

namespace {

struct PatchBindingFieldIds {
    Guid terrain;
    Guid editLayer;
};

const PatchBindingFieldIds& PatchBindingFields() noexcept {
    static const PatchBindingFieldIds Ids = []() noexcept {
        PatchBindingFieldIds found;
        for (const FieldSchema& field : GeneratedType<TerrainPatchComponent>::Schema().fields) {
            const Span<const char> own = EffectiveToolName(field);
            const StringView name(own.Data(), own.Size());
            found.terrain = name == StringView("terrain") ? field.id : found.terrain;
            found.editLayer = name == StringView("editLayer") ? field.id : found.editLayer;
        }

        return found;
    }();
    return Ids;
}

// 지형 owner의 패치 layer 가운데 preferred가 있으면 그것, 없으면 첫 패치 layer다. 패치 layer가
// 없으면 0이다. owner가 지형의 주인이 아니면 TypeMismatch다.
Result<Guid> PatchLayerToFollow(World& world, ObjectHandle owner, const Guid& preferred) noexcept {
    Guid first{};
    bool keepsPreferred = false;
    auto read = world.With<Terrain>(owner, [&](Terrain& terrain) noexcept -> Result<void> {
        for (usize index = 0; index < terrain.editLayers.Size(); ++index) {
            const ObjectHandle handle = terrain.editLayers[index];
            if (!world.With<TerrainPatchLayer>(handle, [](TerrainPatchLayer&) noexcept {})) {
                continue;
            }

            Guid guid{};
            if (auto known = world.With<TerrainEditLayer>(
                    handle, [&guid](TerrainEditLayer& layer) noexcept { guid = layer.guid; });
                !known) {
                return Result<void>::Failure(known.Error());
            }

            keepsPreferred = keepsPreferred || guid == preferred;
            first = first == Guid{} ? guid : first;
        }

        return Result<void>::Success();
    });
    if (!read) {
        return Result<Guid>::Failure(read.Error());
    }

    return Result<Guid>::Success(keepsPreferred ? preferred : first);
}

} // namespace

Result<void> TerrainPatchComponent::CollectEditCompanions(EditCompanions& out) const noexcept {
    const EditChange& change = out.Change();
    const PatchBindingFieldIds& ids = PatchBindingFields();
    return change.origin == EditOrigin::User && change.memberField == ids.terrain
               ? out.Add(ids.editLayer)
               : Result<void>::Success();
}

void TerrainPatchComponent::AfterEdit(const EditChange& change) noexcept {
    if (change.origin != EditOrigin::User || !change.changed || change.cancelled ||
        change.memberField != PatchBindingFields().terrain) {
        return;
    }

    if (terrain_.IsNull()) {
        editLayer_ = Guid{};
        OnPatchValueAssigned();
        return;
    }

    // World 밖의 객체(클래스 기본값)는 지형을 찾을 수 없다.
    if (!HasWorld()) {
        return;
    }

    World& world = GetWorld();
    auto level = world.GetActorLevel(GetOwner());
    auto ref = terrain_.ToRef(TerrainAllocator());
    if (!level || !ref) {
        Log::Warning(terrain::LogTerrain,
                     "The terrain patch keeps its edit layer: its terrain could not be read: "
                     "{Error}",
                     ErrorCodeName(!level ? level.Error() : ref.Error()));
        return;
    }

    // 로드되지 않은 레벨의 지형이면 layer를 알 수 없다. 로드된 뒤의 검사가 본다.
    const ObjectHandle owner = world.Resolve(ref.Value(), level.Value());
    if (owner.IsNull()) {
        return;
    }

    auto layer = PatchLayerToFollow(world, owner, editLayer_);
    if (!layer) {
        Log::Warning(terrain::LogTerrain,
                     "The terrain patch keeps its edit layer: the edit layers of its terrain "
                     "could not be read: {Error}",
                     ErrorCodeName(layer.Error()));
        return;
    }

    editLayer_ = layer.Value();
    if (editLayer_ == Guid{}) {
        // 필드 편집 안에서는 layer를 만들 수 없다. 에디터가 Transaction을 닫기 직전에 만든다.
        if (auto* subsystem = world.GetSubsystem<TerrainWorldSubsystem>()) {
            subsystem->NotePatchWantsLayer(*this);
        }
    }

    OnPatchValueAssigned();
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
