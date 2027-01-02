// BakeScene 형식 시험(Docs/Design/Ignis 14.8.3·14.8.7절 IG3c): 손으로 꾸린 장면의 쓰기·읽기 왕복과
// byte 결정성, revision 규칙(내용에만 의존 — 압축 수준과 무관), 손상(헤더·테이블·몸·해시·잘림·
// 남는 byte·빈틈·bool·enum·번호·정렬·중복·schema 판)의 CorruptData, 쓰기의 InvalidArgument 거부.
#include <Base/InitializerList.h>
#include <Compression/Compression.h>
#include <ContentHashing/ContentHasher.h>
#include <Core/Math/Float16.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/PlatformMath.h>
#include <IgnisCore/IgnisDiagnosticCode.h>
#include <IgnisCore/Scene/BakeSceneFile.h>
#include <IgnisCore/Scene/BakeSurfaceChannelInfo.h>
#include <IgnisCore/Scene/BakeSurfaceSize.h>
#include <StaticLighting/Lightmap/LightmapConstants.h>
#include <TestSupport/Test.h>
#include <string.h>

namespace rocks::test::bake_scene_tests_file {

namespace {

constexpr usize TableEnd = BakeSceneHeaderBytes + BakeSceneChunkCount * BakeSceneChunkEntryBytes;

ErrorCode ErrorOf(const Result<void>& result) noexcept {
    return result ? ErrorCode::None : result.Error();
}

LightBakeKey Key(uint64 high, uint64 low) noexcept {
    LightBakeKey key;
    key.high = high;
    key.low = low;
    return key;
}

AssetId Asset(uint64 high, uint64 low) noexcept {
    return AssetId{Guid{high, low}};
}

BakeTransform Shifted(float x, float y, float z) noexcept {
    BakeTransform transform;
    transform.translation = Vec3(x, y, z);
    return transform;
}

void FillMesh(BakeMesh& mesh, uint32 vertices, bool full) noexcept {
    for (uint32 index = 0; index < vertices; ++index) {
        const float value = static_cast<float>(index);
        CHECK(mesh.positions.TryPushBack(Vec3(value, value * 2.0f, -value)).IsOk());
        CHECK(mesh.normals.TryPushBack(Vec3(0.0f, 0.0f, 1.0f)).IsOk());
        CHECK(mesh.tangents.TryPushBack(Vec4(1.0f, 0.0f, 0.0f, index % 2 == 0 ? 1.0f : -1.0f))
                  .IsOk());
        CHECK(mesh.uv0.TryPushBack(Vec2(value * 0.25f, 0.5f)).IsOk());
        if (full) {
            CHECK(mesh.lightmapUvs.TryPushBack(Vec2(0.125f, value * 0.125f)).IsOk());
            CHECK(mesh.colors.TryPushBack(LinearColor(value, 0.5f, 0.25f, 1.0f)).IsOk());
        }
    }
}

// use의 채널마다 count개 원소(texel 또는 정점)를 seed에서 시작하는 값으로 채운다.
void FillChannels(BakeSurfaceChannels& channels, const BakeSurfaceChannelUse& use, uint32 size,
                  usize count, float seed) noexcept {
    for (const BakeSurfaceChannelInfo& info : BakeSurfaceChannelTable) {
        if (!(use.*info.use)) {
            continue;
        }

        BakeSurfaceImage& image = channels.*info.image;
        image.size = size;
        image.components = info.components;
        CHECK(image.values.TryResize(count * info.components).IsOk());
        for (usize index = 0; index < image.values.Size(); ++index) {
            const float value = seed + 0.125f * static_cast<float>(index % 7);
            image.values[index] = Float16::FromFloat(value).bits;
        }
    }
}

// 인스턴스 표면 하나를 이어 붙인다. grid면 한 변 size의 격자, 아니면 정점 size개다.
void AddInstanceSurface(BakeScene& scene, uint32 instance, uint32 section, bool grid, uint32 size,
                        const BakeSurfaceChannelUse& use, float seed) noexcept {
    BakeInstanceSurface& surface =
        *scene.instanceSurfaces.TryEmplaceBack(scene.GetAllocator()).Value();
    surface.instance = instance;
    surface.section = section;
    surface.sampling = grid ? BakeSurfaceSampling::Grid : BakeSurfaceSampling::Vertex;
    FillChannels(surface.channels, use, size, grid ? static_cast<usize>(size) * size : size, seed);
}

// 조합 둘의 표면이다: 첫째는 재질 공간 Masked, 둘째는 인스턴스 공간 Translucent다. 인스턴스 표면은
// 둘째 조합을 쓰는 section 셋((0, 1) 격자 32, (1, 0) 정점 셋, (2, 0) 격자 16)이다.
void AddSurfaces(BakeScene& scene) noexcept {
    constexpr uint32 MaterialSize = 16;
    BakeMaterialSurface& masked =
        *scene.materialSurfaces.TryEmplaceBack(scene.GetAllocator()).Value();
    masked.blendMode = BakeBlendMode::Masked;
    masked.twoSided = true;
    masked.opacityClip = 0.25f;
    masked.diffuseBoost = 0.5f;
    masked.emissiveBoost = 3.0f;
    FillChannels(masked.channels, BakeChannelsOf(BakeBlendMode::Masked, false), MaterialSize,
                 MaterialSize * MaterialSize, 0.5f);
    BakeMaterialSurface& translucent =
        *scene.materialSurfaces.TryEmplaceBack(scene.GetAllocator()).Value();
    translucent.blendMode = BakeBlendMode::Translucent;

    const BakeSurfaceChannelUse use = BakeChannelsOf(BakeBlendMode::Translucent, false);
    AddInstanceSurface(scene, 0, 1, true, 32, use, 1.0f);
    AddInstanceSurface(scene, 1, 0, false, 3, use, 2.0f);
    AddInstanceSurface(scene, 2, 0, true, 16, use, 3.0f);
}

bool SameImage(const BakeSurfaceImage& left, const BakeSurfaceImage& right) noexcept {
    return left.size == right.size && left.components == right.components &&
           left.values.Size() == right.values.Size() &&
           (left.values.Size() == 0 || memcmp(left.values.Data(), right.values.Data(),
                                              left.values.Size() * sizeof(uint16)) == 0);
}

bool SameChannels(const BakeSurfaceChannels& left, const BakeSurfaceChannels& right) noexcept {
    for (const BakeSurfaceChannelInfo& info : BakeSurfaceChannelTable) {
        if (!SameImage(left.*info.image, right.*info.image)) {
            return false;
        }
    }

    return true;
}

// 모든 chunk에 값이 있는 장면이다. optional이면 하늘과 IES도 담는다.
void MakeScene(BakeScene& scene, bool optional) noexcept {
    scene.settings.quality = LightBakeQuality::High;
    scene.settings.maxBounces = 7;
    scene.settings.seed = 77;
    scene.settings.environmentColor = LinearColor(0.1f, 0.2f, 0.3f, 1.0f);
    scene.settings.forceVolumeLightmapsOnly = true;
    scene.settings.supportLowQualityLightmaps = false;
    scene.origin = Vec3d(512.0, -3.0, 0.5);

    BakeMaterialCombo maskedCombo{Asset(1, 1)};
    maskedCombo.variantHash.bytes[0] = 0x11;
    maskedCombo.variantHash.bytes[ContentHash::Bytes - 1] = 0x22;
    BakeMaterialCombo instanceCombo{Asset(2, 0)};
    instanceCombo.variantHash.bytes[5] = 0x33;
    instanceCombo.instanceChannels = BakeChannelsOf(BakeBlendMode::Translucent, false);
    CHECK(scene.materialCombos.TryPushBack(maskedCombo).IsOk());
    CHECK(scene.materialCombos.TryPushBack(instanceCombo).IsOk());

    Allocator& allocator = scene.GetAllocator();
    BakeMesh& quad = *scene.meshes.TryEmplaceBack(allocator).Value();
    quad.asset = Asset(5, 0);
    quad.lod = 0;
    FillMesh(quad, 4, true);
    for (const uint32 index : {0u, 1u, 2u, 0u, 2u, 3u}) {
        CHECK(quad.indices.TryPushBack(index).IsOk());
    }

    CHECK(quad.sections.TryPushBack(BakeMeshSection{0, 1}).IsOk());
    CHECK(quad.sections.TryPushBack(BakeMeshSection{3, 1}).IsOk());
    BakeMesh& triangle = *scene.meshes.TryEmplaceBack(allocator).Value();
    triangle.asset = Asset(5, 0);
    triangle.lod = 1;
    FillMesh(triangle, 3, false);
    for (const uint32 index : {0u, 1u, 2u}) {
        CHECK(triangle.indices.TryPushBack(index).IsOk());
    }

    CHECK(triangle.sections.TryPushBack(BakeMeshSection{0, 1}).IsOk());

    BakeInstance first;
    first.key = Key(1, 0);
    first.mesh = 0;
    first.lod = 0;
    first.localToWorld = Shifted(1.0f, 2.0f, 3.0f);
    first.flags = BakeInstanceFlagBit(BakeInstanceFlags::CastShadow);
    first.allocation = 0;
    first.lightmapResolution = 16;
    BakeInstance coarse = first;
    coarse.mesh = 1;
    coarse.lod = 1;
    coarse.firstMaterial = 2;
    coarse.flags = BakeInstanceFlagBit(BakeInstanceFlags::OccluderOnly);
    coarse.allocation = BakeNoAllocation;
    coarse.level = 2;
    coarse.lightmapResolution = 8;
    BakeInstance mirrored;
    mirrored.key = Key(2, 5);
    mirrored.subIndex = 3;
    mirrored.mesh = 0;
    mirrored.firstMaterial = 3;
    mirrored.localToWorld.axisX = Vec3(-1.0f, 0.0f, 0.0f);
    mirrored.flags = BakeInstanceFlagBit(BakeInstanceFlags::NegativeDeterminant) |
                     BakeInstanceFlagBit(BakeInstanceFlags::CastShadow);
    mirrored.diffuseBoost = 1.5f;
    mirrored.emissiveBoost = 2.5f;
    mirrored.allocation = 1;
    mirrored.lightmapResolution = 4;
    CHECK(scene.instances.TryPushBack(first).IsOk());
    CHECK(scene.instances.TryPushBack(coarse).IsOk());
    CHECK(scene.instances.TryPushBack(mirrored).IsOk());
    // section 머티리얼: first(quad 둘) 0·1, coarse(삼각형 하나) 1, mirrored(quad 둘) 1·0.
    for (const uint32 combo : {0u, 1u, 1u, 1u, 0u}) {
        CHECK(scene.instanceMaterials.TryPushBack(combo).IsOk());
    }

    CHECK(scene.allocations.TryPushBack(BakeAllocation{0, 16, 1}).IsOk());
    CHECK(scene.allocations.TryPushBack(BakeAllocation{2, 4, 1}).IsOk());
    CHECK((scene.bakedLevels.TryPushBack(0).IsOk() && scene.bakedLevels.TryPushBack(3).IsOk()));
    AddSurfaces(scene);

    BakeLight& rect = *scene.lights.TryEmplaceBack().Value();
    rect.key = Key(3, 0);
    rect.type = BakeLightType::Rect;
    rect.position = Vec3(0.0f, 0.0f, 99.0f);
    rect.direction = Vec3(0.0f, 0.0f, -1.0f);
    rect.tangent = Vec3(1.0f, 0.0f, 0.0f);
    rect.brightness = 16.0f;
    rect.sourceWidth = 40.0f;
    rect.sourceHeight = 30.0f;
    rect.barnDoorAngle = 88.0f;
    if (optional) {
        BakeIesProfile& profile = rect.iesProfile.Emplace(allocator);
        profile.width = 3;
        profile.height = 2;
        for (uint32 index = 0; index < 6; ++index) {
            CHECK(profile.values.TryPushBack(0.1f * static_cast<float>(index + 1)).IsOk());
        }

        BakeLightImage& image = rect.sourceTexture.Emplace(allocator);
        image.width = 2;
        image.height = 1;
        image.scale = Vec2(0.5f, 2.0f);
        image.offset = Vec2(0.25f, -1.0f);
        CHECK(image.texels.TryPushBack(Vec3(1.0f, 2.0f, 3.0f)).IsOk());
        CHECK(image.texels.TryPushBack(Vec3(4.0f, 5.0f, 6.0f)).IsOk());
    }

    BakeLight& sun = *scene.lights.TryEmplaceBack().Value();
    sun.key = Key(4, 0);
    sun.type = BakeLightType::Directional;
    sun.mobility = BakeLightMobility::Stationary;
    sun.uniformPenumbraSize = 0.05f;
    sun.positionRemainder = Vec3(1.0e-5f, -2.0e-5f, 3.0e-5f);
    sun.lightSourceAngle = 0.5357f;
    // 그림자를 끄고 광원 함수만 있는 광원이다(채널을 받는다).
    sun.castShadow = false;
    CHECK(scene.shadowChannels.TryPushBack(NoShadowMapChannel).IsOk());
    CHECK(scene.shadowChannels.TryPushBack(0).IsOk());

    if (optional) {
        BakeSky& sky = scene.sky.Emplace(allocator);
        sky.key = Key(6, 6);
        sky.mobility = BakeLightMobility::Stationary;
        sky.resolution = 2;
        for (uint32 index = 0; index < 24; ++index) {
            CHECK(sky.faces.TryPushBack(LinearColor(static_cast<float>(index), 1.0f, 0.0f, 1.0f))
                      .IsOk());
        }

        sky.lowerHemisphereIsBlack = false;
        sky.color = LinearColor(1.0f, 0.5f, 0.25f, 1.0f);
        sky.lowerHemisphereColor = LinearColor(0.2f, 0.2f, 0.2f, 1.0f);
    }

    BakeImportanceVolume importance;
    importance.key = Key(7, 0);
    importance.shape =
        VolumeShape::TryBox(Vec3d(0.0, 0.0, 50.0), Quatd::Identity(), Vec3d(60.0, 60.0, 60.0))
            .Value();
    CHECK(scene.importanceVolumes.TryPushBack(importance).IsOk());
    BakeDensityVolume density;
    density.key = Key(8, 0);
    density.shape = VolumeShape::TrySphere(Vec3d(1.0, 2.0, 3.0), 25.0).Value();
    density.allowedMipLevelMin = 0;
    density.allowedMipLevelMax = 2;
    CHECK(scene.densityVolumes.TryPushBack(density).IsOk());
    CHECK(scene.portals.TryPushBack(BakePortal{Key(9, 0), Shifted(0.0f, 50.0f, 0.0f)}).IsOk());
    CHECK(scene.portals.TryPushBack(BakePortal{Key(9, 1), Shifted(0.0f, -50.0f, 0.0f)}).IsOk());
}

bool SameBytes(const Array<uint8>& left, const Array<uint8>& right) noexcept {
    return left.Size() == right.Size() &&
           (left.Size() == 0 || memcmp(left.Data(), right.Data(), left.Size()) == 0);
}

uint64 ReadU64At(const uint8* bytes) noexcept {
    uint64 value = 0;
    for (usize index = 0; index < 8; ++index) {
        value |= static_cast<uint64>(bytes[index]) << (8 * index);
    }

    return value;
}

void WriteU32At(uint8* bytes, uint32 value) noexcept {
    for (usize index = 0; index < 4; ++index) {
        bytes[index] = static_cast<uint8>(value >> (8 * index));
    }
}

void WriteU64At(uint8* bytes, uint64 value) noexcept {
    for (usize index = 0; index < 8; ++index) {
        bytes[index] = static_cast<uint8>(value >> (8 * index));
    }
}

// 쓴 파일에서 chunk 원래 byte를 꺼낸다(모두 이은 버퍼와 chunk 끝 위치).
struct RawChunks {
    explicit RawChunks(Allocator& allocator) noexcept : bytes(allocator) {
    }

    Array<uint8> bytes;
    usize ends[BakeSceneChunkCount] = {};

    Span<const uint8> Chunk(uint32 index) const noexcept {
        const usize begin = index == 0 ? 0 : ends[index - 1];
        return bytes.View().Slice(begin, ends[index] - begin);
    }
};

bool Extract(const Array<uint8>& file, RawChunks& out) noexcept {
    for (uint32 index = 0; index < BakeSceneChunkCount; ++index) {
        const uint8* entry = file.Data() + BakeSceneHeaderBytes + index * BakeSceneChunkEntryBytes;
        const uint64 offset = ReadU64At(entry + 4);
        const uint64 size = ReadU64At(entry + 12);
        auto restored = TryDecompressAppend(
            CompressionFormat::Zstd,
            file.View().Slice(static_cast<usize>(offset), static_cast<usize>(size)), 1u << 24,
            out.bytes);
        if (!restored) {
            return false;
        }

        out.ends[index] = out.bytes.Size();
    }

    return true;
}

// chunk 원래 byte로 파일을 다시 짠다(해시·revision을 새로 계산하므로 내용 검사까지 간다). index
// chunk만 replacement로 바꾸고, gapAfter chunk 뒤에는 0 byte 하나를 끼운다(offset은 그 byte를
// 건너뛰게 적는다 — 빈틈).
Array<uint8> Assemble(Allocator& allocator, const RawChunks& raw, uint32 index,
                      Span<const uint8> replacement, int32 gapAfter = -1) noexcept {
    auto settings = CompressionSettings::TryMake(CompressionFormat::Zstd, 3).Value();
    Array<uint8> file(allocator);
    CHECK(file.TryResize(TableEnd).IsOk());
    ContentHasher revision;
    for (uint32 chunk = 0; chunk < BakeSceneChunkCount; ++chunk) {
        const Span<const uint8> original = chunk == index ? replacement : raw.Chunk(chunk);
        const uint64 offset = file.Size();
        auto compressed = TryCompressAppend(settings, original, file);
        CHECK(compressed.IsOk());
        uint8* entry = file.Data() + BakeSceneHeaderBytes + chunk * BakeSceneChunkEntryBytes;
        WriteU32At(entry, chunk + 1);
        WriteU64At(entry + 4, offset);
        WriteU64At(entry + 12, compressed.Value());
        WriteU64At(entry + 20, original.Size());
        const ContentHash hash = ContentHasher::Hash(original);
        memcpy(entry + 28, hash.bytes, ContentHash::Bytes);
        uint8 prefix[12];
        WriteU32At(prefix, chunk + 1);
        WriteU64At(prefix + 4, original.Size());
        revision.Update(Span<const uint8>(prefix, sizeof(prefix)));
        revision.Update(original);
        if (static_cast<int32>(chunk) == gapAfter) {
            CHECK(file.TryPushBack(0).IsOk());
        }
    }

    memcpy(file.Data(), BakeSceneMagic, 4);
    WriteU32At(file.Data() + 4, BakeSceneFormatVersion);
    const ContentHash hash = revision.Finish();
    memcpy(file.Data() + 8, hash.bytes, ContentHash::Bytes);
    WriteU32At(file.Data() + 40, BakeSceneChunkCount);
    return file;
}

// raw의 index chunk를 복사해 at 위치 byte들을 value로 바꾼 파일을 읽은 결과다.
ErrorCode ReadPatched(Allocator& allocator, const RawChunks& raw, BakeSceneChunk kind, usize at,
                      Span<const uint8> value) noexcept {
    const uint32 index = static_cast<uint32>(kind) - 1;
    Array<uint8> chunk(allocator);
    CHECK(chunk.TryAppend(raw.Chunk(index)).IsOk());
    if (at + value.Size() > chunk.Size()) {
        CHECK(chunk.TryResize(at + value.Size()).IsOk());
    }

    memcpy(chunk.Data() + at, value.Data(), value.Size());
    const Array<uint8> file = Assemble(allocator, raw, index, chunk.View());
    BakeScene scene(allocator);
    return ErrorOf(ReadBakeScene(file.View(), scene));
}

// 인스턴스 1(LOD 1, 할당 없음, 둘째 조합)의 표면을 빌리는 인스턴스를 끝에 더한다.
BakeInstance& AddBorrower(BakeScene& scene, uint32 subIndex) noexcept {
    BakeInstance borrower = scene.instances[1];
    borrower.key = Key(3, 0);
    borrower.subIndex = subIndex;
    borrower.localToWorld = Shifted(7.0f, 8.0f, 9.0f);
    borrower.firstMaterial = static_cast<uint32>(scene.instanceMaterials.Size());
    borrower.surfaceInstance = 1;
    CHECK(scene.instances.TryPushBack(borrower).IsOk());
    CHECK(scene.instanceMaterials.TryPushBack(1).IsOk());
    return scene.instances[scene.instances.Size() - 1];
}

} // namespace

// 14.8.7절: 손으로 꾸린 장면(하늘·IES 있음·없음)을 쓰고 읽으면 같다. 두 번 쓰면 byte가 같다.
TEST(BakeScene_RoundTripIsExactAndDeterministic) {
    SystemAllocator allocator;
    for (const bool optional : {true, false}) {
        BakeScene scene(allocator);
        MakeScene(scene, optional);
        Array<uint8> written(allocator);
        REQUIRE(WriteBakeScene(scene, written).IsOk());
        Array<uint8> again(allocator);
        REQUIRE(WriteBakeScene(scene, again).IsOk());
        CHECK(SameBytes(written, again));

        BakeScene loaded(allocator);
        REQUIRE(ReadBakeScene(written.View(), loaded).IsOk());
        Array<uint8> rewritten(allocator);
        REQUIRE(WriteBakeScene(loaded, rewritten).IsOk());
        CHECK(SameBytes(written, rewritten));

        CHECK(loaded.settings == scene.settings);
        CHECK(loaded.origin == scene.origin);
        REQUIRE(loaded.meshes.Size() == 2 && loaded.instances.Size() == 3);
        CHECK(loaded.meshes[0].positions[3] == Vec3(3.0f, 6.0f, -3.0f));
        CHECK(loaded.meshes[0].sections[1] == (BakeMeshSection{3, 1}));
        for (usize index = 0; index < scene.instances.Size(); ++index) {
            CHECK(loaded.instances[index] == scene.instances[index]);
        }

        CHECK(loaded.bakedLevels == scene.bakedLevels);
        REQUIRE(loaded.instanceMaterials.Size() == 5);
        CHECK(loaded.instanceMaterials[3] == 1 && loaded.instanceMaterials[4] == 0);
        CHECK(loaded.meshes[1].lightmapUvs.Size() == 0 && loaded.meshes[1].colors.Size() == 0);
        CHECK(loaded.instances[2] == scene.instances[2]);
        CHECK(loaded.allocations[1] == (BakeAllocation{2, 4, 1}));
        CHECK(loaded.materialCombos[0] == scene.materialCombos[0]);
        CHECK(loaded.materialCombos[1] == scene.materialCombos[1]);
        CHECK(loaded.materialCombos[1].instanceChannels ==
              BakeChannelsOf(BakeBlendMode::Translucent, false));
        REQUIRE(loaded.materialSurfaces.Size() == 2);
        for (usize index = 0; index < 2; ++index) {
            const BakeMaterialSurface& expected = scene.materialSurfaces[index];
            const BakeMaterialSurface& actual = loaded.materialSurfaces[index];
            CHECK(actual.blendMode == expected.blendMode);
            CHECK(actual.twoSided == expected.twoSided);
            CHECK(actual.castShadowAsMasked == expected.castShadowAsMasked);
            CHECK(actual.opacityClip == expected.opacityClip);
            CHECK(actual.diffuseBoost == expected.diffuseBoost);
            CHECK(actual.emissiveBoost == expected.emissiveBoost);
            CHECK(SameChannels(actual.channels, expected.channels));
        }

        REQUIRE(loaded.instanceSurfaces.Size() == 3);
        for (usize index = 0; index < 3; ++index) {
            const BakeInstanceSurface& expected = scene.instanceSurfaces[index];
            const BakeInstanceSurface& actual = loaded.instanceSurfaces[index];
            CHECK(actual.instance == expected.instance);
            CHECK(actual.section == expected.section);
            CHECK(actual.sampling == expected.sampling);
            CHECK(SameChannels(actual.channels, expected.channels));
        }

        REQUIRE(loaded.lights.Size() == 2);
        CHECK(loaded.lights[0].type == BakeLightType::Rect);
        CHECK(loaded.lights[0].tangent == Vec3(1.0f, 0.0f, 0.0f));
        CHECK(loaded.lights[1].mobility == BakeLightMobility::Stationary);
        CHECK(!loaded.lights[1].castShadow);
        CHECK(loaded.lights[1].usesShadowChannel);
        REQUIRE(loaded.shadowChannels.Size() == 2);
        CHECK(loaded.shadowChannels[0] == NoShadowMapChannel);
        CHECK(loaded.shadowChannels[1] == 0);
        CHECK(loaded.lights[0].iesProfile.HasValue() == optional);
        CHECK(loaded.lights[0].brightness == 16.0f);
        CHECK(loaded.lights[0].uniformPenumbraSize == scene.lights[0].uniformPenumbraSize);
        CHECK(loaded.lights[1].uniformPenumbraSize == 0.05f);
        CHECK(loaded.lights[1].positionRemainder == scene.lights[1].positionRemainder);
        CHECK(loaded.lights[0].sourceTexture.HasValue() == optional);
        CHECK(!loaded.lights[1].sourceTexture.HasValue());
        CHECK(loaded.sky.HasValue() == optional);
        if (optional) {
            CHECK(loaded.lights[0].iesProfile.Value().values[5] == 0.6f);
            REQUIRE(loaded.lights[0].sourceTexture.HasValue());
            const BakeLightImage& image = loaded.lights[0].sourceTexture.Value();
            CHECK(image.width == 2 && image.height == 1);
            CHECK(image.scale.x == 0.5f && image.scale.y == 2.0f);
            CHECK(image.offset.x == 0.25f && image.offset.y == -1.0f);
            REQUIRE(image.texels.Size() == 2);
            CHECK(image.texels[1] == Vec3(4.0f, 5.0f, 6.0f));
            CHECK(loaded.sky.Value().faces[23] == LinearColor(23.0f, 1.0f, 0.0f, 1.0f));
            CHECK(!loaded.sky.Value().lowerHemisphereIsBlack);
            CHECK(loaded.sky.Value().color == LinearColor(1.0f, 0.5f, 0.25f, 1.0f));
        }

        CHECK(loaded.importanceVolumes[0].shape.kind == VolumeShapeKind::Box);
        CHECK(loaded.importanceVolumes[0].shape.boxHalfExtent == Vec3d(60.0, 60.0, 60.0));
        CHECK(loaded.densityVolumes[0].shape.radius == 25.0);
        CHECK(loaded.densityVolumes[0].allowedMipLevelMax == 2);
        CHECK(loaded.portals[1] == scene.portals[1]);
    }
}

// 14.8.3절: revision은 내용만 따른다 — 같은 내용이면 같고, chunk마다 값 하나를 바꾸면 다르고,
// zstd 수준이 달라도 같다. 헤더의 revision은 BakeSceneRevision과 같다.
TEST(BakeScene_RevisionFollowsContentOnly) {
    SystemAllocator allocator;
    BakeScene scene(allocator);
    MakeScene(scene, true);
    auto base = BakeSceneRevision(scene);
    REQUIRE(base);
    BakeScene same(allocator);
    MakeScene(same, true);
    CHECK(BakeSceneRevision(same).Value() == base.Value());

    Array<uint8> fast(allocator);
    REQUIRE(WriteBakeScene(scene, fast, 1).IsOk());
    Array<uint8> small(allocator);
    REQUIRE(WriteBakeScene(scene, small, 19).IsOk());
    CHECK(ReadBakeSceneRevision(fast.View()).Value() == base.Value());
    CHECK(ReadBakeSceneRevision(small.View()).Value() == base.Value());

    // chunk마다 값 하나를 바꾼다(Settings·Meshes·Instances·Allocations·MaterialCombos·
    // MaterialSurfaces·Lights·Sky·Volumes·Portals).
    const auto changed = [&](auto&& change) noexcept {
        BakeScene edited(allocator);
        MakeScene(edited, true);
        change(edited);
        auto revision = BakeSceneRevision(edited);
        return revision && revision.Value() != base.Value();
    };
    CHECK(changed([](BakeScene& value) noexcept { value.settings.seed = 78; }));
    CHECK(changed(
        [](BakeScene& value) noexcept { value.settings.supportLowQualityLightmaps = true; }));
    CHECK(changed([](BakeScene& value) noexcept { value.origin.z = 0.25; }));
    CHECK(changed([](BakeScene& value) noexcept { value.meshes[1].uv0[0].x = 9.0f; }));
    CHECK(changed([](BakeScene& value) noexcept { value.meshes[1].variant = 1; }));
    CHECK(changed([](BakeScene& value) noexcept { value.instances[0].diffuseBoost = 2.0f; }));
    CHECK(changed([](BakeScene& value) noexcept { value.instances[0].level = 1; }));
    CHECK(changed([](BakeScene& value) noexcept { value.instances[1].lightmapResolution = 9; }));
    CHECK(changed([](BakeScene& value) noexcept { value.bakedLevels[1] = 4; }));
    CHECK(changed([](BakeScene& value) noexcept { value.allocations[0].lightmapUvChannel = 2; }));
    CHECK(
        changed([](BakeScene& value) noexcept { value.materialCombos[1].material = Asset(3, 0); }));
    CHECK(changed(
        [](BakeScene& value) noexcept { value.materialCombos[0].variantHash.bytes[9] = 1; }));
    CHECK(changed([](BakeScene& value) noexcept { value.materialSurfaces[0].twoSided = false; }));
    CHECK(changed([](BakeScene& value) noexcept { value.materialSurfaces[1].opacityClip = 0.5f; }));
    CHECK(
        changed([](BakeScene& value) noexcept { value.materialSurfaces[1].diffuseBoost = 0.5f; }));
    CHECK(
        changed([](BakeScene& value) noexcept { value.materialSurfaces[1].emissiveBoost = 0.5f; }));
    CHECK(changed([](BakeScene& value) noexcept {
        value.materialSurfaces[0].channels.normal.values[4] = 0;
    }));
    CHECK(changed([](BakeScene& value) noexcept {
        value.instanceSurfaces[2].channels.emissive.values[9] = 0;
    }));
    // 공간만 다른 장면도 다르다. 쓰는 section이 없는 조합 하나를 더해 공간을 바꾼다(재질 공간이면
    // 채널이 있어야 하고 인스턴스 공간이면 없어야 한다).
    const BakeSurfaceChannelUse opaque = BakeChannelsOf(BakeBlendMode::Opaque, false);
    const auto withUnused = [&](const BakeSurfaceChannelUse& instanceChannels) noexcept {
        BakeScene edited(allocator);
        MakeScene(edited, true);
        BakeMaterialCombo unused{Asset(3, 0)};
        unused.instanceChannels = instanceChannels;
        CHECK(edited.materialCombos.TryPushBack(unused).IsOk());
        BakeMaterialSurface& surface = *edited.materialSurfaces.TryEmplaceBack(allocator).Value();
        FillChannels(surface.channels, opaque.Without(instanceChannels), 16, 256, 0.0f);
        auto revision = BakeSceneRevision(edited);
        CHECK(revision.IsOk());
        return revision.Value();
    };
    BakeSurfaceChannelUse albedo;
    albedo.albedo = true;
    CHECK(withUnused({}) != withUnused(opaque));
    CHECK(withUnused({}) != withUnused(albedo));
    CHECK(withUnused(opaque) != withUnused(albedo));
    CHECK(changed([](BakeScene& value) noexcept { value.lights[1].brightness = 3.0f; }));
    CHECK(changed([](BakeScene& value) noexcept { value.lights[1].uniformPenumbraSize = 0.5f; }));
    CHECK(changed([](BakeScene& value) noexcept { value.lights[0].usesShadowChannel = false; }));
    CHECK(changed([](BakeScene& value) noexcept { value.shadowChannels[1] = 1; }));
    CHECK(changed([](BakeScene& value) noexcept {
        value.lights[0].sourceTexture.Value().texels[1].z = 7.0f;
    }));
    CHECK(changed([](BakeScene& value) noexcept { value.sky.Value().intensity = 2.0f; }));
    CHECK(
        changed([](BakeScene& value) noexcept { value.densityVolumes[0].allowedMipLevelMin = 1; }));
    CHECK(changed(
        [](BakeScene& value) noexcept { value.portals[0].transform.translation.x = 1.0f; }));
}

// 14.8.7절: 헤더·테이블·몸·해시 byte 하나 바꿈, 잘림, 끝에 붙은 byte, offset 빈틈은 CorruptData다.
TEST(BakeScene_DamagedFileIsCorruptData) {
    SystemAllocator allocator;
    BakeScene scene(allocator);
    MakeScene(scene, true);
    Array<uint8> written(allocator);
    REQUIRE(WriteBakeScene(scene, written).IsOk());

    const auto readCopy = [&](auto&& damage) noexcept {
        Array<uint8> copy(allocator);
        CHECK(copy.TryAppend(written.View()).IsOk());
        damage(copy);
        BakeScene loaded(allocator);
        MakeScene(loaded, false);
        const ErrorCode error = ErrorOf(ReadBakeScene(copy.View(), loaded));
        // 실패하면 out은 빈 장면이다.
        CHECK(loaded.meshes.Size() == 0 && loaded.lights.Size() == 0 && !loaded.sky.HasValue());
        return error;
    };

    // 헤더(매직·판·revision·chunk 수)와 테이블 칸마다(종류·offset·압축 크기·원래 크기·해시).
    const usize headerBytes[] = {0, 4, 8, 39, 40};
    for (const usize at : headerBytes) {
        CHECK(readCopy([&](Array<uint8>& bytes) noexcept { bytes[at] ^= 0x01; }) ==
              ErrorCode::CorruptData);
    }

    for (uint32 chunk = 0; chunk < BakeSceneChunkCount; ++chunk) {
        const usize entry = BakeSceneHeaderBytes + chunk * BakeSceneChunkEntryBytes;
        const usize fields[] = {0, 4, 12, 20, 28, 59};
        for (const usize field : fields) {
            CHECK(readCopy([&](Array<uint8>& bytes) noexcept { bytes[entry + field] ^= 0x01; }) ==
                  ErrorCode::CorruptData);
        }

        // chunk 몸 가운데 byte다. 빈 chunk에서는 zstd frame 헤더라, 압축 형식이 무시하라고 정한
        // 0x10 bit(unused bit)는 바꿔도 내용이 같다. 그래서 뜻이 있는 bit를 바꾼다.
        const uint64 offset = ReadU64At(written.Data() + entry + 4);
        const uint64 size = ReadU64At(written.Data() + entry + 12);
        CHECK(readCopy([&](Array<uint8>& bytes) noexcept {
                  bytes[static_cast<usize>(offset + size / 2)] ^= 0x01;
              }) == ErrorCode::CorruptData);
    }

    CHECK(readCopy([](Array<uint8>& bytes) noexcept {
              CHECK(bytes.TryResize(bytes.Size() - 1).IsOk());
          }) == ErrorCode::CorruptData);
    CHECK(readCopy([](Array<uint8>& bytes) noexcept {
              CHECK(bytes.TryResize(TableEnd - 1).IsOk());
          }) == ErrorCode::CorruptData);
    CHECK(readCopy([](Array<uint8>& bytes) noexcept { CHECK(bytes.TryPushBack(0).IsOk()); }) ==
          ErrorCode::CorruptData);

    RawChunks raw(allocator);
    REQUIRE(Extract(written, raw));
    const Array<uint8> gap = Assemble(allocator, raw, BakeSceneChunkCount, {}, 3);
    BakeScene loaded(allocator);
    CHECK(ErrorOf(ReadBakeScene(gap.View(), loaded)) == ErrorCode::CorruptData);
    // 다시 짠 파일 자체는 읽힌다(Assemble이 맞다).
    const Array<uint8> rebuilt = Assemble(allocator, raw, BakeSceneChunkCount, {});
    CHECK(ReadBakeScene(rebuilt.View(), loaded).IsOk());
}

// 14.8.7절: 해시가 맞아도 내용이 틀리면 CorruptData다 — bool 2, enum 범위 밖, schema 판, chunk
// 끝에 남는 byte, 번호 범위, 정렬 순서, 키 중복, 빈 chunk의 개수.
TEST(BakeScene_InvalidChunkContentIsCorruptData) {
    SystemAllocator allocator;
    BakeScene scene(allocator);
    MakeScene(scene, true);
    Array<uint8> written(allocator);
    REQUIRE(WriteBakeScene(scene, written).IsOk());
    RawChunks raw(allocator);
    REQUIRE(Extract(written, raw));

    const uint8 two[] = {2};
    const uint8 nine[] = {9};
    const uint8 version[] = {99, 0, 0, 0};
    const uint8 mesh[] = {99, 0, 0, 0};
    // Settings: schema 4 · quality @4 · … · compressLightmaps @53 ·
    // supportLowQualityLightmaps @54.
    CHECK(ReadPatched(allocator, raw, BakeSceneChunk::Settings, 54, Span<const uint8>(two)) ==
          ErrorCode::CorruptData);
    CHECK(ReadPatched(allocator, raw, BakeSceneChunk::Settings, 53, Span<const uint8>(two)) ==
          ErrorCode::CorruptData);
    CHECK(ReadPatched(allocator, raw, BakeSceneChunk::Settings, 4, Span<const uint8>(nine)) ==
          ErrorCode::CorruptData);
    CHECK(ReadPatched(allocator, raw, BakeSceneChunk::Settings, 0, Span<const uint8>(version)) ==
          ErrorCode::CorruptData);
    // chunk 끝에 남는 byte.
    const usize settingsSize = raw.Chunk(0).Size();
    CHECK(ReadPatched(allocator, raw, BakeSceneChunk::Settings, settingsSize,
                      Span<const uint8>(two)) == ErrorCode::CorruptData);
    // Instances: schema 4 · 개수 8 · key 16 · subIndex 4 · mesh @32.
    CHECK(ReadPatched(allocator, raw, BakeSceneChunk::Instances, 32, Span<const uint8>(mesh)) ==
          ErrorCode::CorruptData);

    // Portals: schema 4 · 개수 8 · portal 64 byte 둘 — 둘째 키를 첫째와 같게(중복), 둘을 맞바꿈
    // (정렬).
    const Span<const uint8> portals = raw.Chunk(static_cast<uint32>(BakeSceneChunk::Portals) - 1);
    REQUIRE(portals.Size() == 12 + 2 * 64);
    CHECK(ReadPatched(allocator, raw, BakeSceneChunk::Portals, 76, portals.Slice(12, 16)) ==
          ErrorCode::CorruptData);
    Array<uint8> swapped(allocator);
    CHECK(swapped.TryAppend(portals.Slice(0, 12)).IsOk());
    CHECK(swapped.TryAppend(portals.Slice(76, 64)).IsOk());
    CHECK(swapped.TryAppend(portals.Slice(12, 64)).IsOk());
    CHECK(ReadPatched(allocator, raw, BakeSceneChunk::Portals, 0, swapped.View()) ==
          ErrorCode::CorruptData);

    // Lights는 schema 6이다(IG7g2 — positionRemainder). 옛 판은 읽지 않는다(IGD32).
    const uint8 lightsOld[] = {1, 0, 0, 0};
    CHECK(raw.Chunk(static_cast<uint32>(BakeSceneChunk::Lights) - 1)[0] ==
          BakeSceneLightsSchemaVersion);
    CHECK(ReadPatched(allocator, raw, BakeSceneChunk::Lights, 0, Span<const uint8>(lightsOld)) ==
          ErrorCode::CorruptData);
    const uint8 lightsPrevious[] = {5, 0, 0, 0};
    CHECK(ReadPatched(allocator, raw, BakeSceneChunk::Lights, 0,
                      Span<const uint8>(lightsPrevious)) == ErrorCode::CorruptData);

    // Meshes는 schema 2다(CM6b3 — variant). 옛 판 1은 읽지 않는다.
    CHECK(raw.Chunk(static_cast<uint32>(BakeSceneChunk::Meshes) - 1)[0] ==
          BakeSceneMeshesSchemaVersion);
    CHECK(ReadPatched(allocator, raw, BakeSceneChunk::Meshes, 0, Span<const uint8>(lightsOld)) ==
          ErrorCode::CorruptData);

    // MaterialCombos는 schema 2다(IG4a1 — variantHash·space). 옛 판 1은 읽지 않는다. 조합:
    // schema 4 · 개수 8 · material 16 · variantHash 32 · space @60(첫 조합).
    const uint32 combos = static_cast<uint32>(BakeSceneChunk::MaterialCombos) - 1;
    REQUIRE(raw.Chunk(combos).Size() == 12 + 2 * (16 + ContentHash::Bytes + 1));
    CHECK(raw.Chunk(combos)[0] == BakeSceneMaterialCombosSchemaVersion);
    CHECK(ReadPatched(allocator, raw, BakeSceneChunk::MaterialCombos, 0,
                      Span<const uint8>(lightsOld)) == ErrorCode::CorruptData);
    CHECK(ReadPatched(allocator, raw, BakeSceneChunk::MaterialCombos, 60, Span<const uint8>(two)) ==
          ErrorCode::CorruptData);
    // 공간을 바꾸면 표면 chunk와 맞지 않는다.
    const uint8 one[] = {1};
    CHECK(ReadPatched(allocator, raw, BakeSceneChunk::MaterialCombos, 60, Span<const uint8>(one)) ==
          ErrorCode::CorruptData);

    // StationaryChannels는 schema 2다(IG6a). 옛 판, lights와 다른 개수, 범위 밖 채널, 후보가 아닌
    // 광원의 채널: schema 4 · 개수 8 · 채널 4 둘(rect @12, 태양 @16).
    const uint32 channels = static_cast<uint32>(BakeSceneChunk::StationaryChannels) - 1;
    REQUIRE(raw.Chunk(channels).Size() == 12 + 2 * 4);
    CHECK(raw.Chunk(channels)[0] == BakeSceneStationaryChannelsSchemaVersion);
    const auto channelPatch = [&](usize offset, Span<const uint8> bytes) noexcept {
        return ReadPatched(allocator, raw, BakeSceneChunk::StationaryChannels, offset, bytes);
    };
    const uint8 four[] = {4, 0, 0, 0};
    const uint8 zero[] = {0, 0, 0, 0};
    CHECK(channelPatch(0, Span<const uint8>(lightsOld)) == ErrorCode::CorruptData);
    CHECK(channelPatch(4, Span<const uint8>(one)) == ErrorCode::CorruptData);
    CHECK(channelPatch(16, Span<const uint8>(four)) == ErrorCode::CorruptData);
    CHECK(channelPatch(12, Span<const uint8>(zero)) == ErrorCode::CorruptData);
    CHECK(channelPatch(16, Span<const uint8>(one)) == ErrorCode::None);
    // 손대지 않으면 읽힌다(패치 경로 자체는 맞다).
    CHECK(ReadPatched(allocator, raw, BakeSceneChunk::Portals, 0, portals.Slice(0, 4)) ==
          ErrorCode::None);
}

// 14.9.6절 "chunk 6": schema 1, 범위 밖 enum·bool, 틀린 성분 수·크기·개수, 유한하지 않은 값, 번호가
// 틀린 인스턴스 표면은 CorruptData다.
TEST(BakeScene_InvalidSurfaceChunkIsCorruptData) {
    SystemAllocator allocator;
    BakeScene scene(allocator);
    MakeScene(scene, true);
    Array<uint8> written(allocator);
    REQUIRE(WriteBakeScene(scene, written).IsOk());
    RawChunks raw(allocator);
    REQUIRE(Extract(written, raw));
    const Span<const uint8> chunk =
        raw.Chunk(static_cast<uint32>(BakeSceneChunk::MaterialSurfaces) - 1);

    // 첫 조합: schema 4 · 개수 8 · blendMode @12 · twoSided @13 · castShadowAsMasked @14 · clip @15
    // · diffuseBoost @19 · emissiveBoost @23 · albedo size @27 · components @31 · 개수 @32 · 값
    // @40.
    constexpr usize BlendModeAt = 12;
    constexpr usize AlbedoAt = 27;
    constexpr usize AlbedoValuesAt = 40;
    constexpr usize ImageHeader = 4 + 1 + 8;
    constexpr usize SurfaceHeader = 3 + 3 * 4;
    // 16² 격자의 albedo·opacity·emissive·normal(성분 3·1·3·3)과 없는 transmission이다.
    constexpr usize FirstSurface = SurfaceHeader + 5 * ImageHeader + 256 * (3 + 1 + 3 + 3) * 2;
    constexpr usize SecondSurface = SurfaceHeader + 5 * ImageHeader;
    constexpr usize InstancesAt = BlendModeAt + FirstSurface + SecondSurface;
    REQUIRE(chunk.Size() > InstancesAt + 8);
    CHECK(chunk[0] == BakeSceneMaterialSurfacesSchemaVersion);
    CHECK(chunk[BlendModeAt] == static_cast<uint8>(BakeBlendMode::Masked));
    CHECK(chunk[AlbedoAt] == 16 && chunk[AlbedoAt + 4] == 3);
    CHECK(ReadU64At(chunk.Data() + AlbedoAt + 5) == 256 * 3);
    CHECK(ReadU64At(chunk.Data() + InstancesAt) == 3);

    const auto patched = [&](usize at, uint8 value) noexcept {
        const uint8 bytes[] = {value};
        return ReadPatched(allocator, raw, BakeSceneChunk::MaterialSurfaces, at,
                           Span<const uint8>(bytes));
    };
    CHECK(patched(BlendModeAt, chunk[BlendModeAt]) == ErrorCode::None);
    // 옛 판 1은 읽지 않는다(IGD32).
    CHECK(patched(0, 1) == ErrorCode::CorruptData);
    // 조합 표면의 개수.
    CHECK(patched(4, 1) == ErrorCode::CorruptData);
    CHECK(patched(4, 255) == ErrorCode::CorruptData);
    CHECK(patched(BlendModeAt, 8) == ErrorCode::CorruptData);
    // Opaque에는 opacity가 없다.
    CHECK(patched(BlendModeAt, 0) == ErrorCode::CorruptData);
    CHECK(patched(BlendModeAt + 1, 2) == ErrorCode::CorruptData);
    CHECK(patched(BlendModeAt + 2, 2) == ErrorCode::CorruptData);
    // 채널 머리: 크기, 격자 상한을 넘는 크기, 성분 수, 개수.
    CHECK(patched(AlbedoAt, 32) == ErrorCode::CorruptData);
    CHECK(patched(AlbedoAt + 3, 0xff) == ErrorCode::CorruptData);
    CHECK(patched(AlbedoAt + 4, 0) == ErrorCode::CorruptData);
    CHECK(patched(AlbedoAt + 4, 1) == ErrorCode::CorruptData);
    CHECK(patched(AlbedoAt + 5, 1) == ErrorCode::CorruptData);
    CHECK(patched(AlbedoAt + 12, 0x80) == ErrorCode::CorruptData);
    // 유한하지 않은 값(위 byte의 지수 bit를 모두 켠다)과 유한한 다른 값.
    CHECK(patched(AlbedoValuesAt + 1, 0x7c) == ErrorCode::CorruptData);
    CHECK(patched(AlbedoValuesAt + 1, 0x7e) == ErrorCode::CorruptData);
    CHECK(patched(AlbedoValuesAt + 1, 0x3c) == ErrorCode::None);
    // 인스턴스 표면: 개수, instance, section, sampling.
    CHECK(patched(InstancesAt, 2) == ErrorCode::CorruptData);
    CHECK(patched(InstancesAt + 8, 1) == ErrorCode::CorruptData);
    CHECK(patched(InstancesAt + 12, 0) == ErrorCode::CorruptData);
    CHECK(patched(InstancesAt + 16, 1) == ErrorCode::CorruptData);
    CHECK(patched(InstancesAt + 16, 2) == ErrorCode::CorruptData);
}

// 14.8.3절: 쓰기는 검사를 통과하지 못한 입력을 InvalidArgument로 거부하고 out을 바꾸지 않는다.
TEST(BakeScene_WriteRejectsInvalidScene) {
    SystemAllocator allocator;
    const auto rejected = [&](auto&& change) noexcept {
        BakeScene scene(allocator);
        MakeScene(scene, true);
        change(scene);
        Array<uint8> out(allocator);
        CHECK(out.TryPushBack(42).IsOk());
        const ErrorCode error = ErrorOf(WriteBakeScene(scene, out));
        CHECK(out.Size() == 1 && out[0] == 42);
        // revision도 같은 검사를 한다.
        CHECK(!BakeSceneRevision(scene));
        return error == ErrorCode::InvalidArgument;
    };

    CHECK(rejected([](BakeScene& value) noexcept { value.settings.maxBounces = 0; }));
    CHECK(rejected([](BakeScene& value) noexcept {
        value.settings.quality = static_cast<LightBakeQuality>(9);
    }));
    CHECK(rejected([](BakeScene& value) noexcept {
        const BakeInstance first = value.instances[0];
        value.instances[0] = value.instances[2];
        value.instances[2] = first;
    }));
    CHECK(rejected([](BakeScene& value) noexcept { value.instances[1].lod = 0; }));
    CHECK(rejected([](BakeScene& value) noexcept { value.instances[0].mesh = 2; }));
    CHECK(rejected([](BakeScene& value) noexcept { value.instances[0].flags |= 1u << 8; }));
    CHECK(rejected([](BakeScene& value) noexcept { value.instances[1].allocation = 0; }));
    CHECK(rejected([](BakeScene& value) noexcept { value.allocations[1].instance = 1; }));
    CHECK(rejected([](BakeScene& value) noexcept { value.instances[0].lightmapResolution = 8; }));
    CHECK(rejected([](BakeScene& value) noexcept { value.bakedLevels[0] = 3; }));
    CHECK(rejected([](BakeScene& value) noexcept { value.meshes[0].indices[0] = 4; }));
    CHECK(rejected([](BakeScene& value) noexcept { value.instanceMaterials[1] = 2; }));
    CHECK(rejected([](BakeScene& value) noexcept { value.instances[2].firstMaterial = 2; }));
    CHECK(rejected([](BakeScene& value) noexcept { (void)value.instanceMaterials.TryPopBack(); }));
    CHECK(
        rejected([](BakeScene& value) noexcept { value.meshes[0].sections[1].triangleCount = 2; }));
    CHECK(rejected([](BakeScene& value) noexcept { (void)value.meshes[0].normals.TryPopBack(); }));
    CHECK(rejected([](BakeScene& value) noexcept { value.meshes[1].lod = 0; }));
    // 모양 번호가 LOD보다 앞선다.
    CHECK(rejected([](BakeScene& value) noexcept { value.meshes[0].variant = 1; }));
    CHECK(rejected(
        [](BakeScene& value) noexcept { value.materialCombos[1].material = Asset(1, 0); }));
    CHECK(rejected([](BakeScene& value) noexcept { value.lights[1].key = Key(3, 0); }));
    CHECK(rejected(
        [](BakeScene& value) noexcept { value.lights[0].type = static_cast<BakeLightType>(4); }));
    CHECK(rejected([](BakeScene& value) noexcept {
        (void)value.lights[0].iesProfile.Value().values.TryPopBack();
    }));
    const float infinity = platform::PlatformMath::Infinity<float>();
    CHECK(rejected([&](BakeScene& value) noexcept { value.lights[0].position.y = infinity; }));
    CHECK(rejected([&](BakeScene& value) noexcept { value.lights[0].direction.x = infinity; }));
    CHECK(
        rejected([&](BakeScene& value) noexcept { value.lights[0].attenuationRadius = infinity; }));
    CHECK(rejected([](BakeScene& value) noexcept { value.lights[0].attenuationRadius = -1.0f; }));
    CHECK(rejected([](BakeScene& value) noexcept { value.lights[0].outerConeAngle = 90.0f; }));
    CHECK(rejected([](BakeScene& value) noexcept { value.lights[0].uniformPenumbraSize = 0.0f; }));
    CHECK(rejected([](BakeScene& value) noexcept { value.lights[0].uniformPenumbraSize = 1.5f; }));
    // 그림자 채널: 길이, 범위, 후보가 아닌 광원, 겹치는 두 광원의 같은 채널.
    CHECK(rejected([](BakeScene& value) noexcept { (void)value.shadowChannels.TryPopBack(); }));
    CHECK(rejected([](BakeScene& value) noexcept { value.shadowChannels[1] = 4; }));
    CHECK(rejected([](BakeScene& value) noexcept { value.shadowChannels[1] = -2; }));
    CHECK(rejected([](BakeScene& value) noexcept { value.shadowChannels[0] = 1; }));
    CHECK(rejected([](BakeScene& value) noexcept { value.lights[1].usesShadowChannel = false; }));
    CHECK(rejected([](BakeScene& value) noexcept {
        value.lights[0].mobility = BakeLightMobility::Stationary;
        value.shadowChannels[0] = 0;
    }));
    CHECK(rejected([](BakeScene& value) noexcept { value.sky.Value().resolution = 3; }));
    CHECK(rejected(
        [](BakeScene& value) noexcept { value.densityVolumes[0].allowedMipLevelMin = 3; }));
    CHECK(rejected([](BakeScene& value) noexcept {
        value.densityVolumes[0].allowedMipLevelMax = 4;
        value.densityVolumes[0].allowedMipLevelMin = 0;
    }));
    CHECK(rejected([](BakeScene& value) noexcept {
        value.importanceVolumes[0].shape.kind = static_cast<VolumeShapeKind>(3);
    }));
    CHECK(rejected([](BakeScene& value) noexcept { value.portals[1].key = Key(9, 0); }));
    CHECK(rejected([](BakeScene& value) noexcept {
        // Masked에는 투과 채널이 없다.
        value.materialCombos[0].instanceChannels.transmission = true;
    }));
}

TEST(BakeScene_InstancesBorrowSurfaces) {
    SystemAllocator allocator;
    BakeScene scene(allocator);
    MakeScene(scene, true);
    (void)AddBorrower(scene, 0);
    (void)AddBorrower(scene, 1);
    Array<uint8> bytes(allocator);
    REQUIRE(WriteBakeScene(scene, bytes).IsOk());
    BakeScene loaded(allocator);
    REQUIRE(ReadBakeScene(bytes.View(), loaded).IsOk());
    CHECK(loaded.instances == scene.instances);
    CHECK((loaded.instances[4].surfaceInstance == 1 && loaded.instanceSurfaces.Size() == 3));

    const auto rejected = [&](auto&& change) noexcept {
        BakeScene broken(allocator);
        MakeScene(broken, true);
        (void)AddBorrower(broken, 0);
        change(broken, broken.instances[3]);
        return ErrorOf(ValidateBakeScene(broken)) == ErrorCode::InvalidArgument;
    };
    CHECK(!rejected([](BakeScene&, BakeInstance&) noexcept {}));
    // 없는 번호, 자기 번호, 다시 빌리는 쪽, 할당이 있는 쪽, 다른 메시, 다른 LOD, 다른 조합이다.
    CHECK(rejected([](BakeScene&, BakeInstance& last) noexcept { last.surfaceInstance = 99; }));
    CHECK(rejected([](BakeScene&, BakeInstance& last) noexcept { last.surfaceInstance = 3; }));
    CHECK(rejected([](BakeScene& value, BakeInstance&) noexcept {
        AddBorrower(value, 1).surfaceInstance = 3;
    }));
    CHECK(rejected([](BakeScene& value, BakeInstance& last) noexcept {
        last.mesh = 0;
        last.lod = 0;
        last.surfaceInstance = 0;
        value.instanceMaterials[last.firstMaterial] = 0;
        CHECK(value.instanceMaterials.TryPushBack(1).IsOk());
    }));
    CHECK(rejected([](BakeScene& value, BakeInstance& last) noexcept {
        last.mesh = 0;
        CHECK(value.instanceMaterials.TryPushBack(1).IsOk());
    }));
    CHECK(rejected([](BakeScene&, BakeInstance& last) noexcept { last.lod = 0; }));
    CHECK(rejected([](BakeScene& value, BakeInstance& last) noexcept {
        value.instanceMaterials[last.firstMaterial] = 0;
    }));
    // 빌리는 인스턴스는 자기 표면을 갖지 않고, 빌려 준 쪽의 표면은 있어야 한다.
    CHECK(rejected([](BakeScene& value, BakeInstance&) noexcept {
        AddInstanceSurface(value, 3, 0, false, 3, BakeChannelsOf(BakeBlendMode::Translucent, false),
                           0.0f);
    }));
    CHECK(rejected(
        [](BakeScene&, BakeInstance& last) noexcept { last.surfaceInstance = BakeOwnSurface; }));
}

// 14.9.6절: 표면 배열이 조합·인스턴스와 맞지 않으면 쓰지 않는다.
TEST(BakeScene_WriteRejectsInvalidSurfaces) {
    SystemAllocator allocator;
    const auto errorAfter = [&](auto&& change) noexcept {
        BakeScene scene(allocator);
        MakeScene(scene, true);
        change(scene);
        return ErrorOf(ValidateBakeScene(scene));
    };
    const auto rejected = [&](auto&& change) noexcept {
        return errorAfter(change) == ErrorCode::InvalidArgument;
    };
    CHECK(errorAfter([](BakeScene&) noexcept {}) == ErrorCode::None);

    // 조합마다 하나.
    CHECK(rejected([](BakeScene& value) noexcept { (void)value.materialSurfaces.TryPopBack(); }));
    CHECK(rejected([](BakeScene& value) noexcept {
        value.materialSurfaces[0].blendMode = static_cast<BakeBlendMode>(8);
    }));
    // 통과 기준은 유한해야 한다(인스턴스 공간 조합도). 음수는 된다.
    const auto clipped = [&](usize combo, uint16 bits) noexcept {
        return errorAfter([combo, bits](BakeScene& value) noexcept {
            value.materialSurfaces[combo].opacityClip = Float16::FromBits(bits).ToFloat();
        });
    };
    CHECK(clipped(0, 0x7c00) == ErrorCode::InvalidArgument);
    CHECK(clipped(0, 0xfc00) == ErrorCode::InvalidArgument);
    CHECK(clipped(1, 0x7e00) == ErrorCode::InvalidArgument);
    CHECK(clipped(0, 0xbc00) == ErrorCode::None);
    // 채널 있음: 남는 채널, 빠진 채널, 인스턴스 공간 조합의 채널.
    CHECK(rejected([](BakeScene& value) noexcept {
        value.materialSurfaces[0].blendMode = BakeBlendMode::Opaque;
    }));
    CHECK(rejected([](BakeScene& value) noexcept {
        BakeSurfaceImage& emissive = value.materialSurfaces[0].channels.emissive;
        emissive.size = 0;
        emissive.components = 0;
        emissive.values.Clear();
    }));
    CHECK(rejected([](BakeScene& value) noexcept {
        FillChannels(value.materialSurfaces[1].channels,
                     BakeChannelsOf(BakeBlendMode::Translucent, false), 16, 256, 0.0f);
    }));
    // 없는 채널에 남은 크기.
    CHECK(rejected(
        [](BakeScene& value) noexcept { value.materialSurfaces[1].channels.albedo.size = 16; }));
    // 재질 공간 한 변: 2의 거듭제곱이 아님, 하한 아래, 상한 위. 32는 된다.
    const auto resized = [&](uint32 size) noexcept {
        return errorAfter([size](BakeScene& value) noexcept {
            FillChannels(value.materialSurfaces[0].channels,
                         BakeChannelsOf(BakeBlendMode::Masked, false), size,
                         static_cast<usize>(size) * size, 0.0f);
        });
    };
    CHECK(resized(32) == ErrorCode::None);
    CHECK(resized(24) == ErrorCode::InvalidArgument);
    CHECK(resized(8) == ErrorCode::InvalidArgument);
    CHECK(rejected([](BakeScene& value) noexcept {
        // 값 배열을 만들지 않아도 크기 검사가 먼저 거부한다.
        value.materialSurfaces[0].channels.opacity.size = 4096;
    }));
    // 길이와 유한 값.
    CHECK(rejected([](BakeScene& value) noexcept {
        (void)value.materialSurfaces[0].channels.albedo.values.TryPopBack();
    }));
    CHECK(rejected([](BakeScene& value) noexcept {
        value.materialSurfaces[0].channels.albedo.values[3] = 0x7c00;
    }));
    CHECK(rejected([](BakeScene& value) noexcept {
        value.instanceSurfaces[1].channels.transmission.values[8] = 0xfe00;
    }));

    // 인스턴스 표면: 빠짐, 남음, 번호, 방식, 격자 크기, 정점 수, 채널.
    CHECK(rejected([](BakeScene& value) noexcept { (void)value.instanceSurfaces.TryPopBack(); }));
    CHECK(rejected([](BakeScene& value) noexcept {
        AddInstanceSurface(value, 2, 1, true, 16, BakeChannelsOf(BakeBlendMode::Translucent, false),
                           0.0f);
    }));
    CHECK(rejected([](BakeScene& value) noexcept { value.instanceSurfaces[0].section = 0; }));
    CHECK(rejected([](BakeScene& value) noexcept { value.instanceSurfaces[2].instance = 1; }));
    CHECK(rejected([](BakeScene& value) noexcept {
        value.instanceSurfaces[1].sampling = BakeSurfaceSampling::Grid;
    }));
    CHECK(rejected([](BakeScene& value) noexcept { value.allocations[0].resolution = 32; }));
    CHECK(rejected([](BakeScene& value) noexcept {
        FillChannels(value.instanceSurfaces[1].channels,
                     BakeChannelsOf(BakeBlendMode::Translucent, false), 4, 4, 0.0f);
    }));
    // 공간이 갈리는 조합: 채널은 한쪽에만 있다.
    const auto split = [&](bool isInMaterial, bool isOutOfInstances) noexcept {
        return errorAfter([=](BakeScene& value) noexcept {
            value.materialCombos[1].instanceChannels.opacity = false;
            if (isInMaterial) {
                BakeSurfaceChannelUse opacity;
                opacity.opacity = true;
                FillChannels(value.materialSurfaces[1].channels, opacity, 16, 256, 0.0f);
            }

            for (BakeInstanceSurface& surface : value.instanceSurfaces) {
                if (isOutOfInstances) {
                    BakeSurfaceImage& image = surface.channels.opacity;
                    image.size = 0;
                    image.components = 0;
                    image.values.Clear();
                }
            }
        });
    };
    CHECK(split(true, true) == ErrorCode::None);
    CHECK(split(true, false) == ErrorCode::InvalidArgument);
    CHECK(split(false, true) == ErrorCode::InvalidArgument);
    // Modulate는 castShadowAsMasked일 때만 opacity가 있다.
    const auto modulated = [&](bool castShadowAsMasked) noexcept {
        return errorAfter([castShadowAsMasked](BakeScene& value) noexcept {
            value.materialSurfaces[1].blendMode = BakeBlendMode::Modulate;
            value.materialSurfaces[1].castShadowAsMasked = castShadowAsMasked;
        });
    };
    CHECK(modulated(false) == ErrorCode::InvalidArgument);
    CHECK(modulated(true) == ErrorCode::None);
    // 배율은 유한한 0 이상이다.
    const auto boosted = [&](uint16 bits) noexcept {
        return errorAfter([bits](BakeScene& value) noexcept {
            value.materialSurfaces[1].emissiveBoost = Float16::FromBits(bits).ToFloat();
        });
    };
    CHECK(boosted(0x0000) == ErrorCode::None);
    CHECK(boosted(0xbc00) == ErrorCode::InvalidArgument);
    CHECK(boosted(0x7c00) == ErrorCode::InvalidArgument);
    CHECK(boosted(0x7e00) == ErrorCode::InvalidArgument);
    // 하늘 capture의 표시는 추출 동안만 있다.
    CHECK(rejected([](BakeScene& value) noexcept {
        value.instances[0].flags |= BakeInstanceFlagBit(BakeInstanceFlags::SkyCapture);
    }));
    // 하한으로 잘린 격자(할당 4 → 16)와 같은 크기가 되는 할당 8은 된다.
    CHECK(errorAfter([](BakeScene& value) noexcept {
              value.allocations[1].resolution = 8;
              value.instances[2].lightmapResolution = 8;
          }) == ErrorCode::None);
}

// 진단 번호는 IGN 번호 그대로다(4.6절 테이블).
TEST(BakeScene_DiagnosticCodesMatchTable) {
    CHECK(static_cast<uint16>(IgnisDiagnosticCode::NothingToBake) == 1);
    CHECK(static_cast<uint16>(IgnisDiagnosticCode::LodLightmapUvMismatch) == 9);
    CHECK(static_cast<uint16>(IgnisDiagnosticCode::SettingOutOfRange) == 26);
    CHECK(static_cast<uint16>(IgnisDiagnosticCode::VolumeShapeMissing) == 28);
    CHECK(static_cast<uint16>(IgnisDiagnosticCode::MeshSourceUnavailable) == 32);
    CHECK(static_cast<uint16>(IgnisDiagnosticCode::MaterialTranslationFailed) == 33);
    CHECK(static_cast<uint16>(IgnisDiagnosticCode::MaterialTextureMissing) == 34);
    CHECK(static_cast<uint16>(IgnisDiagnosticCode::SkyCaptureEmpty) == 35);
    CHECK(static_cast<uint16>(IgnisDiagnosticCode::SkyCapturePrimitiveSkipped) == 36);
    CHECK(static_cast<uint16>(IgnisDiagnosticCode::MultipleSkyMedia) == 37);
    CHECK(static_cast<uint16>(IgnisDiagnosticCode::VolumeCellSizeIncreased) == 42);
    CHECK(static_cast<uint16>(IgnisDiagnosticCode::VolumeDoesNotMatchMainLevel) == 43);
    CHECK(static_cast<uint16>(IgnisDiagnosticCode::TexelMarksNotWritten) == 44);
    CHECK(static_cast<uint16>(IgnisDiagnosticCode::PreviewStopped) == 45);
    CHECK(static_cast<uint16>(IgnisDiagnosticCode::AssemblyWithoutLightmap) == 46);
    CHECK(static_cast<uint16>(IgnisDiagnosticCode::SharedInstanceSurface) ==
          IgnisDiagnosticCodeMax);
    CHECK(!IsKnownIgnisDiagnosticCode(0) && IsKnownIgnisDiagnosticCode(47) &&
          !IsKnownIgnisDiagnosticCode(48));
    // 8은 비웠다(14.13.8절).
    CHECK(!IsKnownIgnisDiagnosticCode(IgnisRetiredDiagnosticCode));
}

} // namespace rocks::test::bake_scene_tests_file
