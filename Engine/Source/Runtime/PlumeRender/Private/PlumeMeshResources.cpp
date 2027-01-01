#include "PlumeMeshResources.h"

#include <AssetRuntime/AssetManager.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <Plume/PlumeMeshEntry.h>
#include <PlumeRender/PlumeRenderAssetLookup.h>

#include "PlumeRenderLog.h"

namespace rocks {

namespace {

// 이 상태가 lease 오류를 알린 메시 에셋인가(아니면 적는다 — 적지 못해도 알린다).
bool MeshLeaseFirstWarning(PlumeMeshRendererState& mesh, AssetId asset) noexcept {
    for (const AssetId& warned : mesh.leaseWarned) {
        if (warned == asset) {
            return false;
        }
    }

    (void)mesh.leaseWarned.TryPushBack(asset);
    return true;
}

// 원소 하나의 섹션 머티리얼 칸을 더한다(슬롯마다 하나).
void MeshAppendMaterials(const PlumeRenderAssetLookup& lookup, StringView system,
                         const PlumeRendererState& state, PlumeMeshRendererState& mesh,
                         const PlumeMeshEntry& entry, Array<SceneMaterialRef>& materials) noexcept {
    for (const ObjectHandle material : entry.materials) {
        AssetId asset;
        if (!material.IsNull()) {
            asset = lookup.MaterialAsset(material);
            if (asset.IsNull() && !mesh.materialWarned) {
                mesh.materialWarned = true;
                Log::Warning(
                    LogPlumeRender,
                    "Plume system {System} Mesh renderer {Renderer} mesh {Element} section "
                    "material is not a material asset; it is drawn with the default "
                    "material",
                    system, state.index, entry.sourceIndex);
            }
        }

        (void)materials.TryPushBack(SceneMaterialRef(asset));
    }
}

} // namespace

Result<void> PlumeCollectMeshResources(const PlumeRenderAssetLookup& lookup, StringView system,
                                       Span<PlumeRendererState> states,
                                       Array<SceneMaterialRef>& materials,
                                       Array<ParticleMeshKey>& meshes,
                                       Array<PlumeSentMeshKey>& meshKeys, Array<AssetLease>& leases,
                                       Array<PlumeResourceGroupRange>& groups) noexcept {
    leases.Clear();
    // lease 주소가 움직이지 않게 먼저 다 잡는다(원소마다 하나). 칸 목록도 미리 잡아 더하기가
    // 실패하지 않는다.
    usize entryCount = 0;
    usize materialCount = 0;
    usize meshCount = 0;
    for (const PlumeRendererState& state : states) {
        if (state.kind != PlumeRendererKind::Mesh) {
            continue;
        }

        for (const PlumeMeshEntry& entry : state.mesh.entries) {
            ++entryCount;
            materialCount += entry.materials.Size();
            meshCount += static_cast<usize>(entry.lodCount > 0 ? entry.lodCount : 0);
        }
    }

    if (auto reserved = leases.TryReserve(entryCount); !reserved) {
        return reserved;
    }

    if (auto reserved = materials.TryReserve(materials.Size() + materialCount); !reserved) {
        return reserved;
    }

    if (auto reserved = meshes.TryReserve(meshes.Size() + meshCount); !reserved) {
        return reserved;
    }

    if (auto reserved = meshKeys.TryReserve(meshKeys.Size() + meshCount); !reserved) {
        return reserved;
    }

    for (usize index = 0; index < states.Size(); ++index) {
        PlumeRendererState& state = states[index];
        if (state.kind != PlumeRendererKind::Mesh) {
            continue;
        }

        PlumeMeshRendererState& mesh = state.mesh;
        PlumeResourceGroupRange& group = groups[index];
        group.materialBegin = static_cast<uint32>(materials.Size());
        group.materialCount = 0;
        group.meshBegin = static_cast<uint32>(meshes.Size());
        group.meshCount = 0;
        for (const PlumeMeshEntry& entry : mesh.entries) {
            MeshAppendMaterials(lookup, system, state, mesh, entry, materials);
            group.materialCount += static_cast<uint32>(entry.materials.Size());
            const AssetId asset = lookup.MeshAsset(entry.mesh);
            const AssetLease* lease = nullptr;
            if (!asset.IsNull()) {
                auto acquired = lookup.AcquireMeshLease(asset);
                if (!acquired) {
                    if (acquired.Error() == ErrorCode::OutOfMemory) {
                        return Result<void>::Failure(acquired.Error());
                    }

                    if (MeshLeaseFirstWarning(mesh, asset)) {
                        Log::Warning(LogPlumeRender,
                                     "Plume system {System} Mesh renderer {Renderer} mesh "
                                     "{Element} was not leased ({Error}); the render cache "
                                     "requests it by asset id",
                                     system, state.index, entry.sourceIndex,
                                     ErrorCodeName(acquired.Error()));
                    }
                } else if (acquired.Value().IsValid()) {
                    (void)leases.TryPushBack(Move(acquired.Value()));
                    lease = &leases.Last();
                }
            }

            const ObjectHandle version = lease != nullptr ? lease->Object() : ObjectHandle();
            for (int32 lod = 0; lod < entry.lodCount; ++lod) {
                const uint32 renderLod = static_cast<uint32>(entry.firstLod + lod);
                (void)meshes.TryPushBack(ParticleMeshKey{asset, renderLod, lease});
                (void)meshKeys.TryPushBack(PlumeSentMeshKey{asset, renderLod, version});
                ++group.meshCount;
            }
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
