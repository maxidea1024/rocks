#include "ExtractSurfaceKeys.h"

#include "../Material/BakeMaterialConstantInputs.h"
#include "../Surface/BakeSurfacePlan.h"
#include "ExtractInstanceSurface.h"
#include "ExtractState.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <AssetNugget/NuggetCache.h>
#include <AssetNugget/NuggetKey.h>
#include <AssetNugget/NuggetReflected.h>
#include <MaterialCompiler/MaterialIrModule.h>
#include <Meta/GeneratedType.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>
#include <Texture/TextureBuildSettings.generated.h>
#include <TextureTools/TextureBuild.h>

namespace rocks::bake_extract {

namespace {

namespace extract_surface_keys {

// 표면 굽기 처리기다. 같은 키에서 다른 값이 나올 수 있는 변경(평가기·공급·문맥 값·noise 표, 채널
// 식, 격자 덮기·이웃 채우기, 텍스처 표본, 채널 표기)마다 version Guid를 바꾼다.
constexpr NuggetProcessorId BakeSurfaceNuggetProcessor{
    Guid{0x49474e4953535246ull, 0x0000000000000001ull},
    Guid{0x49474e4953535246ull, 0x0000000100000002ull}};

void WriteVector(NuggetKeyWriter& writer, const Vec3d& value) noexcept {
    writer.WriteF64(value.x);
    writer.WriteF64(value.y);
    writer.WriteF64(value.z);
}

// 배열의 원소 수와 메모리 byte다(원소는 padding 없는 float·uint32 묶음이다).
template <typename T>
void WriteArray(NuggetKeyWriter& writer, const Array<T>& values) noexcept {
    static_assert(sizeof(T) % sizeof(uint32) == 0 && alignof(T) >= alignof(uint32));
    writer.WriteBytes(Span<const uint8>(reinterpret_cast<const uint8*>(values.Data()),
                                        values.Size() * sizeof(T)));
}

void WriteBulk(NuggetKeyWriter& writer, const BulkDataRef& bulk) noexcept {
    writer.WriteDigest(bulk.hash);
    writer.WriteU64(bulk.rawBytes);
}

void WriteSampler(NuggetKeyWriter& writer,
                  const bake_texture::BakeTextureSampler& sampler) noexcept {
    writer.WriteU32(static_cast<uint32>(sampler.filter));
    writer.WriteU32(static_cast<uint32>(sampler.addressU));
    writer.WriteU32(static_cast<uint32>(sampler.addressV));
    writer.WriteU32(static_cast<uint32>(sampler.addressW));
    writer.WriteF32(sampler.border.r);
    writer.WriteF32(sampler.border.g);
    writer.WriteF32(sampler.border.b);
    writer.WriteF32(sampler.border.a);
}

// 원본 없는 텍스처의 저장된 mip이다.
void WriteCooked(NuggetKeyWriter& writer, const TexturePlatformData& data) noexcept {
    writer.WriteU32(static_cast<uint32>(data.dimension));
    writer.WriteU32(data.pixelFormat);
    writer.WriteBool(data.srgb);
    writer.WriteU32(static_cast<uint32>(data.swizzleR));
    writer.WriteU32(static_cast<uint32>(data.swizzleG));
    writer.WriteU32(static_cast<uint32>(data.swizzleB));
    writer.WriteU32(static_cast<uint32>(data.swizzleA));
    WriteBulk(writer, data.tailBulk);
    writer.WriteList(data.mips.Size());
    for (const TextureMipData& mip : data.mips) {
        writer.WriteU32(mip.sizeX);
        writer.WriteU32(mip.sizeY);
        writer.WriteU32(mip.sizeZ);
        writer.WriteU64(mip.byteSize);
        WriteBulk(writer, mip.bulk);
        writer.WriteU64(mip.tailOffset);
    }
}

void WriteCollections(NuggetKeyWriter& writer,
                      const bake_material::BakeMaterialValues& values) noexcept {
    writer.WriteList(values.collections.Size());
    for (const bake_material::BakeMaterialCollection& collection : values.collections) {
        writer.WriteGuid(collection.asset);
        writer.WriteList(collection.vectorCount);
        for (uint32 index = 0; index < collection.vectorCount; ++index) {
            const Vec4& vector = values.collectionVectors[collection.firstVector + index];
            writer.WriteF32(vector.x);
            writer.WriteF32(vector.y);
            writer.WriteF32(vector.z);
            writer.WriteF32(vector.w);
        }
    }
}

} // namespace extract_surface_keys

} // namespace

SurfaceKeys::SurfaceKeys(ExtractState& state) noexcept
    : state_(state), combos_(state.allocator), textures_(state.allocator),
      meshes_(state.allocator) {
}

Result<void> SurfaceKeys::Initialize() noexcept {
    combos_.Clear();
    textures_.Clear();
    if (auto sized = combos_.TryResize(state_.materials.Size()); !sized) {
        return sized;
    }

    return textures_.TryResize(state_.materialTextures.Size());
}

// 원본의 형식·크기는 유효 설정에 있다. 설정은 정규화하지 않는다(결과가 같은데 다시 평가하는 경우는
// 있어도 틀린 적중은 없다).
Result<void>
SurfaceKeys::WriteTextureBuild(NuggetKeyWriter& writer,
                               const bake_texture::BakeTextureSource& source) noexcept {
    using namespace extract_surface_keys;
    ObjectRegistry& registry = state_.packages.Registry();
    auto lease = registry.Types().AcquireValueType(GeneratedType<TextureBuildSettings>::Id(),
                                                   TypeKind::Struct);
    if (!lease) {
        return Result<void>::Failure(lease.Error());
    }

    writer.WriteU32(TextureBuildVersion);
    WriteBulk(writer, source.sourceBulk);
    writer.WriteBool(source.composite);
    if (source.composite) {
        WriteBulk(writer, source.compositeBulk);
    }

    TextureBuildSettings settings = source.settings;
    return WriteReflected(writer, reflection_text::AssignmentTarget::Value(
                                      registry, state_.packages.Access(), lease.Value(), &settings,
                                      state_.allocator));
}

Result<ContentHash> SurfaceKeys::TextureDigest(uint32 number) noexcept {
    using namespace extract_surface_keys;
    if (textures_[number].HasValue()) {
        return Result<ContentHash>::Success(textures_[number].Value());
    }

    const bake_texture::BakeTextureSource& source = state_.materialTextures[number];
    NuggetKeyWriter writer;
    writer.WriteU32(static_cast<uint32>(source.kind));
    writer.WriteU32(source.sizeX);
    writer.WriteU32(source.sizeY);
    writer.WriteU32(source.sizeZ);
    writer.WriteU32(source.slices);
    // OnlyFirstMip이면 1이다.
    writer.WriteU32(source.mips);
    writer.WriteU32(static_cast<uint32>(source.format));
    WriteSampler(writer, source.sampler);
    writer.WriteBool(source.cooked);
    if (source.cooked) {
        WriteCooked(writer, source.platform);
    } else if (auto written = WriteTextureBuild(writer, source); !written) {
        return Result<ContentHash>::Failure(written.Error());
    }

    auto digest = writer.Finish();
    if (digest) {
        textures_[number] = digest.Value();
    }

    return digest;
}

// slot마다 크기와 (표본하면) 텍스처다. 크기만 읽는 slot은 byte가 결과에 닿지 않는다.
Result<void> SurfaceKeys::WriteTextures(NuggetKeyWriter& writer,
                                        const MaterialRecord& record) noexcept {
    const Array<bake_material::BakeScanTexture>& textures =
        state_.translations[record.translation]->scan.textures;
    writer.WriteList(textures.Size());
    for (const bake_material::BakeScanTexture& texture : textures) {
        const material::MaterialTextureExtent& extent = record.values->slotExtents[texture.slot];
        writer.WriteU32(texture.slot);
        writer.WriteU32(extent.x);
        writer.WriteU32(extent.y);
        writer.WriteU32(extent.z);
        writer.WriteBool(texture.sampled);
        if (!texture.sampled) {
            continue;
        }

        auto digest = TextureDigest(record.values->slotSources[texture.slot]);
        if (!digest) {
            return Result<void>::Failure(digest.Error());
        }

        writer.WriteDigest(digest.Value());
    }

    return Result<void>::Success();
}

Result<ContentHash> SurfaceKeys::ComboDigest(uint32 combo) noexcept {
    if (combos_[combo].HasValue()) {
        return Result<ContentHash>::Success(combos_[combo].Value());
    }

    auto digest = RecordDigest(state_.materials[combo]);
    if (digest) {
        combos_[combo] = digest.Value();
    }

    return digest;
}

Result<ContentHash> SurfaceKeys::CloudDigest() noexcept {
    return RecordDigest(state_.cloudMaterial);
}

Result<ContentHash> SurfaceKeys::SkyDigest(uint32 number) noexcept {
    const MaterialRecord& record = state_.skyMaterials[number];
    auto digest = RecordDigest(record);
    if (!digest) {
        return digest;
    }

    // TwoSidedSign이 읽는다. 표면에서는 MaterialDigest가 쓴다.
    NuggetKeyWriter writer;
    writer.WriteDigest(digest.Value());
    writer.WriteBool(record.traits.twoSided);
    return writer.Finish();
}

Result<ContentHash> SurfaceKeys::RecordDigest(const MaterialRecord& record) noexcept {
    using namespace extract_surface_keys;
    const material::IrModule& module = state_.translations[record.translation]->translation.module;
    NuggetKeyWriter writer;
    writer.WriteDigest(module.Hash());
    writer.WriteU32(module.ShadingModels());
    writer.WriteU32(static_cast<uint32>(record.traits.domain));
    writer.WriteU32(static_cast<uint32>(record.traits.blendMode));
    writer.WriteBool(record.traits.tangentSpaceNormal);
    writer.WriteBool(record.lightBake.castShadowAsMasked);
    writer.WriteF32(record.lightBake.exportResolutionScale);
    // 상수 블록의 배치는 IR 해시가 정한다.
    writer.WriteList(record.values->constants.Size());
    for (const float value : record.values->constants) {
        writer.WriteF32(value);
    }

    WriteCollections(writer, *record.values);
    writer.WriteU32(bake_material::BakeSubsurfaceProfileRow);
    writer.WriteBool(state_.bakeView.deferred);
    writer.WriteU32(static_cast<uint32>(state_.bakeView.capabilityTier));
    if (auto written = WriteTextures(writer, record); !written) {
        return Result<ContentHash>::Failure(written.Error());
    }

    return writer.Finish();
}

Result<ContentHash>
SurfaceKeys::MaterialDigest(uint32 combo, const bake_surface::BakeSurfacePlan& plan) noexcept {
    const bool volume = state_.materials[combo].volume;
    NuggetKeyWriter writer;
    writer.WriteBool(volume);
    if (!volume) {
        auto digest = ComboDigest(combo);
        if (!digest) {
            return digest;
        }

        writer.WriteDigest(digest.Value());
    }

    writer.WriteU32(static_cast<uint32>(plan.blendMode));
    writer.WriteBool(plan.twoSided);
    writer.WriteBool(plan.castShadowAsMasked);
    writer.WriteF32(plan.opacityClip);
    writer.WriteF32(plan.diffuseBoost);
    writer.WriteF32(plan.emissiveBoost);
    // 하늘 capture가 sky 재질을 하늘로 다룬다(14.14.2절).
    writer.WriteBool(state_.materials[combo].isSky);
    writer.WriteBool(plan.constant);
    return writer.Finish();
}

// LOD의 빌드 자료 전체다(공급이 읽는 배열). 휜 모양은 정점 대신 곧은 메시의 해시와 곡선 값이다:
// 사인 값의 끝자리가 CPU마다 다를 수 있다(14.8.8절).
Result<ContentHash> SurfaceKeys::MeshDigest(uint32 mesh, uint32 lod) noexcept {
    using namespace extract_surface_keys;
    constexpr uint32 MeshShift = 32;
    // 메시를 휘는 식(SplineMeshCurve, ExtractBentMeshes.cpp)의 결과가 바뀌면 올린다.
    constexpr uint32 BentMeshVersion = 1;
    const uint64 number = (static_cast<uint64>(mesh) << MeshShift) | lod;
    if (const ContentHash* found = meshes_.Find(number); found != nullptr) {
        return Result<ContentHash>::Success(*found);
    }

    const MeshAsset& asset = state_.meshes[mesh];
    NuggetKeyWriter writer;
    if (asset.straightMesh != MeshAsset::NotBent) {
        auto straight = MeshDigest(asset.straightMesh, lod);
        if (!straight) {
            return straight;
        }

        writer.WriteU32(BentMeshVersion);
        writer.WriteDigest(straight.Value());
        writer.WriteDigest(asset.curveHash);
    } else {
        const StaticMeshBuildResult& built = asset.lods[lod];
        WriteArray(writer, built.positions);
        WriteArray(writer, built.normals);
        WriteArray(writer, built.tangents);
        WriteArray(writer, built.binormalSigns);
        writer.WriteU32(built.texCoordChannels);
        WriteArray(writer, built.texCoords);
        WriteArray(writer, built.colors);
        WriteArray(writer, built.indices);
    }

    auto digest = writer.Finish();
    if (digest) {
        if (auto kept = meshes_.InsertOrAssign(number, digest.Value()); !kept) {
            return Result<ContentHash>::Failure(kept.Error());
        }
    }

    return digest;
}

// 공통 머리와 조합, 채널마다의 크기다.
Result<void> SurfaceKeys::WriteHead(NuggetKeyWriter& writer, uint32 combo,
                                    const bake_surface::BakeSurfacePlan& plan) noexcept {
    auto digest = ComboDigest(combo);
    if (!digest) {
        return Result<void>::Failure(digest.Error());
    }

    WriteNuggetKeyHeader(writer, extract_surface_keys::BakeSurfaceNuggetProcessor,
                         state_.nuggets->ProjectGeneration());
    writer.WriteDigest(digest.Value());
    writer.WriteU32(static_cast<uint32>(state_.materials[combo].space));
    writer.WriteList(plan.passCount);
    for (uint32 pass = 0; pass < plan.passCount; ++pass) {
        writer.WriteU32(plan.passes[pass].size);
    }

    return Result<void>::Success();
}

Result<ContentHash> SurfaceKeys::MaterialKey(uint32 combo,
                                             const bake_surface::BakeSurfacePlan& plan) noexcept {
    NuggetKeyWriter writer;
    if (auto head = WriteHead(writer, combo, plan); !head) {
        return Result<ContentHash>::Failure(head.Error());
    }

    return writer.Finish();
}

Result<ContentHash> SurfaceKeys::InstanceKey(uint32 combo,
                                             const bake_surface::BakeSurfacePlan& plan,
                                             const InstanceSurfaceInput& input) noexcept {
    using namespace extract_surface_keys;
    NuggetKeyWriter writer;
    if (auto head = WriteHead(writer, combo, plan); !head) {
        return Result<ContentHash>::Failure(head.Error());
    }

    auto mesh = MeshDigest(input.mesh, input.lod);
    if (!mesh) {
        return mesh;
    }

    writer.WriteU32(static_cast<uint32>(input.sampling));
    writer.WriteU32(input.size);
    writer.WriteDigest(mesh.Value());
    writer.WriteU32(input.firstTriangle);
    writer.WriteU32(input.triangleCount);
    writer.WriteU32(input.lightmapChannel);
    // 역행렬과 행렬식 부호는 이 행렬에서 나온다.
    for (int row = 0; row < 4; ++row) {
        const Vec4d values = input.instance.localToWorld.Row(row);
        writer.WriteF64(values.x);
        writer.WriteF64(values.y);
        writer.WriteF64(values.z);
        writer.WriteF64(values.w);
    }

    WriteVector(writer, input.instance.actorPosition);
    WriteVector(writer, input.instance.boundsCenter);
    WriteVector(writer, input.instance.boundsExtent);
    writer.WriteF64(input.instance.sphereRadius);
    WriteCustomPrimitiveData(writer, CustomPrimitiveDataReadsOf(state_, state_.materials[combo]),
                             input.instance.customPrimitiveData);
    return writer.Finish();
}

} // namespace rocks::bake_extract
