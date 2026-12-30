// 프레임 루프 밖의 장면 진행 시험이다(Docs/Design/RocksStrata 55.3.1절): 연결이 없을 때, 에셋 갱신,
// 안에서 다시 부르기, picking 답과 시험 프레임을 다음 Frame까지 두기.
#include "TexturePreviewTestBench.h"

#include <Config/ConfigContext.h>
#include <Config/Tests/ConfigTestSupport.h>
#include <Core/Containers/Array.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <EditorFramework/Rendering/ShellSceneContent.h>
#include <EditorFramework/Rendering/ShellSceneRendering.h>
#include <RenderBase/RenderNotices.h>
#include <RenderData/EditorPicking.h>
#include <Renderer/RendererSettings.h>
#include <TestSupport/Test.h>

namespace shell_scene_advance_tests_file {

using namespace rocks;
using namespace rocks::editor;
using texture_preview_test::TexturePreviewTestBench;

namespace {

constexpr uint32 AdvanceTargetSide = 8;

// 에셋 갱신을 부른 수를 세고, 시키면 그 안에서 장면을 다시 진행한다.
struct AdvanceAssets {
    void Attach(ShellSceneRendering& scenes) noexcept {
        rendering = &scenes;
        scenes.SetAssetUpdate(
            ShellSceneRendering::AssetUpdate::CreateLambda([this]() noexcept {
                ++updates;
                if (isNested) {
                    rendering->Advance();
                }
            }),
            ShellSceneRendering::ContentQuery::CreateLambda([this]() noexcept { return content; }));
    }

    ShellSceneRendering* rendering = nullptr;
    uint32 updates = 0;
    bool isNested = false;
    ShellSceneContent content = ShellSceneContent::Current;
};

// 프레임을 보낼 때 읽는 렌더러 설정이다(제품에서는 셸 스레드에 늘 묶여 있다).
struct AdvanceSettings {
    bool Start() noexcept {
        return render::RegisterRendererSettings(config.Context()).IsOk() &&
               config.Context().Sync().IsOk() && config.Context().CompleteStartup().IsOk();
    }

    test::config::ConfigFixture config{test::config::DevelopmentRules()};
};

} // namespace

TEST(ShellSceneAdvance_UpdatesAssetsOnlyWhenConnected) {
    AdvanceSettings settings;
    REQUIRE(settings.Start());
    TexturePreviewTestBench bench;
    REQUIRE(bench.Start());
    ShellSceneRendering& scenes = *bench.scenes;
    CHECK(scenes.Content() == ShellSceneContent::Current);
    AdvanceAssets assets;
    assets.Attach(scenes);
    CHECK(scenes.CanRender());
    scenes.Advance();
    // 시작하지 않은 연결은 준비되지 않았다: 렌더 lane이 새 셰이더를 채택할 빈 프레임을 보낸다.
    CHECK(assets.updates == 1 && scenes.FramesSubmitted() == 1);
    // 프레임 루프에서는 UI 프레임이 그 일을 하므로 보내지 않는다.
    scenes.Frame();
    CHECK(scenes.FramesSubmitted() == 1);
    // 안에서 부른 것은 아무 일도 하지 않는다.
    assets.isNested = true;
    scenes.Advance();
    CHECK(assets.updates == 2);
    assets.content = ShellSceneContent::Outdated;
    CHECK(scenes.Content() == ShellSceneContent::Outdated);

    scenes.AttachConnection(nullptr, nullptr, nullptr);
    CHECK(!scenes.CanRender());
    scenes.Advance();
    CHECK(assets.updates == 2);
    scenes.SetAssetUpdate({}, {});
    CHECK(scenes.Content() == ShellSceneContent::Current);
}

TEST(ShellSceneAdvance_KeepsPicksAndTestFrames) {
    AdvanceSettings settings;
    REQUIRE(settings.Start());
    TexturePreviewTestBench bench;
    REQUIRE(bench.Start());
    ShellSceneRendering& scenes = *bench.scenes;
    render::EditorPickResult picked(bench.assets.allocator);
    Array<uint8> bytes(bench.assets.allocator);
    REQUIRE(render::EncodeEditorPickResult(picked, bytes));
    auto blob = render::RenderBlob::TryCopy(bench.assets.allocator, bytes.View());
    REQUIRE(blob);
    REQUIRE(
        bench.assets.lane.PostReadbackResult(Move(blob.Value()), render::EditorPickReadbackTag));
    auto target = scenes.CreateRenderTarget(AdvanceTargetSide, AdvanceTargetSide);
    REQUIRE(target);
    REQUIRE(scenes.SubmitTestFrame({.target = target.Value()}));

    scenes.Advance();
    scenes.Advance();
    CHECK(scenes.EditorPickResultsDelivered() == 0);
    // 시험 프레임은 아직 기다린다.
    CHECK(scenes.SubmitTestFrame({.target = target.Value()}).Error() == ErrorCode::Busy);
    // 보낸 둘은 셰이더 채택을 위한 빈 프레임이다.
    CHECK(scenes.FramesSubmitted() == 2);

    scenes.Frame();
    CHECK(scenes.FramesSubmitted() == 3);
    CHECK(scenes.EditorPickResultsDelivered() == 1);
    CHECK(scenes.SubmitTestFrame({.target = target.Value()}));
    scenes.RemoveTestScene();
    scenes.Frame();
    CHECK(scenes.EditorPickResultsDelivered() == 1);
    scenes.ReleaseRenderTarget(target.Value());
}

} // namespace shell_scene_advance_tests_file
