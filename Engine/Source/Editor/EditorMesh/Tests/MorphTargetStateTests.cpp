#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MorphTargetTestSupport.h"

#include <Core/Math/MathUtility.h>
#include <EditorMesh/MeshEditorIds.h>
#include <TestSupport/Test.h>
#include <ToolElements/Docking/DockManager.h>

// Morph Target Previewer의 상태와, 창의 미리보기에 가중치를 쓰는 시험이다(Docs/Design/MeshEditor
// 17.10절 MX9f1 2·4·5).
namespace morph_target_state_tests_file {

using namespace morph_target_test;
using editor::MeshEditorKind;
using editor::MeshEditorWindow;
using mesh_preview_test::GiveSkinnedMesh;
using mesh_preview_test::PreviewConfig;
using mesh_preview_test::PreviewWindow;
using mesh_preview_test::PreviewWorlds;

namespace {

// 문서에 이은 상태다.
struct StateBench {
    StateBench() noexcept : state(morphs.assets.scene.allocator) {
        ready =
            settings.ready && morphs.ready &&
            state.OnTargetsChanged().TryAddLambda([this]() noexcept { ++targetChanges; }).IsOk() &&
            state.OnWeightsChanged().TryAddLambda([this]() noexcept { ++weightChanges; }).IsOk() &&
            state.Start({.document = morphs.assets.scene.bodyDoc, .mesh = morphs.assets.scene.body})
                .IsOk();
    }

    bool Is(usize index, StringView name, uint32 lods, bool drawn,
            Optional<uint32> vertices = {}) noexcept {
        if (index >= state.Targets().Size()) {
            return false;
        }

        const MorphTargetInfo& info = state.Targets()[index];
        return info.entry.name == morphs.Of(name) && info.entry.lods == lods &&
               info.drawn == drawn && info.vertices == vertices;
    }

    MorphSettings settings;
    MorphScene morphs;
    MorphTargetState state;
    uint32 targetChanges = 0;
    uint32 weightChanges = 0;
    bool ready = false;
};

// 미리보기 World의 스킨 메시 컴포넌트에 fn을 부른다.
template <class Fn>
bool WithComponent(World& world, Fn&& fn) noexcept {
    uint32 found = 0;
    world.ForEachActor([&](ObjectHandle actor) noexcept {
        auto component =
            world.With<SkeletalMeshActor>(actor, [](SkeletalMeshActor& value) noexcept {
                return value.SkeletalMeshComponentHandle();
            });
        if (component && world.With<SkeletalMeshComponent>(component.Value(), fn).IsOk()) {
            ++found;
        }
    });
    return found == 1;
}

} // namespace

// 문서의 morph와 화면의 메시에서 읽은 값을 잇는다. 화면의 이름은 다른 pool의 것이다.
TEST(MorphTargetState_JoinsDocumentAndDrawnMesh) {
    StateBench bench;
    REQUIRE(bench.ready && bench.state.Targets().Size() == 3u);
    CHECK(bench.Is(0, "Blink", 0b011u, false) && bench.Is(1, "Smile", 0b001u, false) &&
          bench.Is(2, "Frown", 0b010u, false));

    constexpr DrawnMorph first[] = {{"blink", 120}, {"Other", 3}};
    constexpr DrawnMorph second[] = {{"Blink", 40}, {"Frown", 9}};
    auto mesh = bench.morphs.Load(first, second, 1);
    REQUIRE(mesh);
    const uint32 changes = bench.targetChanges;
    bench.state.ShowMesh(*mesh);
    CHECK(bench.targetChanges == changes + 1u);
    // 정점 수는 LOD 0의 값이고, LOD 0에 없으면 빈 값이다. 문서에 없는 것은 목록에 없다.
    REQUIRE(bench.state.Targets().Size() == 3u);
    CHECK(bench.Is(0, "Blink", 0b011u, true, 120u) && bench.Is(1, "Smile", 0b001u, false) &&
          bench.Is(2, "Frown", 0b010u, true));
    // 같은 메시면 알리지 않는다.
    bench.state.ShowMesh(*mesh);
    CHECK(bench.targetChanges == changes + 1u);

    String text(bench.morphs.assets.scene.allocator);
    REQUIRE(bench.state.AppendName(bench.state.Targets()[1].entry.name, text));
    CHECK(text.View() == StringView("Smile"));
    CHECK(bench.state
              .Start({.document = bench.morphs.assets.scene.bodyDoc,
                      .mesh = bench.morphs.assets.scene.body})
              .Error() == ErrorCode::AlreadyExists);
    bench.state.Release();
    CHECK(bench.state.Targets().Size() == 3u);
    CHECK(bench.state.AppendName(bench.morphs.Of("Smile"), text).Error() == ErrorCode::NotReady);
}

// 가중치는 상한 안으로 자르고, Auto는 지금 값을 덮어쓰거나 되돌린다. 문서에 없는 이름은 건너뛴다.
TEST(MorphTargetState_Weights) {
    StateBench bench;
    REQUIRE(bench.ready);
    MorphTargetState& state = bench.state;
    const Name smile = bench.morphs.Of("Smile");
    const Name blink = bench.morphs.Of("Blink");
    const Name both[] = {smile, blink};
    const Name missing = bench.morphs.Of("Missing");
    const float limit = MorphTargetState::MaxWeight();
    REQUIRE(limit > 1.0f);

    state.SetWeight(Span<const Name>(&smile, 1), limit * 2.0f);
    CHECK(state.Weight(smile) == Optional<float>(limit) && bench.weightChanges == 1u);
    state.SetWeight(Span<const Name>(&smile, 1), -limit * 2.0f);
    CHECK(state.Weight(smile) == Optional<float>(-limit) && bench.weightChanges == 2u);
    state.SetWeight(Span<const Name>(&missing, 1), 1.0f);
    CHECK(!state.Weight(missing).HasValue() && bench.weightChanges == 2u);

    // 이미 덮어쓴 값은 그대로 두고 Auto인 것만 0으로 덮어쓴다.
    state.SetAutomatic(both, false);
    CHECK(state.Weight(smile) == Optional<float>(-limit) &&
          state.Weight(blink) == Optional<float>(0.0f) && bench.weightChanges == 3u);
    state.SetAutomatic(Span<const Name>(&smile, 1), true);
    CHECK(!state.Weight(smile).HasValue() && state.Weight(blink).HasValue() &&
          bench.weightChanges == 4u);
    state.ClearWeights();
    CHECK(!state.Weight(blink).HasValue() && bench.weightChanges == 5u);
    state.ClearWeights();
    state.SetAutomatic(both, true);
    CHECK(bench.weightChanges == 5u);
}

// 지운 morph의 가중치는 버린다. 실행 취소로 돌아와도 Auto다.
TEST(MorphTargetState_DropsLostWeights) {
    StateBench bench;
    REQUIRE(bench.ready);
    const Name smile = bench.morphs.Of("Smile");
    const Name both[] = {smile, bench.morphs.Of("Blink")};
    bench.state.SetWeight(both, 0.5f);
    REQUIRE(bench.weightChanges == 1u);
    REQUIRE(bench.morphs.Delete("Morph-Smile"));
    CHECK(bench.state.Targets().Size() == 2u && bench.state.Find(smile) == nullptr);
    CHECK(!bench.state.Weight(smile).HasValue() && bench.weightChanges == 2u &&
          bench.state.Weight(both[1]) == Optional<float>(0.5f));
    REQUIRE(bench.morphs.assets.Undo());
    CHECK(bench.state.Targets().Size() == 3u && bench.Is(1, "Smile", 0b001u, false));
    CHECK(!bench.state.Weight(smile).HasValue());
}

// 멈춘 미리보기 World에도 가중치가 닿고, 메시가 바뀌면 다시 쓴다. 탭은 Skeleton Tree의 뒤에 있고,
// 닫으면 모두 Auto로 돌아간다. 정적 메시 창에는 없다.
TEST(MorphTargetWindow_WritesThePreview) {
    MorphScene morphs;
    REQUIRE(morphs.ready);
    PreviewWorlds worlds;
    REQUIRE(worlds.registered);
    PreviewConfig settings(worlds);
    REQUIRE(settings.ready);
    Scene& scene = morphs.assets.scene;
    {
        PreviewWindow still(scene, MeshEditorKind::Static, &worlds);
        REQUIRE(still.window != nullptr);
        CHECK(still.window->Morphs() == nullptr &&
              !still.window->Docks()->IsOpen(editor::SkeletalMeshEditorMorphTargetsTab));
    }

    PreviewWindow bench(scene, MeshEditorKind::Skeletal, &worlds);
    REQUIRE(bench.window != nullptr && bench.window->Morphs() != nullptr);
    ui::DockManager& docks = *bench.window->Docks();
    CHECK(docks.IsOpen(editor::SkeletalMeshEditorMorphTargetsTab) &&
          !docks.IsActive(editor::SkeletalMeshEditorMorphTargetsTab) &&
          docks.IsActive(editor::SkeletalMeshEditorSkeletonTreeTab));

    MorphTargetState& state = *bench.window->Morphs()->State();
    const Name smile = morphs.Of("Smile");
    constexpr DrawnMorph drawn[] = {{"Blink", 120}, {"Smile", 7}};
    World& world = *worlds.last;
    REQUIRE(
        GiveSkinnedMesh(world, SharedPtr<const SkinnedMeshShared>(morphs.Load(drawn, drawn, 1))));
    worlds.Frame();
    REQUIRE(state.Find(smile) != nullptr && state.Find(smile)->drawn);
    const auto weightOfSmile = [&]() noexcept {
        float shown = -100.0f;
        CHECK(WithComponent(world, [&](SkeletalMeshComponent& value) noexcept {
            const Span<const float> weights = value.MorphWeights();
            shown = weights.Size() == 2u ? weights[1] : shown;
        }));
        return shown;
    };
    const auto overrides = [&]() noexcept {
        usize count = 100;
        CHECK(WithComponent(world, [&](SkeletalMeshComponent& value) noexcept {
            count = value.NumMorphTargetOverrides();
        }));
        return count;
    };

    state.SetWeight(Span<const Name>(&smile, 1), 0.75f);
    worlds.Frame();
    CHECK(overrides() == 1u && weightOfSmile() == 0.75f);
    // 0도 덮어쓴 값이다.
    state.SetWeight(Span<const Name>(&smile, 1), 0.0f);
    worlds.Frame();
    CHECK(overrides() == 1u && weightOfSmile() == 0.0f);
    state.SetWeight(Span<const Name>(&smile, 1), 0.5f);
    worlds.Frame();
    // 다시 쿠킹한 메시다.
    REQUIRE(
        GiveSkinnedMesh(world, SharedPtr<const SkinnedMeshShared>(morphs.Load(drawn, drawn, 2))));
    worlds.Frame();
    CHECK(overrides() == 1u && weightOfSmile() == 0.5f);

    REQUIRE(docks.CloseTab(editor::SkeletalMeshEditorMorphTargetsTab));
    worlds.Frame();
    CHECK(!state.Weight(smile).HasValue() && overrides() == 0u && weightOfSmile() == 0.0f);
    // 닫은 채로 쓰면 그대로 남는다. 닫는 순간에만 지운다.
    REQUIRE(docks.OpenTab(editor::SkeletalMeshEditorMorphTargetsTab));
    worlds.Frame();
    state.SetWeight(Span<const Name>(&smile, 1), 0.25f);
    worlds.Frame();
    CHECK(weightOfSmile() == 0.25f);
}

} // namespace morph_target_state_tests_file

#endif
