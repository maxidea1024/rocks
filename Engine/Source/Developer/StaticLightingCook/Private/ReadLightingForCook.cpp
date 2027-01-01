#include <StaticLightingCook/ReadLightingForCook.h>

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <AssetRuntime/OutermostPackage.h>
#include <Base/Compiler.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <Object/ObjectRegistry.h>
#include <StaticLighting/LevelLightingData.generated.h>
#include <StaticLighting/LevelLightingData.h>
#include <StaticLightingCook/LevelLightingDataCook.h>
#include <Texture/Texture.generated.h>

#include "LightingCookFail.h"
#include "LightingTextureRoles.h"

namespace rocks {

namespace read_lighting_for_cook {

using static_lighting_cook::AtlasSlot;
using static_lighting_cook::AtlasSlotRole;
using static_lighting_cook::LightingCookFail;
using static_lighting_cook::LightmapAtlasSlotCount;
using static_lighting_cook::LogStaticLightingCook;
using static_lighting_cook::RoleCooked;

// atlas 한 장의 텍스처 객체다(칸 번호 순).
struct AtlasHandles {
    ObjectHandle slots[LightmapAtlasSlotCount]{};
};

// 칸 번호의 id 자리다(번호는 LightmapAtlasSlotCount 미만).
AssetId& SlotId(LightingAtlasTextures& atlas, uint32 slot) noexcept {
    switch (slot) {
    case 0:
        return atlas.hqCoefficients;
    case 1:
        return atlas.lqCoefficients;
    case 2:
        return atlas.skyOcclusion;
    default:
        return atlas.staticShadow;
    }
}

Result<void> CopyInstance(const LightmapInstanceEntry& from, LightmapInstanceEntry& to) noexcept {
    to.key = from.key;
    to.lod = from.lod;
    to.atlas = from.atlas;
    to.lightmapCoordinateScaleBias = from.lightmapCoordinateScaleBias;
    to.shadowmapCoordinateScaleBias = from.shadowmapCoordinateScaleBias;
    for (uint32 index = 0; index < LightmapCoefficientCount; ++index) {
        to.scaleVectors[index] = from.scaleVectors[index];
        to.addVectors[index] = from.addVectors[index];
    }

    to.shadowChannelMask = from.shadowChannelMask;
    to.invUniformPenumbraSize = from.invUniformPenumbraSize;
#if ROCKS_WITH_EDITOR_DATA
    to.owner = from.owner;
    to.ownerIsPlacement = from.ownerIsPlacement;
#endif

    return to.irrelevantLights.TryAppend(from.irrelevantLights.View());
}

Result<void> CopyVolume(const VolumeLightmapEntry& from, VolumeLightmapEntry& to) noexcept {
    to.levelInstance = from.levelInstance;
    const VolumeLightmapData& source = from.data;
    VolumeLightmapData& target = to.data;
    target.bounds = source.bounds;
    target.indirectionDimensions = source.indirectionDimensions;
    target.indirection = source.indirection;
    target.brickSize = source.brickSize;
    target.brickDataDimensions = source.brickDataDimensions;
    target.ambientVector = source.ambientVector;
    for (usize index = 0; index < VolumeLightmapShLayerCount; ++index) {
        target.shCoefficients[index] = source.shCoefficients[index];
    }

    target.skyBentNormal = source.skyBentNormal;
    target.directionalLightShadowing = source.directionalLightShadowing;
    if (auto copied = target.subLevelBrickPositions.TryAppend(source.subLevelBrickPositions.View());
        !copied) {
        return copied;
    }

    return target.indirectionOriginalValues.TryAppend(source.indirectionOriginalValues.View());
}

// data의 표를 out에, atlas의 텍스처 객체를 atlases에 복사한다. 오류: 할당 실패.
Result<void> CopyTables(const LevelLightingData& data, LightingPart& out,
                        Array<AtlasHandles>& atlases) noexcept {
    for (usize index = 0; index < data.atlases.Size(); ++index) {
        AtlasHandles handles;
        for (uint32 slot = 0; slot < LightmapAtlasSlotCount; ++slot) {
            handles.slots[slot] = AtlasSlot(data.atlases[index], slot).Handle();
        }

        if (auto pushed = atlases.TryPushBack(handles); !pushed) {
            return pushed;
        }
    }

    Allocator& allocator = out.instances.GetAllocator();
    for (const LightmapInstanceEntry& entry : data.instances) {
        LightmapInstanceEntry copy(allocator);
        if (auto copied = CopyInstance(entry, copy); !copied) {
            return copied;
        }

        if (auto pushed = out.instances.TryPushBack(Move(copy)); !pushed) {
            return pushed;
        }
    }

    if (auto copied = out.lights.TryAppend(data.lights.View()); !copied) {
        return copied;
    }

    for (const VolumeLightmapEntry& entry : data.volumes) {
        VolumeLightmapEntry copy(allocator);
        if (auto copied = CopyVolume(entry, copy); !copied) {
            return copied;
        }

        if (auto pushed = out.volumes.TryPushBack(Move(copy)); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

// 자료를 열어 표를 복사한다(읽기 Borrow는 이 안에서만).
Result<void> ReadTables(CookContext& context, AssetId lighting, LightingPart& out,
                        Array<AtlasHandles>& atlases) noexcept {
    ObjectRegistry& registry = *context.registry;
    AssetDiagnostic opened;
    auto package = context.dependencies->Open(lighting, &opened);
    if (!package) {
        return LightingCookFail(context, opened.code, package.Error(), lighting);
    }

    auto asset = registry.FindChild(context.access, package.Value(), StringView());
    if (!asset) {
        return LightingCookFail(context, AssetDiagnosticCode::MissingDependency, asset.Error(),
                                lighting);
    }

    auto borrowed = registry.Resolve<LevelLightingData>(context.access, asset.Value());
    if (!borrowed) {
        return LightingCookFail(context,
                                borrowed.Error() == ErrorCode::TypeMismatch
                                    ? AssetDiagnosticCode::TypeMismatch
                                    : AssetDiagnosticCode::None,
                                borrowed.Error(), lighting);
    }

    auto pointer = borrowed.Value().Get();
    if (!pointer) {
        return LightingCookFail(context, AssetDiagnosticCode::None, pointer.Error(), lighting);
    }

    if (auto valid = pointer.Value()->Validate(); !valid) {
        Log::Error(LogStaticLightingCook,
                   "Lighting data {Lighting} of {Asset} is damaged or was baked with another "
                   "format version; bake the lighting again",
                   lighting.value, context.entry->id.value);
        return LightingCookFail(context, AssetDiagnosticCode::CorruptPackage, valid.Error(),
                                lighting);
    }

    auto copied = CopyTables(*pointer.Value(), out, atlases);
    return copied ? Result<void>::Success()
                  : LightingCookFail(context, AssetDiagnosticCode::None, copied.Error());
}

// 텍스처가 자료와 함께 쿠킹 대상이 되는지다. 대상 계산이 자료를 거쳐 저장한 Hard 의존을 따라간다.
bool IsCookedDependency(const CookContext& context, const AssetIndexEntry& lighting,
                        AssetId texture) noexcept {
    for (const PackageDependencyEntry& dependency : lighting.dependencies) {
        if (dependency.asset == texture && dependency.kind == PackageDependencyKind::Hard) {
            return LevelLightingDataCookProcessor().ClassifyCookDependency(
                       lighting, *context.profile, dependency) != CookDependencyRule::Skip;
        }
    }

    return false;
}

// 텍스처 객체의 id를 out.atlases에 적는다(Borrow 밖 — 바깥 끝 조회).
Result<void> NameAtlases(CookContext& context, const AssetIndexEntry& lighting,
                         Span<const AtlasHandles> atlases, LightingPart& out) noexcept {
    for (const AtlasHandles& handles : atlases) {
        LightingAtlasTextures atlas;
        for (uint32 slot = 0; slot < LightmapAtlasSlotCount; ++slot) {
            if (handles.slots[slot].IsNull() ||
                !RoleCooked(AtlasSlotRole(slot), *context.profile)) {
                continue;
            }

            auto id = OutermostPackageId(*context.registry, context.access, handles.slots[slot]);
            if (!id) {
                return LightingCookFail(context, AssetDiagnosticCode::None, id.Error(),
                                        lighting.id);
            }

            if (!IsCookedDependency(context, lighting, id.Value())) {
                Log::Error(LogStaticLightingCook,
                           "Lighting data {Lighting} uses texture {Texture} that its saved "
                           "dependency list or role tags do not contain; bake the lighting again "
                           "or save the lighting data before cooking",
                           lighting.id.value, id.Value().value);
                return LightingCookFail(context, AssetDiagnosticCode::MissingDependency,
                                        ErrorCode::NotFound, id.Value());
            }

            SlotId(atlas, slot) = id.Value();
        }

        if (auto pushed = out.atlases.TryPushBack(atlas); !pushed) {
            return LightingCookFail(context, AssetDiagnosticCode::None, pushed.Error());
        }
    }

    return Result<void>::Success();
}

} // namespace read_lighting_for_cook

Result<void> ReadLightingForCook(CookContext& context, const AssetIndexEntry& lighting,
                                 LightingPart& out) noexcept {
    using namespace read_lighting_for_cook;
    out.atlases.Clear();
    out.instances.Clear();
    out.lights.Clear();
    out.volumes.Clear();
    if (context.allocator == nullptr || context.registry == nullptr || context.entry == nullptr ||
        context.profile == nullptr || context.dependencies == nullptr) {
        return LightingCookFail(context, AssetDiagnosticCode::None, ErrorCode::InvalidArgument);
    }

    Array<AtlasHandles> atlases(*context.allocator);
    if (auto read = ReadTables(context, lighting.id, out, atlases); !read) {
        return read;
    }

    return NameAtlases(context, lighting, atlases.View(), out);
}

} // namespace rocks
