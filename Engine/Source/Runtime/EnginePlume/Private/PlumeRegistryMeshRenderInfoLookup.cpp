#include <EnginePlume/PlumeRegistryMeshRenderInfoLookup.h>

#include <Core/Error.h>
#include <Material/MaterialBase.generated.h>
#include <Material/MaterialBase.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <Object/ObjectRegistry.h>

namespace rocks {

namespace {

using FindResult = Result<PlumeMeshRenderInfoStatus>;

// 메시가 없다는 뜻의 열기 오류면 NotFound, 아니면 그 오류다(PUD220과 같은 나눔).
FindResult RenderInfoFailure(ErrorCode error) noexcept {
    if (error == ErrorCode::NotFound || error == ErrorCode::StaleHandle ||
        error == ErrorCode::Destroyed || error == ErrorCode::TypeMismatch) {
        return FindResult::Success(PlumeMeshRenderInfoStatus::NotFound);
    }

    return FindResult::Failure(error);
}

// 모든 LOD 섹션 materialIndex 가운데 가장 큰 번호 + 1이다(섹션이 없으면 0).
usize RenderInfoSlotCount(const StaticMesh& mesh) noexcept {
    usize count = 0;
    for (const StaticMeshRenderLod& lod : mesh.renderData.lods) {
        for (const MeshRenderSection& section : lod.sections) {
            const usize needed = static_cast<usize>(section.materialIndex) + 1;
            count = needed > count ? needed : count;
        }
    }

    return count;
}

// LOD마다 화면 크기를 채운다. 오류: OutOfMemory.
Result<void> RenderInfoLods(const StaticMesh& mesh, PlumeMeshRenderInfo& out) noexcept {
    const Span<const StaticMeshRenderLod> lods = mesh.renderData.lods.View();
    if (auto reserved = out.lodScreenSizes.TryReserve(lods.Size()); !reserved) {
        return reserved;
    }

    for (const StaticMeshRenderLod& lod : lods) {
        (void)out.lodScreenSizes.TryPushBack(lod.screenSize);
    }

    return Result<void>::Success();
}

} // namespace

FindResult PlumeRegistryMeshRenderInfoLookup::Find(ObjectHandle mesh,
                                                   PlumeMeshRenderInfo& out) const noexcept {
    out.Clear();
    if (mesh.IsNull()) {
        return FindResult::Success(PlumeMeshRenderInfoStatus::NotFound);
    }

    auto borrowed = registry_.Resolve<StaticMesh>(registry_.OwnerAccess(), mesh);
    if (!borrowed) {
        return RenderInfoFailure(borrowed.Error());
    }

    auto value = borrowed.Value().Get();
    if (!value) {
        return RenderInfoFailure(value.Error());
    }

    const StaticMesh& found = *value.Value();
    if (found.renderData.lods.IsEmpty()) {
        return FindResult::Success(PlumeMeshRenderInfoStatus::NoRenderData);
    }

    const usize slotCount = RenderInfoSlotCount(found);
    if (auto reserved = out.slots.TryReserve(slotCount); !reserved) {
        return FindResult::Failure(reserved.Error());
    }

    for (usize slot = 0; slot < slotCount; ++slot) {
        (void)out.slots.TryPushBack(PlumeMeshSlotMaterial{});
    }

    for (const StaticMeshRenderLod& lod : found.renderData.lods) {
        for (const MeshRenderSection& section : lod.sections) {
            out.slots[static_cast<usize>(section.materialIndex)].used = true;
        }
    }

    // 섹션이 쓰는 번호만 메시 슬롯 머티리얼을 둔다(UE NMRP:322–350 — 슬롯 밖이면 빈 handle).
    for (usize slot = 0; slot < slotCount; ++slot) {
        if (out.slots[slot].used && slot < found.materialSlots.Size()) {
            out.slots[slot].material = found.materialSlots[slot].material.Handle();
        }
    }

    // LOD마다 화면 크기다(10.21.5절 — 메시 행의 StaticMeshLoadInfo.lodScreenSizes와 같은 출처).
    if (auto filled = RenderInfoLods(found, out); !filled) {
        out.Clear();
        return FindResult::Failure(filled.Error());
    }

    out.lodCount = static_cast<int32>(found.renderData.lods.Size());
    out.minLod = found.minLod.defaultValue;
    return FindResult::Success(PlumeMeshRenderInfoStatus::Found);
}

bool PlumeRegistryMeshRenderInfoLookup::IsMaterial(ObjectHandle object) const noexcept {
    if (object.IsNull()) {
        return false;
    }

    auto borrowed = registry_.Resolve<MaterialBase>(registry_.OwnerAccess(), object);
    if (!borrowed) {
        return false;
    }

    return static_cast<bool>(borrowed.Value().Get());
}

bool PlumeRegistryMeshRenderInfoLookup::IsLiveMesh(ObjectHandle mesh) const noexcept {
    if (mesh.IsNull()) {
        return false;
    }

    auto borrowed = registry_.Resolve<StaticMesh>(registry_.OwnerAccess(), mesh);
    if (!borrowed) {
        return false;
    }

    return static_cast<bool>(borrowed.Value().Get());
}

} // namespace rocks
