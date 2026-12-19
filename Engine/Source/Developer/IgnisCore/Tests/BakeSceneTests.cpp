// BakeScene 형식 시험(Docs/Design/Ignis 14.8.3·14.8.7절 IG3c): 손으로 꾸린 장면의 쓰기·읽기 왕복과
// byte 결정성, revision 규칙(내용에만 의존 — 압축 수준과 무관), 손상(헤더·테이블·몸·해시·잘림·
// 남는 byte·빈틈·bool·enum·번호·정렬·중복·schema 판)의 CorruptData, 쓰기의 InvalidArgument 거부.
#include <Base/InitializerList.h>
#include <Compression/Compression.h>
#include <ContentHashing/ContentHasher.h>
#include <Core/Memory/SystemAllocator.h>
#include <IgnisCore/IgnisDiagnosticCode.h>
#include <IgnisCore/Scene/BakeSceneFile.h>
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

// 모든 chunk에 값이 있는 장면이다. optional이면 하늘과 IES도 담는다.
void MakeScene(BakeScene& scene, bool optional) noexcept {
    scene.settings.quality = LightBakeQuality::High;
    scene.settings.maxBounces = 7;
    scene.settings.seed = 77;
    scene.settings.environmentColor = LinearColor(0.1f, 0.2f, 0.3f, 1.0f);
    scene.settings.forceVolumeLightmapsOnly = true;
    scene.origin = Vec3d(512.0, -3.0, 0.5);

    BakeMaterialCombo first{Asset(1, 1)};
    first.variantHash.bytes[0] = 0x11;
    first.variantHash.bytes[ContentHash::Bytes - 1] = 0x22;
    BakeMaterialCombo second{Asset(2, 0)};
    second.variantHash.bytes[5] = 0x33;
    second.space = BakeMaterialSpace::Instance;
    CHECK(scene.materialCombos.TryPushBack(first).IsOk());
    CHECK(scene.materialCombos.TryPushBack(second).IsOk());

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
    BakeInstance coarse = first;
    coarse.mesh = 1;
    coarse.lod = 1;
    coarse.firstMaterial = 2;
    coarse.flags = BakeInstanceFlagBit(BakeInstanceFlags::OccluderOnly);
    coarse.allocation = BakeNoAllocation;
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
    CHECK(scene.instances.TryPushBack(first).IsOk());
    CHECK(scene.instances.TryPushBack(coarse).IsOk());
    CHECK(scene.instances.TryPushBack(mirrored).IsOk());
    // section 머티리얼: first(quad 둘) 0·1, coarse(삼각형 하나) 1, mirrored(quad 둘) 1·0.
    for (const uint32 combo : {0u, 1u, 1u, 1u, 0u}) {
        CHECK(scene.instanceMaterials.TryPushBack(combo).IsOk());
    }

    CHECK(scene.allocations.TryPushBack(BakeAllocation{0, 128, 1}).IsOk());
    CHECK(scene.allocations.TryPushBack(BakeAllocation{2, 64, 1}).IsOk());

    BakeLight& rect = *scene.lights.TryEmplaceBack().Value();
    rect.key = Key(3, 0);
    rect.type = BakeLightType::Rect;
    rect.position = Vec3(0.0f, 0.0f, 99.0f);
    rect.direction = Vec3(0.0f, 0.0f, -1.0f);
    rect.tangent = Vec3(1.0f, 0.0f, 0.0f);
    rect.intensity = 16.0f;
    rect.intensityUnits = BakeLightUnits::Candelas;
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

        rect.iesBrightness.Emplace(BakeIesBrightness{1500.0f, 2.0f});
        rect.useIesBrightness = true;
        rect.iesBrightnessScale = 0.75f;
    }

    BakeLight& sun = *scene.lights.TryEmplaceBack().Value();
    sun.key = Key(4, 0);
    sun.type = BakeLightType::Directional;
    sun.mobility = BakeLightMobility::Stationary;
    sun.lightSourceAngle = 0.5357f;
    sun.castShadow = false;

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
        REQUIRE(loaded.instanceMaterials.Size() == 5);
        CHECK(loaded.instanceMaterials[3] == 1 && loaded.instanceMaterials[4] == 0);
        CHECK(loaded.meshes[1].lightmapUvs.Size() == 0 && loaded.meshes[1].colors.Size() == 0);
        CHECK(loaded.instances[2] == scene.instances[2]);
        CHECK(loaded.allocations[1] == (BakeAllocation{2, 64, 1}));
        CHECK(loaded.materialCombos[0] == scene.materialCombos[0]);
        CHECK(loaded.materialCombos[1] == scene.materialCombos[1]);
        CHECK(loaded.materialCombos[1].space == BakeMaterialSpace::Instance);
        REQUIRE(loaded.lights.Size() == 2);
        CHECK(loaded.lights[0].type == BakeLightType::Rect);
        CHECK(loaded.lights[0].tangent == Vec3(1.0f, 0.0f, 0.0f));
        CHECK(loaded.lights[1].mobility == BakeLightMobility::Stationary);
        CHECK(!loaded.lights[1].castShadow);
        CHECK(loaded.lights[0].iesProfile.HasValue() == optional);
        CHECK(loaded.lights[0].iesBrightness.HasValue() == optional);
        CHECK(!loaded.lights[1].iesBrightness.HasValue());
        CHECK(loaded.sky.HasValue() == optional);
        if (optional) {
            CHECK(loaded.lights[0].iesProfile.Value().values[5] == 0.6f);
            REQUIRE(loaded.lights[0].iesBrightness.HasValue());
            CHECK(loaded.lights[0].iesBrightness.Value().brightness == 1500.0f);
            CHECK(loaded.lights[0].iesBrightness.Value().textureMultiplier == 2.0f);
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

    // chunk마다 값 하나를 바꾼다(Settings·Meshes·Instances·Allocations·MaterialCombos·Lights·
    // Sky·Volumes·Portals).
    const auto changed = [&](auto&& change) noexcept {
        BakeScene edited(allocator);
        MakeScene(edited, true);
        change(edited);
        auto revision = BakeSceneRevision(edited);
        return revision && revision.Value() != base.Value();
    };
    CHECK(changed([](BakeScene& value) noexcept { value.settings.seed = 78; }));
    CHECK(changed([](BakeScene& value) noexcept { value.origin.z = 0.25; }));
    CHECK(changed([](BakeScene& value) noexcept { value.meshes[1].uv0[0].x = 9.0f; }));
    CHECK(changed([](BakeScene& value) noexcept { value.instances[0].diffuseBoost = 2.0f; }));
    CHECK(changed([](BakeScene& value) noexcept { value.allocations[0].resolution = 256; }));
    CHECK(
        changed([](BakeScene& value) noexcept { value.materialCombos[1].material = Asset(3, 0); }));
    CHECK(changed(
        [](BakeScene& value) noexcept { value.materialCombos[0].variantHash.bytes[9] = 1; }));
    CHECK(changed([](BakeScene& value) noexcept {
        value.materialCombos[0].space = BakeMaterialSpace::Instance;
    }));
    CHECK(changed([](BakeScene& value) noexcept { value.lights[1].intensity = 3.0f; }));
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

        // chunk 몸 가운데 byte.
        const uint64 offset = ReadU64At(written.Data() + entry + 4);
        const uint64 size = ReadU64At(written.Data() + entry + 12);
        CHECK(readCopy([&](Array<uint8>& bytes) noexcept {
                  bytes[static_cast<usize>(offset + size / 2)] ^= 0x10;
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
    const uint8 version[] = {2, 0, 0, 0};
    const uint8 mesh[] = {99, 0, 0, 0};
    // Settings: schema 4 · quality @4 · … · compressLightmaps @53.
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

    // Lights는 schema 2다(IG3d4 — IES 밝기). 옛 판 1은 읽지 않는다(IGD32).
    const uint8 lightsOld[] = {1, 0, 0, 0};
    CHECK(raw.Chunk(static_cast<uint32>(BakeSceneChunk::Lights) - 1)[0] ==
          BakeSceneLightsSchemaVersion);
    CHECK(ReadPatched(allocator, raw, BakeSceneChunk::Lights, 0, Span<const uint8>(lightsOld)) ==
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
    const uint8 instanceSpace[] = {1};
    CHECK(ReadPatched(allocator, raw, BakeSceneChunk::MaterialCombos, 60,
                      Span<const uint8>(instanceSpace)) == ErrorCode::None);

    // 빈 chunk(MaterialSurfaces)의 개수가 0이 아니면 schema 1 위반이다.
    const uint8 one[] = {1};
    CHECK(ReadPatched(allocator, raw, BakeSceneChunk::MaterialSurfaces, 4,
                      Span<const uint8>(one)) == ErrorCode::CorruptData);
    // 손대지 않으면 읽힌다(패치 경로 자체는 맞다).
    CHECK(ReadPatched(allocator, raw, BakeSceneChunk::Portals, 0, portals.Slice(0, 4)) ==
          ErrorCode::None);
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
    CHECK(rejected([](BakeScene& value) noexcept { value.meshes[0].indices[0] = 4; }));
    CHECK(rejected([](BakeScene& value) noexcept { value.instanceMaterials[1] = 2; }));
    CHECK(rejected([](BakeScene& value) noexcept { value.instances[2].firstMaterial = 2; }));
    CHECK(rejected([](BakeScene& value) noexcept { (void)value.instanceMaterials.TryPopBack(); }));
    CHECK(
        rejected([](BakeScene& value) noexcept { value.meshes[0].sections[1].triangleCount = 2; }));
    CHECK(rejected([](BakeScene& value) noexcept { (void)value.meshes[0].normals.TryPopBack(); }));
    CHECK(rejected([](BakeScene& value) noexcept { value.meshes[1].lod = 0; }));
    CHECK(rejected(
        [](BakeScene& value) noexcept { value.materialCombos[1].material = Asset(1, 0); }));
    CHECK(rejected([](BakeScene& value) noexcept { value.lights[1].key = Key(3, 0); }));
    CHECK(rejected(
        [](BakeScene& value) noexcept { value.lights[0].type = static_cast<BakeLightType>(4); }));
    CHECK(rejected([](BakeScene& value) noexcept {
        (void)value.lights[0].iesProfile.Value().values.TryPopBack();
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
}

// 진단 번호는 IGN 번호 그대로다(4.6절 테이블).
TEST(BakeScene_DiagnosticCodesMatchTable) {
    CHECK(static_cast<uint16>(IgnisDiagnosticCode::NothingToBake) == 1);
    CHECK(static_cast<uint16>(IgnisDiagnosticCode::LodLightmapUvMismatch) == 9);
    CHECK(static_cast<uint16>(IgnisDiagnosticCode::SettingOutOfRange) == 26);
    CHECK(static_cast<uint16>(IgnisDiagnosticCode::VolumeShapeMissing) == 28);
    CHECK(static_cast<uint16>(IgnisDiagnosticCode::MeshSourceUnavailable) == 32);
    CHECK(static_cast<uint16>(IgnisDiagnosticCode::MaterialTranslationFailed) == 33);
    CHECK(static_cast<uint16>(IgnisDiagnosticCode::MaterialTextureMissing) ==
          IgnisDiagnosticCodeMax);
    CHECK(!IsKnownIgnisDiagnosticCode(0) && IsKnownIgnisDiagnosticCode(34) &&
          !IsKnownIgnisDiagnosticCode(35));
}

} // namespace rocks::test::bake_scene_tests_file
