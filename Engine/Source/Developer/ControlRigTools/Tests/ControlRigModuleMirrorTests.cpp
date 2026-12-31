#include "ControlRigModuleEditScene.h"

#include <Base/InitializerList.h>
#include <ControlRigTools/ControlRigModuleMirror.h>

// 모듈을 거울에 비춰 베끼는 시험이다(Docs/Design/ControlRig 18.10절).
namespace control_rig_module_mirror_tests {

using namespace rocks;
using namespace rocks::rig_tools_test;

using ChangeKind = ControlRigModuleChange::Kind;

struct MirrorScene final : ModuleEditScene {
    MirrorScene() noexcept {
        options.search = "_l";
        options.replacement = "_r";
    }

    ErrorCode Mirror(StringView module) noexcept {
        return MirrorControlRigModule(Context(), rig.object, env.N(module), options, result)
            .Error();
    }

    // 모듈이 준 값의 수가 expected와 같다.
    bool HasNumbers(StringView module, StringView variable,
                    std::initializer_list<double> expected) noexcept {
        for (const ControlRigModuleValue& value : Module(module).values) {
            if (value.variable != env.N(variable)) {
                continue;
            }

            bool isSame = value.value.numbers.Size() == expected.size();
            usize index = 0;
            for (const double number : expected) {
                isSame = isSame && value.value.numbers[index++] == number;
            }

            return isSame;
        }

        return false;
    }

    ControlRigModuleMirrorOptions options;
};

TEST(ControlRigModuleMirror_CopiesTheOtherSide) {
    MirrorScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.Add(scene.leg, "leg_l", scene.Bone("calf_l")) == ErrorCode::None);
    REQUIRE(scene.Add(scene.toe, "toe_l", scene.Socket("leg_l/ankle")) == ErrorCode::None);
    REQUIRE(scene.Connect("leg_l", "pole", {scene.Socket("hip_l")}) == ErrorCode::None);
    scene.Bind("leg_l", "speed", "", "pace_l");
    scene.Bind("toe_l", "speed", "leg_l", "speed");
    const double socket = static_cast<double>(RigElementKind::Socket);
    (void)scene.Give("leg_l", "goal", RigValueType::Element, Span<const double>(&socket, 1),
                     "leg_l/knee");
    REQUIRE(scene.Compile(scene.rig) && scene.diagnostics.items.IsEmpty());

    REQUIRE(scene.Mirror("leg_l") == ErrorCode::None);
    CHECK(scene.result.module == scene.env.N("leg_r"));
    CHECK(scene.ModulesAre({"leg_l", "toe_l", "leg_r", "toe_r"}));
    CHECK(scene.HasParent("leg_r", "") && scene.HasParent("toe_r", "leg_r"));
    CHECK(scene.Module("leg_r").rig.Handle() == scene.leg.object &&
          scene.Module("toe_r").rig.Handle() == scene.toe.object);
    CHECK(scene.IsConnected("leg_r", "base", {scene.Bone("calf_r")}));
    CHECK(scene.IsConnected("leg_r", "end", {scene.Bone("foot_r")}));
    CHECK(scene.IsConnected("leg_r", "pole", {scene.Socket("hip_r")}));
    CHECK(scene.IsConnected("toe_r", "base", {scene.Socket("leg_r/ankle")}));
    REQUIRE(scene.Module("leg_r").bindings.Size() == 1 &&
            scene.Module("toe_r").bindings.Size() == 1);
    CHECK(scene.Module("leg_r").bindings[0].sourceVariable == scene.env.N("pace_r"));
    CHECK(scene.Module("toe_r").bindings[0].sourceModule == scene.env.N("leg_r"));
    CHECK(scene.Module("leg_r").values[0].value.names[0] == scene.env.N("leg_r/knee"));

    // 기본값이 (1, 2, 3)인 offset과 비워 둔 frame도 뒤집는다.
    CHECK(scene.ChangesAre({scene.Change(ChangeKind::ValueMirrored, "leg_r", "offset"),
                            scene.Change(ChangeKind::ValueMirrored, "leg_r", "frame")}));
    CHECK(scene.HasNumbers("leg_r", "offset", {-1.0, 2.0, 3.0}));
    CHECK(scene.HasNumbers("leg_r", "frame", {0.0, 1.0, 0.0, 0.0, 0.0, 0.0, 0.0, 1.0, 1.0, 1.0}));
    CHECK(scene.Compile(scene.rig) && scene.diagnostics.items.IsEmpty());

    // 원래 것은 그대로다.
    CHECK(scene.Module("leg_l").values.Size() == 1);
    CHECK(scene.Module("leg_l").values[0].value.names[0] == scene.env.N("leg_l/knee"));
    CHECK(scene.Module("leg_l").bindings[0].sourceVariable == scene.env.N("pace_l"));
    CHECK(scene.IsConnected("toe_l", "base", {scene.Socket("leg_l/ankle")}));

    // 자식만 비추면 다른 쪽 부모에 붙는다. 이름이 있으면 번호를 붙인다.
    REQUIRE(scene.Mirror("toe_l") == ErrorCode::None);
    CHECK(scene.result.module == scene.env.N("toe_r_1") && scene.result.changes.IsEmpty());
    CHECK(scene.HasParent("toe_r_1", "leg_r"));
    CHECK(scene.IsConnected("toe_r_1", "base", {scene.Socket("leg_r/ankle")}));
    CHECK(scene.Module("toe_r_1").bindings[0].sourceModule == scene.env.N("leg_r"));
}

// 다른 쪽 이름이 없으면 같은 것을 가리킨다.
TEST(ControlRigModuleMirror_KeepsWhatHasNoOtherSide) {
    MirrorScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.Add(scene.leg, "leg", scene.Bone("calf_l")) == ErrorCode::None);
    REQUIRE(scene.Add(scene.toe, "toe", scene.Socket("leg/ankle")) == ErrorCode::None);
    scene.Bind("toe", "speed", "leg", "speed");
    REQUIRE(scene.Mirror("toe") == ErrorCode::None);
    CHECK(scene.result.module == scene.env.N("toe_1") && scene.HasParent("toe_1", "leg"));
    CHECK(scene.IsConnected("toe_1", "base", {scene.Socket("leg/ankle")}));
    CHECK(scene.Module("toe_1").bindings[0].sourceModule == scene.env.N("leg"));

    // 찾을 글자가 없으면 이름을 바꾸지 않는다. 대소문자가 다른 글자도 찾지 않는다.
    scene.options.search = StringView();
    REQUIRE(scene.Mirror("leg") == ErrorCode::None);
    CHECK(scene.IsConnected("leg_1", "base", {scene.Bone("calf_l")}));
    scene.options.search = "_L";
    REQUIRE(scene.Mirror("leg") == ErrorCode::None);
    CHECK(scene.IsConnected(scene.env.names.Acquire(scene.result.module).Value().View(), "base",
                            {scene.Bone("calf_l")}));
    CHECK(scene.Compile(scene.rig) && scene.diagnostics.items.IsEmpty());
}

TEST(ControlRigModuleMirror_FlipsPublicValues) {
    MirrorScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.Add(scene.leg, "leg_l", scene.Bone("calf_l")) == ErrorCode::None);
    const double offset[] = {0.0, 5.0, 6.0};
    // x축으로 90° 돈 변환이다.
    const double half = 0.70710678118654752;
    const double frame[] = {half, 0.0, 0.0, half, 7.0, 8.0, 9.0, 1.0, 2.0, 3.0};
    (void)scene.Give("leg_l", "offset", RigValueType::Vec3, offset);
    (void)scene.Give("leg_l", "frame", RigValueType::Transform, frame);

    // 거울과 뒤집는 축이 같으면 x축으로 도는 것은 그대로다. 뒤집어도 같은 값은 알리지 않는다.
    scene.options.flipAxis = RigAxis::X;
    REQUIRE(scene.Mirror("leg_l") == ErrorCode::None);
    CHECK(scene.ChangesAre({scene.Change(ChangeKind::ValueMirrored, "leg_r", "frame")}));
    CHECK(scene.HasNumbers("leg_r", "offset", {0.0, 5.0, 6.0}));
    CHECK(
        scene.HasNumbers("leg_r", "frame", {half, 0.0, 0.0, half, -7.0, 8.0, 9.0, 1.0, 2.0, 3.0}));

    REQUIRE(scene.Remove("leg_r") == ErrorCode::None);
    scene.options.mirrorAxis = RigAxis::Y;
    scene.options.flipAxis = RigAxis::Y;
    REQUIRE(scene.Mirror("leg_l") == ErrorCode::None);
    CHECK(scene.HasNumbers("leg_r", "offset", {0.0, -5.0, 6.0}));
    CHECK(
        scene.HasNumbers("leg_r", "frame", {-half, 0.0, 0.0, half, 7.0, -8.0, 9.0, 1.0, 2.0, 3.0}));

    // 다른 변수에서 받는 것은 뒤집지 않는다.
    REQUIRE(scene.Remove("leg_r") == ErrorCode::None);
    REQUIRE(scene.Add(scene.leg, "source", scene.Bone("root")) == ErrorCode::None);
    REQUIRE(scene.MoveTo("source", "", "leg_l") == ErrorCode::None);
    scene.Bind("leg_l", "offset", "source", "offset");
    REQUIRE(scene.Mirror("leg_l") == ErrorCode::None);
    CHECK(scene.ChangesAre({scene.Change(ChangeKind::ValueMirrored, "leg_r", "frame")}));
    CHECK(scene.HasNumbers("leg_r", "offset", {0.0, 5.0, 6.0}));
}

// 밖의 모듈에서 받는 변수는 모듈과 변수의 이름을 함께 바꾼 것부터 찾는다.
TEST(ControlRigModuleMirror_FindsTheOtherSourceVariable) {
    MirrorScene scene;
    TestPackage hub;
    REQUIRE(scene.ready && scene.Create<ControlRig>(0x9243, hub));
    scene.AddConnector(hub, "base").isPrimary = true;
    CompileScene content(scene.env);
    for (const StringView name : {"gain", "gain_l", "gain_r", "tint_l", "mute_l", "mute_r"}) {
        scene.AddPublic(content, name, RigValueType::Float);
    }

    scene.AddPublic(content, "tint_r", RigValueType::Vec3);
    for (ControlRigVariable& variable : content.variables) {
        variable.isPublic = variable.name != scene.env.N("mute_r");
    }

    scene.PutInto(hub, content);
    REQUIRE(scene.Compile(hub));
    for (const StringView name : {"hub", "hub_l", "hub_r"}) {
        REQUIRE(scene.Add(hub, name, scene.Bone("root")) == ErrorCode::None);
    }

    REQUIRE(scene.Add(scene.toe, "toe_l", scene.Socket("hip_l")) == ErrorCode::None);
    struct Case {
        StringView module;
        StringView variable;
        StringView otherModule;
        StringView otherVariable;
    };
    const Case cases[] = {
        {"hub_l", "gain_l", "hub_r", "gain_r"},
        {"hub_l", "gain", "hub_r", "gain"},
        {"hub", "gain_l", "hub", "gain_r"},
        {"hub", "gain", "hub", "gain"},
        // 타입이 다르거나 공개가 아니면 변수의 이름은 그대로다.
        {"hub_l", "tint_l", "hub_r", "tint_l"},
        {"hub", "tint_l", "hub", "tint_l"},
        {"hub_l", "mute_l", "hub_r", "mute_l"},
        {"hub", "mute_l", "hub", "mute_l"},
    };
    for (const Case& each : cases) {
        scene.Module("toe_l").bindings.Clear();
        scene.Bind("toe_l", "speed", each.module, each.variable);
        REQUIRE(scene.Mirror("toe_l") == ErrorCode::None);
        CHECK(scene.result.changes.IsEmpty());
        REQUIRE(scene.Module("toe_r").bindings.Size() == 1);
        const ControlRigModuleBinding& binding = scene.Module("toe_r").bindings[0];
        CHECK(binding.sourceModule == scene.env.N(each.otherModule) &&
              binding.sourceVariable == scene.env.N(each.otherVariable));
        REQUIRE(scene.Remove("toe_r") == ErrorCode::None);
    }
}

// 여럿을 잇는 커넥터가 두 쪽을 함께 이었으면 그대로다.
TEST(ControlRigModuleMirror_KeepsPairsOfTargets) {
    MirrorScene scene;
    REQUIRE(scene.ready);
    scene.AddConnector(scene.leg, "extras").isArray = true;
    REQUIRE(scene.Compile(scene.leg));
    REQUIRE(scene.Add(scene.leg, "leg_l", scene.Bone("calf_l")) == ErrorCode::None);
    const RigElementKey left = scene.Socket("hip_l");
    const RigElementKey right = scene.Socket("hip_r");
    const RigElementKey root = scene.Bone("root");
    REQUIRE(scene.Connect("leg_l", "extras", {left, right, root}) == ErrorCode::None);
    REQUIRE(scene.Mirror("leg_l") == ErrorCode::None);
    CHECK(scene.IsConnected("leg_r", "extras", {left, right, root}));
    REQUIRE(scene.Remove("leg_r") == ErrorCode::None);
    REQUIRE(scene.Connect("leg_l", "extras", {left, root}) == ErrorCode::None);
    REQUIRE(scene.Mirror("leg_l") == ErrorCode::None);
    CHECK(scene.IsConnected("leg_r", "extras", {right, root}));
}

// 배열이면 원소마다 뒤집는다.
TEST(ControlRigModuleMirror_FlipsArrays) {
    MirrorScene scene;
    TestPackage path;
    REQUIRE(scene.ready && scene.Create<ControlRig>(0x9243, path));
    scene.AddConnector(path, "base").isPrimary = true;
    CompileScene content(scene.env);
    const double points[] = {1.0, 2.0, 3.0, 4.0, 5.0, 6.0};
    const double frames[] = {0.0, 0.0, 0.0, 1.0, 1.0, 2.0, 3.0, 1.0, 1.0, 1.0,
                             0.0, 0.0, 0.0, 1.0, 4.0, 5.0, 6.0, 1.0, 1.0, 1.0};
    scene.AddPublic(content, "points", RigValueType::Vec3, points);
    content.variables[content.variables.Size() - 1].isArray = true;
    scene.AddPublic(content, "frames", RigValueType::Transform, frames);
    content.variables[content.variables.Size() - 1].isArray = true;
    scene.PutInto(path, content);
    REQUIRE(scene.Compile(path));
    REQUIRE(scene.Add(path, "path_l", scene.Bone("root")) == ErrorCode::None);
    REQUIRE(scene.Mirror("path_l") == ErrorCode::None);
    CHECK(scene.HasNumbers("path_r", "points", {-1.0, 2.0, 3.0, -4.0, 5.0, 6.0}));
    CHECK(
        scene.HasNumbers("path_r", "frames", {0.0, 1.0, 0.0, 0.0, -1.0, 2.0, 3.0, 1.0, 1.0, 1.0,
                                              0.0, 1.0, 0.0, 0.0, -4.0, 5.0, 6.0, 1.0, 1.0, 1.0}));
    CHECK(scene.Compile(scene.rig) && scene.diagnostics.items.IsEmpty());
}

TEST(ControlRigModuleMirror_ReportsWhatIsMissing) {
    MirrorScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.Add(scene.leg, "leg_l", scene.Bone("calf_l")) == ErrorCode::None);
    CHECK(scene.Mirror("leg_r") == ErrorCode::NotFound);
    scene.RigOf(scene.leg).program.Clear();
    CHECK(scene.Mirror("leg_l") == ErrorCode::NotReady);
    CHECK(scene.ModulesAre({"leg_l"}) && scene.result.changes.IsEmpty() &&
          scene.result.module.IsNone());
}

} // namespace control_rig_module_mirror_tests
