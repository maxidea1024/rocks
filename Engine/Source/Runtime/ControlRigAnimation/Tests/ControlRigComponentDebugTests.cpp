#include "ControlRigComponentScene.h"

#include "../../WorldIntegration/Tests/SkinnedMeshTestSupport.h"
#include "../Private/ControlRigAnimationSettings.h"

#include <Base/Compiler.h>
#include <Core/Math/Color.h>
#include <Core/Text/StringBuilder.h>
#include <World/Debug/DebugDrawView.h>
#include <World/Debug/DebugTextBatch.h>
#include <World/Debug/LineBatcher.h>

// ControlRigComponent의 디버그 표시다(Docs/Design/ControlRig 11.9, 12.3절).
#if ROCKS_DEBUG_DRAWING

namespace rocks::test {
namespace control_rig_component_debug_tests_file {

using namespace control_rig_component_fixture;
using SettingsFixture = skinned_mesh_component_tests_file::SettingsFixture;

constexpr int32 Draw = 1;
constexpr int32 DrawConstruction = 2;

// 풀 때마다 컴포넌트 기준의 (0, 0, 10)까지 선 하나와 점 하나를 그리고 글을 적는다. 만들 때에는 점
// 하나를 그린다.
struct DrawScene : ComponentScene {
    DrawScene() noexcept : settings(allocator, types) {
        showsDebug = true;
        (void)Bone("arm", NoElement, At(0.0, 0.0, 10.0));
        On(RigEvent::Construction, DrawConstruction);
        OnStuck(RigEvent::Forward, Draw, "stuck");
        action = [](ComponentScene& scene, RigExecutionContext& context, int32 step) noexcept {
            auto& self = static_cast<DrawScene&>(scene);
            self.solves += step == Draw ? 1 : 0;
            RigDebugOutput* const debug = context.Debug();
            self.hasOutput = debug != nullptr;
            if (debug == nullptr) {
                return;
            }

            const Vec3d ends[] = {Vec3d(), Vec3d(0.0, 0.0, 10.0)};
            const LinearColor red(1.0f, 0.0f, 0.0f, 1.0f);
            if (step == Draw) {
                debug->DrawLines(ends, red, 1.0);
                debug->Print(context.Module(), context.NodeIndex(), context.Iteration(),
                             "arm raised");
            }

            debug->DrawPoints(Span<const Vec3d>(ends + 1, 1), red, 4.0);
        };
    }

    // drawsDebug를 바꾼다.
    void Show(bool shows) noexcept {
        With([shows](ControlRigComponent& rig) noexcept { rig.drawsDebug = shows; });
    }

    const LineBatcher& Shapes() noexcept {
        const DebugDrawView view;
        auto* const lines = world->GetSubsystem<LineBatchSubsystem>();
        lines->DrawSources(&view);
        return lines->SourceBatcher();
    }

    bool HasNoShape() noexcept {
        const LineBatcher& shapes = Shapes();
        return shapes.Lines().IsEmpty() && shapes.Points().IsEmpty();
    }

    const DebugTextBatch& Texts() noexcept {
        const DebugDrawView view;
        auto* const texts = world->GetSubsystem<DebugTextSubsystem>();
        texts->DrawSources(&view);
        return texts->SourceBatch();
    }

    // 글자가 "Control Rig <에셋>" 뒤에 rest를 붙인 것 하나면 참이다.
    bool Says(StringView rest) noexcept {
        StringBuilder<256> text(allocator);
        CHECK(text.TryAppendFormat("Control Rig {}{}", data->asset, rest));
        return SaysOnly(text.View());
    }

    bool SaysOnly(StringView expected) noexcept {
        const DebugTextBatch& batch = Texts();
        return batch.Labels().Size() == 1 && batch.TextOf(batch.Labels()[0]) == expected;
    }

    SettingsFixture settings;
    int solves = 0;
    bool hasOutput = false;
};

TEST(ControlRigComponentDebug_ShowsWhatTheRigDraws) {
    DrawScene scene;
    REQUIRE(scene.Start());
    scene.Step();
    // 켜지 않으면 노드가 그리지도 않는다.
    CHECK((scene.solves == 1 && !scene.hasOutput));
    CHECK((scene.HasNoShape() && scene.Texts().Labels().IsEmpty()));

    Transform3d place = Turned(90.0, 0.0, 0.0, 100.0);
    place.translation.y = 50.0;
    scene.Put(scene.component, place);
    scene.Show(true);
    scene.With([](ControlRigComponent& rig) noexcept { rig.RequestConstruction(); });
    scene.Step(2);
    scene.With([](ControlRigComponent& rig) noexcept { rig.RequestConstruction(); });
    scene.Step();
    const LineBatcher& shapes = scene.Shapes();
    REQUIRE(shapes.Lines().Size() == 1);
    CHECK((shapes.Lines()[0].start - place.translation).IsNearlyZero(1.0e-6));
    const Vec3d end = place.TransformPoint(Vec3d(0.0, 0.0, 10.0));
    CHECK((shapes.Lines()[0].end - end).IsNearlyZero(1.0e-6));
    // 같은 프레임의 만들기가 그린 것도 보인다. 앞 프레임의 것은 지웠다.
    REQUIRE(shapes.Points().Size() == 2);
    CHECK((shapes.Points()[1].position - end).IsNearlyZero(1.0e-6));
    CHECK(scene.Says("\narm raised"));
    const Vec3d above = place.translation + Vec3d(0.0, 0.0, 20.0);
    CHECK((scene.Texts().Labels()[0].location - above).IsNearlyZero(1.0e-6));

    (void)scene.Link(scene.Output("Missing", RigElementKind::Bone, "arm"));
    scene.Step();
    CHECK(scene.Shapes().Points().Size() == 1);
    CHECK(scene.Says(", 1 links not used\narm raised"));

    scene.Show(false);
    CHECK((scene.HasNoShape() && scene.Texts().Labels().IsEmpty()));
    scene.Step();
    CHECK(!scene.hasOutput);
}

// 쉬는 rig에서 켜면 한 번 풀어 그리고, 그 그림이 남는다.
TEST(ControlRigComponentDebug_ARestingRigDrawsOnce) {
    DrawScene scene;
    REQUIRE(scene.Start());
    scene.With([](ControlRigComponent& rig) noexcept { rig.evaluatesOnlyWhenMoved = true; });
    scene.Step(3);
    REQUIRE(scene.solves == 1);
    for (int round = 0; round < 2; ++round) {
        const int before = scene.solves;
        scene.Show(true);
        CHECK(scene.HasNoShape() || round == 1);
        scene.Step(3);
        CHECK(scene.solves == before + (round == 0 ? 1 : 0));
        CHECK(scene.Shapes().Lines().Size() == 1);
        scene.Show(false);
        scene.Step();
        CHECK(scene.HasNoShape());
    }
}

// 돌지 않으면 까닭을 적고 앞의 그림과 글은 보이지 않는다.
TEST(ControlRigComponentDebug_SaysWhyItRests) {
    DrawScene scene;
    REQUIRE(RegisterControlRigAnimationSettings(*scene.settings.context));
    REQUIRE((scene.settings.context->Sync() && scene.Start()));
    scene.Show(true);
    CHECK((scene.HasNoShape() && scene.Says(": not running, it has not been solved")));
    scene.Step();
    CHECK((!scene.HasNoShape() && scene.Says("\narm raised")));
    const auto expectRest = [&](StringView reason) noexcept {
        scene.Step();
        StringBuilder<128> rest(scene.allocator);
        CHECK(rest.TryAppendFormat(": not running, {}", reason));
        CHECK((scene.HasNoShape() && scene.Says(rest.View())));
    };
    REQUIRE(scene.settings.Assign("animation.control_rig.enabled", "false"));
    expectRest("animation.control_rig.enabled is off");
    REQUIRE(scene.settings.Assign("animation.control_rig.enabled", "true"));
    scene.With([](ControlRigComponent& rig) noexcept { CHECK(rig.SetEnabled(false)); });
    expectRest("the component is off");
    scene.With([](ControlRigComponent& rig) noexcept { CHECK(rig.SetEnabled(true)); });
    scene.WithScene(scene.component, [](SceneComponent& value) noexcept {
        CHECK(value.SetRelativeScale(Vec3d(1.0, 0.0, 1.0)));
    });
    expectRest("its scale is zero");
    scene.WithScene(scene.component, [](SceneComponent& value) noexcept {
        CHECK(value.SetRelativeScale(Vec3d::One()));
    });
    // 한도에 걸린 풀이의 그림은 반만 있으므로 보이지 않는다.
    const auto setStuck = [&](bool isStuck) noexcept {
        scene.With([isStuck](ControlRigComponent& rig) noexcept {
            CHECK(rig.ScriptSetVariableBool("stuck", isStuck));
        });
    };
    setStuck(true);
    expectRest("it has not been solved");
    setStuck(false);
    scene.Step();
    CHECK((!scene.HasNoShape() && scene.Says("\narm raised")));
    scene.With([](ControlRigComponent& rig) noexcept {
        detail::ControlRigComponentTestAccess::Stop(rig);
    });
    CHECK((scene.HasNoShape() && scene.SaysOnly("Control Rig: not running, no rig is set")));
}

// 콘솔 변수는 모든 rig를 보인다. 없앤 rig의 것은 없다.
TEST(ControlRigComponentDebug_TheConsoleVariableShowsEveryRig) {
    DrawScene scene;
    REQUIRE(RegisterControlRigAnimationSettings(*scene.settings.context));
    REQUIRE((scene.settings.context->Sync() && scene.Start()));
    const ObjectHandle second = scene.AddRig(scene.AddActor(), "Second");
    REQUIRE(scene.settings.Assign("animation.control_rig.draw", "true"));
    scene.Step(2);
    CHECK((scene.Shapes().Lines().Size() == 2 && scene.Texts().Labels().Size() == 2));
    REQUIRE(scene.world->DestroyComponent(second));
    scene.Step();
    CHECK((scene.Shapes().Lines().Size() == 1 && scene.Texts().Labels().Size() == 1));
    REQUIRE(scene.settings.Assign("animation.control_rig.draw", "false"));
    CHECK((scene.HasNoShape() && scene.Texts().Labels().IsEmpty()));
}

} // namespace control_rig_component_debug_tests_file
} // namespace rocks::test

#endif
