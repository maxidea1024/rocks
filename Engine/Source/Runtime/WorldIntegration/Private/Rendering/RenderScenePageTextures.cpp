#include <WorldIntegration/Rendering/RenderSceneSubsystem.h>

#include "VirtualTexturePageTexels.h"

#include <Core/Math/MathUtility.h>
#include <WorldIntegration/Components/MeshComponent.generated.h>
#include <WorldIntegration/Components/MeshComponent.h>
#include <WorldIntegration/Rendering/RenderSceneConnection.h>
#include <WorldIntegration/Rendering/VirtualTextureReferences.h>
#include <WorldIntegration/Textures/TextureUseRecorder.h>

// 가상 텍스처의 페이지에 그리는 물체와 지형이 텍스처를 얼마나 크게 쓰는지 적고, 텍스처가 선명해지면
// 페이지를 다시 그리게 한다(Docs/Design/TextureStreaming 5.10.6절). 화면의 쓰임과 따로 사용자를
// 하나 더 둔다. 필요한 크기는 카메라와 상관없이 볼륨의 texel이 정한다.
namespace rocks {

namespace {

// texel이 덮는 길이의 하한이다. 볼륨이 지형과 거의 수직이면 길이가 0에 가깝다. 그때는 배율이 커져
// 모든 mip을 요구한다.
constexpr double SmallestPageTexel = 1.0e-9;

bool Contains(Span<const render::RenderVirtualTextureId> textures,
              render::RenderVirtualTextureId texture) noexcept {
    for (const render::RenderVirtualTextureId& listed : textures) {
        if (listed == texture) {
            return true;
        }
    }

    return false;
}

} // namespace

double RenderSceneSubsystem::PageTexelLength(Span<const render::RenderVirtualTextureId> textures,
                                             const Vec3d& up) const noexcept {
    const render::RenderVirtualTextureTileSettings& settings =
        connection_->VirtualTextureTileSettings();
    double shortest = 0.0;
    virtualTextureVolumes_.ForEachLive(
        [&](render::RenderVirtualTextureVolumeId,
            const render::RenderVirtualTextureVolumeDesc& volume) noexcept {
            const double length = Contains(textures, volume.texture)
                                      ? VirtualTexturePageTexelLength(volume, settings)
                                      : 0.0;
            if (length > 0.0) {
                const double along = math::Max(
                    length * VirtualTextureTiltScale(volume.localToWorld, up), SmallestPageTexel);
                shortest = shortest > 0.0 ? math::Min(shortest, along) : along;
            }
        });
    return shortest;
}

void RenderSceneSubsystem::NotePageChanges() noexcept {
    const uint64 volumes = virtualTextureVolumes_.Revision();
    const uint64 settings = connection_->VirtualTextureTileSettingsRevision();
    const bool changesSize = volumes != pageVolumesSeen_ || settings != pageSettingsSeen_;
    pageVolumesSeen_ = volumes;
    pageSettingsSeen_ = settings;
    if (!changesSize && changedRuntimeMaterials_ == nullptr) {
        return;
    }

    for (Primitive& primitive : primitives_) {
        TextureUserRecord& record = primitive.pageTextures;
        if (!primitive.drawsPages || record.usesDirty) {
            continue;
        }

        record.usesDirty = changesSize || HasChangedRuntimeTextures(primitive.materials.View());
        const auto note = [&](const RenderMeshKey&,
                              Span<const SceneMaterialRef> materials) noexcept {
            record.usesDirty = record.usesDirty || HasChangedRuntimeTextures(materials);
        };
        virtualTextureLods_.ForEachReadyLod(primitive.virtualTextureLods, note);
        virtualTextureLods_.ForEachReadyLod(primitive.virtualTextureLodsSent, note);
    }

    // 런타임 머티리얼은 Prepare가 화면의 기록과 함께 본다.
    for (TerrainEntry& entry : terrains_) {
        entry.pageTextures.usesDirty = entry.pageTextures.usesDirty || changesSize;
    }
}

VirtualTextureIds RenderSceneSubsystem::VirtualTexturesOf(ObjectHandle component) noexcept {
    VirtualTextureIds textures;
    (void)world_->With<MeshComponent>(component, [&textures](MeshComponent& mesh) noexcept {
        textures = CollectVirtualTextures(mesh.VirtualTextures());
    });
    return textures;
}

// ---- 물체 ----

void RenderSceneSubsystem::RecordPageTextures(TextureUseRecorder& recorder, Primitive& primitive,
                                              ErrorCode& failure) noexcept {
    TextureUserRecord& record = primitive.pageTextures;
    const uint64 lods = virtualTextureLods_.RevisionOf(primitive.virtualTextureLods);
    const uint64 lodsSent = virtualTextureLods_.RevisionOf(primitive.virtualTextureLodsSent);
    record.usesDirty =
        record.usesDirty || lods != primitive.pageLods || lodsSent != primitive.pageLodsSent;
    // 인스턴스와 자세는 알리지 않고 배율을 바꾼다.
    const bool changesQuietly =
        !record.user.IsNull() &&
        (primitive.kind == render::RenderInstanceKind::InstancedStaticMesh ||
         primitive.kind == render::RenderInstanceKind::SkinnedMesh);
    if (!record.usesDirty && !record.moved && !changesQuietly) {
        return;
    }

    primitive.pageLods = lods;
    primitive.pageLodsSent = lodsSent;
    if (auto written = WritePageTextures(recorder, primitive);
        !written && written.Error() != ErrorCode::ShuttingDown) {
        failure = written.Error();
    }
}

Result<void> RenderSceneSubsystem::WritePageTextures(TextureUseRecorder& recorder,
                                                     Primitive& primitive) noexcept {
    TextureUserRecord& record = primitive.pageTextures;
    const VirtualTextureIds textures = VirtualTexturesOf(primitive.component);
    primitive.drawsPages = textures.count != 0;
    const double texel = PageTexelLength(textures.View(), Vec3d(0.0, 0.0, 0.0));
    TextureUserValues values;
    if (texel <= 0.0 || !ReadTextureUser(primitive.component, primitive.kind, values)) {
        // 볼륨이 들어오면 NotePageChanges가 다시 보게 한다.
        ReleaseTextureUser(record);
        record.usesDirty = false;
        record.moved = false;
        return Result<void>::Success();
    }

    values.fixedSize = true;
    values.scale = values.worldScale / texel;
    // 렌더러가 LOD 목록을 받기 전에는 인스턴스의 메시로 그린다. 새 목록을 기다리는 동안에는 보낸
    // 것으로 그린다.
    TextureUserSections sections[1 + 2 * render::RenderMaxVirtualTextureLods];
    usize count = 0;
    if (primitive.virtualTextureLodsSent == VirtualTextureLodLists::None) {
        sections[count].mesh = primitive.sceneMesh ? nullptr : &primitive.mesh;
        sections[count].materials = primitive.materials.View();
        sections[count].drawn = primitive.materialIds.View();
        ++count;
    }

    const auto add = [&](const RenderMeshKey& mesh,
                         Span<const SceneMaterialRef> materials) noexcept {
        sections[count].mesh = &mesh;
        sections[count].materials = materials;
        ++count;
    };
    virtualTextureLods_.ForEachReadyLod(primitive.virtualTextureLodsSent, add);
    if (primitive.virtualTextureLods != primitive.virtualTextureLodsSent) {
        virtualTextureLods_.ForEachReadyLod(primitive.virtualTextureLods, add);
    }

    return WriteTextureUse(recorder, values, Span<const TextureUserSections>(sections, count),
                           record);
}

void RenderSceneSubsystem::RedrawPages(const Primitive& primitive) noexcept {
    const TextureUserPlace& place = primitive.pageTextures.place;
    const double margin = static_cast<double>(place.margin);
    const Box<double> world(place.bounds.min - Vec3d(margin, margin, margin),
                            place.bounds.max + Vec3d(margin, margin, margin));
    const VirtualTextureIds textures = VirtualTexturesOf(primitive.component);
    virtualTextureVolumes_.InvalidateTextures(textures.View(), world,
                                              render::VirtualTextureInvalidatePriority::Normal);
}

// ---- 지형 ----

void RenderSceneSubsystem::RecordTerrainPages(TextureUseRecorder& recorder, TerrainEntry& entry,
                                              ErrorCode& failure) noexcept {
    TextureUserRecord& record = entry.pageTextures;
    if (!record.usesDirty && !record.moved) {
        return;
    }

    TerrainTextureUser user;
    ReadTerrainTextureUser(entry, user);
    const double texel = PageTexelLength(entry.virtualTextures.View(), user.up);
    if (texel <= 0.0) {
        ReleaseTextureUser(record);
        record.usesDirty = false;
        record.moved = false;
        return;
    }

    user.values.fixedSize = true;
    user.values.scale /= texel;
    auto written = WriteTextureUse(recorder, user.values,
                                   Span<const TextureUserSections>(&user.sections, 1), record);
    if (!written && written.Error() != ErrorCode::ShuttingDown) {
        failure = written.Error();
    }
}

void RenderSceneSubsystem::RedrawTerrainPages(TerrainEntry& entry) noexcept {
    // 아직 보내지 않은 component는 추가가 전체를 그린다.
    if (!entry.addSent || entry.virtualTextures.IsEmpty()) {
        return;
    }

    const int32 last = static_cast<int32>(entry.desc.componentSizeQuads);
    render::RenderTerrainVirtualTextureEdit& edit = entry.virtualTextureEdit;
    edit.movesSurface = !edit.IsEmpty() && edit.movesSurface;
    edit.min = IntVec2(0, 0);
    edit.max = IntVec2(last, last);
    const bool hasOtherChange = entry.dirty && !entry.onlyVirtualTextureEdit;
    MarkTerrainDirty(entry);
    entry.onlyVirtualTextureEdit = !hasOtherChange;
}

} // namespace rocks
