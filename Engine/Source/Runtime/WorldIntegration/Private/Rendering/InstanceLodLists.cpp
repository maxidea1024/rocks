#include <WorldIntegration/Rendering/InstanceLodLists.h>

#include <Core/Assert.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Memory/FrameArena.h>
#include <Core/Move.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <WorldIntegration/Components/MeshComponent.h>
#include <WorldIntegration/Materials/MaterialRenderInfo.h>
#include <WorldIntegration/Rendering/RenderSceneConnection.h>

namespace rocks {

namespace {

inline constexpr LogCategory LogInstanceLods{"WorldIntegration.InstanceLods"};

static_assert(render::RenderMaxInstanceLods == StaticMeshMaxLods);

} // namespace

InstanceLodLists::InstanceLodLists(Allocator& allocator) noexcept
    : allocator_(allocator), lists_(allocator), freeLists_(allocator) {
}

Result<uint32> InstanceLodLists::Create(const InstanceLodSource& source,
                                        Span<const float> screenSizes) noexcept {
    using Created = Result<uint32>;
    if (source.lodCount == 0 || source.lodCount > render::RenderMaxInstanceLods) {
        return Created::Failure(ErrorCode::InvalidArgument);
    }

    auto made = UniquePtr<List>::TryMake(allocator_, allocator_);
    if (!made) {
        return Created::Failure(made.Error());
    }

    List& list = *made.Value();
    if (auto sized = list.lods.TryResize(source.lodCount); !sized) {
        return Created::Failure(sized.Error());
    }

    list.source = source;
    list.users = 1;
    list.revision = ++lastRevision_;
    list.textureRevision = list.revision;
    for (uint32 index = 0; index < source.lodCount; ++index) {
        const uint32 lod = source.firstLod + index;
        list.lods[index].mesh =
            RenderMeshKey{source.mesh, lod, RenderMeshKind::Static, source.version};
        list.lods[index].screenSize = lod < screenSizes.Size() ? screenSizes[lod] : 0.0f;
    }

    if (freeLists_.IsEmpty()) {
        // 놓을 때 실패하지 않게 빈자리 목록의 용량을 함께 잡는다.
        if (auto reserved = freeLists_.TryEnsureCapacity(lists_.Size() + 1); !reserved) {
            return Created::Failure(reserved.Error());
        }

        if (auto added = lists_.TryPushBack(Move(made.Value())); !added) {
            return Created::Failure(added.Error());
        }

        ++liveCount_;
        return Created::Success(static_cast<uint32>(lists_.Size() - 1));
    }

    const uint32 index = freeLists_.Last();
    (void)freeLists_.TryPopBack();
    lists_[index] = Move(made.Value());
    ++liveCount_;
    return Created::Success(index);
}

uint32 InstanceLodLists::AddUser(uint32 list) noexcept {
    if (list != None) {
        ROCKS_ASSERT(lists_[list]->users != 0);
        ++lists_[list]->users;
    }

    return list;
}

void InstanceLodLists::Release(uint32& list) noexcept {
    if (list == None) {
        return;
    }

    List& entry = *lists_[list];
    ROCKS_ASSERT(entry.users != 0);
    --entry.users;
    releasedCount_ += entry.users == 0 ? 1u : 0u;
    list = None;
}

const InstanceLodSource& InstanceLodLists::SourceOf(uint32 list) const noexcept {
    return lists_[list]->source;
}

Result<void> InstanceLodLists::Prepare(uint32 list, RenderSceneConnection& connection,
                                       const AssetLease* held,
                                       const MeshComponent& component) noexcept {
    List& entry = *lists_[list];
    if (entry.complete) {
        return Result<void>::Success();
    }

    // 하나가 실패해도 나머지는 올리기 시작한다.
    Result<void> first = Result<void>::Success();
    bool complete = true;
    for (Lod& lod : entry.lods) {
        if (lod.state == LodState::Loading) {
            if (auto prepared = PrepareLod(entry, lod, connection, held, component);
                !prepared && first) {
                first = Move(prepared);
            }

            if (lod.state == LodState::Ready) {
                entry.revision = ++lastRevision_;
                entry.textureRevision = entry.revision;
            }
        }

        complete = complete && lod.state != LodState::Loading;
    }

    entry.complete = complete;
    return first;
}

Result<void> InstanceLodLists::PrepareLod(List& list, Lod& lod, RenderSceneConnection& connection,
                                          const AssetLease* held,
                                          const MeshComponent& component) noexcept {
    if (!lod.meshUsed) {
        auto used = connection.UseMesh(lod.mesh, held);
        if (!used) {
            return Result<void>::Failure(used.Error());
        }

        lod.id = used.Value();
        lod.meshUsed = true;
    }

    MeshRenderInfo info;
    if (!connection.FindMesh(lod.mesh, info)) {
        return Result<void>::Success();
    }

    if (info.state == MeshRenderState::Failed || info.state == MeshRenderState::Empty) {
        const ErrorCode error =
            info.state == MeshRenderState::Failed ? info.error : ErrorCode::NotFound;
        Log::Warning(
            LogInstanceLods,
            "LOD {Lod} of mesh {Asset} could not be prepared ({Error}); the other LODs are "
            "drawn instead",
            lod.mesh.lod, lod.mesh.asset, ErrorCodeName(error));
        lod.state = LodState::Dropped;
        return Result<void>::Success();
    }

    if (info.state != MeshRenderState::Ready || info.desc == nullptr) {
        return Result<void>::Success();
    }

    if (!lod.materialsUsed) {
        if (auto used = UseMaterials(list, lod, connection, info.sectionMaterialIndices, component);
            !used) {
            return used;
        }
    }

    if (AreMaterialsReady(list, lod, connection)) {
        lod.state = LodState::Ready;
    }

    return Result<void>::Success();
}

Result<void> InstanceLodLists::UseMaterials(List& list, Lod& lod, RenderSceneConnection& connection,
                                            Span<const uint32> slots,
                                            const MeshComponent& component) noexcept {
    const usize first = list.materials.Size();
    if (auto reserved = list.materials.TryEnsureCapacity(first + slots.Size()); !reserved) {
        return reserved;
    }

    if (auto reserved = list.materialIds.TryEnsureCapacity(first + slots.Size()); !reserved) {
        return reserved;
    }

    for (const uint32 slot : slots) {
        SceneMaterialRef material = component.RenderMaterial(slot);
        // 묶음이 텍스처를 쓰는 크기를 적는다(RenderSceneTextureUses.cpp).
        auto used = connection.UseMaterial(material, MaterialUserKind::Measured);
        if (!used && used.Error() != ErrorCode::OutOfMemory) {
            // 없는 머티리얼은 다시 물어도 같다. 화면과 같이 엔진 기본 머티리얼로 그린다.
            Log::Warning(LogInstanceLods,
                         "LOD {Lod} of mesh {Asset} has a section whose material could not be "
                         "requested ({Error}); it is drawn with the engine default material",
                         lod.mesh.lod, lod.mesh.asset, ErrorCodeName(used.Error()));
            material = SceneMaterialRef{};
            used = Result<render::RenderMaterialId>::Success(render::RenderMaterialId{});
        }

        if (!used) {
            while (list.materials.Size() > first) {
                connection.UnuseMaterial(list.materials.Last(), MaterialUserKind::Measured);
                (void)list.materials.TryPopBack();
                (void)list.materialIds.TryPopBack();
            }

            return Result<void>::Failure(used.Error());
        }

        (void)list.materials.TryPushBack(material);
        (void)list.materialIds.TryPushBack(used.Value());
    }

    lod.firstMaterial = static_cast<uint32>(first);
    lod.materialCount = static_cast<uint32>(slots.Size());
    lod.materialsUsed = true;
    list.textureRevision = ++lastRevision_;
    return Result<void>::Success();
}

bool InstanceLodLists::AreMaterialsReady(List& list, const Lod& lod,
                                         const RenderSceneConnection& connection) noexcept {
    for (uint32 index = 0; index < lod.materialCount; ++index) {
        const SceneMaterialRef& material = list.materials[lod.firstMaterial + index];
        if (material.IsNull()) {
            continue;
        }

        MaterialRenderInfo info;
        if (!connection.FindMaterial(material, info)) {
            return false;
        }

        // 실패한 머티리얼은 기다리지 않는다. 그 섹션은 엔진 기본 머티리얼로 그린다.
        render::RenderMaterialId& id = list.materialIds[lod.firstMaterial + index];
        if (info.state == MaterialRenderState::Failed) {
            id = render::RenderMaterialId{};
            continue;
        }

        if (info.state != MaterialRenderState::Ready ||
            connection.ShaderReadinessOf(material) == RenderSceneShaderReadiness::Waiting) {
            return false;
        }

        id = connection.MaterialIdOf(material);
    }

    return true;
}

bool InstanceLodLists::IsComplete(uint32 list) const noexcept {
    return lists_[list]->complete;
}

bool InstanceLodLists::HasLods(uint32 list) const noexcept {
    for (const Lod& lod : lists_[list]->lods) {
        if (lod.state == LodState::Ready) {
            return true;
        }
    }

    return false;
}

bool InstanceLodLists::HasFirstLod(uint32 list) const noexcept {
    return lists_[list]->lods[0].state == LodState::Ready;
}

uint64 InstanceLodLists::RevisionOf(uint32 list) const noexcept {
    return list != None ? lists_[list]->revision : 0;
}

uint64 InstanceLodLists::TextureRevisionOf(uint32 list) const noexcept {
    return list != None ? lists_[list]->textureRevision : 0;
}

Span<const SceneMaterialRef> InstanceLodLists::MaterialsOf(uint32 list) const noexcept {
    return list != None ? lists_[list]->materials.View() : Span<const SceneMaterialRef>{};
}

Span<const render::RenderMaterialId> InstanceLodLists::MaterialIdsOf(uint32 list) const noexcept {
    return list != None ? lists_[list]->materialIds.View() : Span<const render::RenderMaterialId>{};
}

bool InstanceLodLists::HasMaterialsOf(uint32 list, const RenderSceneConnection& connection,
                                      const MeshComponent& component) const noexcept {
    const List& entry = *lists_[list];
    if (!entry.complete) {
        return false;
    }

    for (const Lod& lod : entry.lods) {
        if (lod.state != LodState::Ready) {
            continue;
        }

        MeshRenderInfo info;
        if (!connection.FindMesh(lod.mesh, info) ||
            info.sectionMaterialIndices.Size() != lod.materialCount) {
            return false;
        }

        for (uint32 section = 0; section < lod.materialCount; ++section) {
            if (component.RenderMaterial(info.sectionMaterialIndices[section]) !=
                entry.materials[lod.firstMaterial + section]) {
                return false;
            }
        }
    }

    return true;
}

bool InstanceLodLists::IsSendable(uint32 list,
                                  const RenderSceneConnection& connection) const noexcept {
    const List& entry = *lists_[list];
    for (const Lod& lod : entry.lods) {
        if (lod.state != LodState::Ready) {
            continue;
        }

        if (!connection.IsMeshSendable(lod.mesh)) {
            return false;
        }

        for (uint32 section = 0; section < lod.materialCount; ++section) {
            const uint32 index = lod.firstMaterial + section;
            if (!entry.materialIds[index].IsNull() &&
                !connection.IsMaterialSendable(entry.materials[index])) {
                return false;
            }
        }
    }

    return true;
}

Result<Span<const render::RenderInstanceLod>> InstanceLodLists::Build(FrameArena& arena,
                                                                      uint32 list) const noexcept {
    using Built = Result<Span<const render::RenderInstanceLod>>;
    const List& entry = *lists_[list];
    auto lods = arena.TryNewArray<render::RenderInstanceLod>(entry.lods.Size());
    auto materials = arena.TryNewArray<render::RenderMaterialId>(entry.materialIds.Size());
    if (!lods || !materials) {
        return Built::Failure(!lods ? lods.Error() : materials.Error());
    }

    for (usize index = 0; index < entry.materialIds.Size(); ++index) {
        materials.Value()[index] = entry.materialIds[index];
    }

    usize count = 0;
    for (const Lod& lod : entry.lods) {
        if (lod.state == LodState::Ready) {
            lods.Value()[count++] = render::RenderInstanceLod{
                lod.mesh.lod, lod.id,
                Span<const render::RenderMaterialId>(materials.Value().Data() + lod.firstMaterial,
                                                     lod.materialCount),
                lod.screenSize};
        }
    }

    return Built::Success(Span<const render::RenderInstanceLod>(lods.Value().Data(), count));
}

void InstanceLodLists::Flush(RenderSceneConnection& connection) noexcept {
    for (uint32 index = 0; releasedCount_ != 0 && index < lists_.Size(); ++index) {
        if (!lists_[index] || lists_[index]->users != 0) {
            continue;
        }

        for (const SceneMaterialRef& material : lists_[index]->materials) {
            connection.UnuseMaterial(material, MaterialUserKind::Measured);
        }

        for (const Lod& lod : lists_[index]->lods) {
            if (lod.meshUsed) {
                connection.UnuseMesh(lod.mesh);
            }
        }

        lists_[index].Reset();
        // 용량은 Create가 잡았다.
        (void)freeLists_.TryPushBack(index);
        --releasedCount_;
        --liveCount_;
    }
}

} // namespace rocks
