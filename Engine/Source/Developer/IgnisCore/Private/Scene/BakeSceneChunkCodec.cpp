#include "BakeSceneChunkCodec.h"

#include <Core/Error.h>
#include <IgnisCore/Scene/BakeSurfaceChannelInfo.h>

// BakeScene chunk 표기(Docs/Design/Ignis 14.8.3절): 정수 LE, float bit 그대로, bool u8 0·1, enum
// u8(범위 검사), Optional은 u8 있음 표시 + 값, 배열은 u64 개수 + 원소, 구조체는 필드 순서.
namespace rocks::bake_scene_codec {

namespace {

// 쓰기 오류를 처음 하나만 기억한다(뒤 쓰기는 같은 writer가 다시 실패하거나 버려진다).
class ChunkEncoder {
public:
    explicit ChunkEncoder(ArchiveWriter& writer) noexcept : writer_(writer) {
    }

    void U8(uint8 value) noexcept {
        Record(writer_.WriteU8(value));
    }

    void U32(uint32 value) noexcept {
        Record(writer_.WriteU32(value));
    }

    void I32(int32 value) noexcept {
        Record(writer_.WriteU32(static_cast<uint32>(value)));
    }

    void U64(uint64 value) noexcept {
        Record(writer_.WriteU64(value));
    }

    void F32(float value) noexcept {
        Record(writer_.WriteF32(value));
    }

    void F64(double value) noexcept {
        Record(writer_.WriteF64(value));
    }

    void Bool(bool value) noexcept {
        Record(writer_.WriteBool(value));
    }

    void Count(usize count) noexcept {
        U64(static_cast<uint64>(count));
    }

    void Key(const LightBakeKey& key) noexcept {
        U64(key.high);
        U64(key.low);
    }

    void Asset(const AssetId& asset) noexcept {
        Record(writer_.WriteGuid(asset.value));
    }

    // 32 byte 그대로다.
    void Hash(const ContentHash& hash) noexcept {
        for (const uint8 value : hash.bytes) {
            U8(value);
        }
    }

    void Vector(const Vec2& value) noexcept {
        F32(value.x);
        F32(value.y);
    }

    void Vector(const Vec3& value) noexcept {
        F32(value.x);
        F32(value.y);
        F32(value.z);
    }

    void Vector(const Vec4& value) noexcept {
        F32(value.x);
        F32(value.y);
        F32(value.z);
        F32(value.w);
    }

    void Vector(const Vec3d& value) noexcept {
        F64(value.x);
        F64(value.y);
        F64(value.z);
    }

    void Color(const LinearColor& value) noexcept {
        F32(value.r);
        F32(value.g);
        F32(value.b);
        F32(value.a);
    }

    void Channels(const BakeSurfaceChannels& channels) noexcept {
        Record(WriteBakeSurfaceChannels(writer_, channels));
    }

    void Transform(const BakeTransform& value) noexcept {
        Vector(value.axisX);
        Vector(value.axisY);
        Vector(value.axisZ);
        Vector(value.translation);
    }

    void Shape(const VolumeShape& shape) noexcept {
        U8(static_cast<uint8>(shape.kind));
        Vector(shape.center);
        F64(shape.rotation.x);
        F64(shape.rotation.y);
        F64(shape.rotation.z);
        F64(shape.rotation.w);
        Vector(shape.boxHalfExtent);
        F64(shape.radius);
        F64(shape.halfHeight);
    }

    template <class T>
    void Vectors(const Array<T>& values) noexcept {
        Count(values.Size());
        for (const T& value : values) {
            Vector(value);
        }
    }

    Result<void> Finish() const noexcept {
        return error_ == ErrorCode::None ? Result<void>::Success() : Result<void>::Failure(error_);
    }

private:
    void Record(const Result<void>& result) noexcept {
        if (!result && error_ == ErrorCode::None) {
            error_ = result.Error();
        }
    }

    ArchiveWriter& writer_;
    ErrorCode error_ = ErrorCode::None;
};

// 읽기 오류를 처음 하나만 기억한다. 실패한 뒤의 읽기는 0을 돌려주고 reader를 건드리지 않는다.
// 표기 위반(잘림·한도)은 CorruptData로 바꾼다. 할당 실패는 OutOfMemory 그대로다.
class ChunkDecoder {
public:
    explicit ChunkDecoder(ArchiveReader& reader) noexcept : reader_(reader) {
    }

    bool Failed() const noexcept {
        return error_ != ErrorCode::None;
    }

    void Fail(ErrorCode error) noexcept {
        if (error_ == ErrorCode::None) {
            error_ = error;
        }
    }

    // 할당이나 하위 읽기의 결과를 기록한다.
    void Allocated(const Result<void>& result) noexcept {
        if (!result) {
            Fail(result.Error());
        }
    }

    uint8 U8() noexcept {
        return Take(Failed() ? Result<uint8>::Success(0) : reader_.ReadU8());
    }

    uint32 U32() noexcept {
        return Take(Failed() ? Result<uint32>::Success(0) : reader_.ReadU32());
    }

    int32 I32() noexcept {
        return static_cast<int32>(U32());
    }

    uint64 U64() noexcept {
        return Take(Failed() ? Result<uint64>::Success(0) : reader_.ReadU64());
    }

    float F32() noexcept {
        return Take(Failed() ? Result<float>::Success(0.0f) : reader_.ReadF32());
    }

    double F64() noexcept {
        return Take(Failed() ? Result<double>::Success(0.0) : reader_.ReadF64());
    }

    bool Bool() noexcept {
        return Take(Failed() ? Result<bool>::Success(false) : reader_.ReadBool());
    }

    // u8 enum이다. last보다 크면 CorruptData다.
    template <class E>
    E Enum(E last) noexcept {
        const uint8 value = U8();
        if (value > static_cast<uint8>(last)) {
            Fail(ErrorCode::CorruptData);
            return E{};
        }

        return static_cast<E>(value);
    }

    // 배열 개수다. 남은 byte로 담을 수 없는 개수(원소마다 적어도 minElementBytes)는 CorruptData다
    // — 손상된 개수로 큰 메모리를 잡지 않는다.
    usize Count(usize minElementBytes) noexcept {
        const uint64 count = U64();
        if (Failed()) {
            return 0;
        }

        if (count > reader_.Remaining() / minElementBytes) {
            Fail(ErrorCode::CorruptData);
            return 0;
        }

        return static_cast<usize>(count);
    }

    LightBakeKey Key() noexcept {
        LightBakeKey key;
        key.high = U64();
        key.low = U64();
        return key;
    }

    AssetId Asset() noexcept {
        auto guid = Failed() ? Result<Guid>::Success(Guid{}) : reader_.ReadGuid();
        return AssetId{Take(Move(guid))};
    }

    ContentHash Hash() noexcept {
        ContentHash hash;
        for (uint8& value : hash.bytes) {
            value = U8();
        }

        return hash;
    }

    Vec2 Vector2() noexcept {
        const float x = F32();
        const float y = F32();
        return Vec2(x, y);
    }

    Vec3 Vector3() noexcept {
        const float x = F32();
        const float y = F32();
        const float z = F32();
        return Vec3(x, y, z);
    }

    Vec4 Vector4() noexcept {
        const float x = F32();
        const float y = F32();
        const float z = F32();
        const float w = F32();
        return Vec4(x, y, z, w);
    }

    Vec3d Vector3d() noexcept {
        const double x = F64();
        const double y = F64();
        const double z = F64();
        return Vec3d(x, y, z);
    }

    LinearColor Color() noexcept {
        const float r = F32();
        const float g = F32();
        const float b = F32();
        const float a = F32();
        return LinearColor(r, g, b, a);
    }

    void Channels(BakeSurfaceSampling sampling, BakeSurfaceChannels& channels) noexcept {
        if (!Failed()) {
            Allocated(ReadBakeSurfaceChannels(reader_, sampling, channels));
        }
    }

    BakeTransform Transform() noexcept {
        BakeTransform transform;
        transform.axisX = Vector3();
        transform.axisY = Vector3();
        transform.axisZ = Vector3();
        transform.translation = Vector3();
        return transform;
    }

    VolumeShape Shape() noexcept {
        VolumeShape shape;
        shape.kind = Enum(VolumeShapeKind::Capsule);
        shape.center = Vector3d();
        shape.rotation.x = F64();
        shape.rotation.y = F64();
        shape.rotation.z = F64();
        shape.rotation.w = F64();
        shape.boxHalfExtent = Vector3d();
        shape.radius = F64();
        shape.halfHeight = F64();
        return shape;
    }

    // 개수와 원소를 읽어 values 뒤에 붙인다(read는 원소 하나를 읽는다).
    template <class T, class Read>
    void Elements(Array<T>& values, usize minElementBytes, Read&& read) noexcept {
        const usize count = Count(minElementBytes);
        if (Failed()) {
            return;
        }

        Allocated(values.TryReserve(count));
        for (usize index = 0; index < count && !Failed(); ++index) {
            Allocated(values.TryPushBack(read()));
        }
    }

    Result<void> Finish() noexcept {
        if (!Failed() && !reader_.AtEnd()) {
            Fail(ErrorCode::CorruptData);
        }

        return error_ == ErrorCode::None ? Result<void>::Success() : Result<void>::Failure(error_);
    }

private:
    template <class T>
    T Take(Result<T>&& result) noexcept {
        if (!result) {
            Fail(result.Error() == ErrorCode::OutOfMemory ? ErrorCode::OutOfMemory
                                                          : ErrorCode::CorruptData);
            return T{};
        }

        return result.Value();
    }

    ArchiveReader& reader_;
    ErrorCode error_ = ErrorCode::None;
};

// 원소마다 적어도 이만큼 byte가 있다(개수 검사용 — 실제보다 작거나 같다).
constexpr usize MeshMinBytes = 16 + 4 + 4 + 8 * 8;
constexpr usize InstanceMinBytes = 16 + 4 * 4 + 12 * 4 + 7 * 4;
constexpr usize AllocationMinBytes = 12;
constexpr usize MaterialComboMinBytes = 16 + ContentHash::Bytes + 1;
constexpr usize LightMinBytes = 16 + 2;
constexpr usize VolumeShapeMinBytes = 1 + 8 * 12;
constexpr usize PortalMinBytes = 16 + 12 * 4;
// 없는 채널도 크기 u32·성분 u8·개수 u64를 쓴다.
constexpr usize ChannelsMinBytes = 5 * (4 + 1 + 8);
constexpr usize MaterialSurfaceMinBytes = 3 + 3 * 4 + ChannelsMinBytes;
constexpr usize InstanceSurfaceMinBytes = 4 + 4 + 1 + ChannelsMinBytes;

void EncodeSettings(const BakeScene& scene, ChunkEncoder& encoder) noexcept {
    const BakeSceneSettings& settings = scene.settings;
    encoder.U8(static_cast<uint8>(settings.quality));
    encoder.I32(settings.giSamples);
    encoder.I32(settings.stationaryLightShadowSamples);
    encoder.F32(settings.volumeLightmapQualityMultiplier);
    encoder.I32(settings.maxBounces);
    encoder.Color(settings.environmentColor);
    encoder.F32(settings.environmentIntensity);
    encoder.F32(settings.volumeLightmapDetailCellSize);
    encoder.F32(settings.volumeLightmapMaximumBrickMemoryMiB);
    encoder.I32(settings.packedLightAndShadowMapTextureSize);
    encoder.Bool(settings.compressLightmaps);
    encoder.Bool(settings.supportLowQualityLightmaps);
    encoder.U8(static_cast<uint8>(settings.denoise));
    encoder.U8(static_cast<uint8>(settings.denoiser));
    encoder.U64(settings.seed);
    encoder.F32(settings.maxRayDistance);
    encoder.Bool(settings.forceVolumeLightmapsOnly);
    // 장면 원점은 Settings chunk 끝에 둔다.
    encoder.Vector(scene.origin);
}

void DecodeSettings(ChunkDecoder& decoder, BakeScene& scene) noexcept {
    BakeSceneSettings& settings = scene.settings;
    settings.quality = decoder.Enum(LightBakeQuality::Production);
    settings.giSamples = decoder.I32();
    settings.stationaryLightShadowSamples = decoder.I32();
    settings.volumeLightmapQualityMultiplier = decoder.F32();
    settings.maxBounces = decoder.I32();
    settings.environmentColor = decoder.Color();
    settings.environmentIntensity = decoder.F32();
    settings.volumeLightmapDetailCellSize = decoder.F32();
    settings.volumeLightmapMaximumBrickMemoryMiB = decoder.F32();
    settings.packedLightAndShadowMapTextureSize = decoder.I32();
    settings.compressLightmaps = decoder.Bool();
    settings.supportLowQualityLightmaps = decoder.Bool();
    settings.denoise = decoder.Enum(LightBakeDenoiseMode::DuringInteractivePreview);
    settings.denoiser = decoder.Enum(LightBakeDenoiser::FireflyRemover);
    settings.seed = decoder.U64();
    settings.maxRayDistance = decoder.F32();
    settings.forceVolumeLightmapsOnly = decoder.Bool();
    scene.origin = decoder.Vector3d();
}

void EncodeMeshes(const BakeScene& scene, ChunkEncoder& encoder) noexcept {
    encoder.Count(scene.meshes.Size());
    for (const BakeMesh& mesh : scene.meshes) {
        encoder.Asset(mesh.asset);
        encoder.U32(mesh.variant);
        encoder.U32(mesh.lod);
        encoder.Vectors(mesh.positions);
        encoder.Vectors(mesh.normals);
        encoder.Vectors(mesh.tangents);
        encoder.Vectors(mesh.uv0);
        encoder.Vectors(mesh.lightmapUvs);
        encoder.Count(mesh.colors.Size());
        for (const LinearColor& color : mesh.colors) {
            encoder.Color(color);
        }

        encoder.Count(mesh.indices.Size());
        for (const uint32 index : mesh.indices) {
            encoder.U32(index);
        }

        encoder.Count(mesh.sections.Size());
        for (const BakeMeshSection& section : mesh.sections) {
            encoder.U32(section.firstIndex);
            encoder.U32(section.triangleCount);
        }
    }
}

void DecodeMeshes(ChunkDecoder& decoder, BakeScene& scene) noexcept {
    Allocator& allocator = scene.GetAllocator();
    const usize count = decoder.Count(MeshMinBytes);
    if (decoder.Failed()) {
        return;
    }

    decoder.Allocated(scene.meshes.TryReserve(count));
    for (usize index = 0; index < count && !decoder.Failed(); ++index) {
        auto emplaced = scene.meshes.TryEmplaceBack(allocator);
        if (!emplaced) {
            decoder.Fail(emplaced.Error());
            return;
        }

        BakeMesh& mesh = *emplaced.Value();
        mesh.asset = decoder.Asset();
        mesh.variant = decoder.U32();
        mesh.lod = decoder.U32();
        decoder.Elements(mesh.positions, 12, [&]() noexcept { return decoder.Vector3(); });
        decoder.Elements(mesh.normals, 12, [&]() noexcept { return decoder.Vector3(); });
        decoder.Elements(mesh.tangents, 16, [&]() noexcept { return decoder.Vector4(); });
        decoder.Elements(mesh.uv0, 8, [&]() noexcept { return decoder.Vector2(); });
        decoder.Elements(mesh.lightmapUvs, 8, [&]() noexcept { return decoder.Vector2(); });
        decoder.Elements(mesh.colors, 16, [&]() noexcept { return decoder.Color(); });
        decoder.Elements(mesh.indices, 4, [&]() noexcept { return decoder.U32(); });
        decoder.Elements(mesh.sections, 8, [&]() noexcept {
            BakeMeshSection section;
            section.firstIndex = decoder.U32();
            section.triangleCount = decoder.U32();
            return section;
        });
    }
}

void EncodeInstances(const BakeScene& scene, ChunkEncoder& encoder) noexcept {
    encoder.Count(scene.instances.Size());
    for (const BakeInstance& instance : scene.instances) {
        encoder.Key(instance.key);
        encoder.U32(instance.subIndex);
        encoder.U32(instance.mesh);
        encoder.U32(instance.lod);
        encoder.U32(instance.firstMaterial);
        encoder.Transform(instance.localToWorld);
        encoder.U32(instance.flags);
        encoder.F32(instance.diffuseBoost);
        encoder.F32(instance.emissiveBoost);
        encoder.U32(instance.allocation);
        encoder.U32(instance.level);
        encoder.U32(instance.lightmapResolution);
        encoder.U32(instance.surfaceInstance);
    }

    encoder.Count(scene.instanceMaterials.Size());
    for (const uint32 combo : scene.instanceMaterials) {
        encoder.U32(combo);
    }

    encoder.Count(scene.bakedLevels.Size());
    for (const uint32 level : scene.bakedLevels) {
        encoder.U32(level);
    }
}

void DecodeInstances(ChunkDecoder& decoder, BakeScene& scene) noexcept {
    decoder.Elements(scene.instances, InstanceMinBytes, [&]() noexcept {
        BakeInstance instance;
        instance.key = decoder.Key();
        instance.subIndex = decoder.U32();
        instance.mesh = decoder.U32();
        instance.lod = decoder.U32();
        instance.firstMaterial = decoder.U32();
        instance.localToWorld = decoder.Transform();
        instance.flags = decoder.U32();
        instance.diffuseBoost = decoder.F32();
        instance.emissiveBoost = decoder.F32();
        instance.allocation = decoder.U32();
        instance.level = decoder.U32();
        instance.lightmapResolution = decoder.U32();
        instance.surfaceInstance = decoder.U32();
        return instance;
    });
    decoder.Elements(scene.instanceMaterials, 4, [&]() noexcept { return decoder.U32(); });
    decoder.Elements(scene.bakedLevels, 4, [&]() noexcept { return decoder.U32(); });
}

void EncodeAllocations(const BakeScene& scene, ChunkEncoder& encoder) noexcept {
    encoder.Count(scene.allocations.Size());
    for (const BakeAllocation& allocation : scene.allocations) {
        encoder.U32(allocation.instance);
        encoder.U32(allocation.resolution);
        encoder.U32(allocation.lightmapUvChannel);
    }
}

void DecodeAllocations(ChunkDecoder& decoder, BakeScene& scene) noexcept {
    decoder.Elements(scene.allocations, AllocationMinBytes, [&]() noexcept {
        BakeAllocation allocation;
        allocation.instance = decoder.U32();
        allocation.resolution = decoder.U32();
        allocation.lightmapUvChannel = decoder.U32();
        return allocation;
    });
}

void EncodeMaterialCombos(const BakeScene& scene, ChunkEncoder& encoder) noexcept {
    encoder.Count(scene.materialCombos.Size());
    for (const BakeMaterialCombo& combo : scene.materialCombos) {
        encoder.Asset(combo.material);
        encoder.Hash(combo.variantHash);
        encoder.U8(BakeSurfaceChannelBits(combo.instanceChannels));
    }
}

void DecodeMaterialCombos(ChunkDecoder& decoder, BakeScene& scene) noexcept {
    decoder.Elements(scene.materialCombos, MaterialComboMinBytes, [&]() noexcept {
        BakeMaterialCombo combo;
        combo.material = decoder.Asset();
        combo.variantHash = decoder.Hash();
        const uint8 channels = decoder.U8();
        if ((channels >> BakeSurfaceChannelCount) != 0) {
            decoder.Fail(ErrorCode::CorruptData);
        }

        combo.instanceChannels = BakeSurfaceChannelsFromBits(channels);
        return combo;
    });
}

void EncodeMaterialSurfaces(const BakeScene& scene, ChunkEncoder& encoder) noexcept {
    encoder.Count(scene.materialSurfaces.Size());
    for (const BakeMaterialSurface& surface : scene.materialSurfaces) {
        encoder.U8(static_cast<uint8>(surface.blendMode));
        encoder.Bool(surface.twoSided);
        encoder.Bool(surface.castShadowAsMasked);
        encoder.F32(surface.opacityClip);
        encoder.F32(surface.diffuseBoost);
        encoder.F32(surface.emissiveBoost);
        encoder.Channels(surface.channels);
    }

    encoder.Count(scene.instanceSurfaces.Size());
    for (const BakeInstanceSurface& surface : scene.instanceSurfaces) {
        encoder.U32(surface.instance);
        encoder.U32(surface.section);
        encoder.U8(static_cast<uint8>(surface.sampling));
        encoder.Channels(surface.channels);
    }
}

void DecodeMaterialSurfaces(ChunkDecoder& decoder, BakeScene& scene) noexcept {
    Allocator& allocator = scene.GetAllocator();
    const usize materialCount = decoder.Count(MaterialSurfaceMinBytes);
    if (decoder.Failed()) {
        return;
    }

    decoder.Allocated(scene.materialSurfaces.TryReserve(materialCount));
    for (usize index = 0; index < materialCount && !decoder.Failed(); ++index) {
        auto emplaced = scene.materialSurfaces.TryEmplaceBack(allocator);
        if (!emplaced) {
            decoder.Fail(emplaced.Error());
            return;
        }

        BakeMaterialSurface& surface = *emplaced.Value();
        surface.blendMode = decoder.Enum(BakeBlendMode::TranslucentColoredTransmittance);
        surface.twoSided = decoder.Bool();
        surface.castShadowAsMasked = decoder.Bool();
        surface.opacityClip = decoder.F32();
        surface.diffuseBoost = decoder.F32();
        surface.emissiveBoost = decoder.F32();
        // 재질 공간은 늘 격자다.
        decoder.Channels(BakeSurfaceSampling::Grid, surface.channels);
    }

    const usize instanceCount = decoder.Count(InstanceSurfaceMinBytes);
    if (decoder.Failed()) {
        return;
    }

    decoder.Allocated(scene.instanceSurfaces.TryReserve(instanceCount));
    for (usize index = 0; index < instanceCount && !decoder.Failed(); ++index) {
        auto emplaced = scene.instanceSurfaces.TryEmplaceBack(allocator);
        if (!emplaced) {
            decoder.Fail(emplaced.Error());
            return;
        }

        BakeInstanceSurface& surface = *emplaced.Value();
        surface.instance = decoder.U32();
        surface.section = decoder.U32();
        surface.sampling = decoder.Enum(BakeSurfaceSampling::Vertex);
        decoder.Channels(surface.sampling, surface.channels);
    }
}

void EncodeLights(const BakeScene& scene, ChunkEncoder& encoder) noexcept {
    encoder.Count(scene.lights.Size());
    for (const BakeLight& light : scene.lights) {
        encoder.Key(light.key);
        encoder.U8(static_cast<uint8>(light.type));
        encoder.U8(static_cast<uint8>(light.mobility));
        encoder.Vector(light.position);
        encoder.Vector(light.positionRemainder);
        encoder.Vector(light.direction);
        encoder.Vector(light.tangent);
        encoder.Color(light.color);
        encoder.F32(light.brightness);
        encoder.F32(light.attenuationRadius);
        encoder.Bool(light.useInverseSquaredFalloff);
        encoder.F32(light.lightFalloffExponent);
        encoder.F32(light.sourceRadius);
        encoder.F32(light.softSourceRadius);
        encoder.F32(light.sourceLength);
        encoder.F32(light.innerConeAngle);
        encoder.F32(light.outerConeAngle);
        encoder.F32(light.sourceWidth);
        encoder.F32(light.sourceHeight);
        encoder.F32(light.barnDoorAngle);
        encoder.F32(light.barnDoorLength);
        encoder.F32(light.lightSourceAngle);
        encoder.F32(light.lightSourceSoftAngle);
        encoder.F32(light.indirectLightingIntensity);
        encoder.F32(light.indirectLightingSaturation);
        encoder.Bool(light.castShadow);
        encoder.Bool(light.usesShadowChannel);
        encoder.Bool(light.useAreaShadowsForStationaryLight);
        encoder.F32(light.uniformPenumbraSize);
        encoder.Bool(light.iesProfile.HasValue());
        if (light.iesProfile.HasValue()) {
            const BakeIesProfile& profile = light.iesProfile.Value();
            encoder.U32(profile.width);
            encoder.U32(profile.height);
            encoder.Count(profile.values.Size());
            for (const float value : profile.values) {
                encoder.F32(value);
            }
        }

        encoder.Bool(light.sourceTexture.HasValue());
        if (light.sourceTexture.HasValue()) {
            const BakeLightImage& image = light.sourceTexture.Value();
            encoder.U32(image.width);
            encoder.U32(image.height);
            encoder.Vector(image.scale);
            encoder.Vector(image.offset);
            encoder.Count(image.texels.Size());
            for (const Vec3& texel : image.texels) {
                encoder.Vector(texel);
            }
        }
    }
}

void DecodeLights(ChunkDecoder& decoder, BakeScene& scene) noexcept {
    Allocator& allocator = scene.GetAllocator();
    const usize count = decoder.Count(LightMinBytes);
    if (decoder.Failed()) {
        return;
    }

    decoder.Allocated(scene.lights.TryReserve(count));
    for (usize index = 0; index < count && !decoder.Failed(); ++index) {
        auto emplaced = scene.lights.TryEmplaceBack();
        if (!emplaced) {
            decoder.Fail(emplaced.Error());
            return;
        }

        BakeLight& light = *emplaced.Value();
        light.key = decoder.Key();
        light.type = decoder.Enum(BakeLightType::Rect);
        light.mobility = decoder.Enum(BakeLightMobility::Stationary);
        light.position = decoder.Vector3();
        light.positionRemainder = decoder.Vector3();
        light.direction = decoder.Vector3();
        light.tangent = decoder.Vector3();
        light.color = decoder.Color();
        light.brightness = decoder.F32();
        light.attenuationRadius = decoder.F32();
        light.useInverseSquaredFalloff = decoder.Bool();
        light.lightFalloffExponent = decoder.F32();
        light.sourceRadius = decoder.F32();
        light.softSourceRadius = decoder.F32();
        light.sourceLength = decoder.F32();
        light.innerConeAngle = decoder.F32();
        light.outerConeAngle = decoder.F32();
        light.sourceWidth = decoder.F32();
        light.sourceHeight = decoder.F32();
        light.barnDoorAngle = decoder.F32();
        light.barnDoorLength = decoder.F32();
        light.lightSourceAngle = decoder.F32();
        light.lightSourceSoftAngle = decoder.F32();
        light.indirectLightingIntensity = decoder.F32();
        light.indirectLightingSaturation = decoder.F32();
        light.castShadow = decoder.Bool();
        light.usesShadowChannel = decoder.Bool();
        light.useAreaShadowsForStationaryLight = decoder.Bool();
        light.uniformPenumbraSize = decoder.F32();
        if (decoder.Bool()) {
            BakeIesProfile& profile = light.iesProfile.Emplace(allocator);
            profile.width = decoder.U32();
            profile.height = decoder.U32();
            decoder.Elements(profile.values, 4, [&]() noexcept { return decoder.F32(); });
        }

        if (decoder.Bool()) {
            BakeLightImage& image = light.sourceTexture.Emplace(allocator);
            image.width = decoder.U32();
            image.height = decoder.U32();
            image.scale = decoder.Vector2();
            image.offset = decoder.Vector2();
            decoder.Elements(image.texels, 12, [&]() noexcept { return decoder.Vector3(); });
        }
    }
}

void EncodeSky(const BakeScene& scene, ChunkEncoder& encoder) noexcept {
    encoder.Bool(scene.sky.HasValue());
    if (!scene.sky.HasValue()) {
        return;
    }

    const BakeSky& sky = scene.sky.Value();
    encoder.Key(sky.key);
    encoder.U8(static_cast<uint8>(sky.mobility));
    encoder.Bool(sky.castShadow);
    encoder.U32(sky.resolution);
    encoder.Count(sky.faces.Size());
    for (const LinearColor& texel : sky.faces) {
        encoder.Color(texel);
    }

    encoder.Bool(sky.lowerHemisphereIsBlack);
    encoder.Color(sky.lowerHemisphereColor);
    encoder.Color(sky.color);
    encoder.F32(sky.intensity);
    encoder.F32(sky.indirectLightingIntensity);
}

void DecodeSky(ChunkDecoder& decoder, BakeScene& scene) noexcept {
    if (!decoder.Bool()) {
        return;
    }

    BakeSky& sky = scene.sky.Emplace(scene.GetAllocator());
    sky.key = decoder.Key();
    sky.mobility = decoder.Enum(BakeLightMobility::Stationary);
    sky.castShadow = decoder.Bool();
    sky.resolution = decoder.U32();
    decoder.Elements(sky.faces, 16, [&]() noexcept { return decoder.Color(); });
    sky.lowerHemisphereIsBlack = decoder.Bool();
    sky.lowerHemisphereColor = decoder.Color();
    sky.color = decoder.Color();
    sky.intensity = decoder.F32();
    sky.indirectLightingIntensity = decoder.F32();
}

void EncodeVolumes(const BakeScene& scene, ChunkEncoder& encoder) noexcept {
    encoder.Count(scene.importanceVolumes.Size());
    for (const BakeImportanceVolume& volume : scene.importanceVolumes) {
        encoder.Key(volume.key);
        encoder.Shape(volume.shape);
    }

    encoder.Count(scene.densityVolumes.Size());
    for (const BakeDensityVolume& volume : scene.densityVolumes) {
        encoder.Key(volume.key);
        encoder.Shape(volume.shape);
        encoder.U32(volume.allowedMipLevelMin);
        encoder.U32(volume.allowedMipLevelMax);
    }
}

void DecodeVolumes(ChunkDecoder& decoder, BakeScene& scene) noexcept {
    decoder.Elements(scene.importanceVolumes, 16 + VolumeShapeMinBytes, [&]() noexcept {
        BakeImportanceVolume volume;
        volume.key = decoder.Key();
        volume.shape = decoder.Shape();
        return volume;
    });
    decoder.Elements(scene.densityVolumes, 16 + VolumeShapeMinBytes + 8, [&]() noexcept {
        BakeDensityVolume volume;
        volume.key = decoder.Key();
        volume.shape = decoder.Shape();
        volume.allowedMipLevelMin = decoder.U32();
        volume.allowedMipLevelMax = decoder.U32();
        return volume;
    });
}

void EncodePortals(const BakeScene& scene, ChunkEncoder& encoder) noexcept {
    encoder.Count(scene.portals.Size());
    for (const BakePortal& portal : scene.portals) {
        encoder.Key(portal.key);
        encoder.Transform(portal.transform);
    }
}

void DecodePortals(ChunkDecoder& decoder, BakeScene& scene) noexcept {
    decoder.Elements(scene.portals, PortalMinBytes, [&]() noexcept {
        BakePortal portal;
        portal.key = decoder.Key();
        portal.transform = decoder.Transform();
        return portal;
    });
}

void EncodeStationaryChannels(const BakeScene& scene, ChunkEncoder& encoder) noexcept {
    encoder.Count(scene.shadowChannels.Size());
    for (const int32 channel : scene.shadowChannels) {
        encoder.I32(channel);
    }
}

void DecodeStationaryChannels(ChunkDecoder& decoder, BakeScene& scene) noexcept {
    decoder.Elements(scene.shadowChannels, sizeof(int32), [&]() noexcept { return decoder.I32(); });
}

// chunk의 schema 판이다(값의 내력은 BakeSceneFile.h).
uint32 SchemaOf(BakeSceneChunk kind) noexcept {
    switch (kind) {
    case BakeSceneChunk::Settings:
        return BakeSceneSettingsSchemaVersion;
    case BakeSceneChunk::Meshes:
        return BakeSceneMeshesSchemaVersion;
    case BakeSceneChunk::Instances:
        return BakeSceneInstancesSchemaVersion;
    case BakeSceneChunk::Lights:
        return BakeSceneLightsSchemaVersion;
    case BakeSceneChunk::MaterialCombos:
        return BakeSceneMaterialCombosSchemaVersion;
    case BakeSceneChunk::MaterialSurfaces:
        return BakeSceneMaterialSurfacesSchemaVersion;
    case BakeSceneChunk::StationaryChannels:
        return BakeSceneStationaryChannelsSchemaVersion;
    default:
        return BakeSceneChunkSchemaVersion;
    }
}

} // namespace

Result<void> EncodeChunk(const BakeScene& scene, BakeSceneChunk kind,
                         ArchiveWriter& writer) noexcept {
    ChunkEncoder encoder(writer);
    encoder.U32(SchemaOf(kind));
    switch (kind) {
    case BakeSceneChunk::Settings:
        EncodeSettings(scene, encoder);
        break;
    case BakeSceneChunk::Meshes:
        EncodeMeshes(scene, encoder);
        break;
    case BakeSceneChunk::Instances:
        EncodeInstances(scene, encoder);
        break;
    case BakeSceneChunk::Allocations:
        EncodeAllocations(scene, encoder);
        break;
    case BakeSceneChunk::MaterialCombos:
        EncodeMaterialCombos(scene, encoder);
        break;
    case BakeSceneChunk::Lights:
        EncodeLights(scene, encoder);
        break;
    case BakeSceneChunk::Sky:
        EncodeSky(scene, encoder);
        break;
    case BakeSceneChunk::Volumes:
        EncodeVolumes(scene, encoder);
        break;
    case BakeSceneChunk::Portals:
        EncodePortals(scene, encoder);
        break;
    case BakeSceneChunk::MaterialSurfaces:
        EncodeMaterialSurfaces(scene, encoder);
        break;
    case BakeSceneChunk::StationaryChannels:
        EncodeStationaryChannels(scene, encoder);
        break;
    }

    return encoder.Finish();
}

Result<void> DecodeChunk(BakeSceneChunk kind, ArchiveReader& reader, BakeScene& scene) noexcept {
    ChunkDecoder decoder(reader);
    if (decoder.U32() != SchemaOf(kind)) {
        decoder.Fail(ErrorCode::CorruptData);
        return decoder.Finish();
    }

    switch (kind) {
    case BakeSceneChunk::Settings:
        DecodeSettings(decoder, scene);
        break;
    case BakeSceneChunk::Meshes:
        DecodeMeshes(decoder, scene);
        break;
    case BakeSceneChunk::Instances:
        DecodeInstances(decoder, scene);
        break;
    case BakeSceneChunk::Allocations:
        DecodeAllocations(decoder, scene);
        break;
    case BakeSceneChunk::MaterialCombos:
        DecodeMaterialCombos(decoder, scene);
        break;
    case BakeSceneChunk::Lights:
        DecodeLights(decoder, scene);
        break;
    case BakeSceneChunk::Sky:
        DecodeSky(decoder, scene);
        break;
    case BakeSceneChunk::Volumes:
        DecodeVolumes(decoder, scene);
        break;
    case BakeSceneChunk::Portals:
        DecodePortals(decoder, scene);
        break;
    case BakeSceneChunk::MaterialSurfaces:
        DecodeMaterialSurfaces(decoder, scene);
        break;
    case BakeSceneChunk::StationaryChannels:
        DecodeStationaryChannels(decoder, scene);
        break;
    }

    return decoder.Finish();
}

} // namespace rocks::bake_scene_codec
