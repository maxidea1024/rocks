#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../../../Runtime/StaticLightingWorld/Tests/LevelLightingRegistryFixture.h"
#include "../Private/Shell/ShellLightingViewFeed.h"
#include "ShellLightingTestSupport.h"

#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <Ignis/IgnisValidityProvider.h>
#include <IgnisCore/Lightmap/LightmapTexelMarkSetFile.h>
#include <Object/PropertyPath.h>
#include <Platform/File.h>
#include <World/Actor.generated.h>
#include <World/Lights/PointLight.generated.h>
#include <World/Lights/PointLight.h>

// 구운 조명을 보는 보기 모드에 셸이 주는 자료의 시험이다(Docs/Design/Ignis 14.19.7·14.19.8절):
// 쓰는 viewport가 없으면 넘기지 않고, 끄면 거두고, 문서가 멈춘 프레임에 한 번 다시 만들고, World가
// 바뀌거나 셸이 끝날 때 남기는 것이 없는지 본다. texel 상태를 읽는 규칙은 Ignis의
// LightmapTexelMarkLoader 시험이 본다.
namespace shell_lighting_view_feed_tests_file {

using namespace rocks;
using namespace rocks::shell_lighting_test;
using lighting_registry_test::AuthoredLevel;
using lighting_registry_test::LitTextureIds;
using lighting_registry_test::RegistryScene;
using render::RenderViewMode;

namespace {

constexpr uint32 AtlasWidth = 4;
constexpr uint32 AtlasHeight = 2;

struct FeedScene {
    explicit FeedScene(const char* project, const char* engine) noexcept
        : scene(project, engine), provider(scene.base.session.Packages()) {
        if (!scene.ready) {
            return;
        }

        auto made = UniquePtr<ShellLightingViewFeed>::TryMake(
            scene.env.allocator, scene.env.allocator, *scene.levels, scene.base.session);
        if (!made) {
            return;
        }

        feed = Move(made.Value());
        auto added = feed->OnTexelStatesChanged().TryAddLambda([this]() noexcept { ++changes; });
        ready = added && scene.levels->Open(FixedId(LightingLevelId)) && Render() != nullptr;
    }

    RenderSceneSubsystem* Render() const noexcept {
        World* world = scene.levels->GetWorld();
        return world != nullptr ? world->GetSubsystem<RenderSceneSubsystem>() : nullptr;
    }

    // 셸의 한 프레임이다: 프레임 갱신, 그리기 직전 순서다.
    void Frame() noexcept {
        feed->Tick();
        provider.Update();
        feed->Update(&provider);
    }

    // 할 일이 없을 때까지 프레임을 돌린다.
    bool Settle() noexcept {
        constexpr uint32 MaxFrames = 16;
        for (uint32 frame = 0; frame < MaxFrames; ++frame) {
            Frame();
            if (!feed->HasPendingWork()) {
                return true;
            }
        }

        return false;
    }

    bool Use(const void* viewport, RenderViewMode mode) noexcept {
        return feed->SetViewMode(viewport, mode) && feed->HasPendingWork() && Settle();
    }

    // Stationary point light를 레벨에 놓는다.
    bool AddLight() noexcept {
        World& world = *scene.levels->GetWorld();
        auto light = world.SpawnActor<PointLight>(scene.InLevel());
        if (!light) {
            return false;
        }

        auto root = world.With<Actor>(light.Value(),
                                      [](Actor& actor) noexcept { return actor.RootComponent(); });
        return root &&
               world.With<SceneComponent>(root.Value(),
                                          [](SceneComponent& component) noexcept {
                                              component.SetMobility(ComponentMobility::Stationary);
                                          }) &&
               world.Settle();
    }

    // 편집 명령 하나로 문서의 판을 올린다.
    bool Edit(bool value) noexcept {
        World& world = *scene.levels->GetWorld();
        const ObjectHandle targets[] = {world.LevelWorldSettings(world.MainLevel())};
        PropertyPathBuffer path;
        if (!ParsePropertyPath(world.Objects(), world.Access(), targets[0],
                               "forceVolumeLightmapsOnly", path)) {
            return false;
        }

        FieldValue flag(scene.env.allocator);
        flag.kind = ValueKind::Bool;
        flag.boolean = value;
        CommandHeader header;
        header.document = scene.levels->Document()->Id();
        const uint64 before = scene.levels->Document()->Revision();
        return scene.levels->Commands()
                   .SetProperty(header, targets, path.View(), flag)
                   .IsSuccess() &&
               scene.levels->Document()->Revision() != before;
    }

    LightingScene scene;
    IgnisValidityProvider provider;
    UniquePtr<ShellLightingViewFeed> feed;
    uint32 changes = 0;
    bool ready = false;
};

} // namespace

TEST(ShellLightingViewFeed_FollowsViewModes) {
    FeedScene test("shell-view-feed", "shell-view-feed-engine");
    REQUIRE(test.ready);
    REQUIRE(test.AddLight());
    const int viewports[2] = {};
    RenderSceneSubsystem& render = *test.Render();
    // 쓰는 viewport가 없으면 아무것도 넘기지 않는다.
    REQUIRE(test.Use(&viewports[0], RenderViewMode::Lit));
    CHECK(!render.HasUnbuiltLightmapQuery());
    CHECK(!render.HasStationaryLightOverlap());

    REQUIRE(test.Use(&viewports[0], RenderViewMode::StationaryLightOverlap));
    REQUIRE(render.HasStationaryLightOverlap());
    REQUIRE(render.StationaryLightOverlap().Size() == 1);
    CHECK(render.StationaryLightOverlap()[0].kind == render::RenderLightKind::Point);
    CHECK(render.StationaryLightOverlap()[0].shadowMapChannel >= 0);
    CHECK(!render.HasUnbuiltLightmapQuery());

    // viewport 둘 가운데 하나만 끄면 그대로고, 마지막이 끄면 거둔다.
    REQUIRE(test.Use(&viewports[1], RenderViewMode::StationaryLightOverlap));
    REQUIRE(test.Use(&viewports[0], RenderViewMode::Lit));
    CHECK(render.HasStationaryLightOverlap());
    test.feed->RemoveViewport(&viewports[1]);
    REQUIRE(test.Settle());
    CHECK(!render.HasStationaryLightOverlap());

    // 질의는 한 번 걸면 World가 바뀔 때까지 둔다.
    REQUIRE(test.Use(&viewports[0], RenderViewMode::LightmapDensity));
    CHECK(render.HasUnbuiltLightmapQuery());
    CHECK(render.WillAskUnbuiltLightmaps());
    REQUIRE(test.Use(&viewports[0], RenderViewMode::Lit));
    CHECK(render.HasUnbuiltLightmapQuery());

    // 새 World에는 처음부터 다시 넘긴다.
    REQUIRE(test.scene.levels->Close(true));
    REQUIRE(test.Settle());
    REQUIRE(test.scene.levels->Open(FixedId(LightingLevelId)));
    REQUIRE(test.Settle());
    REQUIRE(test.Render() != nullptr);
    CHECK(!test.Render()->HasUnbuiltLightmapQuery());
    REQUIRE(test.Use(&viewports[0], RenderViewMode::LightmapDensity));
    REQUIRE(test.Use(&viewports[1], RenderViewMode::StationaryLightOverlap));
    CHECK(test.Render()->HasUnbuiltLightmapQuery());
    // 광원은 저장하지 않았으므로 빈 목록이다. 목록이 없는 것과 다르다.
    CHECK(test.Render()->HasStationaryLightOverlap());
    CHECK(test.Render()->StationaryLightOverlap().IsEmpty());

    // 부서지면 World에 남는 것이 없다.
    test.feed.Reset();
    CHECK(!test.Render()->HasUnbuiltLightmapQuery());
    CHECK(!test.Render()->HasStationaryLightOverlap());
}

// 끄는 동안(문서의 판이 프레임마다 오르는 동안)은 미루고, 멈춘 프레임에 한 번 만든다.
TEST(ShellLightingViewFeed_WaitsForTheDocument) {
    FeedScene test("shell-view-feed-drag", "shell-view-feed-drag-engine");
    REQUIRE(test.ready);
    const int viewport = 0;
    RenderSceneSubsystem& render = *test.Render();
    REQUIRE(test.Use(&viewport, RenderViewMode::StationaryLightOverlap));
    CHECK(render.StationaryLightOverlap().IsEmpty());
    REQUIRE(test.AddLight());
    bool value = false;
    constexpr uint32 DragFrames = 3;
    for (uint32 frame = 0; frame < DragFrames; ++frame) {
        value = !value;
        REQUIRE(test.Edit(value));
        test.Frame();
        CHECK(test.feed->HasPendingWork());
        CHECK(render.StationaryLightOverlap().IsEmpty());
    }

    test.Frame();
    CHECK(!test.feed->HasPendingWork());
    CHECK(render.StationaryLightOverlap().Size() == 1);

    // 유효성 판정이 없으면 질의를 걸지 않는다.
    REQUIRE(test.feed->SetViewMode(&viewport, RenderViewMode::LightmapDensity));
    test.feed->Update(nullptr);
    CHECK(!render.HasUnbuiltLightmapQuery());
    test.feed->Update(&test.provider);
    CHECK(render.HasUnbuiltLightmapQuery());
}

// texel 상태는 모드를 쓰는 동안만 넘긴다. 파일이 없으면 다음 프레임 갱신에서 알린다.
TEST(ShellLightingViewFeed_SendsTexelMarks) {
    FeedScene test("shell-view-feed-texels", "shell-view-feed-texels-engine");
    REQUIRE(test.ready);
    AssetEnv& env = test.scene.env;
    RegistryScene lit(env);
    REQUIRE(lit.MakeAuthor());
    const AuthoredLevel source = lit.Author(false);
    const LightBakeKey keys[] = {lit.AuthoredKey(source)};
    constexpr AssetId LitLevelAsset{Guid{0x5445584c, 1}};
    const auto adopt = [&]() noexcept {
        LevelAdoptOptions options;
        options.levelAsset = LitLevelAsset;
        options.lightingPayload = lit.MakePart(keys, FixedId(LitTextureIds[0]), true);
        return options.lightingPayload
                   ? lit.AdoptInto(*test.scene.levels->GetWorld(), source, Move(options))
                   : ObjectHandle{};
    };
    REQUIRE(!adopt().IsNull());

    const int viewport = 0;
    RenderSceneSubsystem& render = *test.Render();
    REQUIRE(test.feed->SetViewMode(&viewport, RenderViewMode::LightmapTexels));
    test.feed->Update(&test.provider);
    // 그리기 직전에는 알리지 않는다. 창의 배치가 이미 끝났다.
    CHECK((test.changes == 0 && !test.feed->IsMissingTexelStates()));
    CHECK(test.feed->HasPendingWork());
    test.feed->Tick();
    CHECK((test.changes == 1 && test.feed->IsMissingTexelStates()));
    REQUIRE(test.Settle());
    CHECK((test.changes == 1 && render.LightmapTexelAtlasCount() == 0));
    CHECK(render.HasUnbuiltLightmapQuery());

    // 모드를 그만 쓰면 안내도 끝난다.
    REQUIRE(test.Use(&viewport, RenderViewMode::Lit));
    CHECK((test.changes == 2 && !test.feed->IsMissingTexelStates()));

    ignis::LightmapTexelMarkSet set(env.allocator);
    ignis::LightmapTexelMarkAtlas atlas(env.allocator);
    atlas.texture = FixedId(LitTextureIds[0]);
    atlas.width = AtlasWidth;
    atlas.height = AtlasHeight;
    REQUIRE(atlas.marks.TryResize(usize{AtlasWidth} * AtlasHeight));
    REQUIRE(set.atlases.TryPushBack(Move(atlas)));
    Array<uint8> bytes(env.allocator);
    REQUIRE(ignis::WriteLightmapTexelMarkSetFile(set, bytes));
    StringBuilder<512> folder(env.allocator);
    REQUIRE(folder.TryAppendFormat("{}/Ignis/{}",
                                   test.scene.base.session.Layout().IntermediateDirectory(),
                                   LitLevelAsset.value));
    REQUIRE(WriteFileAtomically(platform::PhysicalFileSystem(), env.allocator, folder.View(),
                                ignis::LightmapTexelMarkSetFileName, bytes.View()));
    REQUIRE(test.Use(&viewport, RenderViewMode::LightmapTexels));
    CHECK((test.changes == 2 && !test.feed->IsMissingTexelStates()));
    CHECK(render.LightmapTexelAtlasCount() == 1);

    test.feed->RemoveViewport(&viewport);
    REQUIRE(test.Settle());
    CHECK(render.LightmapTexelAtlasCount() == 0);
    REQUIRE(test.Use(&viewport, RenderViewMode::LightmapTexels));
    CHECK(render.LightmapTexelAtlasCount() == 1);
    test.feed.Reset();
    CHECK(render.LightmapTexelAtlasCount() == 0);
}

} // namespace shell_lighting_view_feed_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
