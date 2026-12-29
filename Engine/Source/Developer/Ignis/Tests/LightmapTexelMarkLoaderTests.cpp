// 편집기가 구운 자료의 texel 상태를 모으는 시험이다(Docs/Design/Ignis 14.19.7·14.19.8절): 등록부를
// 따라 자료마다 한 번 읽는지, 같은 자료를 다시 올리면 다시 읽는지, 파일이 없는 자료와 스트리밍
// 셀의 몫을 가르는지 본다.
#include "../../../Runtime/StaticLightingWorld/Tests/LevelLightingRegistryFixture.h"
#include "../../AssetDatabase/Tests/AssetDatabaseTestSupport.h"

#include <Core/AtomicFileWrite.h>
#include <Core/Text/StringBuilder.h>
#include <Ignis/LightmapTexelMarkLoader.h>
#include <IgnisCore/Lightmap/LightmapTexelMarkSetFile.h>

using namespace rocks;
namespace lightmap_texel_mark_loader_tests_file {

using namespace rocks::lighting_registry_test;
using asset_database_test::TempProject;
using ignis::LightmapTexelMark;

namespace {

constexpr AssetId MainAsset{Guid{0x544558454c, 1}};
constexpr AssetId OtherAsset{Guid{0x544558454c, 2}};
constexpr uint32 AtlasWidth = 4;
constexpr uint32 AtlasHeight = 2;

// 굽기가 Level마다 쓰는 폴더다(Docs/Design/Ignis 14.16절).
Result<String> LevelFolder(Allocator& allocator, StringView directory, AssetId level) noexcept {
    return TryFormat(allocator, "{}/Ignis/{}", directory, level.value);
}

// 자료 data와 함께 게시한 것처럼 atlas 하나(모두 mark)와 atlas에 자리가 없는 물체 하나(무효)의
// 파일을 쓴다.
bool WriteMarks(Allocator& allocator, StringView directory, AssetId level, uint64 data,
                LightmapTexelMark mark, const LightBakeKey& object) noexcept {
    ignis::LightmapTexelMarkSet set(allocator);
    set.publishId = LitPublishId(data);
    ignis::LightmapTexelMarkAtlas atlas(allocator);
    atlas.texture = FixedId(LitTextureIds[0]);
    atlas.width = AtlasWidth;
    atlas.height = AtlasHeight;
    for (uint32 texel = 0; texel < AtlasWidth * AtlasHeight; ++texel) {
        if (!atlas.marks.TryPushBack(static_cast<uint8>(mark))) {
            return false;
        }
    }

    ignis::LightmapTexelMarkObject unmapped;
    unmapped.key = object;
    unmapped.invalidTexels = 1;
    Array<uint8> bytes(allocator);
    auto folder = LevelFolder(allocator, directory, level);
    return folder && set.atlases.TryPushBack(Move(atlas)) && set.objects.TryPushBack(unmapped) &&
           ignis::WriteLightmapTexelMarkSetFile(set, bytes) &&
           WriteFileAtomically(platform::PhysicalFileSystem(), allocator, folder.Value().View(),
                               ignis::LightmapTexelMarkSetFileName, bytes.View());
}

struct LoaderScene {
    explicit LoaderScene(const char* tag) noexcept : project(tag), scene(env) {
        ready = project.made && RegisterRegistryTypes(env) && scene.MakeAuthor();
    }

    // 읽을 파일이 남지 않을 때까지 돌리고 그 사이의 갱신 수를 준다.
    uint32 Load() noexcept {
        constexpr uint32 MaxUpdates = 16;
        uint32 updates = 0;
        do {
            loader.Update(*scene.world, project.Root());
            ++updates;
        } while (loader.IsLoading() && updates < MaxUpdates);
        return updates;
    }

    // 읽은 atlas 수다. 모두 크기가 맞고 첫 상태가 mark인지도 본다.
    usize CountAtlases(LightmapTexelMark mark) const noexcept {
        usize count = 0;
        loader.ForEachAtlas([&](const LightingAtlasTextures& textures,
                                const ignis::LightmapTexelMarkAtlas& atlas) noexcept {
            ++count;
            CHECK(textures.hqCoefficients == FixedId(LitTextureIds[0]));
            CHECK(textures.lqCoefficients == FixedId(LitTextureIds[1]));
            CHECK((atlas.width == AtlasWidth && atlas.height == AtlasHeight));
            CHECK(atlas.marks[0] == static_cast<uint8>(mark));
        });
        return count;
    }

    TempProject project;
    AssetEnv env;
    RegistryScene scene;
    LightmapTexelMarkLoader loader;
    bool ready = false;
};

} // namespace

TEST(LightmapTexelMarkLoader_ReadsEachLevelOnce) {
    LoaderScene marks("texel-loader");
    REQUIRE(marks.ready);
    RegistryScene& scene = marks.scene;
    const AuthoredLevel source = scene.Author(true);
    const LitSpec spec = SpecOf(LitAId, 1);
    REQUIRE((scene.Cook(Span<const LitSpec>(&spec, 1)) && scene.MakeWorld(true)));
    const LightBakeKey key = scene.AuthoredKey(source);
    REQUIRE(WriteMarks(marks.env.allocator, marks.project.Root(), MainAsset, LitAId,
                       LightmapTexelMark::Valid, key));

    // 올린 자료가 없으면 할 일도, 빠진 것도 없다.
    const ObjectHandle level = scene.Adopt(source, LitAId, {}, true, MainAsset);
    REQUIRE(!level.IsNull());
    CHECK(marks.Load() == 1u);
    CHECK((!marks.loader.IsMissing() && marks.CountAtlases(LightmapTexelMark::Valid) == 0u));

    REQUIRE((scene.rig.Settle() && scene.registry->IsRegistered(level)));
    CHECK(marks.Load() == 1u);
    CHECK(!marks.loader.IsMissing());
    CHECK(marks.CountAtlases(LightmapTexelMark::Valid) == 1u);
    CHECK(marks.loader.FindObjectMark(*scene.world, scene.ComponentOf(level)) ==
          LightmapTexelMark::Invalid);
    CHECK(marks.loader.FindObjectMark(*scene.world, {}) == LightmapTexelMark::Outside);

    // 자료가 그대로면 파일이 바뀌어도 다시 읽지 않는다.
    const uint64 revision = marks.loader.Revision();
    REQUIRE(WriteMarks(marks.env.allocator, marks.project.Root(), MainAsset, LitAId,
                       LightmapTexelMark::Empty, key));
    CHECK(marks.Load() == 1u);
    CHECK(marks.loader.Revision() == revision);
    CHECK(marks.CountAtlases(LightmapTexelMark::Valid) == 1u);

    // 같은 자료라도 다시 올리면 다시 읽는다.
    REQUIRE(scene.world->SetLevelLightingData(level, AssetId{}));
    REQUIRE(scene.world->SetLevelLightingData(level, FixedId(LitAId)));
    REQUIRE((scene.rig.Settle() && scene.rig.Settle() && scene.registry->IsRegistered(level)));
    CHECK(marks.Load() == 1u);
    CHECK(marks.loader.Revision() > revision);
    CHECK(marks.CountAtlases(LightmapTexelMark::Empty) == 1u);

    // 내리면 놓는다.
    REQUIRE(scene.world->SetLevelLightingData(level, AssetId{}));
    (void)marks.Load();
    CHECK(marks.CountAtlases(LightmapTexelMark::Empty) == 0u);
    CHECK(!marks.loader.IsMissing());

    // 다른 게시가 남긴 파일은 텍스처 id가 같아도 읽지 않는다.
    REQUIRE(WriteMarks(marks.env.allocator, marks.project.Root(), MainAsset, LitBId,
                       LightmapTexelMark::Valid, key));
    REQUIRE(scene.world->SetLevelLightingData(level, FixedId(LitAId)));
    REQUIRE((scene.rig.Settle() && scene.rig.Settle() && scene.registry->IsRegistered(level)));
    (void)marks.Load();
    CHECK(marks.loader.IsMissing());
    CHECK(marks.CountAtlases(LightmapTexelMark::Valid) == 0u);
}

// 파일이 없거나 손상된 자료가 있어도 나머지는 읽고, 한 번에 파일 하나만 읽는다.
TEST(LightmapTexelMarkLoader_TellsMissingFiles) {
    LoaderScene marks("texel-loader-missing");
    REQUIRE(marks.ready);
    RegistryScene& scene = marks.scene;
    const AuthoredLevel mainSource = scene.Author(true);
    const AuthoredLevel otherSource = scene.Author(false);
    const LitSpec specs[] = {SpecOf(LitAId, 1), SpecOf(LitBId, 2)};
    REQUIRE((scene.Cook(Span<const LitSpec>(specs)) && scene.MakeWorld(true)));
    const LightBakeKey key = scene.AuthoredKey(mainSource);
    REQUIRE(WriteMarks(marks.env.allocator, marks.project.Root(), MainAsset, LitAId,
                       LightmapTexelMark::Valid, key));
    const ObjectHandle mainLevel = scene.Adopt(mainSource, LitAId, {}, true, MainAsset);
    const ObjectHandle other = scene.Adopt(otherSource, LitBId, {}, false, OtherAsset);
    REQUIRE((!mainLevel.IsNull() && !other.IsNull() && scene.rig.Settle()));
    REQUIRE((scene.registry->IsRegistered(mainLevel) && scene.registry->IsRegistered(other)));

    marks.loader.Update(*scene.world, marks.project.Root());
    CHECK(marks.loader.IsLoading());
    CHECK(marks.Load() == 1u);
    CHECK(marks.loader.IsMissing());
    CHECK(marks.CountAtlases(LightmapTexelMark::Valid) == 1u);

    // 없는 것도 기억한다. Clear 뒤에는 처음부터 읽는다.
    REQUIRE(WriteMarks(marks.env.allocator, marks.project.Root(), OtherAsset, LitBId,
                       LightmapTexelMark::Valid, key));
    CHECK(marks.Load() == 1u);
    CHECK(marks.loader.IsMissing());
    const uint64 revision = marks.loader.Revision();
    marks.loader.Clear();
    CHECK((!marks.loader.IsMissing() && marks.loader.Revision() > revision));
    CHECK(marks.Load() == 2u);
    CHECK(!marks.loader.IsMissing());
    CHECK(marks.CountAtlases(LightmapTexelMark::Valid) == 2u);

    // 손상된 파일은 없는 것과 같이 다룬다.
    auto folder = LevelFolder(marks.env.allocator, marks.project.Root(), OtherAsset);
    REQUIRE(static_cast<bool>(folder));
    const uint8 damaged[] = {'R', 'I', 'G', 'N', 0};
    REQUIRE(WriteFileAtomically(platform::PhysicalFileSystem(), marks.env.allocator,
                                folder.Value().View(), ignis::LightmapTexelMarkSetFileName,
                                Span<const uint8>(damaged)));
    marks.loader.Clear();
    CHECK(marks.Load() == 2u);
    CHECK(marks.loader.IsMissing());
    CHECK(marks.CountAtlases(LightmapTexelMark::Valid) == 1u);
}

// 저장한 적이 없는 Level은 파일이 없는 것이고, 스트리밍 셀의 몫은 보지 않는다.
TEST(LightmapTexelMarkLoader_SkipsStreamingCells) {
    LoaderScene marks("texel-loader-cells");
    REQUIRE(marks.ready);
    RegistryScene& scene = marks.scene;
    const AuthoredLevel mainSource = scene.Author(true);
    const AuthoredLevel cellSource = scene.Author(false);
    REQUIRE((scene.Cook({}) && scene.MakeWorld(false)));
    const LightBakeKey mainKeys[] = {scene.AuthoredKey(mainSource)};
    const LightBakeKey cellKeys[] = {scene.AuthoredKey(cellSource)};
    auto mainPart = scene.MakePart(mainKeys, FixedId(LitTextureIds[0]), true);
    auto cellPart = scene.MakePart(cellKeys, FixedId(LitTextureIds[0]), false);
    REQUIRE((mainPart && cellPart));
    REQUIRE(!scene.Adopt(mainSource, 0, {}, true, {}, NoStreamingCell, Move(mainPart)).IsNull());
    CHECK(marks.Load() == 1u);
    CHECK(marks.loader.IsMissing());

    const uint64 revision = marks.loader.Revision();
    REQUIRE(!scene.Adopt(cellSource, 0, {}, false, MainAsset, 0, Move(cellPart)).IsNull());
    CHECK(marks.Load() == 1u);
    CHECK(marks.loader.Revision() == revision);
}

} // namespace lightmap_texel_mark_loader_tests_file
