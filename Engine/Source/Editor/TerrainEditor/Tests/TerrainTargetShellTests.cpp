// render target 주고받기와 셸의 시험이다(Docs/Design/Terrain 17.8절 — 에디터 데이터 빌드): 실제
// 텍스처 캐시의 접점, 셸에 붙고 떨어짐.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include "../../EditorFramework/Tests/TexturePreviewTestBench.h"

#include <Config/ConfigContext.h>
#include <Config/Tests/ConfigTestSupport.h>
#include <Core/Error.h>
#include <Core/Math/Color.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <EditorFramework/Panels/PanelRegistry.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <Terrain/TerrainAllocator.h>
#include <TestSupport/Test.h>
#include <ToolElements/Docking/DockManager.h>

#include "../Private/RenderTargets/TerrainShellTargetStore.h"
#include "../Private/RenderTargets/TerrainTargetCommands.h"
#include "../Private/RenderTargets/TerrainTargetShell.h"
#include "TerrainTargetConsoleSupport.h"
#include "TerrainTargetTestSupport.h"

namespace rocks::test::terrain_editor::target_shell_tests_file {

using namespace target_support;
using render::testing::RecordingDevice;

namespace {

constexpr uint64 StoreTarget = 41;
constexpr uint32 StoreWidth = 8;
constexpr uint32 StoreHeight = 4;
constexpr usize StoreTexelBytes = sizeof(float);

// 장면이 없을 때의 답이다.
bool RefusesEverything(TerrainShellTargetStore& store, const AssetId& target) noexcept {
    const uint8 texel[StoreTexelBytes] = {};
    const TerrainFileSize one{.width = 1, .height = 1};
    store.Release(target);
    store.Cancel(1);
    return !store.IsReady() && store.Acquire(target).Error() == ErrorCode::NotReady &&
           store.Describe(target).Error() == ErrorCode::NotReady &&
           store.Clear(target, LinearColor()).Error() == ErrorCode::NotReady &&
           store.Upload(target, one, sizeof(texel), texel).Error() == ErrorCode::NotReady &&
           store.Finish(target).Error() == ErrorCode::NotReady &&
           store.Read(target).Error() == ErrorCode::NotReady &&
           store.Take(1).Error() == ErrorCode::NotReady;
}

} // namespace

// 셸 장면의 텍스처 캐시로 쓰고 읽는다. 장면이 없거나 캐시가 끝났으면 모두 NotReady다.
TEST(TerrainTargetShell_StoreUsesSceneTextures) {
    editor::texture_preview_test::TexturePreviewTestBench bench;
    REQUIRE(bench.assets.AddRenderTarget(
        {StoreTarget, StoreWidth, StoreHeight, RenderTargetTextureFormat::R32Float}));
    REQUIRE(bench.Start());
    editor::ShellExtensions extensions(bench.assets.allocator);
    TerrainShellTargetStore store(extensions);
    const AssetId target = asset_test::FixedId(StoreTarget);
    CHECK(RefusesEverything(store, target));

    extensions.AttachScenes(bench.scenes.Get());
    REQUIRE(store.IsReady() && store.Acquire(target));
    CHECK(store.Describe(target).Error() == ErrorCode::NotReady);
    REQUIRE(bench.assets.RunFrame());
    const auto made = store.Describe(target);
    REQUIRE(made);
    CHECK(made.Value().width == StoreWidth && made.Value().height == StoreHeight &&
          made.Value().format == PixelFormat::R32Float && !made.Value().isWritten);

    const uint8 bytes[StoreWidth * StoreHeight * StoreTexelBytes] = {};
    const TerrainFileSize size{.width = StoreWidth - 1, .height = StoreHeight - 1};
    const usize rowBytes = static_cast<usize>(size.width) * StoreTexelBytes;
    const usize count = rowBytes * static_cast<usize>(size.height);
    REQUIRE(store.Clear(target, LinearColor(0.0f, 0.0f, 0.0f, 1.0f)));
    REQUIRE(store.Upload(target, size, rowBytes, Span<const uint8>(bytes, count)));
    // 대상보다 크면 부른 자리에서 거절한다.
    const TerrainFileSize wide{.width = StoreWidth + 1, .height = 1};
    const usize wideBytes = static_cast<usize>(wide.width) * StoreTexelBytes;
    CHECK(store.Upload(target, wide, wideBytes, Span<const uint8>(bytes, wideBytes)).Error() ==
          ErrorCode::InvalidArgument);
    REQUIRE(store.Finish(target));
    const auto drawn = store.Describe(target);
    REQUIRE(drawn);
    CHECK(drawn.Value().isWritten && drawn.Value().version == made.Value().version &&
          drawn.Value().contentRevision > made.Value().contentRevision);
    (void)bench.assets.DeliverNotices();
    CHECK(bench.assets.CountOps(RecordingDevice::Op::UpdateTextureRegion) == 1);

    const auto number = store.Read(target);
    REQUIRE(number);
    CHECK(store.Take(number.Value()).Error() == ErrorCode::NotReady);
    // packet을 내지 않으므로 다음다음 Update가 올린다.
    REQUIRE(bench.assets.RunFrame() && bench.assets.RunFrame());
    const auto read = store.Take(number.Value());
    REQUIRE(read);
    CHECK(read.Value().width == StoreWidth && read.Value().height == StoreHeight &&
          read.Value().rowBytes == StoreWidth * StoreTexelBytes);
    const auto dropped = store.Read(target);
    REQUIRE(dropped);
    store.Cancel(dropped.Value());
    CHECK(store.Take(dropped.Value()).Error() == ErrorCode::NotFound);

    store.Release(target);
    CHECK(bench.assets.cache->UsersOf(target) == 0);
    bench.assets.cache->Shutdown();
    CHECK(RefusesEverything(store, target));
}

// 셸이 붙은 동안만 명령을 받고, 도는 동안 프레임을 부른다. 다시 붙으면 또 받는다.
TEST(TerrainTargetShell_FollowsShell) {
    AssetEnv env;
    REQUIRE(env.Ready());
    TargetScene scene(env);
    test::config::ConfigFixture settings(test::config::DevelopmentRules());
    rocks::config::ConfigContext& context = settings.Context();
    REQUIRE(RegisterTerrainTargetCommands(context));
    REQUIRE(context.Sync() && context.CompleteStartup());
    auto area = SharedPtr<ui::DockManager>::TryMake(env.allocator, env.allocator);
    REQUIRE(area);
    editor::PanelServices services;
    services.settings = &context;
    editor::PanelRegistry panels(
        env.allocator, *area.Value(),
        editor::PanelLabelFactory::CreateLambda([](const Text&, const ui::FontStyle&) noexcept {
            return Result<SharedPtr<ui::TextLabel>>::Failure(ErrorCode::NotFound);
        }),
        services);
    editor::ShellExtensions extensions(env.allocator);
    TerrainTargetShell shell(scene.service, extensions);
    REQUIRE(shell.Register({}));

    constexpr StringView Export = "terrain.render_target.export_heights /Game/Textures/RT_Terrain";
    String answer(TerrainAllocator());
    const auto isRunning = [&]() noexcept {
        CHECK(ExecuteTargetLine(context, Export, answer));
        return answer.View().Contains("started");
    };
    CHECK(!isRunning());
    // 셸이 붙지 않은 명령줄에서는 패치의 render target을 읽을 수 없다고 바로 답한다.
    const TerrainShellTargetStore store(extensions);
    CHECK(!store.IsAttached());
    for (int32 round = 0; round < 2; ++round) {
        extensions.Attach(panels);
        CHECK(store.IsAttached());
        extensions.TickFrameExtensions();
        CHECK(!extensions.FrameExtensionsNeedFrames());
        REQUIRE(isRunning());
        CHECK(extensions.FrameExtensionsNeedFrames());
        // 열린 레벨이 없어 다음 프레임에 까닭을 남기고 끝난다.
        extensions.TickFrameExtensions();
        CHECK(!extensions.FrameExtensionsNeedFrames());

        // 도는 중에 떨어지면 그만둔다.
        REQUIRE(isRunning());
        extensions.Detach();
        CHECK(!store.IsAttached());
        CHECK(!extensions.FrameExtensionsNeedFrames() && !isRunning());
        CHECK(answer.View().Contains("the terrain editor is not running"));
    }
}

} // namespace rocks::test::terrain_editor::target_shell_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
