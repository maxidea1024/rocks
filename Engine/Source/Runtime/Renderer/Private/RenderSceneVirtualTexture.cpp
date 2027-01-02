#include <Renderer/RenderScene.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Hash/TypeHash.h>
#include <Core/Math/MathUtility.h>
#include <Platform/Memory.h>
#include <Renderer/RenderMaterialTable.h>
#include <Renderer/RenderMeshTable.h>
#include <Renderer/RendererLog.h>
#include <Renderer/VirtualTextureDamage.h>

// 행의 LOD 목록과, 장면의 물체가 가상 텍스처에 그리는 그림과, 게임이 부른 다시 그리기, 미리
// 부르기다(Docs/Design/ VirtualTexture 6.2.1절, 8.3–8.4절).
namespace rocks::render {

namespace {

void ReportUnknownVolume(const char* command, RenderVirtualTextureVolumeId id) noexcept {
    Log::Error(LogRenderer,
               "Render virtual texture {Command} ignored: volume {Index}:{Generation} is not live",
               command, id.slot.index, id.slot.generation);
}

Box<double> PageBoxOf(const BoxSphereBounds<double>& bounds) noexcept {
    return Box<double>(bounds.origin - bounds.boxExtent, bounds.origin + bounds.boxExtent);
}

uint64 HashOf(uint64 hash, double value) noexcept {
    return HashCombine(hash, platform::BitCast<uint64>(value));
}

template <class Vector>
uint64 HashVector2(uint64 hash, const Vector& value) noexcept {
    return HashOf(HashOf(hash, value.x), value.y);
}

template <class Vector>
uint64 HashVector3(uint64 hash, const Vector& value) noexcept {
    return HashOf(HashVector2(hash, value), value.z);
}

// 곡선이 정하는 그림의 해시다. Polyte의 culling 값은 그림이 아니다.
uint64 HashSpline(uint64 hash, const RenderSplineMeshDesc& spline) noexcept {
    hash = HashVector3(hash, spline.startPosition);
    hash = HashVector3(hash, spline.endPosition);
    hash = HashVector3(hash, spline.startTangent);
    hash = HashVector3(hash, spline.endTangent);
    hash = HashVector2(hash, spline.startScale);
    hash = HashVector2(hash, spline.endScale);
    hash = HashVector2(hash, spline.startOffset);
    hash = HashVector2(hash, spline.endOffset);
    hash = HashOf(HashOf(hash, spline.startRoll), spline.endRoll);
    hash = HashVector3(hash, spline.upDirection);
    hash = HashOf(HashOf(hash, spline.meshLow), spline.meshRange);
    hash = HashOf(HashOf(hash, spline.minRatio), spline.maxRatio);
    return HashCombine(hash, (static_cast<uint64>(spline.forwardAxis) << 1) |
                                 (spline.smoothInterpolation ? 1u : 0u));
}

// lods를 받을 수 있으면 nullptr, 아니면 까닭(영어 상수)이다.
const char* LodsViolation(bool drawsLods, Span<const RenderInstanceLod> lods,
                          const RenderMeshTable& meshes,
                          const RenderMaterialTable& materials) noexcept {
    if (!drawsLods) {
        return "the instance neither is an instance group nor draws into virtual textures";
    }

    if (lods.Size() > RenderMaxInstanceLods) {
        return "there are too many LODs";
    }

    for (usize index = 0; index < lods.Size(); ++index) {
        const RenderInstanceLod& lod = lods[index];
        if (index != 0 && lod.lod <= lods[index - 1].lod) {
            return "the LODs are not in ascending order";
        }

        if (lod.lod >= RenderMaxInstanceLods || !math::IsFinite(lod.screenSize) ||
            lod.screenSize < 0.0f) {
            return "a LOD number is too large, or a screen size is negative or not finite";
        }

        const RenderMesh* const mesh = meshes.Find(lod.mesh);
        if (mesh == nullptr) {
            return "a LOD mesh id is not live";
        }

        if (mesh->boneCount != 0) {
            return "a LOD mesh is skinned";
        }

        if (lod.sectionMaterials.Size() != mesh->sections.Size()) {
            return "section material count of a LOD differs from its mesh";
        }

        for (const RenderMaterialId material : lod.sectionMaterials) {
            if (!material.IsNull() && !materials.Contains(material)) {
                return "a section material id of a LOD is not live";
            }
        }
    }

    return nullptr;
}

} // namespace

void RenderScene::ApplyInstanceLods(const SceneChangeList& changes, RenderMeshTable& meshes,
                                    RenderMaterialTable& materials, uint64 frame) noexcept {
    for (const RenderInstanceLods& update : changes.instanceLods) {
        if (!CheckLive(update.id, "LOD list")) {
            continue;
        }

        const uint32 row = update.id.slot.index;
        const VirtualTexturePrimitive* const painted = virtualTextureRows_.Find(row);
        const bool drawsLods =
            InstanceGroup(row) != nullptr || (painted != nullptr && painted->canDraw);
        if (const char* reason = LodsViolation(drawsLods, update.lods, meshes, materials);
            reason != nullptr) {
            Violation("LOD list", update.id, reason);
            continue;
        }

        for (const RenderInstanceLod& lod : update.lods) {
            meshes.AddUser(lod.mesh);
            for (const RenderMaterialId material : lod.sectionMaterials) {
                if (!material.IsNull()) {
                    materials.AddUser(material);
                }
            }
        }

        ReleaseInstanceLods(row, meshes, materials);
        instanceLods_.Set(row, update.lods);
        virtualTextureRows_.Touch(row);
        const bool drewLods = DrawLodCount(row) > 1;
        ResetRowLods(row, meshes);
        if (!drewLods && DrawLodCount(row) == 1) {
            continue;
        }

        // 순번이 같아도 메시가 다를 수 있다. 그림자 캐시가 옛 LOD의 깊이를 남기지 않게 한다.
        if (RebuildDrawItems(row, materials)) {
            MarkDirty(row, frame);
        }

        MarkRowShape(row, frame);
    }
}

void RenderScene::ReleaseInstanceLods(uint32 row, RenderMeshTable& meshes,
                                      RenderMaterialTable& materials) noexcept {
    for (const SceneInstanceLod& lod : instanceLods_.Lods(row)) {
        meshes.RemoveUser(lod.mesh);
        for (const RenderMaterialId material : instanceLods_.Materials(row, lod)) {
            if (!material.IsNull()) {
                materials.RemoveUser(material);
            }
        }
    }
}

void RenderScene::TouchInstanceLods(const RenderMaterialTable& materials, bool all) noexcept {
    for (const uint32 row : virtualTextureRows_.Rows()) {
        bool changed = all;
        for (const SceneInstanceLod& lod : instanceLods_.Lods(row)) {
            for (const RenderMaterialId material : instanceLods_.Materials(row, lod)) {
                changed =
                    changed || materials.ChangeOf(material) == RenderMaterialChange::Structure;
            }
        }

        if (changed) {
            virtualTextureRows_.Touch(row);
        }
    }
}

uint64 RenderScene::VirtualTextureStamp(uint32 row,
                                        const RenderMaterialTable& materials) const noexcept {
    const VirtualTexturePrimitive& primitive = *virtualTextureRows_.Find(row);
    // 페이지마다 그릴지와 LOD, 순서를 정하는 값이다.
    uint64 stamp =
        HashCombine((uint64{drawsBackFaces_[row]} << 24) |
                        (static_cast<uint64>(static_cast<uint8>(primitive.lodBias)) << 16) |
                        (uint64{primitive.cullMips} << 8) | primitive.minCoverage,
                    static_cast<uint32>(sortPriority_[row]));
    for (const double value : localToWorld_[row].m) {
        stamp = HashOf(stamp, value);
    }

    // 머티리얼이 Actor의 위치를 읽을 수 있다. WPO는 페이지에 그리지 않는다(6.1절).
    stamp = HashVector3(stamp, actorWorldPosition_[row]);
    if (IsSplineMesh(row)) {
        stamp = HashSpline(stamp, splines_[row]->current);
    }

    stamp = HashCombine(stamp, CustomPrimitiveDataHash(row));

    bool usesDefault = false;
    const auto addSection = [&](RenderMaterialId id, SectionMaterialChoice choice,
                                uint32 hiding) noexcept {
        const RenderMaterial* const material = materials.Find(id);
        stamp = HashCombine(stamp, HashCombine(id.slot.index, id.slot.generation));
        if (material != nullptr) {
            stamp = HashCombine(stamp, material->structureRevision);
            stamp = HashCombine(stamp, material->lateTextureRevision);
        }

        stamp = HashCombine(stamp, (uint64{hiding} << 8) | static_cast<uint64>(choice));
        usesDefault = usesDefault || choice == SectionMaterialChoice::EngineDefault;
    };
    const auto addMesh = [&stamp](RenderMeshId mesh) noexcept {
        stamp = HashCombine(stamp, HashCombine(mesh.slot.index, mesh.slot.generation));
    };
    const Span<const SceneInstanceLod> lods = instanceLods_.Lods(row);
    if (lods.IsEmpty()) {
        addMesh(mesh_[row]);
        const RowSections& sections = rows_[row];
        for (usize section = 0; section < sections.states.Size(); ++section) {
            // 윤곽선만 바꾸는 선택 표시는 그림이 아니다.
            const SectionState& state = sections.states[section];
            addSection(sections.materials[section], state.choice,
                       state.flags & (RenderSectionHidden | SectionDisabledByMesh));
        }
    }

    // 목록이 있으면 인스턴스의 메시는 그리지 않는다. 그래서 그 LOD가 바뀌어도 그림이 같다.
    for (const SceneInstanceLod& lod : lods) {
        stamp = HashCombine(stamp, lod.lod);
        addMesh(lod.mesh);
        for (const RenderMaterialId material : instanceLods_.Materials(row, lod)) {
            addSection(material, ChooseMeshSectionMaterial(materials, material, false).choice, 0);
        }
    }

    if (usesDefault) {
        addSection(materials.EngineDefault(), SectionMaterialChoice::Own, 0);
    }

    return stamp;
}

bool RenderScene::DrawsInVirtualTextures(uint32 row) const noexcept {
    // Flags는 주 pass의 값이라 게임이 보낸 플래그를 본다.
    const VirtualTexturePrimitive& primitive = *virtualTextureRows_.Find(row);
    return primitive.canDraw && (primitive.flags & RenderInstanceVisible) != 0 && HasInstances(row);
}

void RenderScene::CollectVirtualTextureDamage(const RenderMaterialTable& materials) noexcept {
    for (const uint32 row : virtualTextureRows_.TouchedRows()) {
        if (virtualTextureRows_.Find(row) == nullptr) {
            continue;
        }

        const bool draws = DrawsInVirtualTextures(row);
        virtualTextureRows_.Settle(row, draws, draws ? VirtualTextureStamp(row, materials) : 0,
                                   PageBoxOf(meshBounds_[row]));
    }

    virtualTextureRows_.FinishSettling();
    terrainVirtualTextures_.CollectDamage(terrains_, materials, virtualTextureVolumes_);
}

void RenderScene::ApplyVirtualTextureRequests(const SceneChangeList& changes) noexcept {
    VirtualTextureDamage& damage = virtualTextureRows_.Damage();
    for (const RenderVirtualTextureInvalidate& request : changes.virtualTextureInvalidates) {
        const RenderVirtualTextureVolumeDesc* const volume =
            virtualTextureVolumes_.Find(request.volume);
        if (volume == nullptr) {
            ReportUnknownVolume("invalidate", request.volume);
            continue;
        }

        const bool high = request.priority == VirtualTextureInvalidatePriority::High;
        if (request.everything) {
            damage.AddAll(volume->texture, high);
        } else {
            damage.Add(Span<const RenderVirtualTextureId>(&volume->texture, 1), request.world,
                       high);
        }
    }

    // 취소한 것이 자리를 차지하지 않게 한다.
    for (usize index = virtualTexturePreloads_.Size(); index > 0; --index) {
        if (!virtualTexturePreloads_[index - 1].source->IsWaiting()) {
            (void)virtualTexturePreloads_.TryRemoveAt(index - 1);
        }
    }

    for (const RenderVirtualTexturePreload& request : changes.virtualTexturePreloads) {
        const RenderVirtualTextureVolumeDesc* const volume =
            virtualTextureVolumes_.Find(request.volume);
        if (volume == nullptr) {
            ReportUnknownVolume("preload", request.volume);
            request.source->Fail(ErrorCode::NotFound);
            continue;
        }

        if (virtualTexturePreloads_.Size() >= MaxPendingVirtualTexturePreloads) {
            request.source->Fail(ErrorCode::CapacityExceeded);
            continue;
        }

        if (auto added = virtualTexturePreloads_.TryPushBack(VirtualTexturePreloadRequest{
                volume->texture, request.world, request.level, request.source});
            !added) {
            request.source->Fail(added.Error());
        }
    }
}

void RenderScene::FailVirtualTexturePreloads(ErrorCode error) noexcept {
    for (const VirtualTexturePreloadRequest& request : virtualTexturePreloads_) {
        request.source->Fail(error);
    }

    virtualTexturePreloads_.Clear();
}

} // namespace rocks::render
