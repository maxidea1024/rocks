#include "BakePublishFixture.h"

#include <AssetDatabase/ImportRecord.h>
#include <Base/InitializerList.h>
#include <IgnisCore/IgnisDiagnosticCode.h>

namespace rocks::bake_publish_test {

namespace {

constexpr LightmapTextureKind AllKinds[] = {
    LightmapTextureKind::HqCoefficients, LightmapTextureKind::LqCoefficients,
    LightmapTextureKind::SkyOcclusion, LightmapTextureKind::StaticShadow};

ObjectHandle TextureOf(const LightmapAtlas& atlas, LightmapTextureKind kind) noexcept {
    switch (kind) {
    case LightmapTextureKind::HqCoefficients:
        return atlas.hqCoefficients.Handle();
    case LightmapTextureKind::LqCoefficients:
        return atlas.lqCoefficients.Handle();
    case LightmapTextureKind::SkyOcclusion:
        return atlas.skyOcclusion.Handle();
    case LightmapTextureKind::StaticShadow:
        return atlas.staticShadow.Handle();
    }

    return ObjectHandle{};
}

// 자료의 이름과 글자(A·B)로 끝나는 텍스처 파일 수다.
usize TextureFiles(const MemoryFileSystem& files, StringView data, char letter) noexcept {
    const char suffix[] = {'_', letter, '.', 'r', 'a', 's', 's', 'e', 't', '\0'};
    usize count = 0;
    for (usize index = 0; index < files.NodeCount(); ++index) {
        const StringView name = files.NodeName(index);
        count += name.StartsWith(data) && name.EndsWith(suffix) ? 1 : 0;
    }

    return count;
}

usize MainTextures(const PublishScene& scene, char letter) noexcept {
    return TextureFiles(scene.files, "Content/Maps/Main_LightingData_", letter);
}

usize SubTextures(const PublishScene& scene, char letter) noexcept {
    return TextureFiles(scene.files, "Content/Maps/Sub_LightingData_", letter);
}

// 색인에 고아가 없는지다.
bool HasNoOrphans(AssetEnv& env, const AssetIndex& index) noexcept {
    Array<const AssetIndexEntry*> entries(env.allocator);
    auto path = ParseLogicalPath(env.allocator, MainDataPath);
    if (!path || !index.ListUnder(path.Value().Directory(), true, entries)) {
        return false;
    }

    for (const AssetIndexEntry* entry : entries) {
        if (index.OrphanReason(*entry) != AssetOrphanReason::None) {
            return false;
        }
    }

    return !entries.IsEmpty();
}

// 텍스처 하나의 설정과 원본이 bake의 것인지다.
void CheckTexture(EditorPackageSet& packages, const PublishBake& bake, uint32 atlas,
                  LightmapTextureKind kind, ObjectHandle handle) noexcept {
    const Texture2D* texture = Pointer<Texture2D>(packages.Registry(), handle);
    CHECK(texture != nullptr);
    if (texture == nullptr) {
        return;
    }

    const ignis::LightmapAtlasSize& size = bake.atlases[atlas].size;
    const bool isColor =
        kind == LightmapTextureKind::HqCoefficients || kind == LightmapTextureKind::LqCoefficients;
    CHECK(texture->source.format == bake.FormatOf(atlas, kind));
    CHECK(texture->source.sizeX == size.width);
    CHECK(texture->source.sizeY == size.height * (isColor ? 2 : 1));
    CHECK(texture->source.numSlices == 1);
    CHECK(texture->srgb == 0);
    CHECK(texture->mipGenSettings == TextureMipGenSettings::LeaveExistingMips);
    const bool isShadow = kind == LightmapTextureKind::StaticShadow;
    CHECK(texture->lodGroup == (isShadow ? TextureGroup::Shadowmap : TextureGroup::Lightmap));
    CHECK(texture->compressionNone == (isShadow ? 1u : 0u));
    CHECK(texture->compressionNoAlpha == (kind == LightmapTextureKind::LqCoefficients ? 1u : 0u));
    SystemAllocator allocator;
    Array<uint8> expected(allocator);
    bake.FillTexels(atlas, kind, expected);
    auto package = packages.Registry().GetOutermost(packages.Access(), handle);
    CHECK(package);
    const EditorPackageInfo* info = package ? packages.FindByPackage(package.Value()) : nullptr;
    CHECK(info != nullptr);
    if (info != nullptr) {
        auto bytes = info->store->ReadBulk(texture->source.bulk);
        CHECK(bytes && SameBytes(bytes.Value(), expected.View()));
    }
}

void CheckHeader(const LevelLightingData& data, const PublishBake& bake, uint32 level) noexcept {
    CHECK(data.Validate());
    CHECK(data.bakeSceneRevision == bake.result.sceneRevision);
    CHECK(!(data.publishId == Guid{}));
    CHECK(data.checksum == bake.result.checksum);
    CHECK(data.seed == bake.version);
    CHECK(data.levelFingerprint == bake.Value(700 + level));
    CHECK(data.bakeFingerprint == bake.Value(750));
    CHECK(data.bakedBackend == LightBakeBackend::Cpu);
    CHECK(data.bakedQuality == bake.extracted.scene.settings.quality);
    CHECK(data.bakedSettings == LightBakeWorldSettingsFrom(bake.extracted.scene.settings));
    CHECK(data.fingerprintVersion != 0);
    CHECK(data.backendVersion.View().StartsWith("cpu 6, post "));
    CHECK(data.backendVersion.View().EndsWith(", Test 1"));
    CHECK(data.bakedLevels.Size() == 2);
    CHECK(data.bakedLevels[0] == FixedId(MainLevelId).value);
    CHECK(data.bakedLevelInstances.Size() == 1);
    CHECK(data.bakedLevelInstances[0] == Placement);
}

// 볼륨의 층 하나가 expected 그대로 저장되었는지다.
void CheckLayer(const EditorPackageInfo& info, const VolumeLightmapLayer& layer,
                graphics::PixelFormat format, const Array<uint8>& expected) noexcept {
    CHECK(layer.IsEmpty() == expected.IsEmpty());
    if (layer.IsEmpty() || expected.IsEmpty()) {
        return;
    }

    CHECK(layer.Format() == format);
    auto bytes = info.store->ReadBulk(layer.data);
    CHECK(bytes && SameBytes(bytes.Value(), expected.View()));
}

// 자료 id의 볼륨 전부가 bake에서 게시 번호 level인 몫인지다.
void CheckVolumes(AssetService& service, AssetId id, const PublishBake& bake,
                  uint32 level) noexcept {
    using graphics::PixelFormat;
    const LevelLightingData* data = OpenValue<LevelLightingData>(service, id);
    const EditorPackageInfo* info = service.Packages().Find(id);
    CHECK(data != nullptr && info != nullptr);
    if (data == nullptr || info == nullptr) {
        return;
    }

    usize count = 0;
    for (const BakedVolumePart& part : bake.volume.parts) {
        if (part.level != level) {
            continue;
        }

        ++count;
        const VolumeLightmapEntry* entry = data->FindVolume(part.levelInstance);
        CHECK(entry != nullptr);
        if (entry == nullptr) {
            continue;
        }

        const VolumeLightmapData& value = entry->data;
        CHECK((value.bounds.min == bake.volume.bounds.min &&
               value.bounds.max == bake.volume.bounds.max));
        CHECK(value.indirectionDimensions == bake.volume.indexCells);
        CHECK(value.brickSize == 4);
        CHECK(value.brickDataDimensions == part.atlasBricks * 5);
        CHECK(value.subLevelBrickPositions == part.brickCells);
        CHECK(value.indirection.IsEmpty() == !part.isMain);
        if (part.isMain) {
            CheckLayer(*info, value.indirection, PixelFormat::RGBA8Uint,
                       bake.volume.mainIndirection);
        }

        CheckLayer(*info, value.ambientVector, PixelFormat::RG11B10Ufloat, part.ambientVector);
        for (uint32 layer = 0; layer < VolumeLightmapShLayerCount; ++layer) {
            CheckLayer(*info, value.shCoefficients[layer], PixelFormat::RGBA8Unorm,
                       part.shCoefficients[layer]);
        }

        CheckLayer(*info, value.skyBentNormal, PixelFormat::RGBA8Unorm, part.skyBentNormal);
        CheckLayer(*info, value.directionalLightShadowing, PixelFormat::R8Unorm,
                   part.directionalLightShadowing);
        // 장면의 Static 광원 전부다. 다른 Level의 것도 든다.
        CHECK(value.includedStaticLights.Size() == 2);
        CHECK(value.includedStaticLights.Contains(PublishBake::LightKey(0)));
        CHECK(value.includedStaticLights.Contains(PublishBake::LightKey(2)));
    }

    CHECK(data->volumes.Size() == count);
}

void CheckInstance(const LevelLightingData& data, const PublishBake& bake, uint32 instance,
                   int32 atlas, uint8 channels) noexcept {
    const LightmapInstanceEntry* entry = data.FindInstance(PublishBake::InstanceKey(instance), 0);
    CHECK(entry != nullptr);
    if (entry == nullptr) {
        return;
    }

    const BakedLightmapEntry& baked = bake.entries[instance];
    CHECK(entry->atlas == atlas);
    CHECK(entry->shadowChannelMask == channels);
    CHECK(entry->inputFingerprint == bake.Value(900 + instance));
    CHECK((BakeInstanceOwner{entry->owner, entry->ownerIsPlacement} ==
           PublishBake::OwnerOf(instance)));
    CHECK(entry->relevantStaticLights.Size() == 1);
    CHECK(entry->relevantStaticLights[0] == PublishBake::LightKey(0));
    CHECK(entry->irrelevantLights.Size() == 2);
    CHECK(entry->irrelevantLights[1] == PublishBake::LightKey(2));
    const bool hasLightmap = atlas != NoLightmapAtlas;
    CHECK((entry->lightmapCoordinateScaleBias == baked.coordinateScaleBias) == hasLightmap);
    CHECK((entry->shadowmapCoordinateScaleBias == baked.coordinateScaleBias) == hasLightmap);
    CHECK((entry->invUniformPenumbraSize == baked.invUniformPenumbraSize) == hasLightmap);
    for (uint32 row = 0; row < LightmapCoefficientCount; ++row) {
        CHECK((entry->scaleVectors[row] == baked.quantization.scaleVectors[row]) == hasLightmap);
        CHECK((entry->addVectors[row] == baked.quantization.addVectors[row]) == hasLightmap);
    }
}

// Main 자료 전부가 bake의 것인지다. 디스크에서 다시 연 서비스로 부르면 저장된 내용을 본다.
void CheckMain(AssetService& service, AssetId id, const PublishBake& bake) noexcept {
    const LevelLightingData* data = OpenValue<LevelLightingData>(service, id);
    CHECK(data != nullptr);
    if (data == nullptr) {
        return;
    }

    CheckHeader(*data, bake, MainIndex);
    CheckVolumes(service, id, bake, MainIndex);
    CHECK(data->instances.Size() == 4);
    CheckInstance(*data, bake, 0, 0, 0b0101);
    CheckInstance(*data, bake, 1, 1, 0);
    CheckInstance(*data, bake, 2, NoLightmapAtlas, 0);
    // 가리기만 한 물체는 정체와 지문만 남는다.
    const LightmapInstanceEntry* occluder =
        data->FindInstance(PublishBake::InstanceKey(PublishBake::OccluderIndex), 0);
    CHECK(occluder != nullptr);
    if (occluder != nullptr) {
        CHECK(occluder->atlas == NoLightmapAtlas && occluder->shadowChannelMask == 0);
        CHECK(occluder->inputFingerprint == bake.Value(900 + PublishBake::OccluderIndex));
        CHECK((BakeInstanceOwner{occluder->owner, occluder->ownerIsPlacement} ==
               PublishBake::OwnerOf(PublishBake::OccluderIndex)));
        CHECK(occluder->relevantStaticLights.IsEmpty() && occluder->irrelevantLights.IsEmpty());
    }

    CHECK(data->lights.Size() == 2);
    const LightBakeLightEntry* fixed = data->FindLight(PublishBake::LightKey(0));
    const LightBakeLightEntry* stationary = data->FindLight(PublishBake::LightKey(1));
    CHECK(fixed != nullptr && stationary != nullptr);
    if (fixed != nullptr && stationary != nullptr) {
        CHECK(fixed->hasStaticLighting && !stationary->hasStaticLighting);
        CHECK(fixed->shadowMapChannel == NoShadowMapChannel && stationary->shadowMapChannel == 0);
        CHECK(fixed->inputFingerprint == bake.Value(800));
        CHECK(stationary->inputFingerprint == bake.Value(801));
        CHECK(fixed->depthMap.IsEmpty());
        CHECK(stationary->depthMap.sizeX == PublishBake::DepthWidth);
        CHECK(stationary->depthMap.sizeY == PublishBake::DepthHeight);
        CHECK(stationary->depthMap.worldToLight == bake.depthMaps[0].worldToLight);
        const Array<uint16>& depths = bake.depthMaps[0].depths;
        const Span<const uint8> expected(reinterpret_cast<const uint8*>(depths.Data()),
                                         depths.Size() * sizeof(uint16));
        auto bytes =
            service.Packages().Find(id)->store->ReadBulk(stationary->depthMap.depthSamples);
        CHECK(bytes && SameBytes(bytes.Value(), expected));
    }

    CHECK(data->atlases.Size() == 2);
    if (data->atlases.Size() != 2) {
        return;
    }

    for (const LightmapTextureKind kind : AllKinds) {
        CheckTexture(service.Packages(), bake, 0, kind, TextureOf(data->atlases[0], kind));
    }

    for (const LightmapTextureKind kind :
         {LightmapTextureKind::HqCoefficients, LightmapTextureKind::LqCoefficients}) {
        CheckTexture(service.Packages(), bake, 2, kind, TextureOf(data->atlases[1], kind));
    }

    CHECK(TextureOf(data->atlases[1], LightmapTextureKind::SkyOcclusion).IsNull());
    CHECK(TextureOf(data->atlases[1], LightmapTextureKind::StaticShadow).IsNull());
}

void CheckSub(AssetService& service, AssetId id, const PublishBake& bake) noexcept {
    const LevelLightingData* data = OpenValue<LevelLightingData>(service, id);
    CHECK(data != nullptr);
    if (data == nullptr) {
        return;
    }

    CheckHeader(*data, bake, SubIndex);
    CheckVolumes(service, id, bake, SubIndex);
    CHECK(data->instances.Size() == 1);
    CheckInstance(*data, bake, 3, 0, 0b0001);
    CHECK(data->lights.Size() == 1);
    CHECK(data->FindLight(PublishBake::LightKey(2)) != nullptr);
    CHECK(data->atlases.Size() == 1);
    CheckTexture(service.Packages(), bake, 1, LightmapTextureKind::HqCoefficients,
                 TextureOf(data->atlases[0], LightmapTextureKind::HqCoefficients));
    CheckTexture(service.Packages(), bake, 1, LightmapTextureKind::StaticShadow,
                 TextureOf(data->atlases[0], LightmapTextureKind::StaticShadow));
}

bool AllPublished(const BakePublisher& publisher) noexcept {
    for (const BakePublishLevelResult& level : publisher.Levels()) {
        if (!level.isPublished || level.error != ErrorCode::None) {
            return false;
        }
    }

    return !publisher.Levels().IsEmpty();
}

// 처음 구운 Level 둘을 저장한다. 그 뒤로 두 Level은 자료를 가리킨다.
bool PublishFirst(PublishScene& scene, AssetService& service, const PublishBake& bake) noexcept {
    BakePublisher publisher;
    if (!bake.Publish(service, scene.lock, publisher) || !AllPublished(publisher)) {
        return false;
    }

    for (const BakePublishLevelResult& level : publisher.Levels()) {
        if (!level.isLevelModified ||
            !service.Packages().Save(level.level, scene.lock, EditorSaveOptions{}) ||
            !service.Packages().Close(level.level)) {
            return false;
        }
    }

    return service.Packages().Count() == 0;
}

// Main만 게시한다. Sub는 소멸자가 버린다.
Result<void> PublishMain(PublishScene& scene, AssetService& service, const PublishBake& bake,
                         BakePublisher& publisher) noexcept {
    auto done = publisher.Begin(bake.Desc(service, scene.lock));
    for (uint32 atlas = 0; done && atlas < bake.atlases.Size(); ++atlas) {
        if (bake.atlases[atlas].level == MainIndex) {
            done = publisher.AddAtlas(bake.Images(atlas));
        }
    }

    return done ? publisher.PublishLevel(MainIndex) : Move(done);
}

} // namespace

TEST(BakePublisher_FirstBakeWritesEveryValue) {
    AssetEnv env;
    PublishScene scene(env, "publish-first");
    REQUIRE(scene.ready);
    const PublishBake bake(env.allocator, 1);
    AssetService service(env.allocator, scene.layout, scene.Config(env));
    REQUIRE(service.Initialize());
    BakePublisher publisher;
    REQUIRE(bake.Publish(service, scene.lock, publisher));
    REQUIRE(AllPublished(publisher));
    CHECK(publisher.Diagnostics().IsEmpty());
    CHECK(MainTextures(scene, 'A') == MainTextureCount);
    CHECK(SubTextures(scene, 'A') == SubTextureCount);
    CHECK(scene.files.Has(MainDataFile) && scene.files.Has(SubDataFile));

    // 처음 구운 Level만 열려 있고, 바뀐 상태로 자료를 가리킨다.
    CHECK(service.Packages().Count() == 2);
    for (const BakePublishLevelResult& level : publisher.Levels()) {
        CHECK(level.isLevelModified);
        const EditorPackageInfo* info = service.Packages().Find(level.level);
        REQUIRE(info != nullptr);
        CHECK(info->dirty);
        const LevelAsset* value = OpenValue<LevelAsset>(service, level.level);
        REQUIRE(value != nullptr);
        CHECK(value->lightingData.asset == level.data);
        REQUIRE(service.Packages().Save(level.level, scene.lock, EditorSaveOptions{}));
    }

    ReopenedProject reopened(env, scene);
    REQUIRE(reopened.ready);
    CHECK(HasNoOrphans(env, *reopened.service.Packages().Index()));
    CheckMain(reopened.service, publisher.Levels()[MainIndex].data, bake);
    CheckSub(reopened.service, publisher.Levels()[SubIndex].data, bake);
}

TEST(BakePublisher_OwnerRecordListsTextures) {
    AssetEnv env;
    PublishScene scene(env, "publish-record");
    REQUIRE(scene.ready);
    const PublishBake bake(env.allocator, 1);
    AssetService service(env.allocator, scene.layout, scene.Config(env));
    REQUIRE(service.Initialize());
    BakePublisher publisher;
    REQUIRE(bake.Publish(service, scene.lock, publisher));
    const AssetId data = publisher.Levels()[MainIndex].data;
    ReopenedProject reopened(env, scene);
    REQUIRE(reopened.ready);
    REQUIRE(reopened.service.Packages().Open(data));
    auto record = ReadImportRecord(env.allocator, data,
                                   reopened.service.Packages().Find(data)->importRecord.View());
    REQUIRE(record);
    CHECK(record.Value().OwnedBy(data) && record.Value().IsGenerated());
    CHECK(record.Value().importerName.View() == "Ignis");
    REQUIRE(record.Value().outputs.Size() == MainTextureCount + 1);
    const StringView keys[] = {"Data",           "HqCoefficients0", "LqCoefficients0",
                               "SkyOcclusion0",  "StaticShadow0",   "HqCoefficients1",
                               "LqCoefficients1"};
    for (const StringView key : keys) {
        bool isListed = false;
        for (const ImportOutput& output : record.Value().outputs) {
            isListed = isListed || output.outputKey.View() == key;
        }

        CHECK(isListed);
    }

    // 텍스처마다 이 자료가 소유자다.
    Array<const AssetIndexEntry*> owned(env.allocator);
    REQUIRE(reopened.service.Packages().Index()->FindByOwner(data, owned));
    usize textures = 0;
    for (const AssetIndexEntry* entry : owned) {
        textures += entry->type == GeneratedType<Texture2D>::Id() ? 1 : 0;
    }

    CHECK(textures == MainTextureCount);
}

TEST(BakePublisher_RebakeAlternatesTextureNames) {
    AssetEnv env;
    PublishScene scene(env, "publish-letters");
    REQUIRE(scene.ready);
    AssetService service(env.allocator, scene.layout, scene.Config(env));
    REQUIRE(service.Initialize());
    REQUIRE(PublishFirst(scene, service, PublishBake(env.allocator, 1)));
    Array<uint8> level(env.allocator);
    REQUIRE(level.TryAppend(scene.files.Bytes(MainFile)));
    for (uint32 version = 2; version <= 4; ++version) {
        const char current = version % 2 == 0 ? 'B' : 'A';
        const char previous = version % 2 == 0 ? 'A' : 'B';
        const PublishBake bake(env.allocator, version);
        BakePublisher publisher;
        REQUIRE(bake.Publish(service, scene.lock, publisher));
        REQUIRE(AllPublished(publisher));
        CHECK(publisher.Diagnostics().IsEmpty());
        CHECK(MainTextures(scene, current) == MainTextureCount);
        CHECK(SubTextures(scene, current) == SubTextureCount);
        CHECK(MainTextures(scene, previous) == 0 && SubTextures(scene, previous) == 0);

        // 이미 자료를 가리키는 Level은 열지도 고치지도 않는다.
        CHECK(service.Packages().Count() == 0);
        CHECK(!publisher.Levels()[MainIndex].isLevelModified);
        CHECK(SameBytes(scene.files.Bytes(MainFile), level.View()));
        ReopenedProject reopened(env, scene);
        REQUIRE(reopened.ready);
        CHECK(HasNoOrphans(env, *reopened.service.Packages().Index()));
        CheckMain(reopened.service, publisher.Levels()[MainIndex].data, bake);
        CheckSub(reopened.service, publisher.Levels()[SubIndex].data, bake);
    }
}

// 쓰기가 몇 번째에서 실패하든 그 Level의 디스크는 이전 그대로다. 자료를 열어 둔 경우에는 열린 값도
// 이전 그대로다.
void CheckEveryWriteFailure(AssetEnv& env, PublishScene& scene, bool isDataOpen) noexcept {
    AssetService service(env.allocator, scene.layout, scene.Config(env));
    REQUIRE(service.Initialize());
    const PublishBake first(env.allocator, 1);
    const PublishBake second(env.allocator, 2);
    REQUIRE(PublishFirst(scene, service, first));
    auto found = service.Packages().Index()->FindByPath(
        ParseLogicalPath(env.allocator, MainDataPath).Value());
    REQUIRE(found);
    const AssetId data = found.Value()->id;
    if (isDataOpen) {
        REQUIRE(service.Packages().Open(data));
    }

    const usize openBefore = service.Packages().Count();
    const ContentSnapshot before(env.allocator, scene.files);
    uint32 failures = 0;
    for (uint32 write = 1;; ++write) {
        scene.files.faults.failWriteCall = scene.files.WriteCalls() + write;
        bool isPublished = false;
        {
            BakePublisher publisher;
            REQUIRE(PublishMain(scene, service, second, publisher));
            const BakePublishLevelResult& level = publisher.Levels()[MainIndex];
            isPublished = level.isPublished;
            if (!isPublished) {
                CHECK(level.error != ErrorCode::None && !level.failedPath.IsEmpty());
                REQUIRE(publisher.Diagnostics().Size() == 1);
                const BakeDiagnostic& diagnostic = publisher.Diagnostics()[0];
                CHECK(diagnostic.code == IgnisDiagnosticCode::PublishFailed);
                CHECK(diagnostic.severity == IgnisDiagnosticSeverity::Error);
                CHECK(diagnostic.asset == FixedId(MainLevelId));
                CHECK(diagnostic.detail == static_cast<uint64>(level.error));
            }
        }

        scene.files.faults.failWriteCall = 0;
        if (isPublished) {
            break;
        }

        ++failures;
        CHECK(before.Matches(scene.files));
        CHECK(service.Packages().Count() == openBefore);
        if (isDataOpen) {
            REQUIRE(service.Packages().Find(data) != nullptr);
            CHECK(!service.Packages().Find(data)->dirty);
            CheckMain(service, data, first);
        }

        // 다음 게시가 실패를 바로 다시 볼 수 있게 열린 텍스처를 닫는다.
        if (!isDataOpen) {
            CHECK(service.Packages().Count() == 0);
        }
    }

    // 텍스처 여섯과 자료 하나를 쓰므로 실패할 곳이 그보다 적을 수 없다.
    CHECK(failures > MainTextureCount);
    if (isDataOpen) {
        CheckMain(service, data, second);
        REQUIRE(service.Packages().CloseTemporary({}));
    }

    ReopenedProject reopened(env, scene);
    REQUIRE(reopened.ready);
    CHECK(HasNoOrphans(env, *reopened.service.Packages().Index()));
    CheckMain(reopened.service, data, second);
}

TEST(BakePublisher_WriteFailureKeepsPreviousBake) {
    AssetEnv env;
    PublishScene scene(env, "publish-fail");
    REQUIRE(scene.ready);
    CheckEveryWriteFailure(env, scene, false);
}

TEST(BakePublisher_WriteFailureKeepsOpenData) {
    AssetEnv env;
    PublishScene scene(env, "publish-fail-open");
    REQUIRE(scene.ready);
    CheckEveryWriteFailure(env, scene, true);
}

TEST(BakePublisher_FirstBakeFailureLeavesNothing) {
    AssetEnv env;
    PublishScene scene(env, "publish-fail-first");
    REQUIRE(scene.ready);
    AssetService service(env.allocator, scene.layout, scene.Config(env));
    REQUIRE(service.Initialize());
    const PublishBake bake(env.allocator, 1);
    {
        BakePublisher publisher;
        REQUIRE(publisher.Begin(bake.Desc(service, scene.lock)));
        for (uint32 atlas = 0; atlas < bake.atlases.Size(); ++atlas) {
            REQUIRE(publisher.AddAtlas(bake.Images(atlas)));
        }

        CHECK(MainTextures(scene, 'A') == MainTextureCount);
        scene.files.faults.replace = MemoryError;
        REQUIRE(publisher.PublishLevel(MainIndex));
        scene.files.faults.replace = {};
        const BakePublishLevelResult& main = publisher.Levels()[MainIndex];
        CHECK(!main.isPublished && !main.isLevelModified && main.error != ErrorCode::None);
        CHECK(main.failedPath.View() == MainDataPath);
        CHECK(MainTextures(scene, 'A') == 0 && !scene.files.Has(MainDataFile));

        // Main의 실패는 Sub를 막지 않는다.
        REQUIRE(publisher.PublishLevel(SubIndex));
        CHECK(publisher.Levels()[SubIndex].isPublished);
        CHECK(SubTextures(scene, 'A') == SubTextureCount);
        // 끝난 Level을 다시 부르면, 실패했으면 성공이고 게시했으면 오류다.
        CHECK(publisher.PublishLevel(MainIndex));
        CHECK(publisher.PublishLevel(SubIndex).Error() == ErrorCode::InvalidArgument);
    }

    CHECK(service.Packages().Find(FixedId(MainLevelId)) == nullptr);
    CHECK(SubTextures(scene, 'A') == SubTextureCount);
}

TEST(BakePublisher_DiscardDeletesNewTextures) {
    AssetEnv env;
    PublishScene scene(env, "publish-discard");
    REQUIRE(scene.ready);
    AssetService service(env.allocator, scene.layout, scene.Config(env));
    REQUIRE(service.Initialize());
    REQUIRE(PublishFirst(scene, service, PublishBake(env.allocator, 1)));
    const PublishBake bake(env.allocator, 2);
    const ContentSnapshot before(env.allocator, scene.files);
    for (const bool isExplicit : {true, false}) {
        {
            BakePublisher publisher;
            REQUIRE(publisher.Begin(bake.Desc(service, scene.lock)));
            for (uint32 atlas = 0; atlas < bake.atlases.Size(); ++atlas) {
                REQUIRE(publisher.AddAtlas(bake.Images(atlas)));
                CHECK(service.Packages().Count() == 0);
            }

            CHECK(!before.Matches(scene.files));
            if (isExplicit) {
                publisher.Discard();
                CHECK(before.Matches(scene.files));
                CHECK(publisher.Levels()[MainIndex].error == ErrorCode::Cancelled);
                CHECK(!publisher.Levels()[MainIndex].isPublished);
                CHECK(publisher.Diagnostics().IsEmpty());
            }
        }

        CHECK(before.Matches(scene.files));
        CHECK(service.Packages().Count() == 0);
    }
}

// 게시 도중에 프로그램이 멈춘 것처럼, 새 텍스처를 남긴 채 다시 게시한다.
void CheckLeftoverTextures(AssetEnv& env, PublishScene& scene, bool isFirstBake) noexcept {
    AssetService service(env.allocator, scene.layout, scene.Config(env));
    REQUIRE(service.Initialize());
    if (!isFirstBake) {
        REQUIRE(PublishFirst(scene, service, PublishBake(env.allocator, 1)));
    }

    const PublishBake stopped(env.allocator, 2);
    const char letter = isFirstBake ? 'A' : 'B';
    Array<String> names(env.allocator);
    Array<Array<uint8>> contents(env.allocator);
    {
        BakePublisher publisher;
        REQUIRE(publisher.Begin(stopped.Desc(service, scene.lock)));
        REQUIRE(publisher.AddAtlas(stopped.Images(0)));
        for (usize index = 0; index < scene.files.NodeCount(); ++index) {
            const char suffix[] = {'_', letter, '.', 'r', 'a', 's', 's', 'e', 't', '\0'};
            if (!scene.files.NodeName(index).EndsWith(suffix)) {
                continue;
            }

            String name(env.allocator);
            Array<uint8> bytes(env.allocator);
            REQUIRE(name.TryAssign(scene.files.NodeName(index)));
            REQUIRE(bytes.TryAppend(scene.files.Bytes(name.View())));
            REQUIRE(names.TryPushBack(Move(name)));
            REQUIRE(contents.TryPushBack(Move(bytes)));
        }
    }

    REQUIRE(names.Size() == 4);
    for (usize index = 0; index < names.Size(); ++index) {
        REQUIRE(scene.files.AddFile(names[index].View(), contents[index].View()));
    }

    ReopenedProject project(env, scene);
    REQUIRE(project.ready);
    CHECK(!HasNoOrphans(env, *project.service.Packages().Index()));
    const PublishBake bake(env.allocator, 3);
    BakePublisher publisher;
    REQUIRE(publisher.Begin(bake.Desc(project.service, scene.lock)));
    CHECK(MainTextures(scene, letter) == 0);
    for (uint32 atlas = 0; atlas < bake.atlases.Size(); ++atlas) {
        REQUIRE(publisher.AddAtlas(bake.Images(atlas)));
    }

    REQUIRE(publisher.PublishLevel(MainIndex));
    REQUIRE(publisher.PublishLevel(SubIndex));
    REQUIRE(AllPublished(publisher));
    CHECK(MainTextures(scene, letter) == MainTextureCount);
    ReopenedProject reopened(env, scene);
    REQUIRE(reopened.ready);
    CHECK(HasNoOrphans(env, *reopened.service.Packages().Index()));
    CheckMain(reopened.service, publisher.Levels()[MainIndex].data, bake);
}

TEST(BakePublisher_CleansTexturesOfStoppedFirstBake) {
    AssetEnv env;
    PublishScene scene(env, "publish-stop-first");
    REQUIRE(scene.ready);
    CheckLeftoverTextures(env, scene, true);
}

TEST(BakePublisher_CleansTexturesOfStoppedRebake) {
    AssetEnv env;
    PublishScene scene(env, "publish-stop-again");
    REQUIRE(scene.ready);
    CheckLeftoverTextures(env, scene, false);
}

TEST(BakePublisher_StaleTextureFailureIsWarning) {
    AssetEnv env;
    PublishScene scene(env, "publish-stale");
    REQUIRE(scene.ready);
    AssetService service(env.allocator, scene.layout, scene.Config(env));
    REQUIRE(service.Initialize());
    REQUIRE(PublishFirst(scene, service, PublishBake(env.allocator, 1)));
    {
        const PublishBake bake(env.allocator, 2);
        BakePublisher publisher;
        REQUIRE(publisher.Begin(bake.Desc(service, scene.lock)));
        REQUIRE(publisher.AddAtlas(bake.Images(0)));
        REQUIRE(publisher.AddAtlas(bake.Images(2)));
        scene.files.faults.remove = MemoryBusy;
        REQUIRE(publisher.PublishLevel(MainIndex));
        scene.files.faults.remove = {};
        const BakePublishLevelResult& main = publisher.Levels()[MainIndex];
        CHECK(main.isPublished && main.error == ErrorCode::None);
        REQUIRE(publisher.Diagnostics().Size() == 1);
        const BakeDiagnostic& diagnostic = publisher.Diagnostics()[0];
        CHECK(diagnostic.code == IgnisDiagnosticCode::PublishFailed);
        CHECK(diagnostic.severity == IgnisDiagnosticSeverity::Warning);
        CHECK(diagnostic.asset == main.data);
        CHECK(diagnostic.detail != 0 && diagnostic.values[0] == MainTextureCount);
        CHECK(MainTextures(scene, 'A') == MainTextureCount);
        CHECK(MainTextures(scene, 'B') == MainTextureCount);
    }

    // 남은 것은 다음 게시가 지우고, 쓰고 있는 이름은 건드리지 않는다.
    const PublishBake bake(env.allocator, 3);
    BakePublisher publisher;
    REQUIRE(publisher.Begin(bake.Desc(service, scene.lock)));
    CHECK(MainTextures(scene, 'A') == 0 && MainTextures(scene, 'B') == MainTextureCount);
    REQUIRE(publisher.AddAtlas(bake.Images(0)));
    REQUIRE(publisher.AddAtlas(bake.Images(2)));
    REQUIRE(publisher.PublishLevel(MainIndex));
    CHECK(publisher.Diagnostics().IsEmpty());
    CHECK(MainTextures(scene, 'A') == MainTextureCount && MainTextures(scene, 'B') == 0);
}

// 지우지 못하는 옛 텍스처가 두 글자를 모두 차지해도 다음 글자로 게시한다.
TEST(BakePublisher_UndeletableTexturesDoNotBlockNames) {
    AssetEnv env;
    PublishScene scene(env, "publish-undeletable");
    REQUIRE(scene.ready);
    AssetService service(env.allocator, scene.layout, scene.Config(env));
    REQUIRE(service.Initialize());
    REQUIRE(PublishFirst(scene, service, PublishBake(env.allocator, 1)));
    for (uint32 version = 2; version <= 3; ++version) {
        const PublishBake bake(env.allocator, version);
        BakePublisher publisher;
        scene.files.faults.remove = MemoryBusy;
        REQUIRE(bake.Publish(service, scene.lock, publisher));
        scene.files.faults.remove = {};
        REQUIRE(AllPublished(publisher));
        CheckMain(service, publisher.Levels()[MainIndex].data, bake);
        REQUIRE(service.Packages().CloseTemporary({}));
    }

    CHECK(MainTextures(scene, 'A') == MainTextureCount);
    CHECK(MainTextures(scene, 'B') == MainTextureCount);
    CHECK(MainTextures(scene, 'C') == MainTextureCount);

    // 지울 수 있게 되면 시작할 때 모두 치우고 첫 글자부터 쓴다.
    const PublishBake bake(env.allocator, 4);
    BakePublisher publisher;
    REQUIRE(bake.Publish(service, scene.lock, publisher));
    REQUIRE(AllPublished(publisher));
    CHECK(MainTextures(scene, 'A') == MainTextureCount);
    CHECK(MainTextures(scene, 'B') == 0 && MainTextures(scene, 'C') == 0);
}

// 이름만 닮은 텍스처는 라이트맵이 아니므로 지우지 않는다.
TEST(BakePublisher_KeepsTexturesWithSimilarNames) {
    AssetEnv env;
    PublishScene scene(env, "publish-similar");
    REQUIRE(scene.ready);
    const StringView names[] = {"Content/Maps/Main_LightingData_Backup.rasset",
                                "Content/Maps/Main_LightingData_HqCoefficients_A.rasset",
                                "Content/Maps/Main_LightingData_HqCoefficients0_AB.rasset"};
    uint64 id = 0x5100;
    for (const StringView name : names) {
        REQUIRE(scene.AddAsset<Texture2D>(env, name, id++));
    }

    AssetService service(env.allocator, scene.layout, scene.Config(env));
    REQUIRE(service.Initialize());
    BakePublisher publisher;
    REQUIRE(PublishBake(env.allocator, 1).Publish(service, scene.lock, publisher));
    REQUIRE(AllPublished(publisher));
    for (const StringView name : names) {
        CHECK(scene.files.Has(name));
    }
}

// 이전 텍스처가 사라져 자료의 참조가 끊겨도 다시 구우면 낫는다.
TEST(BakePublisher_RebakeRepairsMissingTexture) {
    AssetEnv env;
    PublishScene scene(env, "publish-repair");
    REQUIRE(scene.ready);
    AssetId data;
    {
        AssetService service(env.allocator, scene.layout, scene.Config(env));
        REQUIRE(service.Initialize());
        REQUIRE(PublishFirst(scene, service, PublishBake(env.allocator, 1)));
    }

    scene.files.Remove("Content/Maps/Main_LightingData_HqCoefficients0_A.rasset");
    REQUIRE(MainTextures(scene, 'A') == MainTextureCount - 1);
    const PublishBake bake(env.allocator, 2);
    {
        AssetService service(env.allocator, scene.layout, scene.Config(env));
        REQUIRE(service.Initialize());
        BakePublisher publisher;
        REQUIRE(bake.Publish(service, scene.lock, publisher));
        REQUIRE(AllPublished(publisher));
        data = publisher.Levels()[MainIndex].data;
    }

    ReopenedProject reopened(env, scene);
    REQUIRE(reopened.ready);
    CHECK(HasNoOrphans(env, *reopened.service.Packages().Index()));
    CheckMain(reopened.service, data, bake);
}

// Level의 이름을 바꿔도 가리키던 자료를 이어 쓴다.
TEST(BakePublisher_RenamedLevelKeepsData) {
    AssetEnv env;
    PublishScene scene(env, "publish-renamed");
    REQUIRE(scene.ready);
    {
        AssetService service(env.allocator, scene.layout, scene.Config(env));
        REQUIRE(service.Initialize());
        REQUIRE(PublishFirst(scene, service, PublishBake(env.allocator, 1)));
    }

    Array<uint8> level(env.allocator);
    REQUIRE(level.TryAppend(scene.files.Bytes(MainFile)));
    scene.files.Remove(MainFile);
    REQUIRE(scene.files.AddFile("Content/Maps/Renamed.rasset", level.View()));
    AssetService service(env.allocator, scene.layout, scene.Config(env));
    REQUIRE(service.Initialize());
    const PublishBake bake(env.allocator, 2);
    BakePublisher publisher;
    REQUIRE(bake.Publish(service, scene.lock, publisher));
    REQUIRE(AllPublished(publisher));
    CHECK(!publisher.Levels()[MainIndex].isLevelModified);
    CHECK(!scene.files.Has("Content/Maps/Renamed_LightingData.rasset"));
    CheckMain(service, publisher.Levels()[MainIndex].data, bake);
}

// 사용자가 고치던 Level은 연결만 더하고 저장하지 않는다.
TEST(BakePublisher_FirstBakeKeepsUserEdits) {
    AssetEnv env;
    PublishScene scene(env, "publish-dirty");
    REQUIRE(scene.ready);
    AssetService service(env.allocator, scene.layout, scene.Config(env));
    REQUIRE(service.Initialize());
    LevelAsset* level = OpenValue<LevelAsset>(service, FixedId(MainLevelId));
    REQUIRE(level != nullptr);
    level->objectCount = 77;
    REQUIRE(service.Packages().MarkDirty(FixedId(MainLevelId)));
    Array<uint8> saved(env.allocator);
    REQUIRE(saved.TryAppend(scene.files.Bytes(MainFile)));
    BakePublisher publisher;
    REQUIRE(PublishBake(env.allocator, 1).Publish(service, scene.lock, publisher));
    REQUIRE(AllPublished(publisher));
    CHECK(publisher.Levels()[MainIndex].isLevelModified);
    CHECK(level->objectCount == 77);
    CHECK(level->lightingData.asset == publisher.Levels()[MainIndex].data);
    CHECK(service.Packages().Find(FixedId(MainLevelId))->dirty);
    CHECK(SameBytes(scene.files.Bytes(MainFile), saved.View()));
}

// attempt번째 할당이 실패한 게시를 한다. 실패한 할당이 없었으면 거짓이다. 디스크에는 언제나 이전
// 굽기나 새 굽기 하나가 온전히 있어야 한다.
bool CheckAllocationFailure(bool isRebake, uint64 attempt) noexcept {
    AssetEnv env;
    PublishScene scene(env, "publish-memory");
    CHECK(scene.ready);
    const PublishBake first(env.allocator, 1);
    const PublishBake second(env.allocator, 2);
    if (isRebake) {
        AssetService service(env.allocator, scene.layout, scene.Config(env));
        CHECK(service.Initialize());
        CHECK(PublishFirst(scene, service, first));
    }

    TaggedFailAllocator failing(env.allocator);
    bool hasFailed = false;
    bool isPublished = false;
    AssetId data;
    {
        AssetService service(failing, scene.layout, scene.Config(env));
        CHECK(service.Initialize());
        BakePublisher publisher;
        failing.FailOnAttempt(attempt);
        const bool isDone = second.Publish(service, scene.lock, publisher);
        hasFailed = failing.Failed();
        failing.DisableFailure();
        CHECK(hasFailed || isDone);
        if (!publisher.Levels().IsEmpty()) {
            const BakePublishLevelResult& main = publisher.Levels()[MainIndex];
            isPublished = main.isPublished;
            data = main.data;
            const EditorPackageInfo* level = service.Packages().Find(FixedId(MainLevelId));
            // 연결하지 못한 Level은 열어 두지 않는다.
            CHECK(isRebake || !isPublished || main.isLevelModified || level == nullptr);
            CHECK(!main.isLevelModified || (level != nullptr && level->dirty));
        }
    }

    ReopenedProject reopened(env, scene);
    CHECK(reopened.ready);
    if (isPublished) {
        CheckMain(reopened.service, data, second);
    } else if (isRebake) {
        const LevelAsset* level = OpenValue<LevelAsset>(reopened.service, FixedId(MainLevelId));
        CHECK(level != nullptr);
        if (level != nullptr) {
            CheckMain(reopened.service, level->lightingData.asset, first);
        }
    }

    // 다음 굽기는 남은 것이 무엇이든 성공한다.
    BakePublisher again;
    CHECK(PublishBake(env.allocator, 3).Publish(reopened.service, scene.lock, again));
    CHECK(AllPublished(again));
    return hasFailed;
}

// 모든 할당을 하나씩 실패시키면 오래 걸리므로 간격을 넓혀 가며 고른다.
void CheckAllocationFailures(bool isRebake) noexcept {
    constexpr uint64 StepShare = 6;
    uint32 failures = 0;
    for (uint64 attempt = 1; CheckAllocationFailure(isRebake, attempt);
         attempt += 1 + attempt / StepShare) {
        ++failures;
    }

    CHECK(failures > 0);
}

TEST(BakePublisher_AllocationFailureOnFirstBake) {
    CheckAllocationFailures(false);
}

TEST(BakePublisher_AllocationFailureOnRebake) {
    CheckAllocationFailures(true);
}

TEST(BakePublisher_NameTakenByAnotherAsset) {
    AssetEnv env;
    PublishScene scene(env, "publish-name");
    REQUIRE(scene.ready);
    REQUIRE(scene.AddAsset<LevelAsset>(env, MainDataFile, 0x5009));
    AssetService service(env.allocator, scene.layout, scene.Config(env));
    REQUIRE(service.Initialize());
    BakePublisher publisher;
    REQUIRE(PublishBake(env.allocator, 1).Publish(service, scene.lock, publisher));
    REQUIRE(AllPublished(publisher));
    CHECK(scene.files.Has("Content/Maps/Main_LightingData2.rasset"));
    CHECK(TextureFiles(scene.files, "Content/Maps/Main_LightingData2_", 'A') == MainTextureCount);
}

bool LinkLevel(PublishScene& scene, AssetService& service, uint64 level, AssetId data) noexcept {
    LevelAsset* value = OpenValue<LevelAsset>(service, FixedId(level));
    return value != nullptr && value->lightingData.TryAssign(data, "") &&
           service.Packages().MarkDirty(FixedId(level)) &&
           service.Packages().Save(FixedId(level), scene.lock, EditorSaveOptions{}) &&
           service.Packages().Close(FixedId(level));
}

TEST(BakePublisher_DataOfAnotherLevelIsNotTaken) {
    AssetEnv env;
    PublishScene scene(env, "publish-other");
    REQUIRE(scene.ready);
    AssetService service(env.allocator, scene.layout, scene.Config(env));
    REQUIRE(service.Initialize());
    const PublishBake bake(env.allocator, 1);
    REQUIRE(PublishFirst(scene, service, bake));
    auto found = service.Packages().Index()->FindByPath(
        ParseLogicalPath(env.allocator, MainDataPath).Value());
    REQUIRE(found);
    const AssetId data = found.Value()->id;

    // 두 Level이 같은 자료를 가리키면 그 자료는 두고 저마다 자기 자료에 쓴다.
    REQUIRE(LinkLevel(scene, service, SubLevelId, data));
    {
        BakePublisher publisher;
        REQUIRE(PublishBake(env.allocator, 2).Publish(service, scene.lock, publisher));
        REQUIRE(AllPublished(publisher));
        CHECK(!(publisher.Levels()[MainIndex].data == data));
        CHECK(!(publisher.Levels()[SubIndex].data == data));
        CHECK(!(publisher.Levels()[MainIndex].data == publisher.Levels()[SubIndex].data));
    }

    // Sub만 가리키는 Main 이름의 자료를 Main이 빼앗지 않는다.
    REQUIRE(LinkLevel(scene, service, SubLevelId, data));
    REQUIRE(LinkLevel(scene, service, MainLevelId, AssetId{}));
    BakePublisher publisher;
    REQUIRE(publisher.Begin(bake.Desc(service, scene.lock)));
    CHECK(publisher.Levels()[SubIndex].data == data);
    CHECK(publisher.Levels()[MainIndex].error == ErrorCode::None);
    CHECK(!(publisher.Levels()[MainIndex].data == data));
}

TEST(BakePublisher_MissingDataFileKeepsId) {
    AssetEnv env;
    PublishScene scene(env, "publish-missing");
    REQUIRE(scene.ready);
    AssetId data;
    {
        AssetService service(env.allocator, scene.layout, scene.Config(env));
        REQUIRE(service.Initialize());
        REQUIRE(PublishFirst(scene, service, PublishBake(env.allocator, 1)));
        data = service.Packages()
                   .Index()
                   ->FindByPath(ParseLogicalPath(env.allocator, MainDataPath).Value())
                   .Value()
                   ->id;
    }

    scene.files.Remove(MainDataFile);
    AssetService service(env.allocator, scene.layout, scene.Config(env));
    REQUIRE(service.Initialize());
    const PublishBake bake(env.allocator, 2);
    BakePublisher publisher;
    REQUIRE(bake.Publish(service, scene.lock, publisher));
    REQUIRE(AllPublished(publisher));
    CHECK(publisher.Levels()[MainIndex].data == data);
    CHECK(!publisher.Levels()[MainIndex].isLevelModified);
    CHECK(MainTextures(scene, 'A') + MainTextures(scene, 'B') == MainTextureCount);
    ReopenedProject reopened(env, scene);
    REQUIRE(reopened.ready);
    CheckMain(reopened.service, data, bake);
}

TEST(BakePublisher_ProtectedLevelFailsBeforeCommit) {
    AssetEnv env;
    PublishScene scene(env, "publish-protected");
    REQUIRE(scene.ready);
    AssetService service(env.allocator, scene.layout, scene.Config(env));
    REQUIRE(service.Initialize());
    REQUIRE(service.Packages().Open(FixedId(MainLevelId)));
    REQUIRE(service.Packages().MarkWriteProtected(FixedId(MainLevelId)));
    const ContentSnapshot before(env.allocator, scene.files);
    {
        BakePublisher publisher;
        REQUIRE(PublishMain(scene, service, PublishBake(env.allocator, 1), publisher));
        const BakePublishLevelResult& main = publisher.Levels()[MainIndex];
        CHECK(main.error == ErrorCode::PermissionDenied && !main.isPublished);
        CHECK(main.failedPath.View() == "/Game/Maps/Main");
    }

    CHECK(before.Matches(scene.files));
    CHECK(service.Packages().Count() == 1);
}

// 볼륨의 진단이 asset 하나의 detail 하나인지다. detail이 0이면 진단이 없어야 한다.
bool HasVolumeMismatch(const BakePublisher& publisher, uint64 level, uint64 detail) noexcept {
    const Span<const BakeDiagnostic> diagnostics = publisher.Diagnostics();
    if (detail == 0) {
        return diagnostics.IsEmpty();
    }

    return diagnostics.Size() == 1 &&
           diagnostics[0].code == IgnisDiagnosticCode::VolumeDoesNotMatchMainLevel &&
           diagnostics[0].severity == IgnisDiagnosticSeverity::Warning &&
           diagnostics[0].asset == FixedId(level) && diagnostics[0].detail == detail;
}

// 주 Level을 빼고 구우면 저장된 주 Level의 볼륨과 견준다.
TEST(BakePublisher_PartFollowsStoredMainVolume) {
    enum class Stored : uint8 {
        Same,
        // 이번 볼륨의 범위나 색인 크기가 다르다.
        OtherBounds,
        OtherCells,
        NoVolume,
        // 자료 파일이 사라졌다.
        NoFile
    };
    struct Case {
        Stored stored;
        uint64 detail;
        bool isPublished;
    };
    const Case cases[] = {{Stored::Same, 0, true},
                          {Stored::OtherBounds, 1, false},
                          {Stored::OtherCells, 1, false},
                          {Stored::NoVolume, 1, false},
                          {Stored::NoFile, 1, false}};
    for (const Case& test : cases) {
        AssetEnv env;
        PublishScene scene(env, "publish-volume-part");
        REQUIRE(scene.ready);
        AssetService service(env.allocator, scene.layout, scene.Config(env));
        REQUIRE(service.Initialize());
        PublishBake first(env.allocator, 1);
        PublishBake second(env.allocator, 2);
        second.KeepOnly(SubIndex);
        switch (test.stored) {
        case Stored::Same:
            break;
        case Stored::OtherBounds:
            second.volume.bounds.min.x -= 100.0;
            break;
        case Stored::OtherCells:
            second.volume.indexCells.z += PublishBake::VolumeCells.z;
            REQUIRE(
                second.volume.mainIndirection.TryResize(second.volume.mainIndirection.Size() * 2));
            break;
        case Stored::NoVolume:
            first.volume = BakedVolumeParts();
            break;
        case Stored::NoFile:
            break;
        }

        REQUIRE(PublishFirst(scene, service, first));
        if (test.stored == Stored::NoFile) {
            scene.files.Remove(MainDataFile);
        }

        BakePublisher publisher;
        REQUIRE(second.Publish(service, scene.lock, publisher));
        REQUIRE((publisher.Levels().Size() == 1 && AllPublished(publisher)));
        CHECK(HasVolumeMismatch(publisher, SubLevelId, test.detail));
        CHECK(service.Packages().Count() == 0);
        if (!test.isPublished) {
            second.volume.parts.Clear();
        }

        ReopenedProject reopened(env, scene);
        REQUIRE(reopened.ready);
        CheckVolumes(reopened.service, publisher.Levels()[0].data, second, 0);
        // 뺀 몫이 있으면 최신으로 보이지 않는다.
        const auto* data =
            OpenValue<LevelLightingData>(reopened.service, publisher.Levels()[0].data);
        REQUIRE(data != nullptr);
        CHECK(data->bakeFingerprint == (test.isPublished ? second.Value(750) : 0));
    }
}

// 몫의 벽돌이 있는 칸과 그 둘레 26칸만 견준다. 색인의 끝에 있는 벽돌은 안쪽만 본다.
TEST(BakePublisher_PartChecksNeighborBricks) {
    AssetEnv env;
    PublishScene scene(env, "publish-volume-neighbor");
    REQUIRE(scene.ready);
    AssetService service(env.allocator, scene.layout, scene.Config(env));
    REQUIRE(service.Initialize());
    REQUIRE(PublishFirst(scene, service, PublishBake(env.allocator, 1)));
    const IntVec3 bricks[] = {PublishBake::SubBrickCell, IntVec3(0, 0, 0),
                              PublishBake::VolumeCells - IntVec3(1, 1, 1)};
    uint32 version = 2;
    for (const IntVec3& brick : bricks) {
        for (int32 z = brick.z - 2; z <= brick.z + 2; ++z) {
            for (int32 y = brick.y - 2; y <= brick.y + 2; ++y) {
                for (int32 x = brick.x - 2; x <= brick.x + 2; ++x) {
                    const IntVec3 cell(x, y, z);
                    const IntVec3 cells = PublishBake::VolumeCells;
                    const IntVec3 offset = cell - brick;
                    const int32 far = math::Max(
                        math::Abs(offset.x), math::Max(math::Abs(offset.y), math::Abs(offset.z)));
                    // 두 칸 떨어진 자리는 축마다 하나만 본다.
                    const int32 sum =
                        math::Abs(offset.x) + math::Abs(offset.y) + math::Abs(offset.z);
                    if (x < 0 || y < 0 || z < 0 || x >= cells.x || y >= cells.y || z >= cells.z ||
                        (far == 2 && sum != 2)) {
                        continue;
                    }

                    PublishBake bake(env.allocator, version++);
                    bake.KeepOnly(SubIndex);
                    bake.volume.parts[0].brickCells[0] = brick;
                    // 저장된 색인에는 어디에도 없는 크기다.
                    bake.SetCell(cell, 1, 2);
                    BakePublisher publisher;
                    REQUIRE(bake.Publish(service, scene.lock, publisher));
                    REQUIRE(AllPublished(publisher));
                    CHECK(HasVolumeMismatch(publisher, SubLevelId, far == 2 ? 0 : 2));
                }
            }
        }
    }
}

// 저장된 볼륨을 읽거나 낡은 몫을 찾다가 메모리가 모자라도 볼륨을 조용히 빼지 않는다.
TEST(BakePublisher_VolumeCheckReportsAllocationFailure) {
    for (const uint32 kept : {SubIndex, MainIndex}) {
        uint32 failures = 0;
        for (uint64 attempt = 1;; attempt += 1 + attempt / 12) {
            AssetEnv env;
            PublishScene scene(env, "publish-volume-memory");
            REQUIRE(scene.ready);
            {
                AssetService service(env.allocator, scene.layout, scene.Config(env));
                REQUIRE(service.Initialize());
                REQUIRE(PublishFirst(scene, service, PublishBake(env.allocator, 1)));
            }

            PublishBake second(env.allocator, 2);
            second.KeepOnly(kept);
            if (kept == MainIndex) {
                second.volume.bounds.max.z += 1600.0;
            }

            TaggedFailAllocator failing(env.allocator);
            bool hasFailed = false;
            {
                AssetService service(failing, scene.layout, scene.Config(env));
                REQUIRE(service.Initialize());
                BakePublisher publisher;
                failing.FailOnAttempt(attempt);
                const bool isDone = second.Publish(service, scene.lock, publisher);
                hasFailed = failing.Failed();
                failing.DisableFailure();
                CHECK(hasFailed || isDone);
                // 끝까지 성공했으면 볼륨의 진단도 빠지지 않는다. 옛 텍스처를 지우다 실패하면
                // Level은 게시되고 PublishFailed Warning만 남으므로 볼륨의 진단만 센다.
                if (isDone && AllPublished(publisher)) {
                    uint32 mismatches = 0;
                    for (const BakeDiagnostic& diagnostic : publisher.Diagnostics()) {
                        const bool isMismatch =
                            diagnostic.code == IgnisDiagnosticCode::VolumeDoesNotMatchMainLevel;
                        CHECK(
                            (isMismatch ||
                             (hasFailed && diagnostic.code == IgnisDiagnosticCode::PublishFailed &&
                              diagnostic.severity == IgnisDiagnosticSeverity::Warning)));
                        CHECK((!isMismatch || (diagnostic.asset == FixedId(SubLevelId) &&
                                               diagnostic.detail == 3)));
                        mismatches += isMismatch ? 1 : 0;
                    }

                    CHECK(mismatches == (kept == MainIndex ? 1u : 0u));
                    ReopenedProject reopened(env, scene);
                    REQUIRE(reopened.ready);
                    CheckVolumes(reopened.service, publisher.Levels()[0].data, second, 0);
                }
            }

            if (!hasFailed) {
                break;
            }

            ++failures;
        }

        CHECK(failures > 0);
    }
}

// 주 Level을 한 번도 굽지 않았으면 몫을 놓을 색인이 없다.
TEST(BakePublisher_PartNeedsBakedMainLevel) {
    AssetEnv env;
    PublishScene scene(env, "publish-volume-alone");
    REQUIRE(scene.ready);
    AssetService service(env.allocator, scene.layout, scene.Config(env));
    REQUIRE(service.Initialize());
    PublishBake bake(env.allocator, 1);
    bake.KeepOnly(SubIndex);
    BakePublisher publisher;
    REQUIRE(bake.Publish(service, scene.lock, publisher));
    REQUIRE(AllPublished(publisher));
    CHECK(HasVolumeMismatch(publisher, SubLevelId, 1));
    const auto* data = OpenValue<LevelLightingData>(service, publisher.Levels()[0].data);
    REQUIRE(data != nullptr);
    CHECK((data->Validate() && data->volumes.IsEmpty() && data->instances.Size() == 1));
}

// 주 Level만 구워 격자가 바뀌면 다른 Level에 남은 몫을 쓰지 못한다.
TEST(BakePublisher_NewMainVolumeMakesPartsStale) {
    enum class Change : uint8 {
        None,
        Bounds,
        Cells,
        NoVolume
    };
    for (const Change change : {Change::None, Change::Bounds, Change::Cells, Change::NoVolume}) {
        AssetEnv env;
        PublishScene scene(env, "publish-volume-main");
        REQUIRE(scene.ready);
        AssetService service(env.allocator, scene.layout, scene.Config(env));
        REQUIRE(service.Initialize());
        const PublishBake first(env.allocator, 1);
        REQUIRE(PublishFirst(scene, service, first));
        PublishBake second(env.allocator, 2);
        second.KeepOnly(MainIndex);
        if (change == Change::Bounds) {
            second.volume.bounds.max.z += 1600.0;
        } else if (change == Change::Cells) {
            second.volume.indexCells.z *= 2;
            for (uint32 cell = 0; cell < 4 * 8 * 16 * 4; ++cell) {
                REQUIRE(second.volume.mainIndirection.TryPushBack(uint8{0}));
            }
        } else if (change == Change::NoVolume) {
            second.volume = BakedVolumeParts();
        }

        BakePublisher publisher;
        REQUIRE(second.Publish(service, scene.lock, publisher));
        REQUIRE(AllPublished(publisher));
        CHECK(HasVolumeMismatch(publisher, SubLevelId,
                                change == Change::Bounds || change == Change::Cells ? 3 : 0));
        CHECK(service.Packages().Count() == 0);
        ReopenedProject reopened(env, scene);
        REQUIRE(reopened.ready);
        CheckVolumes(reopened.service, publisher.Levels()[0].data, second, 0);
    }
}

TEST(BakePublisher_RejectsWrongUse) {
    AssetEnv env;
    PublishScene scene(env, "publish-arguments");
    REQUIRE(scene.ready);
    AssetService service(env.allocator, scene.layout, scene.Config(env));
    REQUIRE(service.Initialize());
    PublishBake bake(env.allocator, 1);
    const ContentSnapshot before(env.allocator, scene.files);
    const auto rejects = [](const BakePublishDesc& desc) noexcept {
        BakePublisher publisher;
        return publisher.Begin(desc).Error() == ErrorCode::InvalidArgument &&
               publisher.Levels().IsEmpty();
    };
    const BakePublishDesc good = bake.Desc(service, scene.lock);
    BakePublishDesc desc = good;
    desc.assets = nullptr;
    CHECK(rejects(desc));
    desc = good;
    desc.lock = nullptr;
    CHECK(rejects(desc));
    const AssetDatabaseLock notHeld;
    desc.lock = &notHeld;
    CHECK(rejects(desc));
    desc = good;
    desc.extracted = nullptr;
    CHECK(rejects(desc));
    desc = good;
    desc.result = nullptr;
    CHECK(rejects(desc));
    desc = good;
    desc.entries = good.entries.Left(1);
    CHECK(rejects(desc));
    bake.atlases[1].level = 2;
    CHECK(rejects(good));
    bake.atlases[1].level = SubIndex;
    // 저장하지 않은 Level은 빈 id로 온다.
    bake.extracted.publishLevels[0] = AssetId{};
    CHECK(rejects(good));
    bake.extracted.publishLevels[0] = FixedId(MainLevelId);

    BakePublisher publisher;
    CHECK(publisher.AddAtlas(bake.Images(0)).Error() == ErrorCode::InvalidArgument);
    CHECK(publisher.PublishLevel(0).Error() == ErrorCode::InvalidArgument);
    publisher.Discard();
    REQUIRE(publisher.Begin(good));
    CHECK(publisher.Begin(good).Error() == ErrorCode::InvalidArgument);
    BakedLightmapImages unknown = bake.Images(0);
    unknown.atlas = 3;
    CHECK(publisher.AddAtlas(Move(unknown)).Error() == ErrorCode::InvalidArgument);
    REQUIRE(publisher.AddAtlas(bake.Images(0)));
    CHECK(publisher.AddAtlas(bake.Images(0)).Error() == ErrorCode::InvalidArgument);
    CHECK(publisher.PublishLevel(MainIndex).Error() == ErrorCode::NotReady);
    CHECK(publisher.PublishLevel(2).Error() == ErrorCode::InvalidArgument);
    publisher.Discard();
    CHECK(before.Matches(scene.files));
}

} // namespace rocks::bake_publish_test
