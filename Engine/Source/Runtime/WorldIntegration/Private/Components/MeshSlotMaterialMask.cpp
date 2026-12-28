#include "MeshSlotMaterialMask.h"

#include <AssetRuntime/BulkData.h>
#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Package.h>
#include <Core/Move.h>
#include <EngineAssets/ComponentAssetLoader.h>
#include <Material/MaterialPhysicalMask.h>
#include <Object/ObjectRegistry.h>
#include <PhysicsAssets/PhysicalMaterial.h>
#include <PhysicsAssets/PhysicalMaterialMask.generated.h>
#include <PhysicsAssets/PhysicalMaterialMask.h>
#include <World/WorldLog.h>

// 메시 슬롯과 override 머티리얼의 물리 재질 마스크 읽기다(Docs/Design/PhysicsModule 14.8절).
namespace mesh_slot_material_mask_file {

using namespace rocks;

namespace {

constexpr char DiagMaskUnusable[] = "PhysicalMaterialMaskUnusable";

// 마스크 에셋 하나의 텍셀이다. 그 마스크를 쓰는 메시와 컴포넌트가 나눠 쥔다.
struct SharedMaskData final : ComponentAssetShared {
    // 읽은 마스크와 지금 값이 같은지다. 편집기가 객체를 바꾸면 다르다.
    bool Matches(const PhysicalMaterialMask& mask) const noexcept {
        return data && cells.SameContent(mask.cells) && data->width == mask.width &&
               data->height == mask.height && data->uvChannel == mask.uvChannel &&
               data->addressX == mask.addressX && data->addressY == mask.addressY;
    }

    BulkDataRef cells;
    SharedPtr<const MaterialMaskData> data;
};

using MaskDataResult = Result<SharedPtr<const MaterialMaskData>>;

MaskDataResult Fail(ErrorCode error) noexcept {
    return MaskDataResult::Failure(error);
}

// 마스크 객체가 든 패키지의 bulk로 텍셀을 만든다.
MaskDataResult MakeMaskData(const MeshSlotMaskContext& context, const PhysicalMaterialMask& mask,
                            ObjectHandle object) noexcept {
    ObjectRegistry& registry = context.registry;
    auto outermost = registry.GetOutermost(registry.OwnerAccess(), object);
    if (!outermost) {
        return Fail(outermost.Error());
    }

    auto package = registry.Resolve<Package>(registry.OwnerAccess(), outermost.Value());
    if (!package) {
        return Fail(package.Error());
    }

    auto value = package.Value().Get();
    if (!value) {
        return Fail(value.Error());
    }

    auto bytes = value.Value()->BulkBytes(mask.cells);
    return bytes ? mask.MakeMaskData(context.allocator, bytes.Value()) : Fail(bytes.Error());
}

// 마스크 객체의 텍셀이다. 이미 읽었으면 나눠 쥔다. 그림이 없는 마스크면 null이다.
MaskDataResult AcquireMaskData(const MeshSlotMaskContext& context, ObjectHandle object) noexcept {
    ObjectRegistry& registry = context.registry;
    auto borrowed = registry.Resolve<PhysicalMaterialMask>(registry.OwnerAccess(), object);
    if (!borrowed) {
        return Fail(borrowed.Error());
    }

    auto value = borrowed.Value().Get();
    if (!value) {
        return Fail(value.Error());
    }

    const PhysicalMaterialMask& mask = *value.Value();
    if (!mask.HasMask()) {
        return MaskDataResult::Success(SharedPtr<const MaterialMaskData>());
    }

    const SharedPtr<const SharedMaskData> found =
        context.loader.FindObjectShared<SharedMaskData>(object);
    if (found && found->Matches(mask)) {
        return MaskDataResult::Success(SharedPtr<const MaterialMaskData>(found, found->data.Get()));
    }

    auto data = MakeMaskData(context, mask, object);
    if (!data) {
        return data;
    }

    auto shared = SharedPtr<SharedMaskData>::TryMake(context.allocator);
    if (!shared) {
        return Fail(shared.Error());
    }

    shared.Value()->cells = mask.cells;
    shared.Value()->data = Move(data.Value());
    // 바뀌기 전의 값을 아직 쥔 곳이 있으면 자리가 차 있다. 그때는 나누지 않는다.
    if (!found) {
        if (auto added = context.loader.AddObjectShared(object, shared.Value()); !added) {
            Log::Warning(context.category,
                         "Physical material mask of asset {Asset} is not shared: {Error}",
                         context.asset, ErrorCodeName(added.Error()));
        }
    }

    return MaskDataResult::Success(
        SharedPtr<const MaterialMaskData>(shared.Value(), shared.Value()->data.Get()));
}

SharedPtr<const TriangleMaterialMask> Unused(const MeshSlotMaskContext& context,
                                             ErrorCode error) noexcept {
    Log::Warning(context.category,
                 "Physical material mask of asset {Asset} is not used: {Error} ({Code})",
                 context.asset, ErrorCodeName(error), DiagPhysMaterialUnresolved);
    return SharedPtr<const TriangleMaterialMask>();
}

} // namespace

} // namespace mesh_slot_material_mask_file

namespace rocks {

SharedPtr<const TriangleMaterialMask> ReadMeshSlotMaterialMask(const MeshSlotMaskContext& context,
                                                               ObjectHandle material) noexcept {
    using namespace mesh_slot_material_mask_file;
    if (material.IsNull()) {
        return SharedPtr<const TriangleMaterialMask>();
    }

    ObjectRegistry& registry = context.registry;
    auto resolved = ResolveMaterialPhysicalMask(registry, registry.OwnerAccess(), material);
    if (!resolved) {
        return Unused(context, resolved.Error());
    }

    const MaterialPhysicalMask& handles = resolved.Value();
    if (handles.mask.IsNull()) {
        return SharedPtr<const TriangleMaterialMask>();
    }

    auto data = AcquireMaskData(context, handles.mask);
    if (!data) {
        return Unused(context, data.Error());
    }

    if (!data.Value()) {
        return SharedPtr<const TriangleMaterialMask>();
    }

    auto made = SharedPtr<TriangleMaterialMask>::TryMake(context.allocator);
    if (!made) {
        return Unused(context, made.Error());
    }

    TriangleMaterialMask& mask = *made.Value();
    mask.mask = Move(data.Value());
    for (usize color = 0; color < MaterialMaskColorCount; ++color) {
        if (handles.materials[color].IsNull()) {
            continue;
        }

        BodyMaterial value;
        if (auto read = ReadPhysicalBodyMaterial(registry, registry.OwnerAccess(),
                                                 handles.materials[color], value);
            !read) {
            Log::Warning(context.category,
                         "Physical material {Color} of the mask of asset {Asset} is not used: "
                         "{Error} ({Code})",
                         static_cast<uint64>(color), context.asset, ErrorCodeName(read.Error()),
                         DiagPhysMaterialUnresolved);
            continue;
        }

        mask.SetMaterial(static_cast<MaterialMaskColor>(color), value);
    }

    return SharedPtr<const TriangleMaterialMask>(Move(made.Value()));
}

bool HasMaskUvs(const TriangleMaterialMask& mask, const TriangleUvData* uvs) noexcept {
    return uvs != nullptr && mask.mask && mask.mask->uvChannel < uvs->channelCount;
}

void WarnMissingMaskUvs(const LogCategory& category, AssetId mesh, usize slot,
                        const TriangleMaterialMask& mask, const TriangleUvData* uvs) noexcept {
    using namespace mesh_slot_material_mask_file;
    if (uvs == nullptr) {
        Log::Warning(category,
                     "The physical material mask of material slot {Slot} is not used on static "
                     "mesh {Asset}: turn on Support Physical Material Masks and give the mesh UVs "
                     "({Code})",
                     static_cast<uint64>(slot), mesh, DiagMaskUnusable);
        return;
    }

    Log::Warning(category,
                 "The physical material mask of material slot {Slot} is not used on static mesh "
                 "{Asset}: it reads UV channel {Channel} and the mesh has {Channels} ({Code})",
                 static_cast<uint64>(slot), mesh, mask.mask ? mask.mask->uvChannel : 0u,
                 uvs->channelCount, DiagMaskUnusable);
}

} // namespace rocks
