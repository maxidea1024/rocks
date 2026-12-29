#include "RigModuleRunScene.h"

#include <Base/InitializerList.h>

// 조립 rig의 인스턴스가 모듈들을 도는 시험이다(Docs/Design/ControlRig 18.7절).
using namespace rocks;
using namespace rocks::rig_test;

namespace rig_module_run_tests_file {

namespace {

constexpr RigElementKind Bone = RigElementKind::Bone;
constexpr RigElementKind Pivot = RigElementKind::Pivot;
constexpr RigElementKind Control = RigElementKind::Control;
constexpr RigElementKind Connector = RigElementKind::Connector;
constexpr uint32 NoModule = RigHierarchy::NoModule;

constexpr RigEvent Events[] = {RigEvent::Construction, RigEvent::PostConstruction,
                               RigEvent::PreForward, RigEvent::Forward, RigEvent::PostForward};

enum : int32 {
    Making,
    MadeAll,
    Before,
    Moving,
    After
};

// 모듈의 그래프처럼 짧은 이름으로 찾는다.
uint32 FindIn(RigModuleRunScene& scene, const RigExecutionContext& context, RigElementKind kind,
              StringView name) noexcept {
    return context.TryFindElement(RigElementRef{RigElementKey{kind, scene.Text(name)}});
}

} // namespace

// 이벤트 하나를 모든 모듈이 돈 뒤에 다음 이벤트로 간다.
TEST(RigModuleRuns_EveryModuleRunsBeforeTheNextEvent) {
    RigModuleRunScene scene;
    scene.action = [](RigModuleRunScene& owner, RigExecutionContext& context, int32 step) noexcept {
        owner.Note(step * 3 + static_cast<int32>(context.Module()) - (step < Before ? 0 : 6) + 1);
    };
    for (int32 step = After; step >= Making; --step) {
        scene.On(Events[step], step);
    }

    (void)scene.AddModule("a", "root");
    (void)scene.AddModule("b", "root");
    (void)scene.AddModule("c", "root");
    scene.Start();
    CHECK(scene.rig.HasEvent(RigEvent::Construction) && scene.rig.HasEvent(RigEvent::Forward) &&
          !scene.rig.HasEvent(RigEvent::Backward));
    CHECK(scene.Run(RigEvent::Construction).isComplete && scene.TakeCalls() == 123456);
    CHECK(scene.Run().isComplete && scene.TakeCalls() == 123456789);
    CHECK(scene.Run(RigEvent::Backward).isComplete && scene.TakeCalls() == 0);
}

// 이름을 붙인 이벤트는 그 이름을 가진 모든 모듈이 차례로 돈다.
TEST(RigModuleRuns_NamedEventsReachEveryModule) {
    RigModuleRunScene scene;
    scene.action = [](RigModuleRunScene& owner, RigExecutionContext& context, int32) noexcept {
        owner.Note(static_cast<int32>(context.Module()) + 1);
    };
    scene.On(RigEvent::Named, Moving, scene.Text("Recoil"));
    (void)scene.AddModule("a", "root");
    (void)scene.AddModule("still", "root", Bone, true);
    (void)scene.AddModule("b", "root");
    scene.Start();
    CHECK(scene.rig.HasEvent(RigEvent::Named, scene.Text("Recoil")) &&
          !scene.rig.HasEvent(RigEvent::Named, scene.Text("Jump")));
    CHECK(scene.rig.Execute(scene.Text("Recoil"), scene.Input()).isComplete);
    CHECK(scene.TakeCalls() == 13);
    CHECK(scene.rig.Execute(scene.Text("Jump"), scene.Input()).isComplete);
    CHECK(scene.TakeCalls() == 0);
}

// 모듈의 이름을 붙이면 그 모듈만 돈다. 글로 찾으면 이름 풀을 채우지 않는다.
TEST(RigModuleRuns_NamedEventsCanRunOneModule) {
    using Scene = RigModuleRunScene;
    RigModuleRunScene scene;
    scene.action = [](RigModuleRunScene& owner, RigExecutionContext& context, int32) noexcept {
        owner.Note(static_cast<int32>(context.Module()) + 1);
    };
    scene.On(RigEvent::Named, Moving, scene.Text("Recoil"));
    const uint32 a = scene.AddModule("a", "root");
    (void)scene.AddModule("still", "root", Bone, true);
    const uint32 b = scene.AddModule("b", "root");
    scene.Receive(a, Scene::Speed, NoModule);
    scene.Start();
    const ControlRigData& data = *scene.data;
    const ControlRigEventTarget every = data.FindEvent(StringView("Recoil"));
    CHECK(every.IsFound() && every.module == NoModule);
    const ControlRigEventTarget one = data.FindEvent(StringView("b/Recoil"));
    CHECK(one.event == scene.Text("Recoil") && one.module == b);
    CHECK(!scene.names.TryFind("b/Recoil"));
    for (const StringView missing :
         {"", "/", "b/", "/Recoil", "c/Recoil", "b/Jump", "still/Recoil", "a/b/Recoil", "Jump"}) {
        CHECK(!data.FindEvent(missing).IsFound());
    }

    CHECK(scene.rig.Execute(every, scene.Input()).isComplete && scene.TakeCalls() == 13);
    // 받는 변수는 돌지 않는 모듈의 것도 옮긴다.
    scene.Pace() = 9.0;
    CHECK(scene.rig.Execute(one, scene.Input()).isComplete && scene.TakeCalls() == 3);
    CHECK(scene.SpeedOf(a) == 9.0);
    const ControlRigEventTarget named = data.FindEvent(scene.Text("a/Recoil"));
    CHECK(named.module == a && !data.FindEvent(Name()).IsFound());
    CHECK(scene.rig.Execute(named, scene.Input()).isComplete && scene.TakeCalls() == 1);
}

// 게임이 모듈의 변수에서 읽은 요소는 모듈 밖에서도 뜻이 있는 이름으로 풀 수 있다.
TEST(RigModuleRuns_KeysResolveInTheirModule) {
    RigModuleRunScene scene;
    const uint32 a = scene.AddModule("a", "root");
    const uint32 b = scene.AddModule("b", "root");
    scene.Start();
    CHECK(scene.Run(RigEvent::Construction).isComplete);
    const auto resolve = [&](uint32 module, RigElementKind kind, StringView name) noexcept {
        const uint32 variable = module == NoModule ? 0 : scene.data->modules[module].firstVariable;
        return scene.rig.ResolveKey(variable, RigElementRef{{kind, scene.Text(name)}});
    };
    const auto key = [&](RigElementKind kind, StringView name) noexcept {
        return RigElementKey{kind, scene.Text(name)};
    };
    CHECK(resolve(a, Control, "foot") == key(Control, "a/foot"));
    CHECK(resolve(b, Control, "foot") == key(Control, "b/foot"));
    CHECK(resolve(b, Control, "a/foot") == key(Control, "a/foot"));
    CHECK(resolve(b, RigElementKind::Connector, "base") == key(Bone, "root"));
    // 이은 것이 없거나 없는 요소면 그대로다.
    CHECK(resolve(b, RigElementKind::Connector, "aim") == key(RigElementKind::Connector, "aim"));
    CHECK(resolve(a, Control, "hand") == key(Control, "hand"));
    CHECK(resolve(NoModule, Control, "foot") == key(Control, "foot"));
    // 이미 풀린 요소는 어느 모듈의 변수에 있든 같다.
    const RigElementRef found = scene.rig.Hierarchy().Reference(scene.Find(Control, "a/foot"));
    CHECK(scene.rig.ResolveKey(scene.data->modules[b].firstVariable, found) == found.key);
    CHECK(scene.rig.ResolveKey(0, RigElementRef{{Control, scene.Text("foot")}, NoElement, b}) ==
          key(Control, "b/foot"));
}

// 주는 쪽에서 아직 찾지 못한 요소도 받는 쪽의 같은 이름이 되지 않는다.
TEST(RigModuleRuns_MissingElementsKeepTheirModule) {
    using Scene = RigModuleRunScene;
    RigModuleRunScene scene;
    scene.action = [](RigModuleRunScene& owner, RigExecutionContext& context, int32) noexcept {
        const auto target = owner.VariableOf(1, Scene::Target).Get<RigElementRef>();
        if (context.Module() == 1) {
            owner.Note(context.TryFindElement(target) == NoElement ? 1 : 2);
        }
    };
    scene.On(RigEvent::Forward, Moving);
    const uint32 a = scene.AddModule("a", "root");
    const uint32 b = scene.AddModule("b", "root");
    // eye는 b에만 있다. a는 aim을 잇지 않았다.
    scene.Connect(b, "aim", "root");
    scene.Receive(b, Scene::Target, a, Scene::Target);
    scene.Start();
    CHECK(scene.Run(RigEvent::Construction).isComplete);
    CHECK(scene.Find(Pivot, "a/eye") == NoElement && scene.Find(Pivot, "b/eye") != NoElement);
    RigElementRef& given = scene.VariableOf(a, Scene::Target).Get<RigElementRef>();
    given = RigElementRef{{Pivot, scene.Text("eye")}};
    CHECK(scene.Run().isComplete && scene.TakeCalls() == 1);
    given = RigElementRef{{RigElementKind::Connector, scene.Text("aim")}};
    CHECK(scene.Run().isComplete && scene.TakeCalls() == 1);
    given = RigElementRef{{RigElementKind::Connector, scene.Text("base")}};
    CHECK(scene.Run().isComplete && scene.TakeCalls() == 2);
}

// 바탕에서 받은 요소는 같은 이름의 자기 요소가 되지 않는다. 계층을 다시 만든 뒤에도 그렇다.
TEST(RigModuleRuns_BaseElementsStayInTheBase) {
    using Scene = RigModuleRunScene;
    RigModuleRunScene scene;
    scene.action = [](RigModuleRunScene& owner, RigExecutionContext& context, int32) noexcept {
        if (context.Module() != NoModule) {
            const uint32 module = context.Module();
            const auto target = owner.VariableOf(module, Scene::Target).Get<RigElementRef>();
            const uint32 found = context.TryFindElement(target);
            CHECK(found != NoElement && found == owner.Find(Pivot, "hip"));
            CHECK(FindIn(owner, context, Pivot, "hip") != found);
            ++owner.calls;
        }
    };
    scene.On(RigEvent::Forward, Moving);
    (void)scene.Pivot("hip", 0, At(5.0, 0.0, 0.0));
    const uint32 goal =
        scene.own.Variable(scene.Text("goal"), scene.own.Element(Pivot, scene.Text("hip")), true)
            .Index();
    for (const StringView name : {"a", "b"}) {
        scene.Receive(scene.AddModule(name, "root"), Scene::Target, NoModule, goal);
    }

    scene.Start();
    CHECK(scene.Run(RigEvent::Construction).isComplete);
    // 그래프에 적은 이름으로도, 찾은 요소로도 같다.
    CHECK(scene.Run().isComplete && scene.TakeCalls() == 2);
    scene.VariableOf(NoModule, goal).Get<RigElementRef>() =
        scene.rig.Hierarchy().Reference(scene.Find(Pivot, "hip"));
    CHECK(scene.Run().isComplete && scene.TakeCalls() == 2);
    CHECK(scene.Run(RigEvent::Construction).isComplete);
    CHECK(scene.Run().isComplete && scene.TakeCalls() == 2);
    // 번호가 다른 요소의 것이 되어도 이름으로 다시 찾는다.
    scene.VariableOf(NoModule, goal).Get<RigElementRef>().lastFound = scene.Find(Pivot, "a/hip");
    CHECK(scene.Run().isComplete && scene.TakeCalls() == 2);
}

// 에셋에 적은 메타데이터의 요소도 적은 모듈의 이름으로 읽는다.
TEST(RigModuleRuns_AssetMetadataKeepsItsModule) {
    RigModuleRunScene scene;
    scene.metadataTarget = scene.Text("foot");
    scene.action = [](RigModuleRunScene& owner, RigExecutionContext& context, int32) noexcept {
        const RigHierarchy& hierarchy = context.Hierarchy();
        RigValueView value;
        // 도는 모듈과 상관없이 a의 것이다.
        REQUIRE(hierarchy.FindMetadata(owner.Find(Pivot, "a/hip"), owner.Text("goal"), value, 0));
        CHECK(context.FindElement(value.Get<RigElementRef>()) == owner.Find(Control, "a/foot"));
        ++owner.calls;
    };
    scene.On(RigEvent::Forward, Moving);
    (void)scene.AddModule("a", "root");
    (void)scene.AddModule("b", "root");
    scene.Start();
    CHECK(scene.Run(RigEvent::Construction).isComplete);
    CHECK(scene.Run().isComplete && scene.TakeCalls() == 2);
}

// 에셋의 요소는 그 모듈의 Construction 바로 앞에 들어간다. 앞 모듈이 만든 것에 붙을 수 있다.
TEST(RigModuleRuns_ElementsEnterRightBeforeTheirModule) {
    RigModuleRunScene scene;
    scene.action = [](RigModuleRunScene& owner, RigExecutionContext& context, int32) noexcept {
        RigHierarchy& rig = context.Hierarchy();
        // 짧은 이름은 자기 것이다.
        const uint32 foot = FindIn(owner, context, Control, "foot");
        REQUIRE(foot != NoElement && rig.ModuleOf(foot) == context.Module());
        CHECK(rig.ControlValue(foot, RigPoseKind::Initial).AsFloat() == 2.0);
        if (context.Module() == 0) {
            CHECK(FindIn(owner, context, Control, "b/foot") == NoElement);
            const auto tip =
                context.Builder()->AddSocket(owner.Text("a/tip"), foot, At(0.0, 0.0, 4.0));
            REQUIRE(tip);
            CHECK(context.Builder()->SetModule(tip.Value(), 0, owner.Text("tip")));
        } else {
            CHECK(FindIn(owner, context, Control, "a/foot") != NoElement);
        }
    };
    scene.On(RigEvent::Construction, Making);
    (void)scene.AddModule("a", "root");
    const uint32 b = scene.AddModule("b", "a/tip", RigElementKind::Socket);
    scene.Connect(b, "aim", "root");
    scene.Start();
    REQUIRE(scene.Run(RigEvent::Construction).isComplete);
    const RigHierarchy& rig = scene.rig.Hierarchy();
    // root와 tip, a의 둘, b의 셋이다. a는 aim을 잇지 않아 eye가 없다.
    CHECK(rig.ElementCount() == 7 && scene.Find(Pivot, "a/eye") == NoElement);
    const uint32 hip = scene.Find(Pivot, "b/hip");
    const uint32 eye = scene.Find(Pivot, "b/eye");
    REQUIRE(hip != NoElement && eye != NoElement);
    CHECK(rig.FirstParent(hip) == scene.Find(RigElementKind::Socket, "a/tip") &&
          rig.FirstParent(eye) == scene.Find(Bone, "root"));
    // root(10,0,0) + a/hip(1,2,0) + a/foot(0,0,3)와 그 값(X로 2) + tip(0,0,4) + b/hip(1,2,0)
    CHECK(NearTransform(rig.Transform(hip, RigSpace::Global), At(14.0, 4.0, 7.0)));
    CHECK(NearTransform(rig.Transform(eye, RigSpace::Global), At(10.0, 7.0, 0.0)));
    CHECK(rig.ShortName(hip) == scene.Text("hip") && rig.ModuleOf(hip) == b);
    // 에셋의 태그는 그 모듈이 단 것이다.
    CHECK(rig.HasTag(hip, scene.Text("leg"), b) && !rig.HasTag(hip, scene.Text("leg")) &&
          !rig.HasTag(hip, scene.Text("leg"), 0));

    // 다시 만들어도 같고, 지킨 컨트롤은 전체 이름으로 돌아온다.
    CHECK(scene.rig.SetControlValue(scene.Text("b/foot"), RigControlType::Float,
                                    RigControlValue::FromFloat(6.0)));
    REQUIRE(scene.Run(RigEvent::Construction).isComplete);
    CHECK(rig.ElementCount() == 7);
    CHECK(rig.ControlValue(scene.Find(Control, "b/foot")).AsFloat() == 6.0 &&
          rig.ControlValue(scene.Find(Control, "a/foot")).AsFloat() == 2.0);
}

// 이을 것이 없는 모듈과 그 모듈의 요소에 이은 모듈은 쉰다. 다른 모듈은 돈다.
TEST(RigModuleRuns_UnconnectedModulesRest) {
    RigLogCapture logs;
    logs.Find(0, "module \"tail\": the module does not run: a required connector");
    logs.Find(1, "module \"tip\": the module does not run: a required connector");
    logs.Find(2, "module \"loose\": the module does not run: a required connector");
    logs.Find(3, "does not run");
    RigModuleRunScene scene;
    scene.action = [](RigModuleRunScene& owner, RigExecutionContext& context, int32) noexcept {
        owner.Note(static_cast<int32>(context.Module()) + 1);
    };
    scene.On(RigEvent::Construction, Making);
    scene.On(RigEvent::Forward, Moving);
    (void)scene.AddModule("tail", "tail_01");
    (void)scene.AddModule("tip", "tail/hip", Pivot);
    (void)scene.AddModule("loose", "");
    (void)scene.AddModule("leg", "root");
    scene.Start();
    for (uint32 round = 0; round < 3; ++round) {
        CHECK(scene.Run(RigEvent::Construction).isComplete && scene.TakeCalls() == 4);
        CHECK(scene.Run().isComplete && scene.TakeCalls() == 4);
        CHECK(scene.rig.Hierarchy().ElementCount() == 3);
        scene.rig.LogNewFailures();
    }

    CHECK(logs.Count(0) == 1 && logs.Count(1) == 1 && logs.Count(2) == 1 && logs.Count(3) == 3);
}

// 자리가 없는 요소에는 붙지 못한다.
TEST(RigModuleRuns_CurvesCannotCarryAModule) {
    RigModuleRunScene scene;
    CHECK(scene.builder.AddCurve(scene.Text("smile")));
    (void)scene.AddModule("a", "smile", RigElementKind::Curve);
    const uint32 b = scene.AddModule("b", "root");
    scene.Connect(b, "aim", "smile", RigElementKind::Curve);
    scene.Start();
    CHECK(scene.Run().isComplete);
    CHECK(scene.Find(Pivot, "a/hip") == NoElement && scene.Find(Pivot, "b/hip") != NoElement &&
          scene.Find(Pivot, "b/eye") == NoElement);
}

// 만든 뒤에 잇는 커넥터는 뒤 모듈이 만든 것에도 이어진다. Construction에서는 읽지 못한다.
TEST(RigModuleRuns_LateConnectorsWaitForEveryModule) {
    RigModuleRunScene scene;
    scene.action = [](RigModuleRunScene& owner, RigExecutionContext& context, int32 step) noexcept {
        if (context.Module() != 0) {
            return;
        }

        const RigElementRef late{RigElementKey{Connector, owner.Text("late")}};
        const uint32 found = context.FindElement(late);
        CHECK(step == Making ? found == NoElement
                             : found != NoElement &&
                                   context.Hierarchy().Key(found).name == owner.Text("b/hip"));
    };
    for (int32 step = Making; step <= After; ++step) {
        scene.On(Events[step], step);
    }

    const uint32 a = scene.AddModule("a", "root");
    (void)scene.AddModule("b", "root");
    scene.Connect(a, "late", "b/hip", Pivot, true);
    scene.Start();
    const RigExecuteResult made = scene.Run(RigEvent::Construction);
    CHECK(made.isComplete && made.failureCount == 1 && made.firstFailure.module == a &&
          made.firstFailure.error == RigNodeError::NotAllowed);
    const RigExecuteResult ran = scene.Run();
    CHECK(ran.isComplete && ran.failureCount == 0);
}

// 꼭 이어야 하는 것이 만든 뒤에도 없으면 PostConstruction부터 돌지 않는다. 요소는 남는다.
TEST(RigModuleRuns_MissingLateConnectorsStopAfterConstruction) {
    RigLogCapture logs;
    logs.Find(0, "module \"b\": the module stops after the construction");
    logs.Find(1, "stops after the construction");
    RigModuleRunScene scene;
    scene.needsLate = true;
    scene.action = [](RigModuleRunScene& owner, RigExecutionContext& context, int32 step) noexcept {
        owner.Note(step * 2 + static_cast<int32>(context.Module()) - (step == Making ? 0 : 2) + 1);
    };
    scene.On(RigEvent::Construction, Making);
    scene.On(RigEvent::Forward, Moving);
    const uint32 a = scene.AddModule("a", "root");
    const uint32 b = scene.AddModule("b", "root");
    scene.Connect(a, "late", "b/hip", Pivot, true);
    scene.Connect(b, "late", "nowhere", Bone, true);
    scene.Start();
    CHECK(scene.Run(RigEvent::Construction).isComplete && scene.TakeCalls() == 12);
    CHECK(scene.Run().isComplete && scene.TakeCalls() == 5);
    CHECK(scene.Find(Pivot, "b/hip") != NoElement);
    scene.rig.LogNewFailures();
    CHECK(logs.Count(0) == 1 && logs.Count(1) == 1);
}

// 받는 변수는 이벤트마다, 이벤트가 없는 모듈까지 차례로 옮긴다.
TEST(RigModuleRuns_VariablesPassThroughQuietModules) {
    RigModuleRunScene scene;
    scene.action = [](RigModuleRunScene& owner, RigExecutionContext& context, int32 step) noexcept {
        if (context.Module() == 2) {
            owner.calls = static_cast<int64>(owner.SpeedOf(2));
            // 고쳐도 다음 이벤트 앞에 덮인다.
            owner.VariableOf(2, RigModuleRunScene::Speed).Get<double>() = -1.0;
        } else if (step == Before && owner.mode == 1) {
            owner.VariableOf(0, RigModuleRunScene::Speed).Get<double>() = 30.0;
        }
    };
    for (int32 step = Making; step <= After; ++step) {
        scene.On(Events[step], step);
    }

    const uint32 a = scene.AddModule("a", "root");
    const uint32 b = scene.AddModule("b", "root", Bone, true);
    const uint32 c = scene.AddModule("c", "root");
    // 돌지 않는 모듈도 지나간다.
    const uint32 lost = scene.AddModule("lost", "nowhere");
    const uint32 d = scene.AddModule("d", "root", Bone, true);
    using Scene = RigModuleRunScene;
    scene.Receive(a, Scene::Speed, NoModule);
    scene.Receive(b, Scene::Speed, a, Scene::Speed);
    scene.Receive(c, Scene::Speed, b, Scene::Speed);
    scene.Receive(lost, Scene::Speed, b, Scene::Speed);
    scene.Receive(d, Scene::Speed, lost, Scene::Speed);
    scene.Start();
    CHECK(scene.data->ReceivesValue(scene.data->modules[c].firstVariable + Scene::Speed) &&
          !scene.data->ReceivesValue(scene.data->modules[c].firstVariable + Scene::Log) &&
          !scene.data->ReceivesValue(0));
    CHECK(scene.rig.FindVariable(scene.Text("d/speed")) ==
          scene.data->modules[d].firstVariable + Scene::Speed);
    CHECK(scene.Run(RigEvent::Construction).isComplete && scene.TakeCalls() == 5);
    scene.Pace() = 8.0;
    CHECK(scene.Run().isComplete && scene.TakeCalls() == 8);
    CHECK(scene.SpeedOf(b) == 8.0 && scene.SpeedOf(lost) == 8.0 && scene.SpeedOf(d) == 8.0);

    // a가 받지 않고 스스로 정하면 다음 모듈이 같은 이벤트에서 받는다.
    CHECK(scene.modules[a].bindings.TryPopBack());
    scene.Start();
    CHECK(scene.Run(RigEvent::Construction).isComplete && scene.TakeCalls() == 1);
    scene.mode = 1;
    CHECK(scene.Run().isComplete && scene.TakeCalls() == 30 && scene.SpeedOf(d) == 30.0);
}

// 요소는 주는 쪽의 이름으로 풀어 옮긴다. 두 모듈의 foot이 섞이지 않는다.
TEST(RigModuleRuns_ElementsKeepTheirModuleWhenTheyMove) {
    using Scene = RigModuleRunScene;
    RigModuleRunScene scene;
    scene.action = [](RigModuleRunScene& owner, RigExecutionContext& context, int32) noexcept {
        RigElementRef& target =
            owner.VariableOf(context.Module(), Scene::Target).Get<RigElementRef>();
        if (context.Module() == 0) {
            target = RigElementRef{RigElementKey{Control, owner.Text("foot")}};
        } else {
            CHECK(target.key == (RigElementKey{Control, owner.Text("a/foot")}));
            CHECK(context.FindElement(target) ==
                  context.Hierarchy().Find(RigElementKey{Control, owner.Text("a/foot")}));
            ++owner.calls;
        }
    };
    scene.On(RigEvent::Forward, Moving);
    const uint32 a = scene.AddModule("a", "root");
    const uint32 b = scene.AddModule("b", "root");
    scene.Receive(b, Scene::Target, a, Scene::Target);
    scene.Start();
    CHECK(scene.Run().isComplete && scene.TakeCalls() == 1);
}

// 연결하거나 Reset하면 기본값에 모듈 목록의 값을 얹은 것이다.
TEST(RigModuleRuns_ResetGivesTheListedValues) {
    RigModuleRunScene scene;
    const uint32 a = scene.AddModule("a", "root");
    const uint32 b = scene.AddModule("b", "root");
    scene.Give(b, 4.0);
    scene.Start();
    CHECK(scene.SpeedOf(a) == 1.0 && scene.SpeedOf(b) == 4.0);
    scene.VariableOf(a, RigModuleRunScene::Speed).Get<double>() = 9.0;
    scene.VariableOf(b, RigModuleRunScene::Speed).Get<double>() = 9.0;
    CHECK(scene.Run(RigEvent::Construction).isComplete);
    CHECK(scene.SpeedOf(a) == 9.0 && scene.SpeedOf(b) == 9.0);
    CHECK(scene.rig.Reset());
    CHECK(scene.SpeedOf(a) == 1.0 && scene.SpeedOf(b) == 4.0 &&
          scene.rig.IsConstructionRequested());
}

// 한도 하나를 모든 모듈이 나눠 쓴다. 넘은 모듈에서 멈추고 뒤는 돌지 않는다.
TEST(RigModuleRuns_ModulesShareTheLimit) {
    RigLogCapture logs;
    logs.Find(0, "module \"b\": event Forward stopped at the instruction limit");
    logs.Find(1, "module \"c\": event Construction stopped at the instruction limit");
    logs.Find(2, "stopped at the instruction limit");
    RigModuleRunScene scene;
    scene.action = [](RigModuleRunScene& owner, RigExecutionContext& context, int32) noexcept {
        if (context.Spend(100)) {
            owner.Note(static_cast<int32>(context.Module()) + 1);
        }
    };
    scene.On(RigEvent::Construction, Making);
    scene.On(RigEvent::Forward, Moving);
    for (const StringView name : {"a", "b", "c"}) {
        (void)scene.AddModule(name, "root");
    }

    scene.Receive(1, RigModuleRunScene::Speed, NoModule);
    scene.Start();
    const RigExecuteResult made = scene.Run(RigEvent::Construction);
    const RigExecuteResult ran = scene.Run();
    CHECK(made.isComplete && ran.isComplete && scene.TakeCalls() == 123123);
    CHECK(ran.instructionCount > 300 && made.instructionCount > 300);

    // 한도가 어디에 걸려도 앞 모듈까지만 돈다.
    RigExecuteInput input = scene.Input();
    int64 last = 0;
    for (input.maxInstructions = 0; input.maxInstructions <= ran.instructionCount;
         ++input.maxInstructions) {
        const RigExecuteResult limited = scene.rig.Execute(RigEvent::Forward, input);
        const int64 calls = scene.TakeCalls();
        CHECK(limited.isComplete == (input.maxInstructions == ran.instructionCount));
        CHECK(limited.instructionCount <= input.maxInstructions);
        CHECK(calls >= last && (calls == 0 || calls == 1 || calls == 12 || calls == 123));
        CHECK(limited.isComplete == (calls == 123));
        last = calls;
    }

    scene.rig.LogNewFailures();
    CHECK(logs.Count(0) == 1 && logs.Count(2) == 3);
    input.maxInstructions = 250;
    CHECK(!scene.rig.Execute(RigEvent::Construction, input).isComplete);
    CHECK(scene.TakeCalls() == 12 && scene.rig.IsConstructionStopped() &&
          scene.rig.ConstructionSerial() == 0);
    scene.rig.LogNewFailures();
    CHECK(logs.Count(1) == 1);
    CHECK(scene.Run().isComplete && scene.TakeCalls() == 123123);
}

// 오류는 모듈마다 따로 알린다. 프로그램이 같아 노드의 번호도 같다.
TEST(RigModuleRuns_FailuresNameTheirModule) {
    RigLogCapture logs;
    logs.Find(0, ", module \"a\": node 0 (Test.Action) failed");
    logs.Find(1, ", module \"b\": node 0 (Test.Action) failed");
    logs.Find(2, "failed");
    RigModuleRunScene scene;
    scene.action = [](RigModuleRunScene& owner, RigExecutionContext& context, int32) noexcept {
        (void)context.FindElement(RigElementRef{RigElementKey{Bone, owner.Text("hand")}});
    };
    scene.On(RigEvent::Forward, Moving);
    const uint32 a = scene.AddModule("a", "root");
    (void)scene.AddModule("b", "root");
    scene.Start();
    for (uint32 round = 0; round < 3; ++round) {
        const RigExecuteResult ran = scene.Run();
        CHECK(ran.isComplete && ran.failureCount == 2);
        CHECK(ran.firstFailure.module == a && ran.firstFailure.node == 0 &&
              ran.firstFailure.error == RigNodeError::MissingElement);
        scene.rig.LogNewFailures();
        scene.rig.RequestConstruction();
    }

    CHECK(logs.Count(0) == 1 && logs.Count(1) == 1 && logs.Count(2) == 2);
}

// 메시의 본이 모듈의 요소와 이름이 같다. 읽을 때는 알 수 없다.
TEST(RigModuleRuns_TakenNamesStopTheModule) {
    RigLogCapture logs;
    logs.Find(0, "module \"b\": the module does not run: the rig already has an item");
    RigModuleRunScene scene;
    scene.action = [](RigModuleRunScene& owner, RigExecutionContext& context, int32) noexcept {
        owner.Note(static_cast<int32>(context.Module()) + 1);
        if (context.Module() == 0) {
            CHECK(context.Builder()->AddControl(owner.Text("b/foot"), 0, RigControlSettings()));
        }
    };
    scene.On(RigEvent::Construction, Making);
    (void)scene.AddModule("a", "root");
    (void)scene.AddModule("b", "root");
    (void)scene.AddModule("c", "root");
    scene.Start();
    CHECK(scene.Run(RigEvent::Construction).isComplete && scene.TakeCalls() == 13);
    // 일부만 들어가지 않는다.
    CHECK(scene.Find(Pivot, "b/hip") == NoElement && scene.Find(Pivot, "c/hip") != NoElement);
    scene.rig.LogNewFailures();
    CHECK(logs.Count(0) == 1);
}

// 넣지 않을 요소의 이름은 누가 가져도 된다.
TEST(RigModuleRuns_LeftOutElementsNeedNoRoom) {
    RigModuleRunScene scene;
    CHECK(scene.builder.AddPivot(scene.Text("a/eye"), NoElement, At(0.0, 0.0, 0.0)));
    const uint32 a = scene.AddModule("a", "root");
    scene.Start();
    CHECK(scene.Run(RigEvent::Construction).isComplete);
    CHECK(scene.Find(Pivot, "a/hip") != NoElement);
    scene.Connect(a, "aim", "root");
    scene.Start();
    CHECK(scene.Run(RigEvent::Construction).isComplete);
    CHECK(scene.Find(Pivot, "a/hip") == NoElement);
}

TEST(RigModuleRuns_TooManyElementsStopTheModule) {
    RigLogCapture logs;
    logs.Find(0, "module \"b\": the module does not run: the rig has too many items");
    RigModuleRunScene scene;
    // aim을 잇지 않아 모듈마다 둘이다. a의 것까지 들어가고 b의 것은 들어가지 않는다.
    while (scene.hierarchy.ElementCount() < RigHierarchy::MaxElements - 3) {
        // 이름 풀의 한도에 닿지 않게 종류 둘이 이름을 함께 쓴다.
        const uint32 count = scene.hierarchy.ElementCount();
        const Name name = scene.Numbered("c", count / 2);
        REQUIRE(count % 2 == 0 ? scene.builder.AddCurve(name)
                               : scene.builder.AddPivot(name, NoElement, At(0.0, 0.0, 0.0)));
    }

    (void)scene.AddModule("a", "root");
    (void)scene.AddModule("b", "root");
    scene.Start();
    CHECK(scene.Run().isComplete);
    CHECK(scene.Find(Pivot, "a/hip") != NoElement && scene.Find(Pivot, "b/hip") == NoElement);
    scene.rig.LogNewFailures();
    CHECK(logs.Count(0) == 1);
}

// 모듈이 만든 본은 메시의 본이 아니다.
TEST(RigModuleRuns_BonesNamedLikeTheMeshAreReported) {
    RigLogCapture logs;
    logs.Find(0, "module \"a\": the bone has the name of a mesh bone");
    logs.Find(1, "the name of a mesh bone");
    RigModuleRunScene scene;
    scene.action = [](RigModuleRunScene& owner, RigExecutionContext& context, int32) noexcept {
        for (const StringView name : {"root", "extra"}) {
            const Name full = owner.Full(owner.Text("a"), owner.Text(name));
            const auto added = context.Builder()->AddBone(full, NoElement, At(0.0, 0.0, 0.0));
            REQUIRE(added);
            CHECK(context.Builder()->SetModule(added.Value(), 0, owner.Text(name)));
        }
    };
    scene.On(RigEvent::Construction, Making);
    (void)scene.AddModule("a", "root");
    const ControlRigBone mesh[] = {{scene.Text("root"), -1, At(10.0, 0.0, 0.0), false}};
    auto made = ControlRigBones::Create(mesh, Span<const Name>(), scene.allocator);
    REQUIRE(made);
    scene.bones = Move(made.Value());
    scene.Start();
    for (uint32 round = 0; round < 2; ++round) {
        CHECK(scene.Run(RigEvent::Construction).isComplete);
        scene.rig.LogNewFailures();
    }

    CHECK(logs.Count(0) == 1 && logs.Count(1) == 1);
}

// 조작 이벤트는 끌고 있는 컨트롤의 모듈만 돈다.
TEST(RigModuleRuns_InteractionRunsOnlyTheDraggedModules) {
    RigModuleRunScene scene;
    scene.action = [](RigModuleRunScene& owner, RigExecutionContext& context, int32) noexcept {
        owner.Note(static_cast<int32>(context.Module()) + 1);
    };
    scene.On(RigEvent::Interaction, Moving);
    (void)scene.Control("all", NoElement, RigControlType::Float);
    for (const StringView name : {"a", "b", "c"}) {
        (void)scene.AddModule(name, "root");
    }

    scene.Start();
    const auto drag = [&](std::initializer_list<StringView> controls) noexcept {
        Array<Name> list(scene.allocator);
        for (const StringView control : controls) {
            CHECK(list.TryPushBack(scene.Text(control)));
        }

        RigExecuteInput input = scene.Input();
        input.draggedControls = list.View();
        CHECK(scene.rig.Execute(RigEvent::Interaction, input).isComplete);
        return scene.TakeCalls();
    };
    CHECK(drag({}) == 0 && drag({"all"}) == 0 && drag({"none"}) == 0);
    CHECK(drag({"b/foot"}) == 2 && drag({"c/foot", "all", "a/foot"}) == 13);
}

namespace {

// 상태, 변수, 컨트롤과 자세를 모두 바꾸며 도는 조립 rig다.
void BuildBusyRig(RigModuleRunScene& scene) noexcept {
    scene.action = [](RigModuleRunScene& owner, RigExecutionContext& context, int32 step) noexcept {
        RigHierarchy& rig = context.Hierarchy();
        const uint32 module = context.Module();
        if (step == Making) {
            const Name full = owner.Full(rig.ModuleName(module), owner.Text("toe"));
            const auto toe = context.Builder()->AddBone(
                full, FindIn(owner, context, Control, "foot"), At(2.0, 0.0, 0.0));
            REQUIRE(toe);
            CHECK(context.Builder()->SetModule(toe.Value(), module, owner.Text("toe")));
            return;
        }

        const uint32 toe = FindIn(owner, context, Bone, "toe");
        REQUIRE(toe != NoElement);
        Transform3d place = rig.Transform(toe, RigSpace::Local);
        place.translation.x += 1.5;
        CHECK(rig.SetTransform(toe, place, RigSpace::Local));
    };
    scene.On(RigEvent::Construction, Making);
    RigTestTables& t = scene.limb;
    t.Event(RigEvent::Forward);
    (void)t.Call("Test.Action", t.Constant(RigValueType::Int, Moving));
    for (const StringView key : {"Test.KeptCount", "Test.Count"}) {
        const RigOperand count = t.Work(RigValueType::Float);
        (void)t.Call(key, count, t.Work(RigValueType::Bool));
        (void)t.Call("Test.Append",
                     RigOperand::Make(RigOperandTable::Variable, RigModuleRunScene::Log), count);
    }

    (void)t.Emit(RigOpcode::End);
    (void)scene.AddModule("a", "root");
    const uint32 b = scene.AddModule("b", "a/toe", Bone);
    const uint32 c = scene.AddModule("c", "b/foot", Control);
    scene.Connect(c, "aim", "a/hip", Pivot);
    scene.Give(c, 4.0);
    scene.Receive(b, RigModuleRunScene::Speed, NoModule);
}

// 두 인스턴스의 변수와 자세가 비트까지 같은지다.
bool RunsTheSame(RigModuleRunScene& scene, ControlRigInstance& left,
                 ControlRigInstance& right) noexcept {
    bool isSame = left.Hierarchy().ElementCount() == right.Hierarchy().ElementCount();
    for (const ControlRigModuleData& module : scene.data->modules) {
        const uint32 log = module.firstVariable + RigModuleRunScene::Log;
        const uint32 speed = module.firstVariable + RigModuleRunScene::Speed;
        const Span<const double> one = left.Variable(log).Values<double>();
        const Span<const double> other = right.Variable(log).Values<double>();
        isSame = isSame && one.Size() == other.Size() &&
                 left.Variable(speed).Get<double>() == right.Variable(speed).Get<double>();
        for (usize index = 0; isSame && index < one.Size(); ++index) {
            isSame = one[index] == other[index];
        }
    }

    for (uint32 element = 0; isSame && element < left.Hierarchy().ElementCount(); ++element) {
        const Transform3d one = left.Hierarchy().Transform(element, RigSpace::Global);
        const Transform3d other = right.Hierarchy().Transform(element, RigSpace::Global);
        isSame = left.Hierarchy().Key(element) == right.Hierarchy().Key(element) &&
                 one.translation == other.translation && one.rotation == other.rotation &&
                 one.scale == other.scale;
    }

    return isSame;
}

void ClearLogs(RigModuleRunScene& scene) noexcept {
    for (uint32 module = 0; module < scene.data->modules.Size(); ++module) {
        scene.VariableOf(module, RigModuleRunScene::Log).Clear();
    }
}

} // namespace

// 묻는 평가가 쓰는 사본이다. 두 번째부터 할당하지 않고, 사본을 돌려도 원본은 그대로다.
TEST(RigModuleRuns_CopiesContinueTheSame) {
    RigModuleRunScene scene;
    BuildBusyRig(scene);
    scene.Start();
    test::NFailAllocator counting(scene.allocator);
    ControlRigInstance copy(counting);
    RandomStream random(0x10d);
    for (uint32 round = 0; round < 40; ++round) {
        if (round > 0) {
            ClearLogs(scene);
        }

        scene.Pace() = random.NextDouble01();
        if (random.NextUInt32Below(5) == 0) {
            scene.rig.RequestConstruction();
        }

        if (random.NextUInt32Below(4) == 0) {
            scene.rig.InterruptState();
        } else if (random.NextUInt32Below(6) == 0) {
            scene.rig.ResetSimulation();
        }

        counting.DisableFailure();
        REQUIRE(copy.CopyFrom(scene.rig));
        CHECK(round < 20 || counting.Attempts() == 0);
        for (uint32 run = 0; run < 1 + round % 3; ++run) {
            CHECK(copy.Execute(RigEvent::Forward, scene.Input()).isComplete);
        }

        REQUIRE(copy.CopyFrom(scene.rig));
        CHECK(copy.Execute(RigEvent::Forward, scene.Input()).isComplete);
        CHECK(scene.Run().isComplete);
        CHECK(RunsTheSame(scene, copy, scene.rig));
    }
}

// 모듈의 상태는 서로 섞이지 않고, 중단하면 모두 함께 끊긴다.
TEST(RigModuleRuns_StatesBelongToTheirModule) {
    RigModuleRunScene scene;
    BuildBusyRig(scene);
    scene.Start();
    const auto logged = [&](std::initializer_list<double> expected) noexcept {
        bool isSame = true;
        for (uint32 module = 0; module < 3; ++module) {
            const Span<const double> found =
                scene.VariableOf(module, RigModuleRunScene::Log).Values<double>();
            usize index = 0;
            isSame = isSame && found.Size() == expected.size();
            for (const double value : expected) {
                isSame = isSame && found[index++] == value;
            }
        }

        ClearLogs(scene);
        return isSame;
    };
    CHECK(scene.Run().isComplete && scene.Run().isComplete);
    CHECK(logged({1.0, 1.0, 2.0, 2.0}));
    scene.rig.InterruptState();
    CHECK(scene.Run().isComplete && logged({3.0, 1.0}));
    scene.rig.ResetSimulation();
    CHECK(scene.Run().isComplete && logged({1.0, 1.0}));
}

// 할당이 어디서 실패해도 다시 하면 같은 결과다. 두 번째 프레임부터 할당하지 않는다.
TEST(RigModuleRuns_AllocationFailuresAreRetried) {
    RigModuleRunScene scene;
    BuildBusyRig(scene);
    scene.Load();
    uint64 attempt = 1;
    for (bool isDone = false; !isDone; ++attempt) {
        scene.counting.FailOnAttempt(attempt);
        const auto bound = scene.rig.Bind(scene.data, scene.bones);
        isDone = bound.IsOk();
        CHECK(isDone || (bound.Error() == ErrorCode::OutOfMemory && !scene.rig.IsBound()));
    }

    CHECK(attempt > 30);
    uint32 failures = 0;
    for (attempt = 1;; ++attempt) {
        // 앞에서 얻은 자리를 쓰지 않게 새로 잇는다.
        scene.counting.DisableFailure();
        REQUIRE(scene.rig.Bind(scene.data, scene.bones));
        scene.counting.FailOnAttempt(attempt);
        const bool isMade = scene.rig.ConstructIfRequested(scene.Input());
        scene.counting.DisableFailure();
        if (isMade) {
            break;
        }

        ++failures;
        CHECK(scene.rig.IsConstructionRequested() && scene.rig.ConstructionSerial() == 0);
        REQUIRE(scene.rig.ConstructIfRequested(scene.Input()));
        CHECK(scene.rig.Hierarchy().ElementCount() == 11);
    }

    CHECK(failures > 10);
    for (uint32 round = 0; round < 6; ++round) {
        ClearLogs(scene);
        scene.counting.DisableFailure();
        CHECK(scene.Run().isComplete);
        CHECK(round < 2 || scene.counting.Attempts() == 0);
    }

    ControlRigInstance expected(scene.allocator);
    REQUIRE(expected.CopyFrom(scene.rig));
    test::NFailAllocator failing(scene.allocator);
    failures = 0;
    for (attempt = 1;; ++attempt) {
        ControlRigInstance copy(failing);
        failing.FailOnAttempt(attempt);
        const auto copied = copy.CopyFrom(scene.rig);
        failing.DisableFailure();
        if (copied) {
            break;
        }

        ++failures;
        CHECK(!copy.IsBound() || !copy.Execute(RigEvent::Forward, scene.Input()).isComplete);
        CHECK(copy.CopyFrom(scene.rig) && RunsTheSame(scene, copy, expected));
    }

    CHECK(failures > 30 && RunsTheSame(scene, scene.rig, expected));
}

// 혼자 돌린 모듈 rig와, 한 조립 rig에서 다른 이름으로 두 번 돌린 것이 같다.
TEST(RigModuleRuns_RunsLikeTheRigAlone) {
    RigModuleRunScene scene;
    BuildBusyRig(scene);
    // 셋 모두 같은 자리에 붙인다.
    scene.modules.Clear();
    (void)scene.AddModule("left", "root");
    (void)scene.AddModule("right", "root");
    scene.Start();

    // 모듈이 하나뿐인 조립 rig가 아니라 모듈이 없는 rig다. 요소는 손으로 옮긴다.
    auto made = SharedPtr<ControlRigData>::TryMake(scene.allocator, scene.allocator);
    REQUIRE(made);
    ControlRigData& alone = *made.Value();
    REQUIRE(alone.hierarchy.CopyFrom(scene.hierarchy));
    RigHierarchyBuilder builder(alone.hierarchy);
    const auto hip = builder.AddPivot(scene.Text("hip"), 0, At(1.0, 2.0, 0.0));
    REQUIRE(hip);
    RigControlSettings settings;
    settings.type = RigControlType::Float;
    const auto foot =
        builder.AddControl(scene.Text("foot"), hip.Value(), settings, At(0.0, 0.0, 3.0));
    REQUIRE(foot);
    alone.program = scene.Link(scene.limb);
    const RigElementKey root{Bone, scene.Text("root")};
    REQUIRE(alone.connections.Add(scene.Text("base"), Span<const RigElementKey>(&root, 1)));
    // 혼자 돌면 모듈이 없으므로 짧은 이름 그대로 만든다.
    scene.action = [](RigModuleRunScene& owner, RigExecutionContext& context, int32 step) noexcept {
        RigHierarchy& rig = context.Hierarchy();
        const uint32 module = context.Module();
        const uint32 base =
            context.FindElement(RigElementRef{RigElementKey{Connector, owner.Text("base")}});
        CHECK(base == rig.Find(RigElementKey{Bone, owner.Text("root")}));
        if (step == Making) {
            const Name toe = owner.Text("toe");
            const auto added = context.Builder()->AddBone(
                module == NoModule ? toe : owner.Full(rig.ModuleName(module), toe),
                FindIn(owner, context, Pivot, "hip"), At(2.0, 0.0, 0.0));
            REQUIRE(added);
            CHECK(module == NoModule || context.Builder()->SetModule(added.Value(), module, toe));
            return;
        }

        const uint32 toe = FindIn(owner, context, Bone, "toe");
        REQUIRE(toe != NoElement);
        const Transform3d turned =
            Transform3d::MultiplyDiscardShear(Turned(10.0 * owner.mode, 5.0, 0.0, 1.5 * owner.mode),
                                              rig.Transform(toe, RigSpace::Local));
        CHECK(rig.SetTransform(toe, turned, RigSpace::Local));
    };
    ControlRigInstance single(scene.allocator);
    REQUIRE(single.Bind(SharedPtr<const ControlRigData>(Move(made.Value())), scene.bones));
    for (scene.mode = 1; scene.mode < 8; ++scene.mode) {
        CHECK(scene.Run().isComplete);
        CHECK(single.Execute(RigEvent::Forward, scene.Input()).isComplete);
        const uint32 own = single.Hierarchy().Find(RigElementKey{Bone, scene.Text("toe")});
        REQUIRE(own != NoElement);
        const Transform3d expected = single.Hierarchy().Transform(own, RigSpace::Global);
        for (const StringView name : {"left/toe", "right/toe"}) {
            const uint32 toe = scene.Find(Bone, name);
            REQUIRE(toe != NoElement);
            const Transform3d found = scene.rig.Hierarchy().Transform(toe, RigSpace::Global);
            CHECK(found.translation == expected.translation &&
                  found.rotation == expected.rotation && found.scale == expected.scale);
        }

        const Span<const double> ownLog = single.Variable(0).Values<double>();
        for (uint32 module = 0; module < 2; ++module) {
            const Span<const double> found =
                scene.VariableOf(module, RigModuleRunScene::Log).Values<double>();
            REQUIRE(found.Size() == ownLog.Size());
            for (usize index = 0; index < found.Size(); ++index) {
                CHECK(found[index] == ownLog[index]);
            }
        }
    }
}

} // namespace rig_module_run_tests_file
