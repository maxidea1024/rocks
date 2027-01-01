#include "MeshDisplacementInput.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Core/Math/MathUtility.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <Object/ObjectRegistry.h>
#include <Texture/Texture.generated.h>
#include <TextureTools/TextureLinearDecode.h>

#include "MeshCookCommon.h"
#include "StaticMeshCookReference.h"

namespace rocks::mesh_cook {

namespace {

namespace mesh_displacement_input {

// 경고의 setting 값이다(AssetDiagnosticCode::PolyteDisplacement). 2는 MeshCookPolyte.cpp,
// 3은 StaticMeshCookPolyte.cpp가 쓴다.
constexpr uint32 NoTargetErrorWarning = 0;
constexpr uint32 SrgbWarning = 1;

// 메시에서 읽은 슬롯 하나다.
struct SlotMap {
    uint32 slot = 0;
    ObjectHandle texture{};
    float magnitude = 0.0f;
    float center = 0.0f;
};

Result<void> Warn(const CookContext& context, uint32 setting) noexcept {
    auto warned = CookWarn(context, AssetDiagnosticCode::PolyteDisplacement, setting);
    return warned ? Result<void>::Success()
                  : CookFail(context, AssetDiagnosticCode::None, warned.Error());
}

Result<void> ReadSlots(const CookContext& context, ObjectHandle mesh,
                       Array<SlotMap>& out) noexcept {
    auto borrowed = context.registry->Resolve<StaticMesh>(context.access, mesh);
    if (!borrowed) {
        return CookFail(context, AssetDiagnosticCode::None, borrowed.Error());
    }

    auto value = borrowed.Value().Get();
    if (!value) {
        return CookFail(context, AssetDiagnosticCode::None, value.Error());
    }

    const StructRefArray<MeshDisplacementMap>& maps = value.Value()->displacementMaps;
    for (usize slot = 0; slot < maps.Size(); ++slot) {
        const MeshDisplacementMap& map = maps[slot];
        if (map.texture.Handle().IsNull() || map.magnitude == 0.0f) {
            continue;
        }

        if (!math::IsFinite(map.magnitude) || !math::IsFinite(map.center)) {
            return CookFail(context, AssetDiagnosticCode::InvalidSetting,
                            ErrorCode::InvalidArgument, slot);
        }

        const SlotMap read{static_cast<uint32>(slot), map.texture.Handle(), map.magnitude,
                           map.center};
        if (auto pushed = out.TryPushBack(read); !pushed) {
            return CookFail(context, AssetDiagnosticCode::None, pushed.Error());
        }
    }

    return Result<void>::Success();
}

PolyteHeightAddress AddressOf(TextureAddress address) noexcept {
    switch (address) {
    case TextureAddress::Clamp:
        return PolyteHeightAddress::Clamp;
    case TextureAddress::Mirror:
        return PolyteHeightAddress::Mirror;
    case TextureAddress::Border:
        return PolyteHeightAddress::Border;
    case TextureAddress::Wrap:
        break;
    }

    return PolyteHeightAddress::Wrap;
}

Result<void> ReadTexture(CookContext& context, const SlotMap& map,
                         MeshDisplacementSource& out) noexcept {
    auto opened = OpenReferencedAsset(context, map.texture);
    if (!opened) {
        return Result<void>::Failure(opened.Error());
    }

    const AssetId asset = opened.Value().asset;
    auto borrowed = context.registry->Resolve<Texture2D>(context.access, map.texture);
    if (!borrowed) {
        return ReferencedAssetFail(context, asset, AssetDiagnosticCode::MissingDependency,
                                   borrowed.Error(), map.slot);
    }

    auto value = borrowed.Value().Get();
    if (!value) {
        return ReferencedAssetFail(context, asset, AssetDiagnosticCode::None, value.Error(),
                                   map.slot);
    }

    const Texture2D& texture = *value.Value();
    if (texture.source.format == TextureSourceFormat::Invalid || texture.source.numSlices != 1) {
        return ReferencedAssetFail(context, asset, AssetDiagnosticCode::InvalidSource,
                                   ErrorCode::InvalidArgument, map.slot);
    }

    out.slot = map.slot;
    out.asset = asset;
    out.bulk = opened.Value().bulk;
    out.source = texture.source;
    out.settings.width = texture.source.sizeX;
    out.settings.height = texture.source.sizeY;
    out.settings.addressX = AddressOf(texture.addressX);
    out.settings.addressY = AddressOf(texture.addressY);
    out.settings.border = texture.borderColor == TextureBorderColor::OpaqueWhite ? 1.0f : 0.0f;
    out.settings.center = map.center;
    out.settings.magnitude = map.magnitude;
    return texture.srgb != 0 ? Warn(context, SrgbWarning) : Result<void>::Success();
}

} // namespace mesh_displacement_input

} // namespace

bool MayDisplace(const StaticMesh& mesh) noexcept {
    if (!mesh.virtualGeometry.enabled || !(mesh.virtualGeometry.trimRelativeError > 0.0f)) {
        return false;
    }

    for (usize slot = 0; slot < mesh.displacementMaps.Size(); ++slot) {
        const MeshDisplacementMap& map = mesh.displacementMaps[slot];
        if (!map.texture.Handle().IsNull() && map.magnitude != 0.0f) {
            return true;
        }
    }

    return false;
}

Result<void> CollectMeshDisplacement(CookContext& context, ObjectHandle mesh,
                                     const VirtualGeometrySettings& settings,
                                     Array<MeshDisplacementSource>& out) noexcept {
    using namespace mesh_displacement_input;
    out.Clear();
    Array<SlotMap> slots(*context.allocator);
    if (auto read = ReadSlots(context, mesh, slots); !read || slots.IsEmpty()) {
        return read;
    }

    if (!(settings.trimRelativeError > 0.0f)) {
        return Warn(context, NoTargetErrorWarning);
    }

    for (const SlotMap& slot : slots) {
        MeshDisplacementSource source;
        if (auto read = ReadTexture(context, slot, source); !read) {
            return read;
        }

        if (auto pushed = out.TryPushBack(source); !pushed) {
            return CookFail(context, AssetDiagnosticCode::None, pushed.Error());
        }
    }

    return Result<void>::Success();
}

void WriteMeshDisplacementKey(NuggetKeyWriter& writer, Span<const MeshDisplacementSource> sources,
                              const VirtualGeometrySettings& settings) noexcept {
    if (sources.IsEmpty()) {
        return;
    }

    writer.WriteI64(settings.displacementUvChannel);
    writer.WriteList(sources.Size());
    for (const MeshDisplacementSource& source : sources) {
        const PolyteHeightMapSettings& map = source.settings;
        writer.WriteU32(source.slot);
        writer.WriteU32(static_cast<uint32>(source.source.format));
        writer.WriteU32(map.width);
        writer.WriteU32(map.height);
        writer.WriteDigest(source.source.bulk.hash);
        writer.WriteU32(static_cast<uint32>(map.addressX));
        writer.WriteU32(static_cast<uint32>(map.addressY));
        writer.WriteF32(map.border);
        writer.WriteF32(map.center);
        writer.WriteF32(map.magnitude);
    }
}

Result<void> LoadMeshDisplacement(CookContext& context, Span<const MeshDisplacementSource> sources,
                                  MeshDisplacementMaps& out) noexcept {
    Allocator& allocator = *context.allocator;
    // slots가 maps의 원소를 가리키므로 자리를 먼저 모두 잡는다.
    if (auto reserved = out.maps.TryReserve(sources.Size()); !reserved) {
        return CookFail(context, AssetDiagnosticCode::None, reserved.Error());
    }

    if (!sources.IsEmpty()) {
        if (auto sized = out.slots.TryResize(usize{sources[sources.Size() - 1].slot} + 1); !sized) {
            return CookFail(context, AssetDiagnosticCode::None, sized.Error());
        }
    }

    for (const MeshDisplacementSource& source : sources) {
        const auto fail = [&](ErrorCode error) noexcept {
            return ReferencedAssetFail(context, source.asset,
                                       error == ErrorCode::OutOfMemory
                                           ? AssetDiagnosticCode::None
                                           : AssetDiagnosticCode::InvalidSource,
                                       error, source.slot);
        };
        Array<uint8> scratch(allocator);
        PackageBulkSource& bulk = source.bulk != nullptr ? *source.bulk : *context.bulkSource;
        auto bytes = bulk.ReadTransientBulk(source.source.bulk, scratch);
        if (!bytes) {
            return fail(bytes.Error());
        }

        Array<float> heights(allocator);
        if (auto decoded = DecodeTextureSourceChannel(source.source, bytes.Value(), heights);
            !decoded) {
            return fail(decoded.Error());
        }

        PolyteHeightMap map(allocator);
        if (auto built = map.Build(source.settings, Move(heights)); !built) {
            return fail(built.Error());
        }

        (void)out.maps.TryPushBack(Move(map));
        out.slots[source.slot] = &out.maps[out.maps.Size() - 1];
    }

    return Result<void>::Success();
}

} // namespace rocks::mesh_cook
