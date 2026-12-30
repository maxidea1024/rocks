#include "ExchangeRigListTestSupport.h"

#include <Base/InitializerList.h>

// 옮긴 노드가 UE의 노드와 같은 결과를 내는지 보는 시험이다(Docs/Design/UnrealExchange 28.8절).
// 기대값은 UE 노드의 식을 손으로 셈한 것이다.
using namespace rocks;
using namespace rocks::exchange_test;
namespace exchange_rig_node_result_tests_file {

namespace {

constexpr StringView Chain = R"([{"Type": "Bone", "Name": "a"}, {"Type": "Bone", "Name": "b"},
                                 {"Type": "Bone", "Name": "c"}, {"Type": "Bone", "Name": "d"}])";
constexpr StringView BoneA = R"({"Type": "Bone", "Name": "a"})";
constexpr StringView BoneB = R"({"Type": "Bone", "Name": "b"})";
constexpr StringView BoneC = R"({"Type": "Bone", "Name": "c"})";
constexpr StringView BoneD = R"({"Type": "Bone", "Name": "d"})";

constexpr StringView Curve = R"({"EditorCurveData": {"Keys": [
        {"InterpMode": "RCIM_Linear", "TangentMode": "RCTM_Auto",
         "TangentWeightMode": "RCTWM_WeightedNone", "Time": 0.0, "Value": 1.0, "ArriveTangent": 0.0,
         "ArriveTangentWeight": 0.0, "LeaveTangent": 0.0, "LeaveTangentWeight": 0.0},
        {"InterpMode": "RCIM_Linear", "TangentMode": "RCTM_Auto",
         "TangentWeightMode": "RCTWM_WeightedNone", "Time": 1.0, "Value": 3.0, "ArriveTangent": 0.0,
         "ArriveTangentWeight": 0.0, "LeaveTangent": 0.0, "LeaveTangentWeight": 0.0}],
        "DefaultValue": 3.4028234663852886e+38, "PreInfinityExtrap": "RCCE_Constant",
        "PostInfinityExtrap": "RCCE_Constant"}, "ExternalCurve": "None"})";

// 값 노드의 출력 out을 log에 적는다.
void LogOf(RigListScene& scene, StringView type, std::initializer_list<JsonEdit> edits,
           StringView out) noexcept {
    StringBuilder<> name(scene.allocator);
    StringBuilder<> place(scene.allocator);
    CHECK(name.TryAppendFormat("Node{}", scene.text.nodeCount));
    CHECK(place.TryAppendFormat("{}.{}", name.View(), out));
    scene.Place(name.View(), type, edits);
    scene.text.Log(place.View());
}

} // namespace

TEST(UnrealExchangeRigResult_RunOnce) {
    RigListScene scene;
    REQUIRE(scene.ready);
    scene.text.Event();
    scene.Execute("Setup", "RigVMFunction_ControlFlowRunOnce", {}, "ExecuteContext");
    scene.text.From("Setup.Once");
    scene.text.LogValue("1");
    scene.text.From("Setup.Completed");
    scene.text.LogValue("2");
    REQUIRE(scene.Begin());
    CHECK(scene.Logs(1, 2) && scene.Logs(2) && scene.Logs(2));
}

// 프레임은 0.25초다.
TEST(UnrealExchangeRigResult_Timer) {
    RigListScene scene;
    REQUIRE(scene.ready);
    scene.text.Event();
    scene.Execute("Clock", "RigVMFunction_ControlFlowTimer", {{"Duration", "0.5"}, {"Speed", "1"}},
                  "ExecuteContext");
    scene.text.From("Clock.JustStarted");
    scene.text.LogValue("10");
    scene.text.From("Clock.IsRunning");
    scene.text.LogValue("20");
    scene.text.From("Clock.JustFinished");
    scene.text.LogValue("30");
    scene.text.From("Clock.Completed");
    scene.text.Log("Clock.Time");
    scene.text.Log("Clock.Ratio");
    REQUIRE(scene.Begin());
    CHECK(scene.Logs(10, 20, 0, 0));
    CHECK(scene.Logs(20, 0.25, 0.5));
    CHECK(scene.Logs(30, 0.5, 1));
    CHECK(scene.Logs(0.5, 1));
}

// 몸통은 항목마다의 값을, 끝난 뒤에는 UE처럼 빈 항목을 읽는다.
TEST(UnrealExchangeRigResult_PoseLoop) {
    RigListScene scene;
    REQUIRE(scene.ready);
    RigGraphText& text = scene.text;
    text.Event();
    scene.Place("Pose", "RigUnit_HierarchyCreatePoseItemArray", {{"Entries", R"([
        {"Item": {"Type": "Bone", "Name": "b"}, "LocalTransform": {"Rotation": {"X": 0.0, "Y": 0.0, "Z": 0.0, "W": 1.0},
          "Translation": {"X": 1.0, "Y": 0.0, "Z": 0.0}, "Scale3D": {"X": 1.0, "Y": 1.0, "Z": 1.0}},
         "GlobalTransform": {"Rotation": {"X": 0.0, "Y": 0.0, "Z": 0.0, "W": 1.0},
          "Translation": {"X": 7.0, "Y": 0.0, "Z": 0.0}, "Scale3D": {"X": 1.0, "Y": 1.0, "Z": 1.0}},
         "UseEulerAngles": false, "EulerAngles": {"X": 0.0, "Y": 0.0, "Z": 0.0},
         "CurveValue": 0.0},
        {"Item": {"Type": "Bone", "Name": "c"}, "LocalTransform": {"Rotation": {"X": 0.0, "Y": 0.0, "Z": 0.0, "W": 1.0},
          "Translation": {"X": 1.0, "Y": 0.0, "Z": 0.0}, "Scale3D": {"X": 1.0, "Y": 1.0, "Z": 1.0}},
         "GlobalTransform": {"Rotation": {"X": 0.0, "Y": 0.0, "Z": 0.0, "W": 1.0},
          "Translation": {"X": 9.0, "Y": 0.0, "Z": 0.0}, "Scale3D": {"X": 1.0, "Y": 1.0, "Z": 1.0}},
         "UseEulerAngles": false, "EulerAngles": {"X": 0.0, "Y": 0.0, "Z": 0.0},
         "CurveValue": 0.0}])"}});
    scene.Execute("Loop", "RigUnit_PoseLoop", {});
    text.Link("Pose.Pose", "Loop.Pose");
    text.Log("Loop.GlobalTransform.Translation.X");
    text.Log("Loop.Ratio");
    text.From("Loop.Completed");
    text.Log("Loop.GlobalTransform.Translation.X");
    text.Log("Loop.GlobalTransform.Scale3D.X");
    REQUIRE(scene.Begin());
    CHECK(scene.Logs(7, 0, 9, 1, 0, 1) && scene.Logs(7, 0, 9, 1, 0, 1));
}

// 타입마다 다른 노드가 된다. 없는 이름과 다른 타입은 Default다.
TEST(UnrealExchangeRigResult_Metadata) {
    RigListScene scene;
    REQUIRE(scene.ready);
    RigGraphText& text = scene.text;
    text.Event();
    text.Node("SetOne", "Dispatch", "/Script/ControlRig.RigDispatch_SetMetadata",
              R"(IO ExecuteContext exec; In Item FRigElementKey {"Type":"Bone","Name":"b"}; )"
              R"(In Name FName "mass"; In NameSpace ERigMetaDataNameSpace "Self"; )"
              R"(In Value float 2.5; Out Success bool)");
    text.Join("SetOne");
    text.Node("SetMany", "Dispatch", "/Script/ControlRig.RigDispatch_SetMetadata",
              R"(IO ExecuteContext exec; In Item FRigElementKey {"Type":"Bone","Name":"b"}; )"
              R"(In Name FName "steps"; In NameSpace ERigMetaDataNameSpace "Self"; )"
              R"(In Value float[] [4,5]; Out Success bool)");
    text.Join("SetMany");
    struct Case {
        StringView node;
        StringView name;
    };

    for (const Case& each : {Case{"Known", "mass"}, Case{"Unknown", "weight"}}) {
        StringBuilder<> pins(scene.allocator);
        StringBuilder<> value(scene.allocator);
        CHECK(pins.TryAppendFormat(
            R"(In Item FRigElementKey {{"Type":"Bone","Name":"b"}}; In Name FName "{}"; )"
            R"(In NameSpace ERigMetaDataNameSpace "Self"; In Default float 1.5; Out Value float; )"
            R"(Out Found bool)",
            each.name));
        CHECK(value.TryAppendFormat("{}.Value", each.node));
        text.Node(each.node, "Dispatch", "/Script/ControlRig.RigDispatch_GetMetadata", pins.View());
        text.Log(value.View());
    }

    text.Node("Many", "Dispatch", "/Script/ControlRig.RigDispatch_GetMetadata",
              R"(In Item FRigElementKey {"Type":"Bone","Name":"b"}; In Name FName "steps"; )"
              R"(In NameSpace ERigMetaDataNameSpace "Self"; In Default float[] []; )"
              R"(Out Value float[]; Out Found bool)");
    text.Dispatch("Pick", "ArrayGetAtIndex",
                  "In Array float[] []; In Index int32 1; Out Element float");
    text.Link("Many.Value", "Pick.Array");
    text.Log("Pick.Element");
    REQUIRE(scene.Begin());
    CHECK(scene.Logs(2.5, 1.5, 5));
    CHECK(scene.Count("Rig.SetMetadata") == 1 && scene.Count("Rig.SetMetadataArray") == 1 &&
          scene.Count("Rig.GetMetadata") == 2 && scene.Count("Rig.GetMetadataArray") == 1);
}

// 애니메이션이 없으면 속성도 없다. 지원하지 않는 타입은 옮기지 못한 노드다.
TEST(UnrealExchangeRigResult_AnimationAttributes) {
    RigListScene scene;
    REQUIRE(scene.ready);
    scene.text.Event();
    scene.text.Node("Read", "Dispatch", "/Script/ControlRig.RigDispatch_GetAnimAttribute",
                    R"(In Name FName "heat"; In BoneName FName "b"; In Default float 3.5; )"
                    R"(Out Value float; Out Found bool)");
    scene.text.Log("Read.Value");
    REQUIRE(scene.Begin());
    CHECK(scene.Logs(3.5) && scene.Count("Rig.GetAnimationAttribute") == 1);

    RigListScene other;
    REQUIRE(other.ready);
    other.text.Event();
    other.text.Node("Read", "Dispatch", "/Script/ControlRig.RigDispatch_GetAnimAttribute",
                    R"(In Name FName "heat"; In BoneName FName "b"; In Default FRotator null; )"
                    R"(Out Value FRotator; Out Found bool)");
    other.text.Log("Read.Value.Yaw");
    CHECK(other.Import(other.types.View()) && other.Lost("Read", ExchangeRigNodeProblem::NoMatch));
}

TEST(UnrealExchangeRigResult_Curves) {
    RigListScene scene;
    REQUIRE(scene.ready);
    scene.text.Event();
    // 0.25에서 1.5이고, 0–1을 10–20으로 옮긴다. 키가 없으면 비율 그대로다.
    LogOf(scene, "RigVMFunction_AnimEvalRichCurve",
          {{"Value", "2.5"},
           {"SourceMaximum", "10"},
           {"TargetMinimum", "10"},
           {"TargetMaximum", "20"},
           {"Curve", Curve}},
          "Result");
    LogOf(scene, "RigVMFunction_AnimEvalRichCurve",
          {{"Value", "2.5"},
           {"SourceMaximum", "10"},
           {"TargetMinimum", "10"},
           {"TargetMaximum", "20"}},
          "Result");
    REQUIRE(scene.Begin());
    CHECK(scene.Logs(25, 12.5));

    RigListScene asset;
    REQUIRE(asset.ready);
    asset.text.Event();
    LogOf(asset, "RigVMFunction_AnimEvalRichCurve",
          {{"SourceMaximum", "10"}, {"Curve", R"({"ExternalCurve": "/Game/A/Curve.Curve"})"}},
          "Result");
    CHECK(asset.Import(asset.types.View()) && asset.DisabledCount() == 1);
}

// 변수로 이어진 목표도 된다. 노드에 적는 설정은 이을 수 없다. 곧은 사슬은 천천히 굽으므로 여러 번
// 되풀이한다.
TEST(UnrealExchangeRigResult_FullBodyIk) {
    constexpr StringView Effectors = R"([{"Bone": "d", "Transform": {"Rotation": {"X": 0.0,
        "Y": 0.0, "Z": 0.0, "W": 1.0}, "Translation": {"X": 20.0, "Y": 8.0, "Z": 0.0}, "Scale3D":
        {"X": 1.0, "Y": 1.0, "Z": 1.0}}, "PositionAlpha": 1.0, "RotationAlpha": 1.0,
        "StrengthAlpha": 1.0, "ChainDepth": 2, "PullChainAlpha": 0.5, "PinRotation": 0.0}])";
    RigListScene scene;
    REQUIRE(scene.ready);
    scene.text.Variable("reach", "double", "24");
    scene.text.Event();
    scene.text.Get("Reach", "reach", "double");
    scene.Execute("Body", "RigUnit_PBIK",
                  {{"Root", R"("a")"},
                   {"Effectors", Effectors},
                   {"ExcludedBones", R"(["None"])"},
                   {"BoneSettings", R"([{"Bone": "c", "RotationStiffness": 0.25, "Z": "Limited",
                                        "MinZ": -90.0, "MaxZ": 90.0}])"},
                   {"Settings.Iterations", "600"},
                   {"Settings.RootBehavior", R"("PinToInput")"}});
    scene.text.Link("Reach.Value", "Body.Effectors.0.Transform.Translation.X");
    REQUIRE(scene.Begin());
    scene.Run();
    CHECK(scene.IsAt("a", {0.0, 0.0, 0.0}, 1.0e-3) && scene.IsAt("d", {24.0, 8.0, 0.0}, 0.2));

    RigListScene linked;
    REQUIRE(linked.ready);
    linked.text.Variable("reach", "double", "24");
    linked.text.Event();
    linked.text.Get("Reach", "reach", "double");
    linked.Execute("Body", "RigUnit_PBIK", {{"Root", R"("a")"}, {"Effectors", Effectors}});
    linked.text.Link("Reach.Value", "Body.Effectors.0.PullChainAlpha");
    CHECK(linked.Import(linked.types.View()) &&
          linked.Lost("Body", ExchangeRigNodeProblem::LinkedSetting));
}

// 세 풀이가 모두 끝을 목표에 놓는다.
TEST(UnrealExchangeRigResult_ChainSolvers) {
    for (const StringView type :
         {StringView("RigUnit_CCDIKItemArray"), StringView("RigUnit_FABRIKItemArray")}) {
        RigListScene scene;
        REQUIRE(scene.ready);
        scene.text.Event();
        scene.Execute("Solve", type,
                      {{"Items", Chain},
                       {"EffectorTransform.Translation", R"({"X": 15.0, "Y": 10.0, "Z": 0.0})"},
                       {"Precision", "0.001"},
                       {"MaxIterations", "200"}});
        REQUIRE(scene.Begin());
        scene.Run();
        CHECK(scene.IsAt("a", {0.0, 0.0, 0.0}) && scene.IsAt("d", {15.0, 10.0, 0.0}, 0.01));
    }
}

// 극의 방향도 자리다. 팔꿈치는 극 쪽으로 굽고, 기준을 적으면 기준의 회전만 따른다.
TEST(UnrealExchangeRigResult_TwoBoneIk) {
    struct Case {
        StringView kind;
        StringView space;
        StringView pole;
    };

    // a는 원점에서 Z축으로 90도 돈 자세다. 세 가지 모두 +Y에 있는 극이다.
    const Case cases[] = {
        {R"("Location")", R"({"Type": "None", "Name": "None"})",
         R"({"X": 0.0, "Y": 50.0, "Z": 0.0})"},
        {R"("Direction")", R"({"Type": "None", "Name": "None"})",
         R"({"X": 0.0, "Y": 50.0, "Z": 0.0})"},
        {R"("Direction")", BoneD, R"({"X": 50.0, "Y": 0.0, "Z": 0.0})"},
    };
    for (const Case& each : cases) {
        RigListScene scene;
        REQUIRE(scene.ready);
        scene.text.Event();
        scene.Execute(
            "Turn", "RigUnit_SetTransform",
            {{"Item", BoneD},
             {"Value.Rotation",
              R"({"X": 0.0, "Y": 0.0, "Z": 0.7071067811865476, "W": 0.7071067811865476})"},
             {"Value.Translation", R"({"X": 100.0, "Y": 0.0, "Z": 0.0})"}});
        scene.Execute("Solve", "RigUnit_TwoBoneIKSimplePerItem",
                      {{"ItemA", BoneA},
                       {"ItemB", BoneB},
                       {"EffectorItem", BoneC},
                       {"Effector.Translation", R"({"X": 12.0, "Y": 0.0, "Z": 0.0})"},
                       {"PoleVector", each.pole},
                       {"PoleVectorKind", each.kind},
                       {"PoleVectorSpace", each.space}});
        REQUIRE(scene.Begin());
        scene.Run();
        CHECK(scene.IsAt("b", {6.0, 8.0, 0.0}, 1.0e-3) &&
              scene.IsAt("c", {12.0, 0.0, 0.0}, 1.0e-3));
    }
}

// 값으로 받는 풀이다. 극은 늘 자리고, 길이는 극의 뒤에 온 핀이 아니라 제 핀에서 읽는다.
TEST(UnrealExchangeRigResult_TwoBoneIkOfValues) {
    RigListScene scene;
    REQUIRE(scene.ready);
    scene.text.Event();
    scene.Place("Points", "RigUnit_TwoBoneIKSimpleVectors",
                {{"Effector", R"({"X": 12.0, "Y": 0.0, "Z": 0.0})"},
                 {"PoleVector", R"({"X": 0.0, "Y": 50.0, "Z": 0.0})"},
                 {"BoneALength", "10"},
                 {"BoneBLength", "10"}});
    scene.Place("Bones", "RigUnit_TwoBoneIKSimpleTransforms",
                {{"Effector.Translation", R"({"X": 12.0, "Y": 0.0, "Z": 0.0})"},
                 {"PoleVector", R"({"X": 0.0, "Y": 50.0, "Z": 0.0})"},
                 {"BoneALength", "10"},
                 {"BoneBLength", "10"}});
    for (const StringView out :
         {StringView("Points.Elbow.X"), StringView("Points.Elbow.Y"),
          StringView("Points.Effector.X"), StringView("Bones.Elbow.Translation.X"),
          StringView("Bones.Elbow.Translation.Y"), StringView("Bones.Effector.Translation.X"),
          StringView("Bones.Root.Rotation.Z"), StringView("Bones.Root.Rotation.W")}) {
        scene.text.Log(out);
    }

    // 위팔은 (0.6, 0.8)을 본다. 53.13도의 반이다.
    REQUIRE(scene.Begin());
    CHECK(scene.Logs(6, 8, 12, 6, 8, 12, 0.4472135954999579, 0.8944271909999159));
}

// 기준이 있으면 목표는 기준의 공간에 있다. c에서 (10, 10)만큼 떨어진 곳을 본다.
TEST(UnrealExchangeRigResult_AimInSpace) {
    const JsonEdit bone[] = {{"Item", BoneC},
                             {"Primary.Target", R"({"X": 20.0, "Y": 10.0, "Z": 0.0})"},
                             {"Primary.Space", BoneB},
                             {"Secondary.Target", R"({"X": 0.0, "Y": 0.0, "Z": 1.0})"},
                             {"Secondary.Kind", R"("Direction")"},
                             {"Secondary.Space", BoneA}};
    RigListScene scene;
    REQUIRE(scene.ready);
    scene.text.Event();
    scene.Place("Aim", "RigUnit_AimItem", bone);
    scene.text.Join("Aim", "ExecutePin");
    REQUIRE(scene.Begin());
    scene.Run();
    CHECK(scene.IsAt("d", {27.0710678118655, 7.0710678118655, 0.0}));

    RigListScene value;
    REQUIRE(value.ready);
    value.text.Event();
    value.Place("Aim", "RigUnit_AimBoneMath",
                {{"InputTransform.Translation", R"({"X": 20.0, "Y": 0.0, "Z": 0.0})"},
                 {"Primary.Target", R"({"X": 20.0, "Y": 10.0, "Z": 0.0})"},
                 {"Primary.Space", BoneB},
                 {"Secondary.Target", R"({"X": 0.0, "Y": 0.0, "Z": 1.0})"},
                 {"Secondary.Kind", R"("Direction")"},
                 {"Secondary.Space", BoneA}});
    value.text.Log("Aim.Result.Translation.X");
    value.text.Log("Aim.Result.Rotation.Z");
    value.text.Log("Aim.Result.Rotation.W");
    REQUIRE(value.Begin());
    CHECK(value.Logs(20, 0.3826834323650898, 0.9238795325112867));
}

// 곧은 사슬은 제자리에 있고, 둘째 축만 극을 본다. 기준은 X축으로 90도 돈 본이다.
TEST(UnrealExchangeRigResult_SpringIkInSpace) {
    struct Case {
        StringView space;
        StringView pole;
    };

    const Case cases[] = {{R"("None")", R"({"X": 0.0, "Y": 0.0, "Z": 1.0})"},
                          {R"("d")", R"({"X": 0.0, "Y": 1.0, "Z": 0.0})"}};
    for (const Case& each : cases) {
        RigListScene scene;
        REQUIRE(scene.ready);
        scene.text.Event();
        scene.Execute(
            "Turn", "RigUnit_SetTransform",
            {{"Item", BoneD},
             {"Value.Rotation",
              R"({"X": 0.7071067811865476, "Y": 0.0, "Z": 0.0, "W": 0.7071067811865476})"},
             {"Value.Translation", R"({"X": 30.0, "Y": 0.0, "Z": 0.0})"}});
        scene.Execute("Solve", "RigUnit_SpringIK",
                      {{"StartBone", R"("a")"},
                       {"EndBone", R"("c")"},
                       {"PoleVector", each.pole},
                       {"PoleVectorSpace", each.space}});
        REQUIRE(scene.Begin());
        scene.Run();
        CHECK(scene.IsAt("b", {10.0, 0.0, 0.0}, 0.05));
        const uint32 element =
            scene.pose.Find(RigElementKey{RigElementKind::Bone, scene.Text("b")});
        REQUIRE(element != RigHierarchy::NoElement);
        const Vec3d side = scene.pose.Transform(element, RigSpace::Global)
                               .rotation.RotateVector(Vec3d(0.0, 1.0, 0.0));
        CHECK(math::Abs(side.y) < 1.0e-3 && math::Abs(side.z - 1.0) < 1.0e-3);
    }
}

// 극의 방향은 두 끝의 가운데에서 그만큼만 떨어진 자리다. 굽은 사슬의 첫 본은 극의 반대쪽을 볼 수
// 있다.
TEST(UnrealExchangeRigResult_SpringIkPoleIsNear) {
    RigListScene scene;
    REQUIRE(scene.ready);
    scene.text.Event();
    scene.Execute("Raise", "RigUnit_SetTransform",
                  {{"Item", BoneB}, {"Value.Translation", R"({"X": 6.0, "Y": 0.0, "Z": 8.0})"}});
    scene.Execute("Lower", "RigUnit_SetTransform",
                  {{"Item", BoneC}, {"Value.Translation", R"({"X": 12.0, "Y": 0.0, "Z": 0.0})"}});
    scene.Execute("Solve", "RigUnit_SpringIK",
                  {{"StartBone", R"("a")"},
                   {"EndBone", R"("c")"},
                   {"PoleVector", R"({"X": 0.0, "Y": 0.0, "Z": 1.0})"}});
    REQUIRE(scene.Begin());
    scene.Run();
    const uint32 element = scene.pose.Find(RigElementKey{RigElementKind::Bone, scene.Text("a")});
    REQUIRE(element != RigHierarchy::NoElement);
    const Vec3d side =
        scene.pose.Transform(element, RigSpace::Global).rotation.RotateVector(Vec3d(0.0, 1.0, 0.0));
    CHECK(side.x > 0.5 && side.z < -0.3);
}

// UE의 회전 스프링은 라디안이다. 세기가 0이면 토크가 그대로 속도가 된다. 회전 스프링은 1/60초씩
// 풀고 그만큼 늦게 보인다(ControlRig 14.3절).
TEST(UnrealExchangeRigResult_SpringTorqueIsInRadians) {
    RigListScene scene;
    REQUIRE(scene.ready);
    scene.text.Event();
    LogOf(scene, "RigUnit_SpringInterpQuaternionV2",
          {{"Strength", "0"}, {"Torque", R"({"X": 0.0, "Y": 0.0, "Z": 2.0})"}},
          "AngularVelocity.Z");
    REQUIRE(scene.Begin());
    CHECK(scene.Logs(0) && scene.Logs(2.0 * (0.25 - 1.0 / 60.0)));
}

// 평활 시간이 0이면 바로 닿는다.
TEST(UnrealExchangeRigResult_SpringWithoutSmoothing) {
    RigListScene scene;
    REQUIRE(scene.ready);
    scene.text.Variable("value", "float", "1");
    scene.text.Event();
    scene.Execute("Damp", "RigVMFunction_SpringDampFloat",
                  {{"Target", "10"}, {"SmoothingTime", "0"}});
    scene.text.Get("Read", "value", "float");
    scene.text.Link("Read.Value", "Damp.Value");
    scene.text.Log("Damp.Value");
    REQUIRE(scene.BeginLoosely());
    CHECK(scene.Logs(1) && scene.Logs(10));
}

TEST(UnrealExchangeRigResult_NoiseFillsEveryAxis) {
    RigListScene scene;
    REQUIRE(scene.ready);
    scene.text.Event();
    scene.Place("Noise", "RigVMFunction_NoiseVector2", {{"Minimum", "5"}, {"Maximum", "5"}});
    scene.text.Log("Noise.Result.X");
    scene.text.Log("Noise.Result.Y");
    scene.text.Log("Noise.Result.Z");
    REQUIRE(scene.Begin());
    CHECK(scene.Logs(5, 5, 5));
}

// 유효하지 않은 상자까지의 거리는 0이다.
TEST(UnrealExchangeRigResult_InvalidBoxes) {
    for (const bool isValid : {true, false}) {
        RigListScene scene;
        REQUIRE(scene.ready);
        scene.text.Event();
        scene.Place("Away", "RigVMFunction_MathBoxGetDistance",
                    {{"Box", isValid ? StringView(R"({"Min": {"X": -1.0, "Y": -1.0, "Z": -1.0},
                                  "Max": {"X": 1.0, "Y": 1.0, "Z": 1.0}, "IsValid": true})")
                                     : StringView(R"({"Min": {"X": -1.0, "Y": -1.0, "Z": -1.0},
                                  "Max": {"X": 1.0, "Y": 1.0, "Z": 1.0}, "IsValid": false})")},
                     {"Square", "false"},
                     {"Position", R"({"X": 11.0, "Y": 0.0, "Z": 0.0})"}});
        scene.text.Log("Away.Distance");
        REQUIRE(scene.Begin());
        CHECK(scene.Logs(isValid ? 10 : 0));
    }
}

// 결과가 다를 수 있는 값일 때만 알린다. 이어진 값이면 알 수 없으므로 알린다.
TEST(UnrealExchangeRigResult_WarnsOnlyWhenItMatters) {
    enum class Weight : uint8 {
        Whole,
        Half,
        Linked
    };
    for (const Weight weight : {Weight::Whole, Weight::Half, Weight::Linked}) {
        RigListScene scene;
        REQUIRE(scene.ready);
        scene.text.Variable("weight", "float", "1");
        scene.text.Event();
        scene.text.Get("Read", "weight", "float");
        scene.Execute("Solve", "RigUnit_FABRIKItemArray",
                      {{"Items", Chain}, {"Weight", weight == Weight::Half ? "0.5" : "1.0"}});
        if (weight == Weight::Linked) {
            scene.text.Link("Read.Value", "Solve.Weight");
        }

        REQUIRE(scene.BeginLoosely());
        CHECK(scene.attempt->Clean() == (weight == Weight::Whole));
    }
}

// 열거자가 이어져 있으면 돌 때 어느 것이든 올 수 있다. Rocks에 없는 것이 섞인 열거형이면 알린다.
TEST(UnrealExchangeRigResult_WarnsAboutLinkedEnumerators) {
    const struct {
        StringView type;
        StringView value;
        StringView node;
        StringView pin;
        bool isWhole;
    } cases[] = {
        {"ETraceTypeQuery", R"("TraceTypeQuery2")", "RigUnit_SphereTraceByTraceChannel",
         "TraceChannel", false},
        {"ERigVMClampSpatialMode", R"("Sphere")", "RigVMFunction_MathVectorClampSpatially", "Type",
         true},
    };
    for (const auto& each : cases) {
        for (const bool isLinked : {false, true}) {
            RigListScene scene;
            REQUIRE(scene.ready);
            scene.text.Variable("mode", each.type, each.value);
            scene.text.Event();
            scene.text.Get("Read", "mode", each.type);
            scene.Place("Node", each.node, {{each.pin, each.value}});
            scene.text.Log(each.isWhole ? StringView("Node.Result.X")
                                        : StringView("Node.HitLocation.X"));
            if (isLinked) {
                StringBuilder<> target(scene.allocator);
                REQUIRE(target.TryAppendFormat("Node.{}", each.pin));
                scene.text.Link("Read.Value", target.View());
            }

            REQUIRE(scene.BeginLoosely());
            CHECK(scene.attempt->Clean() == (each.isWhole || !isLinked));
        }
    }
}

// 지금 값을 주면 거기서 떠난다. 세기는 1초에 떠는 수라 2/π면 0.25초에 1만큼 줄어든다. 첫 실행은
// 시간을 쓰지 않는다(ControlRig 14.3절).
TEST(UnrealExchangeRigResult_SpringFromCurrent) {
    RigListScene scene;
    REQUIRE(scene.ready);
    scene.text.Event();
    LogOf(scene, "RigUnit_SpringInterpV2",
          {{"Target", "20"},
           {"Strength", "0.6366197723675814"},
           {"bUseCurrentInput", "true"},
           {"Current", "10"}},
          "Result");
    REQUIRE(scene.Begin());
    CHECK(scene.Logs(10) && scene.Logs(12.642411176571153));
}

// 쉬는 자세에서 축은 구의 앞과 90도고, 안쪽 0.4와 바깥 0.6의 가운데다. 기준이 9도 돌면 0.55로 간다.
TEST(UnrealExchangeRigResult_SphericalPose) {
    struct Case {
        StringView space;
        double expected;
    };

    const Case cases[] = {{R"({"Type": "None", "Name": "None"})", 0.5}, {BoneD, 0.25}};
    for (const Case& each : cases) {
        RigListScene scene;
        REQUIRE(scene.ready);
        scene.text.Event();
        scene.Execute(
            "Turn", "RigUnit_SetTransform",
            {{"Item", BoneD},
             {"Value.Rotation",
              R"({"X": 0.0, "Y": 0.0, "Z": 0.07845909572784494, "W": 0.996917333733128})"},
             {"Value.Translation", R"({"X": 30.0, "Y": 0.0, "Z": 0.0})"}});
        scene.Execute("Read", "RigUnit_SphericalPoseReader",
                      {{"DriverItem", BoneB},
                       {"ActiveRegionSize", "0.4"},
                       {"FalloffSize", "0.6"},
                       {"OptionalParentItem", each.space}});
        scene.text.Log("Read.OutputParam");
        REQUIRE(scene.Begin());
        CHECK(scene.Logs(each.expected));
    }
}

// 부모의 무게로 섞고, 오프셋을 두지 않으면 부모의 자리로 간다.
TEST(UnrealExchangeRigResult_Constraints) {
    constexpr StringView Parents = R"([{"Item": {"Type": "Bone", "Name": "a"}, "Weight": 1.0},
                                       {"Item": {"Type": "Bone", "Name": "c"}, "Weight": 3.0}])";
    for (const StringView type : {StringView("RigUnit_ParentConstraint"),
                                  StringView("RigUnit_PositionConstraintLocalSpaceOffset")}) {
        RigListScene scene;
        REQUIRE(scene.ready);
        scene.text.Event();
        scene.Execute("Follow", type,
                      {{"Child", BoneD}, {"bMaintainOffset", "false"}, {"Parents", Parents}});
        REQUIRE(scene.Begin());
        scene.Run();
        CHECK(scene.IsAt("d", {15.0, 0.0, 0.0}));
    }

    // 막은 축은 움직이지 않는다.
    RigListScene scene;
    REQUIRE(scene.ready);
    scene.text.Event();
    scene.Execute("Follow", "RigUnit_PositionConstraintLocalSpaceOffset",
                  {{"Child", BoneD},
                   {"bMaintainOffset", "false"},
                   {"Filter.bX", "false"},
                   {"Parents", Parents}});
    REQUIRE(scene.Begin());
    scene.Run();
    CHECK(scene.IsAt("d", {30.0, 0.0, 0.0}));
}

// 정도의 범위를 바꾸면 그 범위에서의 비율이다.
TEST(UnrealExchangeRigResult_ModifyTransforms) {
    constexpr StringView Items =
        R"([{"Item": {"Type": "Bone", "Name": "b"}, "Transform": {"Rotation":
        {"X": 0.0, "Y": 0.0, "Z": 0.0, "W": 1.0}, "Translation": {"X": 0.0, "Y": 4.0, "Z": 0.0},
        "Scale3D": {"X": 1.0, "Y": 1.0, "Z": 1.0}}}])";
    RigListScene scene;
    REQUIRE(scene.ready);
    scene.text.Event();
    scene.Execute("Move", "RigUnit_ModifyTransforms",
                  {{"ItemToModify", Items}, {"Weight", "4"}, {"WeightMaximum", "8"}});
    REQUIRE(scene.Begin());
    scene.Run();
    CHECK(scene.IsAt("b", {10.0, 2.0, 0.0}));
}

// 범위가 뒤집혀 있어도 작은 쪽에서 큰 쪽으로 센다.
TEST(UnrealExchangeRigResult_ModifyWithAReversedRange) {
    constexpr StringView Items =
        R"([{"Item": {"Type": "Bone", "Name": "b"}, "Transform": {"Rotation":
        {"X": 0.0, "Y": 0.0, "Z": 0.0, "W": 1.0}, "Translation": {"X": 0.0, "Y": 4.0, "Z": 0.0},
        "Scale3D": {"X": 1.0, "Y": 1.0, "Z": 1.0}}}])";
    RigListScene scene;
    REQUIRE(scene.ready);
    scene.text.Event();
    scene.Execute("Move", "RigUnit_ModifyTransforms",
                  {{"ItemToModify", Items},
                   {"Weight", "0.25"},
                   {"WeightMinimum", "1"},
                   {"WeightMaximum", "0"}});
    REQUIRE(scene.Begin());
    scene.Run();
    CHECK(scene.IsAt("b", {10.0, 1.0, 0.0}));
}

TEST(UnrealExchangeRigResult_ChainInfo) {
    RigListScene scene;
    REQUIRE(scene.ready);
    scene.text.Event();
    scene.Place("Info", "RigUnit_ChainInfo", {{"Items", Chain}, {"Param", "0.5"}});
    for (const StringView out :
         {StringView("Info.ChainLength"), StringView("Info.ParamLength"),
          StringView("Info.ChainStretchFactor"),
          StringView("Info.InterpolatedTransform.Translation.X"),
          StringView("Info.SegmentInfo.SegmentLength"), StringView("Info.SegmentInfo.SegmentParam"),
          StringView("Info.SegmentInfo.SegmentParamLength")}) {
        scene.text.Log(out);
    }

    REQUIRE(scene.Begin());
    CHECK(scene.Logs(30, 15, 1, 15, 10, 0.5, 5));
}

// 만든 노드의 설정을 다른 노드가 이어 쓴다.
TEST(UnrealExchangeRigResult_Splines) {
    constexpr StringView Points = R"([{"X": 0.0, "Y": 0.0, "Z": 0.0}, {"X": 10.0, "Y": 0.0,
        "Z": 0.0}, {"X": 20.0, "Y": 0.0, "Z": 0.0}, {"X": 30.0, "Y": 0.0, "Z": 0.0}])";
    RigListScene scene;
    REQUIRE(scene.ready);
    scene.text.Event();
    scene.Place("Made", "RigUnit_ControlRigSplineFromPoints",
                {{"Points", Points}, {"SamplesPerSegment", "8"}});
    scene.Place("Middle", "RigUnit_PositionFromControlRigSpline", {{"U", "0.5"}});
    scene.Place("Whole", "RigUnit_GetLengthControlRigSpline", {});
    scene.Place("Near", "RigUnit_ClosestParameterFromControlRigSpline",
                {{"Position", R"({"X": 15.0, "Y": 3.0, "Z": 0.0})"}});
    for (const StringView to :
         {StringView("Middle.Spline"), StringView("Whole.Spline"), StringView("Near.Spline")}) {
        scene.text.Link("Made.Spline", to);
    }

    scene.text.Log("Middle.Position.X");
    scene.text.Log("Whole.Length");
    REQUIRE(scene.Begin());
    CHECK(scene.Logs(15, 30));
}

// 글은 이름으로 다룬다.
TEST(UnrealExchangeRigResult_Texts) {
    const JsonEdit left[] = {{"Value", R"("shoulder")"}, {"Count", "3"}};
    const JsonEdit middle[] = {{"Value", R"("shoulder")"}, {"Start", "2"}, {"Count", "3"}};
    const JsonEdit rest[] = {{"Value", R"("shoulder")"}, {"Start", "5"}, {"Count", "-1"}};
    const JsonEdit number[] = {{"Value", "42"}, {"Digits", "4"}};
    const struct {
        StringView type;
        Span<const JsonEdit> edits;
        StringView expected;
    } cases[] = {
        {"RigVMFunction_StringLeft", left, "sho"},
        {"RigVMFunction_StringRight", left, "der"},
        {"RigVMFunction_StringMiddle", middle, "oul"},
        {"RigVMFunction_StringMiddle", rest, "der"},
        {"RigVMFunction_StringPadInteger", number, "0042"},
    };
    for (const auto& each : cases) {
        RigListScene scene;
        REQUIRE(scene.ready);
        scene.text.Variable("shown", "FString", R"("")");
        scene.text.Event();
        scene.Place("Text", each.type, each.edits);
        scene.text.Set("Keep", "shown", "FString");
        scene.text.Link("Text.Result", "Keep.Value");
        REQUIRE(scene.Begin());
        scene.Run();
        const Name found =
            scene.runner.Variable(scene.program->FindVariable(scene.Text("shown"))).Get<Name>();
        CHECK(found == scene.Text(each.expected));
    }
}

// 값만 지나 보내는 노드는 그대로 지나가고 알린다.
TEST(UnrealExchangeRigResult_VisualDebugPassesValues) {
    RigListScene scene;
    REQUIRE(scene.ready);
    scene.text.Event();
    scene.Place("Seen", "RigVMFunction_VisualDebugVectorNoSpace",
                {{"Value", R"({"X": 3.0, "Y": 0.0, "Z": 0.0})"}});
    scene.text.Log("Seen.Value.X");
    REQUIRE(scene.BeginLoosely());
    CHECK(scene.Logs(3) && !scene.attempt->Clean());
}

} // namespace exchange_rig_node_result_tests_file
