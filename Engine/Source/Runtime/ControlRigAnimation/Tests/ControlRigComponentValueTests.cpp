#include "ControlRigComponentScene.h"

#include <ScriptWorld/Tests/ScriptWorldTestSupport.h>

#include <Base/InitializerList.h>

// 게임이 함수로 준 값이 rig를 다시 연결해도 남는 시험이다(Docs/Design/ControlRig 12.6절).
namespace rocks::test {
namespace control_rig_component_value_tests_file {

using namespace control_rig_component_fixture;
using RigAccess = detail::ControlRigComponentTestAccess;

ErrorCode ErrorOf(const Result<void>& result) noexcept {
    return result ? ErrorCode::None : result.Error();
}

// 컨트롤 dial과 hook, 변수 speed와 list가 있는 rig다.
struct ValueScene : ComponentScene {
    ValueScene() noexcept {
        (void)Control("dial", NoElement, RigControlType::Float);
        (void)Control("hook", NoElement, RigControlType::Transform);
        (void)tables.Variable(Text("speed"), tables.Number(1.0), true);
        (void)tables.Variable(Text("list"), tables.NumberArray(1.0, 2.0), true);
    }

    // 같은 이름에 다른 것이 있는 rig다. dial과 speed는 Bool이고 hook과 list는 없다.
    SharedPtr<const ControlRigData> OtherRig() noexcept {
        tables = rig_test::RigTestTables(allocator);
        CHECK(hierarchy.CopyFrom(RigHierarchy(allocator)));
        (void)Control("dial", NoElement, RigControlType::Bool);
        (void)tables.Variable(Text("speed"), tables.Constant(RigValueType::Bool, 0), true);
        return MakeRig();
    }

    void Use(const SharedPtr<const ControlRigData>& rig) noexcept {
        With([&](ControlRigComponent& value) noexcept { RigAccess::Use(value, rig); });
    }

    // 처음 값으로 돌아간 rig를 연결한다.
    void Rebind() noexcept {
        Use(MakeRig());
    }

    ErrorCode SetDial(double value) noexcept {
        ErrorCode error = ErrorCode::None;
        With([&](ControlRigComponent& rig) noexcept {
            error = ErrorOf(rig.SetControlValue(Text("dial"), RigControlType::Float,
                                                RigControlValue::FromFloat(value)));
        });
        return error;
    }

    ErrorCode SetSpeed(double value) noexcept {
        ErrorCode error = ErrorCode::None;
        With([&](ControlRigComponent& rig) noexcept {
            error =
                ErrorOf(rig.SetVariable(Text("speed"), RigValueView(RigValueType::Float, &value)));
        });
        return error;
    }

    ErrorCode SetList(Span<const double> values) noexcept {
        RigArray list(RigValueType::Float, allocator);
        CHECK(list.Resize(static_cast<uint32>(values.Size())));
        for (usize index = 0; index < values.Size(); ++index) {
            *static_cast<double*>(list.At(static_cast<uint32>(index))) = values[index];
        }

        ErrorCode error = ErrorCode::None;
        With([&](ControlRigComponent& rig) noexcept {
            error = ErrorOf(rig.SetVariable(Text("list"), RigValueView(list)));
        });
        return error;
    }

    // 만들지 않았거나 없으면 None이다.
    double Dial() noexcept {
        double found = None;
        With([&](const ControlRigComponent& rig) noexcept {
            const auto value = rig.ScriptControlFloat("dial");
            found = value ? *value : None;
        });
        return found;
    }

    double Speed() noexcept {
        double found = None;
        With([&](const ControlRigComponent& rig) noexcept {
            const auto value = rig.ScriptVariableFloat("speed");
            found = value ? *value : None;
        });
        return found;
    }

    bool ListIs(Span<const double> expected) noexcept {
        bool isSame = false;
        With([&](ControlRigComponent& component) noexcept {
            ControlRigInstance& rig = RigAccess::Rig(component);
            const RigValueSlot slot = rig.Variable(rig.FindVariable(Text("list")));
            const Span<const double> found = slot.Values<double>();
            isSame = found.Size() == expected.Size();
            for (usize index = 0; isSame && index < found.Size(); ++index) {
                isSame = found[index] == expected[index];
            }
        });
        return isSame;
    }

    static constexpr double None = -1000.0;
};

constexpr double Initial[] = {1.0, 2.0};
constexpr double Longer[] = {7.0, 8.0, 9.0};

TEST(ControlRigComponentValues_SurviveANewRig) {
    ValueScene scene;
    REQUIRE(scene.Start());
    // 만들기 전에 준 컨트롤은 만든 뒤에 들어간다. 변수는 바로 들어간다.
    CHECK((scene.SetDial(4.0) == ErrorCode::None && scene.SetSpeed(3.0) == ErrorCode::None));
    CHECK((scene.Dial() == ValueScene::None && scene.Speed() == 3.0));
    scene.Step();
    CHECK((scene.Dial() == 4.0 && scene.ListIs(Initial)));

    // 이름마다 마지막에 준 것이 남는다.
    CHECK((scene.SetDial(5.0) == ErrorCode::None && scene.SetSpeed(6.0) == ErrorCode::None));
    CHECK(scene.SetList(Span<const double>(Longer).Left(1)) == ErrorCode::None);
    CHECK(scene.SetList(Longer) == ErrorCode::None);
    const RigElementKey hook{RigElementKind::Control, scene.Text("hook")};
    scene.With([&](ControlRigComponent& rig) noexcept {
        CHECK(rig.SetElementTransform(hook, Placed(At(0.0, 0.0, 7.0)), ControlRigSpace::Component));
    });
    for (int round = 0; round < 2; ++round) {
        scene.Rebind();
        CHECK((scene.Dial() == ValueScene::None && scene.Speed() == 6.0));
        CHECK(scene.ListIs(Longer));
        scene.Step();
        CHECK(scene.Dial() == 5.0);
        CHECK(NearTransform(scene.Element(RigElementKind::Control, "hook"), At(0.0, 0.0, 7.0)));
    }

    // 연결한 뒤 만들기 전에 준 것이 기억한 것보다 뒤다.
    scene.Rebind();
    CHECK((scene.SetDial(8.0) == ErrorCode::None && scene.SetSpeed(9.0) == ErrorCode::None));
    scene.Step();
    CHECK((scene.Dial() == 8.0 && scene.Speed() == 9.0));
    scene.With([](ControlRigComponent& rig) noexcept { rig.RequestConstruction(); });
    scene.Step();
    CHECK((scene.Dial() == 8.0 && scene.Speed() == 9.0));
}

// 수 하나를 주는 함수는 ScaleFloat 컨트롤에도 쓴다.
TEST(ControlRigComponentValues_FloatFitsScaleFloat) {
    ComponentScene scene;
    (void)scene.Control("size", NoElement, RigControlType::ScaleFloat);
    REQUIRE(scene.Start());
    double given = 2.0;
    const auto give = [&]() noexcept {
        scene.With([&](ControlRigComponent& rig) noexcept {
            CHECK(rig.ScriptSetControlFloat("size", given));
        });
    };
    const auto isGiven = [&]() noexcept {
        bool isSame = false;
        scene.With([&](const ControlRigComponent& rig) noexcept {
            const auto value = rig.ScriptControlFloat("size");
            isSame = value && *value == given;
        });
        return isSame;
    };
    give();
    scene.Step();
    CHECK(isGiven());
    given = 3.0;
    give();
    CHECK(isGiven());
}

// 새 rig에 넣을 수 없는 것은 한 번 알리고 잊는다.
TEST(ControlRigComponentValues_DropWhatDoesNotFit) {
    script_world::Logs logs;
    ValueScene scene;
    REQUIRE(scene.Start());
    const auto first = scene.data;
    const auto before = logs.Warnings();
    CHECK((scene.SetDial(4.0) == ErrorCode::None && scene.SetSpeed(3.0) == ErrorCode::None));
    CHECK(scene.SetList(Longer) == ErrorCode::None);
    // 만들기 전이라 없는 이름인지 아직 모른다.
    scene.With([&](ControlRigComponent& rig) noexcept {
        CHECK(rig.SetControlValue(scene.Text("nowhere"), RigControlType::Bool,
                                  RigControlValue::FromBool(true)));
    });
    scene.Step();
    CHECK(logs.Warnings() == before + 1);
    CHECK(logs.Contains("the value given to control \"nowhere\" is dropped"));

    const auto other = scene.OtherRig();
    scene.Use(other);
    scene.Step();
    CHECK(logs.Warnings() == before + 4);
    CHECK(logs.Contains("the value given to control \"dial\" is dropped"));
    CHECK(logs.Contains("the value given to variable \"speed\" is dropped"));
    CHECK(logs.Contains("the value given to variable \"list\" is dropped"));
    scene.With([](const ControlRigComponent& rig) noexcept {
        const auto dial = rig.ScriptControlBool("dial");
        const auto speed = rig.ScriptVariableBool("speed");
        CHECK((dial && !*dial && speed && !*speed));
    });

    // 잊었으므로 앞의 rig로 돌아와도 처음 값이다.
    scene.Use(first);
    scene.Step();
    CHECK(logs.Warnings() == before + 4);
    CHECK((scene.Dial() == 0.0 && scene.Speed() == 1.0));
}

// 메모리가 모자라도 준 값을 잃지 않는다.
TEST(ControlRigComponentValues_OutOfMemory) {
    // 처음 주는 값은 온전히 기억하거나 실패를 돌려준다.
    for (uint64 attempt = 1; attempt <= 4; ++attempt) {
        ValueScene scene;
        REQUIRE(scene.Start());
        scene.objects.FailOnAttempt(attempt);
        const ErrorCode error = scene.SetDial(4.0);
        const bool hasFailed = scene.objects.Attempts() >= attempt;
        scene.objects.DisableFailure();
        CHECK(error == (hasFailed ? ErrorCode::OutOfMemory : ErrorCode::None));
        scene.Rebind();
        scene.Step();
        CHECK(scene.Dial() == (hasFailed ? 0.0 : 4.0));
    }

    ValueScene scene;
    REQUIRE(scene.Start());
    CHECK((scene.SetDial(4.0) == ErrorCode::None && scene.SetSpeed(3.0) == ErrorCode::None));
    CHECK(scene.SetList(Longer) == ErrorCode::None);
    scene.Step();
    uint64 attempts = 0;
    uint64 attempt = 0;
    do {
        ++attempt;
        const auto rig = scene.MakeRig();
        scene.objects.FailOnAttempt(attempt);
        scene.Use(rig);
        attempts = scene.objects.Attempts();
        scene.objects.DisableFailure();
        // 실패했으면 다음 프레임에 다시 연결한다.
        scene.Step();
        CHECK((scene.Dial() == 4.0 && scene.Speed() == 3.0 && scene.ListIs(Longer)));
    } while (attempts >= attempt && attempt < 200);
    CHECK((attempt > 3 && attempt < 200));
}

// 매 프레임 같은 이름에 주는 값은 할당하지 않는다.
TEST(ControlRigComponentValues_DoNotAllocateAgain) {
    ValueScene scene;
    REQUIRE(scene.Start());
    scene.Step();
    CHECK((scene.SetDial(4.0) == ErrorCode::None && scene.SetSpeed(3.0) == ErrorCode::None));
    CHECK(scene.SetList(Longer) == ErrorCode::None);
    const auto before = scene.objects.Attempts();
    for (int round = 0; round < 3; ++round) {
        CHECK(scene.SetDial(5.0 + round) == ErrorCode::None);
        CHECK(scene.SetSpeed(6.0 + round) == ErrorCode::None);
        CHECK(scene.SetList(Longer) == ErrorCode::None);
    }

    CHECK(scene.objects.Attempts() == before);
}

// --- 잇기의 비중 ---

TEST(ControlRigComponentValues_LinkWeight) {
    ComponentScene scene;
    (void)scene.Bone("arm", NoElement, At(0.0, 0.0, 40.0));
    (void)scene.Control("hook", NoElement, RigControlType::Transform);
    REQUIRE(scene.Start());
    const ObjectHandle part = scene.AddPart(scene.actor, "Part");
    const ObjectHandle hand = scene.AddPart(scene.actor, "Hand");
    scene.Put(hand, At(0.0, 0.0, 20.0));
    const uint32 output = scene.Link(scene.Output("Part", RigElementKind::Bone, "arm"));
    const uint32 input = scene.Link(scene.Input("Hand", RigElementKind::Control, "hook"));
    const auto set = [&](uint32 link, float weight) noexcept {
        ErrorCode error = ErrorCode::None;
        scene.With([&](ControlRigComponent& rig) noexcept {
            error = ErrorOf(rig.SetLinkWeight(link, weight));
        });
        return error;
    };
    CHECK(set(output, 0.0f) == ErrorCode::None);
    scene.Step();
    CHECK(scene.Place(part).translation.z == 0.0);
    CHECK(set(output, 1.0f) == ErrorCode::None);
    scene.Step();
    CHECK(scene.Place(part).translation.z == 40.0);
    CHECK(scene.Element(RigElementKind::Control, "hook").translation.z == 20.0);
    // 비중만 바꾸므로 잇기의 상태는 그대로다.
    CHECK(set(input, 0.0f) == ErrorCode::None);
    CHECK(scene.State(input) == ControlRigLinkState::Linked);
    scene.With([&](const ControlRigComponent& rig) noexcept {
        CHECK((rig.Links()[output].weight == 1.0f && rig.Links()[input].weight == 0.0f));
    });
    CHECK(set(2, 1.0f) == ErrorCode::InvalidArgument);
    CHECK(set(output, platform::PlatformMath::Infinity<float>()) == ErrorCode::InvalidArgument);
    CHECK(scene.State(output) == ControlRigLinkState::Linked);
}

// 쉬는 rig는 입력의 비중이 바뀔 때만 푼다. 출력의 비중은 풀지 않고도 나간다.
TEST(ControlRigComponentValues_LinkWeightWakesARestingRig) {
    ComponentScene scene;
    (void)scene.Bone("arm", NoElement, At(0.0, 0.0, 40.0));
    (void)scene.Control("hook", NoElement, RigControlType::Transform);
    REQUIRE(scene.Start());
    const ObjectHandle part = scene.AddPart(scene.actor, "Part");
    (void)scene.AddPart(scene.actor, "Hand");
    const uint32 output = scene.Link(scene.Output("Part", RigElementKind::Bone, "arm"));
    const uint32 input = scene.Link(scene.Input("Hand", RigElementKind::Control, "hook"));
    int solves = 0;
    scene.With([&](ControlRigComponent& rig) noexcept {
        rig.evaluatesOnlyWhenMoved = true;
        CHECK(rig.solveFinished.TryAddLambda([&](auto&&...) noexcept { ++solves; }));
    });
    scene.Step(3);
    CHECK((solves == 1 && scene.Place(part).translation.z == 40.0));
    scene.With([&](ControlRigComponent& rig) noexcept {
        CHECK(rig.SetLinkWeight(output, 0.5f));
        CHECK(rig.SetLinkWeight(input, 1.0f));
    });
    scene.Put(part, At(0.0, 0.0, 0.0));
    scene.Step();
    CHECK((solves == 1 && scene.Place(part).translation.z == 20.0));
    scene.With([&](ControlRigComponent& rig) noexcept { CHECK(rig.SetLinkWeight(input, 0.5f)); });
    scene.Step(2);
    CHECK(solves == 2);
}

} // namespace control_rig_component_value_tests_file
} // namespace rocks::test
