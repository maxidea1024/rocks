#include "ControlRigModuleEditScene.h"

#include <ControlRigTools/ControlRigModuleMirror.h>
#include <TestSupport/NFailAllocator.h>

// 모듈을 고치는 명령의 시험이다(Docs/Design/ControlRig 18.10절).
namespace control_rig_module_command_tests {

using namespace rocks;
using namespace rocks::rig_tools_test;

using ChangeKind = ControlRigModuleChange::Kind;
using Scene = ModuleEditScene;

TEST(ControlRigModuleCommands_AddNamesAndConnects) {
    Scene scene;
    REQUIRE(scene.ready);
    // 자손인 본이 하나뿐이면 end를 저절로 잇는다. 선택 커넥터는 그대로다.
    REQUIRE(scene.Add(scene.leg, "leg_l", scene.Bone("calf_l")) == ErrorCode::None);
    CHECK(scene.result.module == scene.env.N("leg_l"));
    CHECK(scene.ChangesAre(
        {scene.Change(ChangeKind::Connected, "leg_l", "end", scene.Bone("foot_l"))}));
    CHECK(scene.ModulesAre({"leg_l"}) && scene.HasParent("leg_l", ""));
    CHECK(scene.Module("leg_l").rig.Handle() == scene.leg.object);
    CHECK(scene.IsConnected("leg_l", "base", {scene.Bone("calf_l")}));
    CHECK(scene.IsConnected("leg_l", "end", {scene.Bone("foot_l")}));
    CHECK(scene.IsConnected("leg_l", "pole", {}));
    CHECK(scene.Compile(scene.rig) && scene.diagnostics.items.IsEmpty());

    // 자손인 본이 둘이라 고르지 않는다. 이름이 있으면 번호를 붙인다.
    REQUIRE(scene.Add(scene.leg, "leg_l", scene.Bone("thigh_l")) == ErrorCode::None);
    CHECK(scene.result.module == scene.env.N("leg_l_1") && scene.result.changes.IsEmpty());
    CHECK(scene.IsConnected("leg_l_1", "end", {}));

    // 잇지 않고 더한다.
    REQUIRE(scene.Add(scene.toe, "") == ErrorCode::None);
    CHECK(scene.result.module == scene.env.N("Module") && scene.result.changes.IsEmpty());
    CHECK(scene.ModulesAre({"leg_l", "leg_l_1", "Module"}));
    CHECK(scene.Module("Module").connections.IsEmpty());

    // 다른 모듈의 요소에 이으면 그 모듈의 자식이다.
    REQUIRE(scene.Add(scene.toe, "toe", scene.Socket("leg_l/ankle")) == ErrorCode::None);
    CHECK(scene.HasParent("toe", "leg_l"));
}

TEST(ControlRigModuleCommands_AddRefusesWhatCannotRun) {
    Scene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.Add(scene.leg, "leg", scene.Bone("calf_l")) == ErrorCode::None);
    const auto isSame = [&]() noexcept {
        return scene.ModulesAre({"leg"}) && scene.result.changes.IsEmpty() &&
               scene.result.module.IsNone();
    };
    CHECK(scene.Add(scene.leg, "a/b") == ErrorCode::InvalidArgument && isSame());
    CHECK(scene.Add(scene.rig, "self") == ErrorCode::InvalidArgument && isSame());
    CHECK(scene.Add(TestPackage{}, "none") == ErrorCode::NotFound && isSame());
    // 커브에는 붙을 수 없고, 없는 본과 규칙에 맞지 않는 본에도 잇지 못한다.
    CHECK(scene.Add(scene.leg, "leg", scene.Key(RigElementKind::Curve, "smile")) ==
              ErrorCode::InvalidArgument &&
          isSame());
    CHECK(scene.Add(scene.leg, "leg", scene.Bone("tail")) == ErrorCode::InvalidArgument &&
          isSame());
    CHECK(scene.Add(scene.toe, "toe", scene.Bone("root")) == ErrorCode::InvalidArgument &&
          isSame());

    // 커넥터가 없는 rig다.
    TestPackage plain;
    REQUIRE(scene.Create<ControlRig>(0x9250, plain));
    CHECK(scene.Add(plain, "plain") == ErrorCode::InvalidArgument && isSame());

    // 바탕의 소켓이 이미 toes/knee라는 이름을 갖는다.
    scene.AddElement(scene.rig, RigElementKind::Socket, "toes/knee");
    CHECK(scene.Add(scene.leg, "toes") == ErrorCode::AlreadyExists && isSame());
}

TEST(ControlRigModuleCommands_AddStopsAtTheLimit) {
    Scene scene;
    REQUIRE(scene.ready);
    for (uint32 index = 0; index < RigHierarchy::MaxModules; ++index) {
        REQUIRE(scene.Add(scene.toe, "toe") == ErrorCode::None);
    }

    CHECK(scene.Add(scene.toe, "toe") == ErrorCode::CapacityExceeded);
    CHECK(scene.Rig().modules.Size() == RigHierarchy::MaxModules);
}

TEST(ControlRigModuleCommands_ConnectingTheBaseMovesTheModule) {
    Scene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.Add(scene.toe, "toe", scene.Socket("hip_l")) == ErrorCode::None);
    REQUIRE(scene.Add(scene.leg, "leg", scene.Bone("calf_l")) == ErrorCode::None);
    CHECK(scene.HasParent("toe", ""));

    // 지금은 뒤에 도는 leg의 소켓에도 이을 수 있다.
    REQUIRE(scene.Connect("toe", "base", {scene.Socket("leg/ankle")}) == ErrorCode::None);
    CHECK(scene.HasParent("toe", "leg") && scene.ModulesAre({"toe", "leg"}));
    CHECK(scene.IsConnected("toe", "base", {scene.Socket("leg/ankle")}));

    // 자기와 자손의 것에는 잇지 못한다.
    const RigElementKey own = scene.Socket("leg/knee");
    CHECK(scene.Connect("leg", "base", {own}) == ErrorCode::InvalidArgument);
    CHECK(scene.IsConnected("leg", "base", {scene.Bone("calf_l")}));

    // 바탕의 요소면 부모는 그대로다.
    REQUIRE(scene.Connect("toe", "base", {scene.Socket("hip_r")}) == ErrorCode::None);
    CHECK(scene.HasParent("toe", "leg"));

    // 기본 커넥터를 다른 본으로 옮기면 end는 새 자손에 다시 잇는다.
    REQUIRE(scene.Connect("leg", "base", {scene.Bone("calf_r")}) == ErrorCode::None);
    CHECK(scene.IsConnected("leg", "end", {scene.Bone("foot_r")}));
    CHECK(scene.ChangesAre(
        {scene.Change(ChangeKind::Disconnected, "leg", "end", scene.Bone("foot_l")),
         scene.Change(ChangeKind::Connected, "leg", "end", scene.Bone("foot_r"))}));
    // 아직 되는 것이면 그대로 둔다.
    REQUIRE(scene.Connect("leg", "base", {scene.Bone("thigh_r")}) == ErrorCode::None);
    CHECK(scene.IsConnected("leg", "end", {scene.Bone("foot_r")}) &&
          scene.result.changes.IsEmpty());
}

TEST(ControlRigModuleCommands_ConnectChecksItsTargets) {
    Scene scene;
    scene.AddConnector(scene.leg, "extras").isArray = true;
    REQUIRE(scene.ready && scene.Compile(scene.leg));
    REQUIRE(scene.Add(scene.leg, "leg", scene.Bone("calf_l")) == ErrorCode::None);
    const RigElementKey left = scene.Bone("thigh_l");
    const RigElementKey right = scene.Bone("thigh_r");
    CHECK(scene.Connect("arm", "pole", {left}) == ErrorCode::NotFound);
    CHECK(scene.Connect("leg", "hand", {left}) == ErrorCode::NotFound);
    CHECK(scene.Connect("leg", "pole", {}) == ErrorCode::InvalidArgument);
    CHECK(scene.Connect("leg", "pole", {left, right}) == ErrorCode::InvalidArgument);
    CHECK(scene.Connect("leg", "extras", {left, left}) == ErrorCode::InvalidArgument);
    CHECK(scene.Connect("leg", "extras", {left, scene.Bone("tail")}) == ErrorCode::InvalidArgument);
    CHECK(scene.IsConnected("leg", "pole", {}) && scene.IsConnected("leg", "extras", {}));
    CHECK(ConnectControlRigModule(scene.Context(), scene.rig.object, scene.env.N("leg"), Name(),
                                  Span<const RigElementKey>(&left, 1), scene.result)
              .Error() == ErrorCode::NotFound);

    // 준 차례가 남는다. 다시 이으면 바뀐다.
    REQUIRE(scene.Connect("leg", "extras", {right, left}) == ErrorCode::None);
    CHECK(scene.IsConnected("leg", "extras", {right, left}) && scene.result.changes.IsEmpty());
    REQUIRE(scene.Connect("leg", "extras", {left}) == ErrorCode::None);
    CHECK(scene.IsConnected("leg", "extras", {left}));
    REQUIRE(scene.Connect("leg", "pole", {right}) == ErrorCode::None);
    CHECK(scene.IsConnected("leg", "pole", {right}));
    CHECK(scene.HasParent("leg", ""));
}

TEST(ControlRigModuleCommands_AutoConnectKeepsWhatIsConnected) {
    Scene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.Add(scene.leg, "leg", scene.Bone("thigh_l")) == ErrorCode::None);
    const auto connect = [&]() noexcept {
        return AutoConnectControlRigModule(scene.Context(), scene.rig.object, scene.env.N("leg"),
                                           scene.result)
            .Error();
    };
    CHECK(connect() == ErrorCode::None && scene.IsConnected("leg", "end", {}));
    REQUIRE(scene.Connect("leg", "end", {scene.Bone("calf_l")}) == ErrorCode::None);
    CHECK(connect() == ErrorCode::None && scene.result.changes.IsEmpty());
    CHECK(scene.IsConnected("leg", "end", {scene.Bone("calf_l")}));

    // 기본 커넥터를 잇지 않았으면 아무 일도 하지 않는다.
    REQUIRE(scene.Disconnect("leg", "base") == ErrorCode::None);
    CHECK(connect() == ErrorCode::None && scene.result.changes.IsEmpty());
    CHECK(scene.Module("leg").connections.IsEmpty());
}

TEST(ControlRigModuleCommands_DisconnectingTheBaseCutsTheModule) {
    Scene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.Add(scene.leg, "thigh", scene.Bone("calf_l")) == ErrorCode::None);
    REQUIRE(scene.Add(scene.leg, "leg", scene.Bone("calf_r")) == ErrorCode::None);
    REQUIRE(scene.MoveTo("leg", "thigh") == ErrorCode::None);
    REQUIRE(scene.Connect("leg", "pole", {scene.Bone("root")}) == ErrorCode::None);
    REQUIRE(scene.Add(scene.toe, "toe", scene.Socket("leg/ankle")) == ErrorCode::None);

    // 하나만 끊는다. 두 번 끊어도 된다.
    REQUIRE(scene.Disconnect("leg", "pole") == ErrorCode::None);
    CHECK(scene.ChangesAre(
        {scene.Change(ChangeKind::Disconnected, "leg", "pole", scene.Bone("root"))}));
    CHECK(scene.Disconnect("leg", "pole") == ErrorCode::None && scene.result.changes.IsEmpty());
    CHECK(scene.Disconnect("leg", "hand") == ErrorCode::NotFound);
    CHECK(scene.HasParent("leg", "thigh"));

    REQUIRE(scene.Connect("leg", "pole", {scene.Bone("root")}) == ErrorCode::None);
    REQUIRE(scene.Disconnect("leg", "base") == ErrorCode::None);
    CHECK(scene.ChangesAre(
        {scene.Change(ChangeKind::Disconnected, "leg", "base", scene.Bone("calf_r")),
         scene.Change(ChangeKind::Disconnected, "leg", "end", scene.Bone("foot_r")),
         scene.Change(ChangeKind::Disconnected, "leg", "pole", scene.Bone("root"))}));
    CHECK(scene.HasParent("leg", "") && scene.Module("leg").connections.IsEmpty());
    // 자식은 그대로다.
    CHECK(scene.HasParent("toe", "leg"));
    CHECK(scene.IsConnected("toe", "base", {scene.Socket("leg/ankle")}));
}

// 모듈 rig에서 없어진 커넥터의 연결은 다른 명령이 건드리지 않고, 끊을 수는 있다.
TEST(ControlRigModuleCommands_OldProblemsStay) {
    Scene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.Add(scene.leg, "leg", scene.Bone("calf_l")) == ErrorCode::None);
    const double one = 1.0;
    (void)scene.Give("leg", "height", RigValueType::Float, Span<const double>(&one, 1));
    ControlRigModuleConnection lost(scene.env.allocator);
    lost.connector = scene.env.N("hand");
    ControlRigTarget target;
    target.kind = RigElementKind::Bone;
    target.name = scene.env.N("root");
    CHECK(lost.targets.TryPushBack(target));
    CHECK(scene.Module("leg").connections.TryPushBack(Move(lost)));
    REQUIRE(scene.Add(scene.toe, "toe", scene.Socket("hip_l")) == ErrorCode::None);
    CHECK(scene.result.changes.IsEmpty() && scene.Module("leg").values.Size() == 1);
    REQUIRE(scene.Rename("leg", "limb") == ErrorCode::None);
    CHECK(scene.result.changes.IsEmpty());
    CHECK(scene.IsConnected("limb", "hand", {scene.Bone("root")}));
    REQUIRE(scene.Disconnect("limb", "hand") == ErrorCode::None);
    CHECK(scene.IsConnected("limb", "hand", {}));
}

TEST(ControlRigModuleCommands_RemoveTakesTheDescendants) {
    Scene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.Add(scene.leg, "leg", scene.Bone("calf_l")) == ErrorCode::None);
    REQUIRE(scene.Add(scene.toe, "toe", scene.Socket("leg/ankle")) == ErrorCode::None);
    REQUIRE(scene.Add(scene.leg, "other", scene.Bone("calf_r")) == ErrorCode::None);
    REQUIRE(scene.Connect("other", "pole", {scene.Socket("leg/knee")}) == ErrorCode::None);
    scene.Bind("other", "speed", "toe", "speed");
    REQUIRE(scene.Compile(scene.rig) && scene.diagnostics.items.IsEmpty());

    CHECK(scene.Remove("arm") == ErrorCode::NotFound);
    REQUIRE(scene.Remove("leg") == ErrorCode::None);
    CHECK(scene.ModulesAre({"other"}) && scene.result.module == scene.env.N("leg"));
    CHECK(scene.ChangesAre(
        {scene.Change(ChangeKind::ModuleRemoved, "toe"),
         scene.Change(ChangeKind::Disconnected, "other", "pole", scene.Socket("leg/knee")),
         scene.Change(ChangeKind::BindingRemoved, "other", "speed")}));
    CHECK(scene.IsConnected("other", "pole", {}) && scene.Module("other").bindings.IsEmpty());
    CHECK(scene.IsConnected("other", "end", {scene.Bone("foot_r")}));

    // 마지막 모듈을 빼면 보통 rig다.
    REQUIRE(scene.Remove("other") == ErrorCode::None);
    CHECK(scene.ModulesAre({}) && scene.Compile(scene.rig));
}

TEST(ControlRigModuleCommands_MoveCutsLateLinks) {
    Scene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.Add(scene.leg, "a", scene.Bone("calf_l")) == ErrorCode::None);
    REQUIRE(scene.Add(scene.leg, "b", scene.Bone("calf_r")) == ErrorCode::None);
    REQUIRE(scene.Add(scene.toe, "c", scene.Socket("a/ankle")) == ErrorCode::None);
    REQUIRE(scene.Connect("b", "pole", {scene.Socket("a/knee")}) == ErrorCode::None);

    CHECK(scene.MoveTo("b", "d") == ErrorCode::NotFound);
    CHECK(scene.MoveTo("b", "", "d") == ErrorCode::NotFound);
    CHECK(scene.MoveTo("a", "a") == ErrorCode::CycleDetected);
    CHECK(scene.MoveTo("a", "c") == ErrorCode::CycleDetected);
    CHECK(scene.MoveTo("a", "", "a") == ErrorCode::InvalidArgument);
    CHECK(scene.MoveTo("b", "", "c") == ErrorCode::InvalidArgument);
    CHECK(scene.ModulesAre({"a", "b", "c"}));

    // 맨 뒤로 가면 b가 a보다 먼저 돈다.
    REQUIRE(scene.MoveTo("a", "") == ErrorCode::None);
    CHECK(scene.ModulesAre({"b", "c", "a"}));
    CHECK(scene.ChangesAre(
        {scene.Change(ChangeKind::Disconnected, "b", "pole", scene.Socket("a/knee"))}));
    CHECK(scene.HasParent("c", "a") && scene.IsConnected("c", "base", {scene.Socket("a/ankle")}));

    REQUIRE(scene.MoveTo("a", "", "b") == ErrorCode::None);
    CHECK(scene.ModulesAre({"a", "b", "c"}) && scene.result.changes.IsEmpty());
    REQUIRE(scene.MoveTo("b", "a", "c") == ErrorCode::None);
    CHECK(scene.ModulesAre({"a", "b", "c"}) && scene.HasParent("b", "a"));
    REQUIRE(scene.MoveTo("b", "a") == ErrorCode::None);
    CHECK(scene.ModulesAre({"a", "c", "b"}));
}

TEST(ControlRigModuleCommands_RenameFixesEveryMention) {
    Scene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.Add(scene.leg, "leg", scene.Bone("calf_l")) == ErrorCode::None);
    REQUIRE(scene.Add(scene.toe, "toe", scene.Socket("leg/ankle")) == ErrorCode::None);
    REQUIRE(scene.Add(scene.leg, "leg_r", scene.Bone("calf_r")) == ErrorCode::None);
    scene.Bind("toe", "speed", "leg", "speed");
    const double socket = static_cast<double>(RigElementKind::Socket);
    const Span<const double> kind(&socket, 1);
    (void)scene.Give("leg_r", "goal", RigValueType::Element, kind, "leg/knee");
    // 자기 것의 짧은 이름과 다른 모듈의 것은 그대로다.
    (void)scene.Give("leg", "goal", RigValueType::Element, kind, "knee");
    ControlRigVariable& focus = scene.Rig().variables[2];
    CHECK(focus.defaultValue.numbers.TryPushBack(socket));
    CHECK(focus.defaultValue.names.TryPushBack(scene.env.N("leg/ankle")));

    CHECK(scene.Rename("leg", "leg_r") == ErrorCode::AlreadyExists);
    CHECK(scene.Rename("leg", "a/b") == ErrorCode::InvalidArgument);
    CHECK(scene.Rename("leg", "") == ErrorCode::InvalidArgument);
    CHECK(scene.Rename("arm", "limb") == ErrorCode::NotFound);
    CHECK(focus.defaultValue.names[0] == scene.env.N("leg/ankle"));
    CHECK(scene.ModulesAre({"leg", "toe", "leg_r"}));

    REQUIRE(scene.Rename("leg", "limb") == ErrorCode::None);
    CHECK(scene.ModulesAre({"limb", "toe", "leg_r"}) && scene.result.changes.IsEmpty());
    CHECK(scene.result.module == scene.env.N("limb") && scene.HasParent("toe", "limb"));
    CHECK(scene.IsConnected("toe", "base", {scene.Socket("limb/ankle")}));
    CHECK(scene.Module("toe").bindings[0].sourceModule == scene.env.N("limb"));
    CHECK(scene.Module("leg_r").values[0].value.names[0] == scene.env.N("limb/knee"));
    CHECK(scene.Module("limb").values[0].value.names[0] == scene.env.N("knee"));
    CHECK(focus.defaultValue.names[0] == scene.env.N("limb/ankle"));
    CHECK(scene.IsConnected("leg_r", "end", {scene.Bone("foot_r")}));
    CHECK(scene.Compile(scene.rig) && scene.diagnostics.items.IsEmpty());

    // 같은 이름이면 그대로다.
    CHECK(scene.Rename("limb", "limb") == ErrorCode::None);
    CHECK(scene.result.module == scene.env.N("limb"));
}

TEST(ControlRigModuleCommands_ReplaceKeepsWhatFits) {
    Scene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.Add(scene.leg, "leg", scene.Socket("hip_l")) == ErrorCode::None);
    REQUIRE(scene.Connect("leg", "end", {scene.Bone("thigh_l")}) == ErrorCode::None);
    const double numbers[] = {4.0, 5.0, 6.0};
    (void)scene.Give("leg", "speed", RigValueType::Float, Span<const double>(numbers, 1));
    (void)scene.Give("leg", "offset", RigValueType::Vec3, numbers);
    REQUIRE(scene.Compile(scene.rig) && scene.diagnostics.items.IsEmpty());

    CHECK(scene.Replace("leg", ObjectHandle{}) == ErrorCode::NotFound);
    CHECK(scene.Replace("leg", scene.rig.object) == ErrorCode::InvalidArgument);
    CHECK(scene.Module("leg").rig.Handle() == scene.leg.object);

    // toe에는 base와 speed만 있다.
    REQUIRE(scene.Replace("leg", scene.toe.object) == ErrorCode::None);
    CHECK(scene.Module("leg").rig.Handle() == scene.toe.object);
    CHECK(scene.ChangesAre(
        {scene.Change(ChangeKind::Disconnected, "leg", "end", scene.Bone("thigh_l")),
         scene.Change(ChangeKind::ValueRemoved, "leg", "offset")}));
    CHECK(scene.IsConnected("leg", "base", {scene.Socket("hip_l")}));
    CHECK(scene.Module("leg").values.Size() == 1);

    // toe의 base는 본에 이을 수 없다.
    REQUIRE(scene.Add(scene.leg, "other", scene.Bone("calf_r")) == ErrorCode::None);
    REQUIRE(scene.Replace("other", scene.toe.object) == ErrorCode::None);
    CHECK(scene.Module("other").connections.IsEmpty() && scene.HasParent("other", ""));
}

// 컴파일하지 않은 rig가 있으면 이을 수는 없지만 나머지는 된다.
TEST(ControlRigModuleCommands_OnlyConnectingNeedsPrograms) {
    Scene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.Add(scene.leg, "leg", scene.Bone("calf_l")) == ErrorCode::None);
    scene.RigOf(scene.leg).program.Clear();
    CHECK(scene.Add(scene.toe, "toe", scene.Socket("hip_l")) == ErrorCode::NotReady);
    CHECK(scene.Connect("leg", "pole", {scene.Bone("root")}) == ErrorCode::NotReady);
    CHECK(scene.ModulesAre({"leg"}));
    CHECK(scene.Add(scene.toe, "toe") == ErrorCode::None);
    CHECK(scene.Rename("toe", "nail") == ErrorCode::None);
    CHECK(scene.MoveTo("nail", "leg") == ErrorCode::None && scene.HasParent("nail", "leg"));
    CHECK(scene.Replace("leg", scene.toe.object) == ErrorCode::None);
    CHECK(scene.Disconnect("leg", "base") == ErrorCode::None);
    CHECK(scene.Remove("leg") == ErrorCode::None && scene.ModulesAre({}));
}

// 바탕의 요소에 단 메타데이터의 요소도 고친다.
TEST(ControlRigModuleCommands_RenameFixesMetadata) {
    Scene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.Add(scene.leg, "leg", scene.Bone("calf_l")) == ErrorCode::None);
    ControlRigMetadata metadata(scene.env.allocator);
    metadata.name = scene.env.N("joints");
    metadata.type = RigValueType::Element;
    metadata.isArray = true;
    const double kinds[] = {static_cast<double>(RigElementKind::Socket),
                            static_cast<double>(RigElementKind::Bone)};
    CHECK(metadata.value.numbers.TryAppend(kinds));
    CHECK(metadata.value.names.TryPushBack(scene.env.N("leg/knee")));
    CHECK(metadata.value.names.TryPushBack(scene.env.N("root")));
    CHECK(scene.Rig().elements[0].metadata.TryPushBack(Move(metadata)));
    REQUIRE(scene.Rename("leg", "limb") == ErrorCode::None);
    const Array<Name>& names = scene.Rig().elements[0].metadata[0].value.names;
    CHECK(names[0] == scene.env.N("limb/knee") && names[1] == scene.env.N("root"));
}

// Name은 대소문자가 달라도 같지만 보이는 글자는 바뀐다.
TEST(ControlRigModuleCommands_RenameChangesTheCase) {
    Scene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.Add(scene.leg, "leg", scene.Bone("calf_l")) == ErrorCode::None);
    REQUIRE(scene.Add(scene.toe, "toe", scene.Socket("leg/ankle")) == ErrorCode::None);
    REQUIRE(scene.Rename("leg", "Leg") == ErrorCode::None);
    const auto hasText = [&](Name name, StringView text) noexcept {
        auto lease = scene.env.names.Acquire(name);
        return lease && lease.Value().View() == text;
    };
    CHECK(hasText(scene.Rig().modules[0].name, "Leg") && hasText(scene.result.module, "Leg"));
    CHECK(hasText(scene.Module("toe").parent, "Leg"));
    CHECK(hasText(scene.Module("toe").connections[0].targets[0].name, "Leg/ankle"));
    CHECK(scene.result.changes.IsEmpty() && scene.Compile(scene.rig));
}

// 저장하는 중인 rig는 바꾸지 않는다. 저장이 끝나면 된다.
TEST(ControlRigModuleCommands_WaitForTheSave) {
    Scene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.Add(scene.leg, "leg_l", scene.Bone("calf_l")) == ErrorCode::None);
    REQUIRE(scene.Add(scene.toe, "toe_l", scene.Socket("leg_l/ankle")) == ErrorCode::None);
    const ModuleListContent before = scene.Content();
    {
        auto pin = scene.Registry().PinForEncode(scene.Registry().OwnerAccess(), scene.rig.object);
        REQUIRE(pin);
        CHECK(scene.Add(scene.toe, "late") == ErrorCode::Busy);
        CHECK(scene.Rename("leg_l", "limb") == ErrorCode::Busy);
        CHECK(scene.MoveTo("toe_l", "") == ErrorCode::Busy);
        CHECK(scene.Disconnect("leg_l", "base") == ErrorCode::Busy);
        CHECK(scene.Replace("leg_l", scene.toe.object) == ErrorCode::Busy);
        CHECK(scene.Remove("toe_l") == ErrorCode::Busy);
        CHECK(scene.Content() == before && scene.result.changes.IsEmpty() &&
              scene.result.module.IsNone());
    }

    CHECK(scene.Rename("leg_l", "limb") == ErrorCode::None && !(scene.Content() == before));
}

// 모듈 넷이 서로를 가리키는 목록이다. 명령의 메모리는 failing에서 온다.
struct FailingScene final : Scene {
    FailingScene() noexcept : failing(system) {
        ready = ready && Add(leg, "leg_l", Bone("calf_l")) == ErrorCode::None &&
                Add(toe, "toe_l", Socket("leg_l/ankle")) == ErrorCode::None &&
                Add(leg, "other", Bone("calf_r")) == ErrorCode::None &&
                Connect("other", "pole", {Socket("leg_l/knee")}) == ErrorCode::None &&
                Add(toe, "last", Socket("hip_r")) == ErrorCode::None;
        if (!ready) {
            return;
        }

        Bind("other", "speed", "leg_l", "speed");
        // 초안은 요소의 배열의 할당자를 쓴다.
        Array<ControlRigElement> elements(failing);
        for (ControlRigElement& element : Rig().elements) {
            CHECK(elements.TryPushBack(Move(element)));
        }

        Rig().elements = Move(elements);
        ready = &Rig().elements.GetAllocator() == &failing;
    }

    // failing보다 오래 사는 것에 그 메모리가 남지 않게 한다.
    ~FailingScene() noexcept {
        while (Rig().modules.Size() != 0) {
            const Name name = Rig().modules[0].name;
            if (!RemoveControlRigModule(Context(), rig.object, name, result)) {
                platform::Fatal("Control rig test module cannot be removed");
            }
        }

        Rig().elements = Array<ControlRigElement>(env.allocator);
    }

    // 어느 할당이 실패해도 목록이 그대로이고, 모자라지 않으면 된다.
    template <typename Command>
    bool KeepsTheList(Command&& command) noexcept {
        const ModuleListContent before = Content();
        for (usize attempt = 1; attempt < 100000; ++attempt) {
            failing.FailFromAttempt(attempt);
            const ErrorCode error = command();
            failing.DisableFailure();
            if (error == ErrorCode::None) {
                return attempt > 1 && !(Content() == before);
            }

            if (error != ErrorCode::OutOfMemory || !(Content() == before) ||
                !result.changes.IsEmpty() || !result.module.IsNone()) {
                return false;
            }
        }

        return false;
    }

    SystemAllocator system;
    test::NFailAllocator failing;
};

TEST(ControlRigModuleCommands_ReplaceFailuresChangeNothing) {
    FailingScene scene;
    REQUIRE(scene.ready);
    CHECK(scene.KeepsTheList([&]() noexcept { return scene.Replace("leg_l", scene.toe.object); }));
    CHECK(scene.Module("leg_l").rig.Handle() == scene.toe.object);
    CHECK(scene.Module("leg_l").connections.IsEmpty());
}

TEST(ControlRigModuleCommands_AddFailuresChangeNothing) {
    FailingScene scene;
    REQUIRE(scene.ready);
    CHECK(scene.KeepsTheList(
        [&]() noexcept { return scene.Add(scene.leg, "leg_l", scene.Bone("calf_r")); }));
    CHECK(scene.IsConnected("leg_l_1", "end", {scene.Bone("foot_r")}));
}

TEST(ControlRigModuleCommands_ListFailuresChangeNothing) {
    FailingScene scene;
    REQUIRE(scene.ready);
    CHECK(scene.KeepsTheList([&]() noexcept { return scene.Rename("leg_l", "limb_l"); }));
    CHECK(scene.KeepsTheList([&]() noexcept { return scene.MoveTo("limb_l", ""); }));
    CHECK(scene.KeepsTheList([&]() noexcept { return scene.Disconnect("limb_l", "base"); }));
    CHECK(scene.KeepsTheList([&]() noexcept { return scene.Remove("limb_l"); }));
    CHECK(scene.ModulesAre({"other", "last"}));
}

TEST(ControlRigModuleCommands_MirrorFailuresChangeNothing) {
    FailingScene scene;
    REQUIRE(scene.ready);
    ControlRigModuleMirrorOptions options;
    options.search = "_l";
    options.replacement = "_r";
    CHECK(scene.KeepsTheList([&]() noexcept {
        return MirrorControlRigModule(scene.Context(), scene.rig.object, scene.env.N("leg_l"),
                                      options, scene.result)
            .Error();
    }));
    CHECK(scene.HasParent("toe_r", "leg_r"));
}

} // namespace control_rig_module_command_tests
