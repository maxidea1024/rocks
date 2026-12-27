// 렌더 장면으로 grass map을 그리는 쪽의 시험이다(Docs/Design/Terrain 6.8.2절 "그리는 쪽"): 번호와
// 결과의 짝, 보내지 않은 component, 다시 보내기를 기다리는 component, 옛 머티리얼, 취소, 연결 끊김.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Core/Error.h>
#include <Terrain/Components/TerrainComponent.generated.h>
#include <Terrain/Components/TerrainComponent.h>
#include <TerrainEditor/TerrainEditorMerge.h>
#include <TestSupport/Test.h>
#include <World/World.h>

#include "../../../Runtime/Terrain/Tests/TerrainRenderSendTestSupport.h"
#include "../Private/Grass/TerrainGrassSceneDriver.h"
#include "../Private/Grass/TerrainSceneGrassRenderer.h"
#include "TerrainEditorTestSupport.h"

namespace rocks::test::terrain_editor::scene_grass_renderer_tests_file {

using terrain_render_send::SendFakeScene;
using terrain_render_send::SendStep;

namespace {

constexpr uint32 AskedWeights = 3;

// 답을 정해 둔 장면이다. Advance마다 기다리는 요청을 끝낸다.
class FakeSceneDriver final : public TerrainGrassSceneDriver {
public:
    explicit FakeSceneDriver(SendFakeScene& scene) noexcept : scene_(scene) {
    }

    bool CanRender() const noexcept override {
        return canRender;
    }

    uint64 LoadingCount() const noexcept override {
        return loadingCount;
    }

    bool IsContentCurrent() const noexcept override {
        return isCurrent;
    }

    void Advance() noexcept override {
        ++advances;
        scene_.FinishGrassMaps();
    }

    bool canRender = true;
    uint64 loadingCount = 0;
    bool isCurrent = true;
    uint32 advances = 0;

private:
    SendFakeScene& scene_;
};

// 콘솔 설정을 등록한 문맥이다(EditorScene보다 먼저 만든다).
struct GrassRendererSettings {
    GrassRendererSettings() noexcept : fixture(test::config::DevelopmentRules()) {
        config::ConfigContext& context = fixture.Context();
        ready = terrain::RegisterTerrainConsoleSettings(context).IsOk() && context.Sync().IsOk() &&
                context.CompleteStartup().IsOk();
    }

    test::config::ConfigFixture fixture;
    bool ready = false;
};

// 주인과 region의 component가 가짜 렌더 장면에 있는 지형이다.
struct GrassRendererRig {
    GrassRendererRig() noexcept : editor(OpsLayerCount, false, true, &settings.fixture.Context()) {
        ready = settings.ready && editor.ready && GetWorld().SetRenderTerrainScene(&scene).IsOk();
        scene.Connect();
        TerrainEditorMerge merge(GetWorld(), editor.History(), paint, TerrainTestCollision(),
                                 TerrainTestSplineModulation(), TerrainTestSplineMeshes());
        ready = ready && merge.Attach().IsOk();
        merge.Tick();
        ready = ready && GetWorld().Tick(SendStep).IsOk() && scene.componentCount == 2;
    }

    World& GetWorld() noexcept {
        return editor.GetWorld();
    }

    ObjectHandle Owner() const noexcept {
        return editor.scene.component;
    }

    Result<uint64> Begin(ObjectHandle component) noexcept {
        return renderer.Begin(GetWorld(), {.component = component,
                                           .weightCount = AskedWeights,
                                           .readsPhysicalMaterial = component != Owner()});
    }

    // 결과가 하나뿐이고 ticket의 것이면 그 오류다. 아니면 Unsupported다.
    ErrorCode TakeOnly(uint64 ticket) noexcept {
        TerrainGrassMapResult extra;
        if (!renderer.Take(GetWorld(), result) || result.ticket != ticket) {
            return ErrorCode::Unsupported;
        }

        return renderer.Take(GetWorld(), extra) ? ErrorCode::Unsupported : result.error;
    }

    bool SetVisible(bool isVisible) noexcept {
        return GetWorld()
            .With<TerrainComponent>(Owner(),
                                    [isVisible](TerrainComponent& value) noexcept {
                                        return value.SetVisibility(isVisible);
                                    })
            .IsOk();
    }

    SendFakeScene scene;
    GrassRendererSettings settings;
    EditorScene editor;
    OpsNoPaintLayers paint;
    FakeSceneDriver driver{scene};
    TerrainSceneGrassRenderer renderer{driver};
    TerrainGrassMapResult result;
    bool ready = false;
};

} // namespace

TEST(TerrainEditor_SceneGrassMatchesTickets) {
    GrassRendererRig rig;
    REQUIRE(rig.ready);
    REQUIRE(rig.renderer.IsAvailable(rig.GetWorld()));
    auto first = rig.Begin(rig.Owner());
    auto second = rig.Begin(rig.editor.scene.regionComponent);
    REQUIRE(first && second);
    CHECK(first.Value() != 0 && second.Value() != 0 && first.Value() != second.Value());
    REQUIRE(rig.scene.grassRequests.Size() == 2);
    CHECK(rig.scene.grassRequests[0].wanted.weightCount == AskedWeights);
    CHECK(!rig.scene.grassRequests[0].wanted.readsPhysicalMaterial);
    CHECK(rig.scene.grassRequests[1].wanted.readsPhysicalMaterial);
    CHECK(!(rig.scene.grassRequests[0].component == rig.scene.grassRequests[1].component));
    CHECK(!rig.renderer.Take(rig.GetWorld(), rig.result));

    const uint32 secondRequest = rig.scene.grassRequests[1].number;
    rig.renderer.Cancel(first.Value());
    CHECK(rig.scene.grassCancels == 1 && rig.scene.grassRequests.Size() == 1);
    rig.renderer.Wait(rig.GetWorld());
    CHECK(rig.driver.advances == 1);
    CHECK(rig.TakeOnly(second.Value()) == ErrorCode::None);
    REQUIRE(rig.result.heights.Size() == 1 && rig.result.weights.Size() == AskedWeights);
    CHECK(rig.result.heights[0] == secondRequest);
    REQUIRE(rig.result.physicalMaterials.Size() == 1);
    CHECK(rig.result.physicalMaterials[0] == secondRequest);

    // 요청이 없으면 장면을 돌리지 않는다. 모르는 번호는 무시한다.
    rig.renderer.Wait(rig.GetWorld());
    rig.renderer.Cancel(second.Value());
    CHECK(rig.driver.advances == 1 && rig.scene.grassCancels == 1);
}

// 숨긴 component는 NotFound다. 다시 보내기를 기다리는 동안은 요청을 넣지 않고 NotReady다.
TEST(TerrainEditor_SceneGrassFollowsSentState) {
    GrassRendererRig rig;
    REQUIRE(rig.ready);
    REQUIRE(rig.SetVisible(false));
    auto hiding = rig.Begin(rig.Owner());
    REQUIRE(hiding);
    CHECK(rig.scene.grassRequests.IsEmpty());
    CHECK(rig.TakeOnly(hiding.Value()) == ErrorCode::NotReady);

    // Wait가 미룬 변경을 처리한다. 이미 끝난 요청뿐이어도 그렇다.
    auto waiting = rig.Begin(rig.Owner());
    REQUIRE(waiting);
    rig.renderer.Wait(rig.GetWorld());
    CHECK(rig.driver.advances == 1);
    CHECK(rig.TakeOnly(waiting.Value()) == ErrorCode::NotReady);
    CHECK(rig.Begin(rig.Owner()).Error() == ErrorCode::NotFound);

    REQUIRE(rig.SetVisible(true));
    rig.scene.failGrassMap = ErrorCode::StaleHandle;
    REQUIRE(rig.GetWorld().UpdateEditorFrame(0.0));
    CHECK(rig.Begin(rig.Owner()).Error() == ErrorCode::DependencyFailed);
    rig.scene.failGrassMap = ErrorCode::None;
    auto shown = rig.Begin(rig.Owner());
    REQUIRE(shown);
    rig.renderer.Wait(rig.GetWorld());
    CHECK(rig.TakeOnly(shown.Value()) == ErrorCode::None);
}

// 장면이 옛 머티리얼을 보이는 동안은 그리지 않는다. 연결이 바뀌면 앞의 요청은 NotReady로 끝난다.
TEST(TerrainEditor_SceneGrassNeedsCurrentScene) {
    GrassRendererRig rig;
    REQUIRE(rig.ready);
    rig.driver.loadingCount = 2;
    CHECK(rig.renderer.LoadingCount(rig.GetWorld()) == 2);
    rig.driver.isCurrent = false;
    // 읽는 중이면 기다리면 된다. 읽는 것도 없이 뒤처졌으면 지금은 그릴 수 없다.
    CHECK(!rig.renderer.IsPostponed(rig.GetWorld()));
    rig.driver.loadingCount = 0;
    CHECK(rig.renderer.IsPostponed(rig.GetWorld()));
    auto old = rig.Begin(rig.Owner());
    REQUIRE(old);
    CHECK(rig.scene.grassRequests.IsEmpty() && rig.TakeOnly(old.Value()) == ErrorCode::NotReady);

    rig.driver.isCurrent = true;
    CHECK(!rig.renderer.IsPostponed(rig.GetWorld()));
    auto cut = rig.Begin(rig.Owner());
    REQUIRE(cut);
    rig.scene.Connect();
    CHECK(rig.TakeOnly(cut.Value()) == ErrorCode::NotReady);
    // 새 연결에는 아직 보내지 않았다.
    CHECK(rig.Begin(rig.Owner()).Error() == ErrorCode::NotFound);

    rig.scene.Disconnect();
    CHECK(!rig.renderer.IsAvailable(rig.GetWorld()));
    CHECK(rig.Begin(rig.Owner()).Error() == ErrorCode::NotFound);
    rig.scene.Connect();
    rig.driver.canRender = false;
    CHECK(!rig.renderer.IsAvailable(rig.GetWorld()));
}

} // namespace rocks::test::terrain_editor::scene_grass_renderer_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
