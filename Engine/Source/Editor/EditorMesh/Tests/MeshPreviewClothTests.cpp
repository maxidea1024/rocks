#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../../../Runtime/WorldIntegration/Tests/SkinnedMeshTestSupport.h"
#include "../Private/Clothing/ClothingState.h"
#include "../Private/Clothing/ClothingTab.h"
#include "../Private/Clothing/Paint/ClothPaintViewportTool.h"
#include "../Private/MeshEditorWindow.h"
#include "../Private/Preview/MeshPreview.h"
#include "MeshClothTestSupport.h"
#include "MeshPreviewSectionTestSupport.h"

#include <EditorViewport/EditorPreviewScene.h>
#include <EditorViewport/EditorViewportView.h>

#include <Cloth/ClothSimResult.h>
#include <Core/Optional.h>
#include <UiCore/KeyEvent.h>
#include <WorldIntegration/Components/ClothSimulationUpdate.h>

// 스킨 메시 미리보기의 천 시험이다(Docs/Design/MeshEditor 15.5절 MX7d): Realtime과 화면에 있음을
// 따라 움직임, 칠하는 동안 멈춤과 H, 다시 돌 때 기준 자세에서 시작, 정적 메시는 돌지 않음.
namespace mesh_preview_cloth_tests_file {

using namespace rocks;
using namespace mesh_details_test;
using namespace mesh_preview_section_test;
using rocks::test::skinned_mesh_component_tests_file::SkinnedAssets;

namespace {

constexpr double ClothFrame = 1.0 / 60.0;
// 천이 눈에 띄게(1 cm 넘게) 처지는 프레임 수와, 멈춤을 보는 프레임 수다.
constexpr uint32 ClothFallFrames = 10;
constexpr uint32 ClothHeldFrames = 3;
constexpr float ClothFallen = -1.0f;
// 천을 다시 만든 프레임과 첫 천 진행 프레임이다.
constexpr uint32 ClothRestartFrames = 2;
// 메시 LOD 둘 모두에 천이 있다(시험 메시는 LOD 1을 그린다).
constexpr uint32 ClothLods = 2;
constexpr uint32 ClothLodMask = 3;
// 시험 천의 자유 정점이다. 기준 자세의 높이는 0이다(SkinnedAssets::AddTestCloth).
constexpr usize ClothFreeVertex = 3;

// 천이 움직이는 스킨 메시 창이다. 소멸 순서: 창 → 메시 사본의 재료 → 설정 → World 서비스.
struct ClothBench {
    ClothBench(Scene& scene, PreviewWorlds& owner, SkinnedAssets& assets) noexcept
        : worlds(owner), section(scene, MeshEditorKind::Skeletal, owner) {
        if (!section.ready) {
            return;
        }

        const SharedPtr<const SkinnedMeshShared> shared =
            assets.ReadWithLods(owner.allocator, ClothLods, 0, {}, false, ClothLodMask);
        World& world = GetWorld();
        world.ForEachActor([&](ObjectHandle actor) noexcept {
            auto found =
                world.With<SkeletalMeshActor>(actor, [](SkeletalMeshActor& value) noexcept {
                    return value.SkeletalMeshComponentHandle();
                });
            if (found) {
                component = found.Value();
            }
        });
        auto applied = world.With<SkeletalMeshComponent>(
            component, [&](SkeletalMeshComponent& value) noexcept {
                return value.ApplyLoadedSkinnedMesh(value.GetSkinnedAsset().asset, shared);
            });
        // 처음 값은 원격 접속이면 꺼짐이다.
        section.Viewport().View().SetRealtime(true);
        ready = shared && applied && world.GetPhysicsScene() != nullptr;
    }

    MeshEditorWindow& Window() noexcept {
        return *section.window->window;
    }

    World& GetWorld() noexcept {
        return Window().Preview()->Scene()->GetWorld();
    }

    void Run(uint32 frames) noexcept {
        for (uint32 frame = 0; frame < frames; ++frame) {
            worlds.Frame(ClothFrame);
        }
    }

    // 그릴 자유 정점의 높이다(cm). 스킨 자세로 그리면(천이 멈췄거나, 천을 다시 만들고 아직
    // 진행하지 않았으면) 빈 값이다.
    Optional<float> Height() noexcept {
        ClothSimulationUpdate update(worlds.allocator);
        CHECK(GetWorld().With<SkeletalMeshComponent>(
            component, [&](SkeletalMeshComponent& value) noexcept {
                return value.GetUpdateClothSimulationData(update);
            }));
        if (update.results.IsEmpty() || update.results[0].positions.Size() <= ClothFreeVertex) {
            return Optional<float>();
        }

        return Optional<float>(update.results[0].positions[ClothFreeVertex].z);
    }

    bool HasFallen() noexcept {
        const Optional<float> height = Height();
        return height.HasValue() && height.Value() < ClothFallen;
    }

    // 다시 도는 천이 기준 자세 가까이에서 시작했는지다(앞서 처진 자세를 잇지 않는다).
    bool RestartsFromRest() noexcept {
        Run(ClothRestartFrames);
        const Optional<float> height = Height();
        return height.HasValue() && height.Value() > ClothFallen;
    }

    bool HoldKey(bool down) noexcept {
        return Window().PaintTool()->OnKey({.input = down
                                                         ? input::InputEvent::KeyDown(input::Key::H)
                                                         : input::InputEvent::KeyUp(input::Key::H),
                                            .chord = {.key = input::Key::H}});
    }

    PreviewWorlds& worlds;
    SectionBench section;
    ObjectHandle component;
    bool ready = false;
};

} // namespace

// 천은 Realtime이고 화면에 있는 동안 움직인다. 멈춘 동안은 마지막 모습이고, 다시 켜면 거기서
// 이어진다.
TEST(MeshPreview_ClothFollowsRealtime) {
    Scene scene;
    REQUIRE(scene.ready);
    PreviewWorlds worlds;
    worlds.physics = true;
    REQUIRE(worlds.registered);
    PreviewConfig settings(worlds);
    REQUIRE(settings.ready);
    SkinnedAssets assets(worlds);
    REQUIRE(assets.ready);
    ClothBench bench(scene, worlds, assets);
    REQUIRE(bench.ready);
    CHECK(!bench.Height().HasValue());
    bench.Run(ClothFallFrames);
    CHECK(bench.GetWorld().State() == WorldState::Playing);
    REQUIRE(bench.HasFallen());

    // 바뀐 Realtime은 다음 프레임부터다.
    editor::EditorViewportView& view = bench.section.Viewport().View();
    view.SetRealtime(false);
    bench.Run(1);
    const Optional<float> held = bench.Height();
    REQUIRE(held.HasValue());
    bench.Run(ClothHeldFrames);
    CHECK(bench.Height().HasValue() && bench.Height().Value() == held.Value());

    view.SetRealtime(true);
    bench.Run(ClothHeldFrames);
    const Optional<float> moved = bench.Height();
    REQUIRE(moved.HasValue());
    CHECK(moved.Value() != held.Value() && moved.Value() < ClothFallen);

    // 창에서 빠지면 멈춘다.
    bench.section.app.SetRoot({});
    bench.Run(1);
    CHECK(!bench.Window().Preview()->Scene()->IsTicking());
    const Optional<float> hidden = bench.Height();
    REQUIRE(hidden.HasValue());
    bench.Run(ClothHeldFrames);
    CHECK(bench.Height().HasValue() && bench.Height().Value() == hidden.Value());
}

// 칠하기를 켜면 마스크를 고르지 않아도 천을 멈추고 스킨 자세로 그린다. H를 누르는 동안과 칠하기를
// 끈 뒤에는 기준 자세에서 다시 움직인다.
TEST(MeshPreview_ClothStopsWhilePainting) {
    Scene scene;
    REQUIRE(scene.ready);
    REQUIRE(mesh_cloth_test::AddCloths(scene, true));
    PreviewWorlds worlds;
    worlds.physics = true;
    REQUIRE(worlds.registered);
    PreviewConfig settings(worlds);
    REQUIRE(settings.ready);
    SkinnedAssets assets(worlds);
    REQUIRE(assets.ready);
    ClothBench bench(scene, worlds, assets);
    REQUIRE(bench.ready);
    MeshEditorWindow& window = bench.Window();
    bench.Run(ClothFallFrames);
    CHECK(bench.HasFallen());

    window.SetClothPaintActive(true);
    REQUIRE(window.Clothing()->State() != nullptr);
    bench.Run(1);
    CHECK(!bench.Height().HasValue());
    window.Clothing()->State()->SelectCloth(0);
    bench.Run(1);
    CHECK(!bench.Height().HasValue());

    CHECK(bench.HoldKey(true));
    CHECK(bench.RestartsFromRest());
    bench.Run(ClothFallFrames);
    CHECK(bench.HasFallen());
    CHECK(bench.HoldKey(false));
    bench.Run(1);
    CHECK(!bench.Height().HasValue());

    CHECK(bench.HoldKey(true));
    bench.Run(ClothFallFrames);
    CHECK(bench.HasFallen());
    window.PaintTool()->OnViewFocusLost();
    bench.Run(1);
    CHECK(!bench.Height().HasValue());

    // 둘째 천에는 마스크가 없다.
    window.Clothing()->State()->SelectCloth(1);
    bench.Run(1);
    CHECK(!bench.Height().HasValue());

    window.SetClothPaintActive(false);
    CHECK(bench.RestartsFromRest());
    bench.Run(ClothFallFrames);
    CHECK(bench.HasFallen());
}

// 정적 메시 미리보기의 World는 시작하지 않는다.
TEST(MeshPreview_StaticWorldDoesNotTick) {
    Scene scene;
    REQUIRE(scene.ready);
    PreviewWorlds worlds;
    REQUIRE(worlds.registered);
    PreviewConfig settings(worlds);
    REQUIRE(settings.ready);
    SectionBench bench(scene, MeshEditorKind::Static, worlds);
    REQUIRE(bench.ready);
    worlds.Frame(ClothFrame);
    worlds.Frame(ClothFrame);
    const editor::EditorPreviewScene& preview = *bench.window->window->Preview()->Scene();
    CHECK(!preview.IsTicking() && preview.GetWorld().State() == WorldState::Initialized);
}

} // namespace mesh_preview_cloth_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
