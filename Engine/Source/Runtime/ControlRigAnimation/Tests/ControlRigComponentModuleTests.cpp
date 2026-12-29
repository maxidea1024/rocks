#include "ControlRigComponentScene.h"
#include "ControlRigModularRig.h"

#include <Base/InitializerList.h>

// 컴포넌트가 조립 rig를 쓰는 시험이다(Docs/Design/ControlRig 18.7절).
namespace rocks::test {
namespace control_rig_component_module_tests_file {

using namespace control_rig_component_fixture;
using rig_test::ModularRig;
using RigAccess = detail::ControlRigComponentTestAccess;

// 모듈 arm_l과 arm_r에 컨트롤 dial과 변수 speed, given, secret이 있다. arm_l의 given은 바탕의 변수
// pace를 받는다.
struct ModuleScene : ComponentScene {
    enum : uint32 {
        Speed,
        Given,
        Secret
    };

    ModuleScene() noexcept : modular(allocator, names, nodes) {
        (void)modular.own.Variable(Text("pace"), modular.own.Number(5.0), true);
        (void)modular.limb.Variable(Text("speed"), modular.limb.Number(1.0), true);
        (void)modular.limb.Variable(Text("given"), modular.limb.Number(1.0), true);
        (void)modular.limb.Variable(Text("secret"), modular.limb.Number(1.0), false);
        CHECK(modular.bindings.TryPushBack(
            ControlRigModuleData::Binding{Given, RigHierarchy::NoModule, 0}));
        action = [](ComponentScene& owner, RigExecutionContext& context, int32 step) noexcept {
            auto& scene = static_cast<ModuleScene&>(owner);
            scene.calls = scene.calls * 10 + step + static_cast<int32>(context.Module());
        };
    }

    bool StartModules() noexcept {
        data = modular.Make(hierarchy, {"arm_l", "arm_r"});
        return Start();
    }

    ErrorCode Set(StringView name, double value) noexcept {
        ErrorCode error = ErrorCode::None;
        With([&](ControlRigComponent& rig) noexcept {
            error = rig.SetVariable(Text(name), RigValueView(RigValueType::Float, &value)).Error();
        });
        return error;
    }

    double Get(StringView name) noexcept {
        double value = -1.0;
        With([&](ControlRigComponent& component) noexcept {
            const ControlRigInstance* const rig = component.Instance();
            REQUIRE(rig != nullptr);
            const uint32 variable = rig->FindVariable(Text(name));
            REQUIRE(variable != RigProgram::NoIndex);
            value = rig->Variable(variable).Get<double>();
        });
        return value;
    }

    ErrorCode Run(StringView event) noexcept {
        ErrorCode error = ErrorCode::None;
        With([&](ControlRigComponent& rig) noexcept {
            error = rig.Execute(Text(event), 0.0).Error();
        });
        return error;
    }

    int32 TakeCalls() noexcept {
        const int32 taken = calls;
        calls = 0;
        return taken;
    }

    ModularRig modular;
    int32 calls = 0;
};

TEST(ControlRigComponentModules_VariablesHaveFullNames) {
    ModuleScene scene;
    scene.modular.On(RigEvent::Forward, 1);
    REQUIRE(scene.StartModules());
    scene.Step();
    CHECK(scene.TakeCalls() == 12);
    CHECK(scene.Set("arm_l/speed", 3.0) == ErrorCode::None);
    CHECK(scene.Set("pace", 7.0) == ErrorCode::None);
    CHECK(scene.Get("arm_l/speed") == 3.0 && scene.Get("arm_r/speed") == 1.0);
    CHECK(scene.Set("speed", 3.0) == ErrorCode::NotFound);
    CHECK(scene.Set("arm_l/secret", 3.0) == ErrorCode::Unsupported);

    // 다른 변수에서 받는 것은 써도 덮이므로 받지 않는다. 읽을 수는 있다.
    CHECK(scene.Set("arm_l/given", 3.0) == ErrorCode::Unsupported);
    CHECK(scene.Set("arm_r/given", 3.0) == ErrorCode::None);
    scene.Step();
    CHECK(scene.Get("arm_l/given") == 7.0 && scene.Get("arm_r/given") == 3.0);

    // 준 값은 rig를 다시 연결해도 남는다. 그사이 받는 변수가 된 것은 버린다.
    CHECK(scene.modular.bindings.TryPushBack(
        ControlRigModuleData::Binding{ModuleScene::Speed, RigHierarchy::NoModule, 0}));
    scene.data = scene.modular.Make(scene.hierarchy, {"arm_l", "arm_r"});
    scene.With([&](ControlRigComponent& rig) noexcept { RigAccess::Use(rig, scene.data); });
    scene.Step();
    CHECK(scene.Get("pace") == 7.0 && scene.Get("arm_r/given") == 3.0);
    CHECK(scene.Get("arm_l/speed") == 7.0);
}

TEST(ControlRigComponentModules_ControlsHaveFullNames) {
    ModuleScene scene;
    REQUIRE(scene.StartModules());
    scene.Step();
    scene.With([&](ControlRigComponent& rig) noexcept {
        const RigControlValue value = RigControlValue::FromFloat(4.0);
        CHECK(rig.SetControlValue(scene.Text("arm_r/dial"), RigControlType::Float, value));
        CHECK(rig.SetControlValue(scene.Text("dial"), RigControlType::Float, value).Error() ==
              ErrorCode::NotFound);
        const RigHierarchy& hierarchy = rig.Instance()->Hierarchy();
        const auto dial = [&](StringView name) noexcept {
            const uint32 element = hierarchy.Find({RigElementKind::Control, scene.Text(name)});
            return element == NoElement ? -1.0 : hierarchy.ControlValue(element).AsFloat();
        };
        CHECK(dial("arm_r/dial") == 4.0 && dial("arm_l/dial") == 0.0);
    });
}

TEST(ControlRigComponentModules_EventsRunAllOrOne) {
    ModuleScene scene;
    scene.modular.On(RigEvent::Named, 1, scene.Text("Wave"));
    REQUIRE(scene.StartModules());
    scene.Step();
    CHECK(scene.TakeCalls() == 0);
    CHECK(scene.Run("Wave") == ErrorCode::None && scene.TakeCalls() == 12);
    CHECK(scene.Run("arm_r/Wave") == ErrorCode::None && scene.TakeCalls() == 2);
    CHECK(scene.Run("arm_l/Wave") == ErrorCode::None && scene.TakeCalls() == 1);
    CHECK(scene.Run("leg/Wave") == ErrorCode::NotFound);
    CHECK(scene.Run("arm_l/Jump") == ErrorCode::NotFound);
    CHECK(scene.Run("arm_l/") == ErrorCode::NotFound);
    // 스크립트는 글로 부른다. 부른 글을 이름 풀에 넣지 않는다.
    scene.With([&](ControlRigComponent& rig) noexcept {
        CHECK(rig.ScriptExecute("arm_r/Wave", 0.0));
        CHECK(rig.ScriptExecute("arm_r/Never", 0.0).Error() == ErrorCode::NotFound);
        CHECK(rig.ScriptVariableFloat("arm_r/speed").HasValue());
        CHECK(!rig.ScriptVariableFloat("arm_r/secret").HasValue());
    });
    CHECK(scene.TakeCalls() == 2 && !scene.names.TryFind("arm_r/Never"));
}

// 모듈 하나라도 스스로 바뀌면 쉬지 않는다.
TEST(ControlRigComponentModules_RestLooksAtEveryModule) {
    for (const bool changesByItself : {false, true}) {
        ModuleScene scene;
        if (changesByItself) {
            const RigOperand count =
                scene.modular.limb.Variable(scene.Text("count"), scene.modular.limb.Number(0.0));
            scene.modular.limb.Event(RigEvent::Forward);
            (void)scene.modular.limb.Call("Test.Action",
                                          scene.modular.limb.Constant(RigValueType::Int, 1));
            scene.modular.limb.Copy(scene.modular.limb.Number(1.0), count);
            (void)scene.modular.limb.Emit(RigOpcode::End);
        } else {
            scene.modular.On(RigEvent::Forward, 1);
        }

        scene.action = [](ComponentScene& owner, RigExecutionContext&, int32) noexcept {
            ++static_cast<ModuleScene&>(owner).calls;
        };
        REQUIRE(scene.StartModules());
        scene.With([](ControlRigComponent& rig) noexcept {
            rig.evaluatesOnlyWhenMoved = true;
            rig.resetsToInitial = true;
        });
        scene.Step(4);
        CHECK(scene.TakeCalls() == (changesByItself ? 8 : 2));
        // 모듈의 값을 바꾸면 다시 푼다.
        CHECK(scene.Set("arm_r/speed", 9.0) == ErrorCode::None);
        scene.Step();
        CHECK(scene.TakeCalls() == 2);
    }
}

} // namespace control_rig_component_module_tests_file
} // namespace rocks::test
