#include "AnimationGraphComponentRig.h"

#include <Animation/Composition/CompositionBlendMode.h>
#include <Core/Move.h>
#include <WorldIntegration/Components/VisibilityBasedPoseTick.generated.h>

#include <Base/InitializerList.h>

// 컴포넌트가 재생하는 그래프의 관성, 슬롯의 경고, 할당
// 실패다(Docs/Design/AnimationGraph 15.6, 15.7, 15.8, 15.10절). 관성의 시간은 모두 0.25초다.
namespace rocks::test {
namespace skeletal_mesh_animation_graph_inertia_tests_file {

using namespace graph_component_fixture;
using Option = VisibilityBasedPoseTick;

constexpr float PlayedArm = 60.0f;

struct InertiaRig : GraphRig {
    MutableComposition Inertial(StringView group = "DefaultGroup") noexcept {
        const MutableComposition data = Pose(group, "DefaultSlot", 0.0f, PlayedArm);
        if (data) {
            data->blendIn.mode = CompositionBlendMode::Inertial;
            data->blendOut.mode = CompositionBlendMode::Inertial;
        }

        return data;
    }

    bool StopAll() noexcept {
        return With([](SkeletalMeshComponent& c) noexcept {
            return c.StopAllAnimationCompositions({}).IsOk();
        });
    }

    bool Hide(Option option) noexcept {
        fixture.world->SetDedicatedServer(true);
        return With([&](SkeletalMeshComponent& c) noexcept {
            c.SetVisibilityBasedPoseTick(option);
            return true;
        });
    }
};

// 컴포지션을 한 번도 재생하지 않아도 고르기의 관성이 정한 시간에 끝난다. 받는 곳이 그래프의 노드든
// 컴포넌트든 같다.
TEST(SkeletalMeshGraphInertia_Switch) {
    for (const bool inertializes : {false, true}) {
        InertiaRig rig;
        GraphSpec spec;
        spec.switches = true;
        spec.inertializes = inertializes;
        REQUIRE(rig.ready && rig.UseGraph(spec) && rig.Tick(HalfBlend) && rig.Tick(HalfBlend));
        CHECK(rig.IsArm(CalmArm));
        REQUIRE(rig.Set("Flag", true) && rig.Tick(HalfBlend));
        CHECK(rig.IsArm(Blended(CalmArm, FastestArm)));
        REQUIRE(rig.Tick(HalfBlend));
        CHECK(rig.IsArm(FastestArm));
    }
}

// 필요한 본만 물으면 관성을 뺀 목표 자세이고, 물어도 다음 자세가 바뀌지 않는다.
TEST(SkeletalMeshGraphInertia_Query) {
    for (const bool inertializes : {false, true}) {
        InertiaRig rig;
        GraphSpec spec;
        spec.switches = true;
        spec.inertializes = inertializes;
        REQUIRE(rig.ready && rig.UseGraph(spec) && rig.Tick(HalfBlend) && rig.Set("Flag", true) &&
                rig.Tick(HalfBlend * 0.5));
        CHECK(rig.With([](SkeletalMeshComponent& c) noexcept {
            constexpr uint16 Bones[] = {Arm};
            Transform3f at[1];
            return c.EvaluateAnimationBones(Bones, at).IsOk() &&
                   Near(at[0].translation.x, FastestArm, GraphTolerance);
        }));
        REQUIRE(rig.Tick(HalfBlend * 0.5));
        CHECK(rig.IsArm(Blended(CalmArm, FastestArm)));
    }
}

// 슬롯의 컴포지션도 관성으로 시작하고 끝난다. 갱신하기 전에 다시 평가해도 요청이 남는다.
TEST(SkeletalMeshGraphInertia_Slot) {
    for (const bool inertializes : {false, true}) {
        InertiaRig rig;
        GraphSpec spec;
        spec.inertializes = inertializes;
        REQUIRE(rig.ready && rig.UseGraph(spec) && rig.Apply(Attack, rig.Inertial()) &&
                rig.Tick(HalfBlend) && rig.Tick(HalfBlend));
        REQUIRE(!rig.Play(Attack).IsNull() && rig.With([](SkeletalMeshComponent& c) noexcept {
            c.RefreshBoneTransforms();
            return true;
        }));
        CHECK(rig.IsArm(CalmArm));
        REQUIRE(rig.Tick(HalfBlend));
        CHECK(rig.IsArm(Blended(CalmArm, PlayedArm)));
        REQUIRE(rig.Tick(HalfBlend) && rig.Tick(HalfBlend));
        CHECK(rig.IsArm(PlayedArm));
        REQUIRE(rig.StopAll() && rig.Tick(HalfBlend));
        CHECK(rig.IsArm(Blended(PlayedArm, CalmArm)));
        REQUIRE(rig.Tick(HalfBlend));
        CHECK(rig.IsArm(CalmArm));
    }
}

// 컴포지션을 재생한 프레임에 그래프가 바뀌어도 보이던 pose에서 한 번 잇는다. 즉시 이벤트의 처리기가
// 바꿔도 같다.
TEST(SkeletalMeshGraphInertia_GraphChangesWhileRequested) {
    for (const bool insideHandler : {false, true}) {
        InertiaRig rig;
        REQUIRE(rig.ready && rig.UseGraph() && rig.Tick(HalfBlend) && rig.Tick(HalfBlend));
        const MutableComposition data = rig.Inertial();
        const GraphData other = rig.NewGraph();
        const auto reference = rig.GraphReference(OtherGraphAsset);
        REQUIRE(data && other && rig.AddEvent(data, "combo", 0.0625f, 0.0f, true) &&
                rig.Apply(Attack, data));
        bool changed = false;
        auto act = [&](SkeletalMeshComponent& c, const SkeletalMeshClipEvent&) noexcept {
            if (insideHandler) {
                changed = c.SetAnimationGraph(reference).IsOk() &&
                          c.ApplyLoadedAnimationGraph(OtherGraphAsset, other).IsOk();
            }
        };
        REQUIRE(rig.OnEvent(act) && !rig.Play(Attack).IsNull());
        if (!insideHandler) {
            REQUIRE(rig.UseGraph(other, OtherGraphAsset));
            CHECK(rig.IsArm(CalmArm));
        }

        REQUIRE(rig.Tick(HalfBlend));
        CHECK(changed == insideHandler && rig.Loaded() == other.Get());
        CHECK(rig.IsArm(Blended(CalmArm, PlayedArm)));
        REQUIRE(rig.Tick(HalfBlend));
        CHECK(rig.IsArm(PlayedArm));
        REQUIRE(rig.Tick(HalfBlend));
        CHECK(rig.IsArm(PlayedArm));
    }
}

// 바꾼 뒤 그래프를 갱신하기 전에 다시 평가해도 보이던 pose에서 잇는다. 새 그래프에 관성 노드가
// 있어도 같다.
TEST(SkeletalMeshGraphInertia_GraphChangesBeforeUpdate) {
    const auto pause = [](InertiaRig& rig, bool value) noexcept {
        return rig.With([&](SkeletalMeshComponent& c) noexcept {
            c.SetPauseAnims(value);
            c.RefreshBoneTransforms();
            return true;
        });
    };
    for (const bool inertializes : {false, true}) {
        GraphSpec spec;
        spec.inertializes = inertializes;

        InertiaRig paused;
        REQUIRE(paused.ready && paused.UseGraph(spec) && paused.Tick(HalfBlend) &&
                paused.Tick(HalfBlend) && paused.Apply(Attack, paused.Inertial()) &&
                !paused.Play(Attack).IsNull() &&
                paused.UseGraph(paused.NewGraph(spec), OtherGraphAsset) && pause(paused, true) &&
                paused.Tick(HalfBlend) && paused.Tick(HalfBlend));
        CHECK(paused.IsArm(CalmArm));
        REQUIRE(pause(paused, false) && paused.Tick(HalfBlend));
        CHECK(paused.IsArm(Blended(CalmArm, PlayedArm)));
        REQUIRE(paused.Tick(HalfBlend));
        CHECK(paused.IsArm(PlayedArm));

        // 이동이 먼저 진행한 시간은 관성의 첫 시간이 된다.
        InertiaRig moved;
        REQUIRE(moved.ready && moved.SetMode(RootMotionMode::Everything) && moved.UseGraph(spec) &&
                moved.Tick(HalfBlend) && moved.Tick(HalfBlend) &&
                moved.Apply(Attack, moved.Inertial()));
        (void)moved.Advance(HalfBlend);
        REQUIRE(!moved.Play(Attack).IsNull() &&
                moved.UseGraph(moved.NewGraph(spec), OtherGraphAsset) && moved.Tick(HalfBlend));
        CHECK(moved.IsArm(Blended(CalmArm, PlayedArm)));
        REQUIRE(moved.Tick(HalfBlend));
        CHECK(moved.IsArm(PlayedArm));
    }
}

// 그래프를 로드하기 전이거나 시작하지 못했으면 컴포넌트가 참조 pose에서 잇는다.
TEST(SkeletalMeshGraphInertia_WithoutInstance) {
    for (const bool fails : {false, true}) {
        InertiaRig rig;
        GraphSpec foreign;
        foreign.skeleton = ForeignSkeleton;
        REQUIRE(rig.ready && rig.SetGraph() && rig.Apply(Attack, rig.Inertial()));
        REQUIRE(!fails || rig.ApplyGraphError(rig.NewGraph(foreign)) == ErrorCode::None);
        REQUIRE(!rig.Play(Attack).IsNull() && rig.Tick(HalfBlend));
        CHECK(!rig.IsGraphPlaying() && rig.IsArm(Blended(ReferenceArm, PlayedArm)));
        REQUIRE(rig.Tick(HalfBlend));
        CHECK(rig.IsArm(PlayedArm));
    }
}

// 보이지 않을 때 재생 중에만 갱신하는 설정에서, 컴포지션의 관성은 끝까지 잇고 고르기의 관성만
// 남았으면 멈춘다.
TEST(SkeletalMeshGraphInertia_Hidden) {
    constexpr Option WhenPlaying = Option::OnlyTickAnimationCompositionsAndRefreshBonesWhenPlaying;
    for (const bool inertializes : {false, true}) {
        InertiaRig stopped;
        GraphSpec spec;
        spec.inertializes = inertializes;
        REQUIRE(stopped.ready && stopped.UseGraph(spec) &&
                stopped.Apply(Attack, stopped.Inertial()) && !stopped.Play(Attack).IsNull() &&
                stopped.Tick(0.5) && stopped.Tick(0.5) && stopped.Hide(WhenPlaying));
        CHECK(stopped.IsArm(PlayedArm));
        REQUIRE(stopped.StopAll() && stopped.Tick(HalfBlend));
        CHECK(stopped.IsArm(Blended(PlayedArm, CalmArm)));
        REQUIRE(stopped.Tick(HalfBlend));
        CHECK(stopped.IsArm(CalmArm));

        InertiaRig switched;
        spec.switches = true;
        REQUIRE(switched.ready && switched.UseGraph(spec) && switched.Tick(HalfBlend) &&
                switched.Tick(HalfBlend) && switched.Set("Flag", true) &&
                switched.Tick(HalfBlend) && switched.Hide(WhenPlaying) && switched.Tick(HalfBlend));
        CHECK(switched.IsArm(Blended(CalmArm, FastestArm)));
    }
}

// 그래프에 있는 슬롯은 slotLayers에 없어도 알리지 않는다. 그래프에 없는 슬롯은 그래프마다 한 번
// 알린다. 그래프를 재생하지 않으면 slotLayers를 본다.
TEST(SkeletalMeshGraphSlot_Warnings) {
    GraphLogCapture capture;
    InertiaRig rig;
    REQUIRE(capture.ready && rig.ready && rig.SetLayers({{"UpperBody", "arm"}}) && rig.UseGraph() &&
            rig.Apply(Attack, rig.Pose("DefaultGroup", "DefaultSlot", 0.0f, PlayedArm)) &&
            rig.Apply(Wave, rig.Pose("Face", "Mouth", 0.0f, PlayedArm)));
    REQUIRE(!rig.Play(Attack).IsNull());
    CHECK(capture.Pumped().noSlotNode == 0 && capture.Pumped().noSlotLayer == 0);
    REQUIRE(!rig.Play(Wave).IsNull() && !rig.Play(Wave).IsNull());
    CHECK(capture.Pumped().noSlotNode == 1);
    // 도는 재생을 새 그래프에서 다시 본다.
    REQUIRE(rig.UseGraph(rig.NewGraph(), OtherGraphAsset));
    CHECK(capture.Pumped().noSlotNode == 2 && capture.Pumped().noSlotLayer == 0);
    REQUIRE(rig.SetGraph(AssetId{}) && !rig.Play(Wave).IsNull());
    CHECK(capture.Pumped().noSlotNode == 2 && capture.Pumped().noSlotLayer == 1);
}

// 시작하다 할당에 실패하면 재생하지 않고, 자료를 다시 넣으면 재생한다.
TEST(SkeletalMeshGraphMemory_Start) {
    constexpr uint64 MaxAttempts = 1024;
    bool finished = false;
    uint32 failed = 0;
    for (uint64 attempt = 1; attempt <= MaxAttempts && !finished; ++attempt) {
        InertiaRig rig;
        GraphSpec spec;
        spec.switches = true;
        spec.withEvents = true;
        REQUIRE(rig.ready && rig.SetGraph());
        const GraphData graph = rig.NewGraph(spec);
        REQUIRE(graph);
        NFailAllocator& allocator = rig.fixture.worldAllocator;
        allocator.FailOnAttempt(attempt);
        const ErrorCode error = rig.ApplyGraphError(graph);
        finished = allocator.Attempts() < attempt;
        allocator.DisableFailure();
        CHECK(error == ErrorCode::None || error == ErrorCode::OutOfMemory);
        CHECK(!finished || (rig.IsGraphPlaying() && rig.IsArm(CalmArm)));
        failed += rig.IsGraphPlaying() ? 0 : 1;
        REQUIRE(rig.IsGraphPlaying() || rig.ApplyGraphError(rig.NewGraph(spec)) == ErrorCode::None);
        REQUIRE(rig.Tick(HalfBlend));
        CHECK(rig.IsGraphPlaying() && rig.IsArm(CalmArm));
    }

    CHECK(finished && failed > 0);
}

// 한 프레임의 할당이 실패해도 그래프는 남고 다음 프레임에 이어진다. 같은 이벤트가 두 번 나오지
// 않는다.
TEST(SkeletalMeshGraphMemory_Tick) {
    constexpr uint64 MaxAttempts = 1024;
    bool finished = false;
    for (uint64 attempt = 1; attempt <= MaxAttempts && !finished; ++attempt) {
        InertiaRig rig;
        GraphSpec spec;
        spec.withEvents = true;
        REQUIRE(rig.ready && rig.UseGraph(spec) && rig.Apply(Attack, rig.Inertial()) &&
                rig.Tick(0.1875) && rig.Set("Speed", 0.5f) && !rig.Play(Attack).IsNull());
        NFailAllocator& allocator = rig.fixture.worldAllocator;
        allocator.FailOnAttempt(attempt);
        const bool ticked = rig.Tick(HalfBlend);
        finished = allocator.Attempts() < attempt;
        allocator.DisableFailure();
        REQUIRE(ticked);
        CHECK(rig.IsGraphPlaying() && rig.HasFloat("Speed", 0.5f));
        CHECK(!finished || rig.IsArm(Blended(CalmArm, PlayedArm)));
        REQUIRE(rig.Tick(HalfBlend) && rig.Tick(HalfBlend) && rig.Tick(HalfBlend));
        CHECK(rig.IsArm(PlayedArm) && rig.CountOf(Phase::Triggered, "step") <= 1);
        REQUIRE(rig.StopAll() && rig.Tick(HalfBlend) && rig.Tick(HalfBlend));
        CHECK(rig.IsArm((CalmArm + FastestArm) * 0.5f));
    }

    CHECK(finished);
}

} // namespace skeletal_mesh_animation_graph_inertia_tests_file
} // namespace rocks::test
