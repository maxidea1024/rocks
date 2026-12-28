// 게시가 쓰는 texel 상태 파일 시험(Docs/Design/Ignis 14.19.6·14.19.8절): 자료와 함께 읽히는지, 다른
// 굽기의 파일을 거르는지, 쓰지 못해도 게시가 성공하는지 본다.
#include "BakePublishFixture.h"

#include <Core/AtomicFileWrite.h>
#include <Core/FileRead.h>
#include <Ignis/ReadLightmapTexelMarks.h>
#include <IgnisCore/Lightmap/LightmapTexelMarkSetFile.h>

namespace rocks::bake_publish_test {

namespace bake_publisher_texel_mark_tests_file {

namespace {

// 배치 안의 라이트맵이 없는 인스턴스다(PublishBake).
constexpr uint32 UnlitInstance = 2;

BakePublishDesc DescOf(const PublishBake& bake, const PublishScene& scene, AssetService& service,
                       StringView directory) noexcept {
    BakePublishDesc desc = bake.Desc(service, scene.lock);
    desc.intermediateDirectory = directory;
    return desc;
}

bool Publish(const PublishBake& bake, const BakePublishDesc& desc,
             BakePublisher& publisher) noexcept {
    if (!publisher.Begin(desc)) {
        return false;
    }

    // atlas는 어느 순서로 더해도 된다.
    for (usize left = bake.atlases.Size(); left > 0; --left) {
        if (!publisher.AddAtlas(bake.Images(static_cast<uint32>(left - 1)))) {
            return false;
        }
    }

    for (uint32 level = 0; level < publisher.Levels().Size(); ++level) {
        if (!publisher.PublishLevel(level) || !publisher.Levels()[level].isPublished) {
            return false;
        }
    }

    return true;
}

// 게시한 자료의 publishId와 atlas마다의 HQ 텍스처 id다.
bool ReadPublished(AssetService& service, AssetId data, Guid& publishId,
                   Array<LightingAtlasTextures>& out) noexcept {
    const LevelLightingData* value = OpenValue<LevelLightingData>(service, data);
    if (value == nullptr) {
        return false;
    }

    EditorPackageSet& packages = service.Packages();
    publishId = value->publishId;
    out.Clear();
    for (usize index = 0; index < value->atlases.Size(); ++index) {
        auto package = packages.Registry().GetOutermost(
            packages.Access(), value->atlases[index].hqCoefficients.Handle());
        const EditorPackageInfo* info = package ? packages.FindByPackage(package.Value()) : nullptr;
        LightingAtlasTextures textures;
        if (info == nullptr) {
            return false;
        }

        textures.hqCoefficients = info->id;
        if (!out.TryPushBack(textures)) {
            return false;
        }
    }

    return true;
}

} // namespace

TEST(BakePublisher_WritesTexelMarks) {
    AssetEnv env;
    PublishScene scene(env, "publish-marks");
    REQUIRE(scene.ready);
    PublishBake bake(env.allocator, 1);
    // 인스턴스 1을 2와 같은 ISM의 인스턴스로 만든다. 라이트맵도 없다.
    BakeInstance& merged = bake.extracted.scene.instances[1];
    merged.key = PublishBake::InstanceKey(UnlitInstance);
    bake.extracted.instanceFingerprints[1] = 0;
    bake.entries[1].atlas = ignis::BakeNoIndex;
    AssetService service(env.allocator, scene.layout, scene.Config(env));
    REQUIRE(service.Initialize());
    BakePublisher publisher;
    const StringView directory = scene.layout.IntermediateDirectory();
    REQUIRE(Publish(bake, DescOf(bake, scene, service, directory), publisher));
    CHECK(publisher.Diagnostics().IsEmpty());

    Guid publishId;
    Array<LightingAtlasTextures> atlases(env.allocator);
    REQUIRE(ReadPublished(service, publisher.Levels()[MainIndex].data, publishId, atlases));
    REQUIRE(atlases.Size() == 2);
    const LightmapTexelMarkSource source{directory, FixedId(MainLevelId), publishId,
                                         atlases.View()};
    auto read = ReadLightmapTexelMarks(source);
    REQUIRE(static_cast<bool>(read));
    const ignis::LightmapTexelMarkSet& set = read.Value();
    REQUIRE(set.atlases.Size() == 2);
    constexpr uint32 MainAtlases[] = {0, 2};
    for (usize index = 0; index < set.atlases.Size(); ++index) {
        const ignis::LightmapTexelMarkAtlas& atlas = set.atlases[index];
        const ignis::LightmapAtlasSize& size = bake.atlases[MainAtlases[index]].size;
        CHECK((atlas.width == size.width && atlas.height == size.height));
        REQUIRE(atlas.marks.Size() == usize{size.width} * size.height);
        for (usize texel = 0; texel < atlas.marks.Size(); ++texel) {
            CHECK(atlas.marks[texel] == PublishBake::Mark(MainAtlases[index], texel));
        }
    }

    constexpr uint32 EmptyTexels =
        PublishBake::AllocationSide * PublishBake::AllocationSide - PublishBake::CoveredTexels;
    REQUIRE(set.objects.Size() == 1);
    const ignis::LightmapTexelMarkObject& object = set.objects[0];
    CHECK(object.key == PublishBake::InstanceKey(UnlitInstance));
    CHECK(object.emptyTexels == 2 * EmptyTexels);
    // 인스턴스 1의 통계는 유효하다.
    CHECK(object.validTexels == PublishBake::CoveredTexels);
    CHECK(object.invalidTexels == PublishBake::CoveredTexels);

    // 다른 Level의 자료에는 그 Level의 것만 든다.
    REQUIRE(ReadPublished(service, publisher.Levels()[SubIndex].data, publishId, atlases));
    auto sub = ReadLightmapTexelMarks({directory, FixedId(SubLevelId), publishId, atlases.View()});
    REQUIRE(static_cast<bool>(sub));
    CHECK((sub.Value().atlases.Size() == 1 && sub.Value().objects.IsEmpty()));
}

// 지금 자료와 함께 쓴 파일만 읽는다. 다시 구우면 새 파일로 바뀐다.
TEST(BakePublisher_TexelMarksFollowData) {
    AssetEnv env;
    PublishScene scene(env, "publish-marks-stale");
    REQUIRE(scene.ready);
    AssetService service(env.allocator, scene.layout, scene.Config(env));
    REQUIRE(service.Initialize());
    const StringView directory = scene.layout.IntermediateDirectory();
    const PublishBake first(env.allocator, 1);
    // 같은 장면을 다시 구운 것이다. 결과의 checksum이 같아도 게시는 다르다.
    const PublishBake second(env.allocator, 1);
    Guid oldPublishId;
    Guid publishId;
    Array<LightingAtlasTextures> oldAtlases(env.allocator);
    Array<LightingAtlasTextures> atlases(env.allocator);
    {
        BakePublisher publisher;
        REQUIRE(Publish(first, DescOf(first, scene, service, directory), publisher));
        REQUIRE(
            ReadPublished(service, publisher.Levels()[MainIndex].data, oldPublishId, oldAtlases));
        for (const BakePublishLevelResult& level : publisher.Levels()) {
            REQUIRE(service.Packages().Save(level.level, scene.lock, EditorSaveOptions{}));
        }
    }

    BakePublisher publisher;
    REQUIRE(Publish(second, DescOf(second, scene, service, directory), publisher));
    REQUIRE(ReadPublished(service, publisher.Levels()[MainIndex].data, publishId, atlases));
    CHECK(!(publishId == oldPublishId));
    const LightmapTexelMarkSource good{directory, FixedId(MainLevelId), publishId, atlases.View()};
    CHECK(ReadLightmapTexelMarks(good));
    const auto errorOf = [](const LightmapTexelMarkSource& source) noexcept {
        return ReadLightmapTexelMarks(source).Error();
    };
    LightmapTexelMarkSource source = good;
    source.publishId = oldPublishId;
    CHECK(errorOf(source) == ErrorCode::NotFound);
    source.publishId = Guid{};
    CHECK(errorOf(source) == ErrorCode::NotFound);
    source = good;
    source.atlases = oldAtlases.View();
    CHECK(errorOf(source) == ErrorCode::NotFound);
    source.atlases = atlases.View().Left(1);
    CHECK(errorOf(source) == ErrorCode::NotFound);
    source = good;
    source.level = FixedId(MainLevelId + 0x100);
    CHECK(errorOf(source) == ErrorCode::NotFound);

    // 상한 파일이다.
    auto folder = TryFormat(env.allocator, "{}/Ignis/{}", directory, FixedId(MainLevelId).value);
    REQUIRE(static_cast<bool>(folder));
    const uint8 garbage[] = {1, 2, 3};
    REQUIRE(WriteFileAtomically(platform::PhysicalFileSystem(), env.allocator,
                                folder.Value().View(), ignis::LightmapTexelMarkSetFileName,
                                Span<const uint8>(garbage)));
    CHECK(errorOf(good) == ErrorCode::CorruptData);
}

// 상태 파일은 검사용이다. 쓰지 못해도 구운 조명은 게시된다.
TEST(BakePublisher_TexelMarkFailureIsWarning) {
    AssetEnv env;
    PublishScene scene(env, "publish-marks-fail");
    REQUIRE(scene.ready);
    // 폴더가 있어야 할 자리에 파일이 있다.
    const uint8 garbage[] = {1, 2, 3};
    REQUIRE(WriteFileAtomically(platform::PhysicalFileSystem(), env.allocator, scene.layout.Root(),
                                "Blocked", Span<const uint8>(garbage)));
    auto blocked = TryFormat(env.allocator, "{}/Blocked", scene.layout.Root());
    REQUIRE(static_cast<bool>(blocked));
    AssetService service(env.allocator, scene.layout, scene.Config(env));
    REQUIRE(service.Initialize());
    PublishBake bake(env.allocator, 1);
    BakePublisher publisher;
    REQUIRE(Publish(bake, DescOf(bake, scene, service, blocked.Value().View()), publisher));
    const Span<const BakeDiagnostic> diagnostics = publisher.Diagnostics();
    REQUIRE(diagnostics.Size() == publisher.Levels().Size());
    for (usize index = 0; index < diagnostics.Size(); ++index) {
        CHECK(diagnostics[index].code == IgnisDiagnosticCode::TexelMarksNotWritten);
        CHECK(diagnostics[index].severity == IgnisDiagnosticSeverity::Warning);
        CHECK(diagnostics[index].asset == publisher.Levels()[index].level);
        CHECK(diagnostics[index].detail != 0);
    }
}

} // namespace bake_publisher_texel_mark_tests_file

} // namespace rocks::bake_publish_test
