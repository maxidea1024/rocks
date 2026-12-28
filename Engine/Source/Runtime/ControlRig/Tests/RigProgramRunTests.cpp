#include "RigTestProgram.h"

using namespace rocks;
using namespace rocks::rig_test;

TEST(RigProgramRun_CallsNodesInOrder) {
    RigProgramScene scene;
    RigTestTables& t = scene.tables;
    const RigOperand speed = t.Variable(scene.Text("speed"), t.Number(2.0), true);
    const RigOperand sum = t.Work(RigValueType::Float);
    t.Event(RigEvent::Forward);
    (void)t.Call("Test.Add", speed, t.Number(3.0), sum);
    scene.Append(sum);
    t.Copy(sum, speed);
    (void)t.Emit(RigOpcode::End);
    scene.Start();
    CHECK(scene.Run().isComplete);
    CHECK(scene.Run().failureCount == 0);
    CHECK(scene.TakeLog(5.0, 8.0));
    scene.Variable("speed").Get<double>() = 10.0;
    (void)scene.Run();
    CHECK(scene.TakeLog(13.0));
    REQUIRE(scene.runner.ResetVariables());
    (void)scene.Run();
    CHECK(scene.TakeLog(5.0));
    CHECK(scene.program.Variables()[1].isPublic && !scene.program.Variables()[0].isPublic);
    CHECK(scene.program.FindVariable(scene.Text("none")) == RigProgram::NoIndex);
    CHECK(scene.program.FindEvent(RigEvent::Backward) == RigProgram::NoIndex);
    CHECK(scene.program.NodeKey(0) == StringView("Test.Add") && scene.program.NodeCount() == 2);
}

TEST(RigProgramRun_BranchesOnAValue) {
    RigProgramScene scene;
    RigTestTables& t = scene.tables;
    const RigOperand value = t.Variable(scene.Text("value"), t.Number(0.0));
    const RigOperand isLess = t.Work(RigValueType::Bool);
    t.Event(RigEvent::Forward);
    (void)t.Call("Test.Less", value, t.Number(1.0), isLess);
    const uint32 toElse = t.JumpIfFalse(isLess);
    scene.Append(1.0);
    const uint32 toEnd = t.Emit(RigOpcode::Jump);
    t.PatchJump(toElse);
    scene.Append(2.0);
    t.PatchJump(toEnd);
    scene.Append(3.0);
    (void)t.Emit(RigOpcode::End);
    scene.Start();
    (void)scene.Run();
    CHECK(scene.TakeLog(1.0, 3.0));
    scene.Variable("value").Get<double>() = 1.0;
    (void)scene.Run();
    CHECK(scene.TakeLog(2.0, 3.0));
}

TEST(RigProgramRun_JumpsByTable) {
    RigProgramScene scene;
    RigTestTables& t = scene.tables;
    const RigOperand choice = t.Variable(scene.Text("choice"), t.Constant(RigValueType::Enum, 0));
    t.Event(RigEvent::Forward);
    CHECK(t.operands.TryPushBack(choice));
    (void)t.Emit(RigOpcode::JumpTable, static_cast<uint32>(t.operands.Size() - 1), 0, 3);
    // 표에 없는 값이다.
    scene.Append(-1.0);
    uint32 ends[4];
    ends[0] = t.Emit(RigOpcode::Jump);
    const int32 values[] = {-5, 2, 2000000000};
    for (uint32 index = 0; index < 3; ++index) {
        CHECK(t.jumps.TryPushBack(RigProgramJump{values[index], t.Next()}));
        scene.Append(static_cast<double>(index));
        ends[index + 1] = t.Emit(RigOpcode::Jump);
    }

    for (const uint32 end : ends) {
        t.PatchJump(end);
    }

    (void)t.Emit(RigOpcode::End);
    scene.Start();
    const auto runs = [&scene](int32 value) noexcept {
        scene.Variable("choice").Get<int32>() = value;
        (void)scene.Run();
    };
    runs(-5);
    CHECK(scene.TakeLog(0.0));
    runs(2);
    CHECK(scene.TakeLog(1.0));
    runs(2000000000);
    CHECK(scene.TakeLog(2.0));
    runs(-6);
    runs(3);
    runs(2000000001);
    CHECK(scene.TakeLog(-1.0, -1.0, -1.0));
}

TEST(RigProgramRun_RepeatsACount) {
    RigProgramScene scene;
    RigTestTables& t = scene.tables;
    const RigOperand count = t.Variable(scene.Text("count"), t.Constant(RigValueType::Int, 3));
    const RigOperand index = t.Work(RigValueType::Int);
    const RigOperand ratio = t.Work(RigValueType::Float);
    const RigOperand number = t.Work(RigValueType::Float);
    t.Event(RigEvent::Forward);
    const uint32 loop = t.BeginLoop(count, index, ratio);
    t.Copy(index, number);
    scene.Append(number);
    scene.Append(ratio);
    t.EndLoop(loop);
    scene.Append(9.0);
    (void)t.Emit(RigOpcode::End);
    scene.Start();
    (void)scene.Run();
    CHECK(scene.TakeLog(0.0, 0.0, 1.0, 0.5, 2.0, 1.0, 9.0));
    scene.Variable("count").Get<int32>() = 1;
    (void)scene.Run();
    CHECK(scene.TakeLog(0.0, 0.0, 9.0));
    const int32 emptyCounts[] = {0, -1, NumericLimits<int32>::Min()};
    for (const int32 none : emptyCounts) {
        scene.Variable("count").Get<int32>() = none;
        (void)scene.Run();
        CHECK(scene.TakeLog(9.0));
    }
}

TEST(RigProgramRun_LeavesAndContinuesTheInnerLoop) {
    RigProgramScene scene;
    RigTestTables& t = scene.tables;
    const RigOperand outer = t.Work(RigValueType::Int);
    const RigOperand inner = t.Work(RigValueType::Int);
    const RigOperand outerNumber = t.Work(RigValueType::Float);
    const RigOperand innerNumber = t.Work(RigValueType::Float);
    const RigOperand isFirst = t.Work(RigValueType::Bool);
    const RigOperand isSecond = t.Work(RigValueType::Bool);
    t.Event(RigEvent::Forward);
    const uint32 outerLoop = t.BeginLoop(t.Constant(RigValueType::Int, 2), outer);
    const uint32 innerLoop = t.BeginLoop(t.Constant(RigValueType::Int, 5), inner);
    t.Copy(inner, innerNumber);
    // 0은 건너뛰고, 2에서 나간다.
    (void)t.Call("Test.Less", innerNumber, t.Number(1.0), isFirst);
    const uint32 toCheck = t.JumpIfFalse(isFirst);
    (void)t.Emit(RigOpcode::LoopContinue);
    t.PatchJump(toCheck);
    (void)t.Call("Test.Less", innerNumber, t.Number(2.0), isSecond);
    const uint32 toExit = t.JumpIfFalse(isSecond);
    scene.Append(innerNumber);
    const uint32 toEnd = t.Emit(RigOpcode::Jump);
    t.PatchJump(toExit);
    (void)t.Emit(RigOpcode::LoopExit);
    // 점프는 자기 반복의 LoopEnd로 갈 수 있다.
    t.PatchJump(toEnd);
    t.EndLoop(innerLoop);
    t.Copy(outer, outerNumber);
    scene.Append(outerNumber);
    t.EndLoop(outerLoop);
    (void)t.Emit(RigOpcode::End);
    scene.Start();
    (void)scene.Run();
    CHECK(scene.TakeLog(1.0, 0.0, 1.0, 1.0));
}

TEST(RigProgramRun_RepeatsForEachElement) {
    RigProgramScene scene;
    RigTestTables& t = scene.tables;
    const RigOperand values = t.Variable(scene.Text("values"), t.NumberArray(4.0, 5.0, 6.0, 7.0));
    const RigOperand limit = t.Variable(scene.Text("limit"), t.Constant(RigValueType::Int, 4));
    const RigOperand element = t.Work(RigValueType::Float);
    t.Event(RigEvent::Forward);
    const uint32 loop = t.BeginLoop(values, RigOperand(), RigOperand(), element);
    scene.Append(element);
    (void)t.Call("Test.Resize", values, limit);
    t.EndLoop(loop);
    (void)t.Emit(RigOpcode::End);
    scene.Start();
    (void)scene.Run();
    CHECK(scene.TakeLog(4.0, 5.0, 6.0, 7.0));
    // 도는 동안 줄면 남은 것만 돈다. 늘어난 것은 돌지 않는다.
    scene.Variable("limit").Get<int32>() = 2;
    (void)scene.Run();
    CHECK(scene.TakeLog(4.0, 5.0));
    scene.Variable("limit").Get<int32>() = 6;
    (void)scene.Run();
    CHECK(scene.TakeLog(4.0, 5.0));
    CHECK(scene.Variable("values").AsArray().Count() == 6);
    scene.Variable("limit").Get<int32>() = 0;
    (void)scene.Run();
    CHECK(scene.TakeLog(4.0));
    (void)scene.Run();
    CHECK(scene.TakeLog());
}

TEST(RigProgramRun_CallsOtherEvents) {
    RigProgramScene scene;
    RigTestTables& t = scene.tables;
    t.Event(RigEvent::Named, scene.Text("step"));
    scene.Append(1.0);
    (void)t.Emit(RigOpcode::End);
    t.Event(RigEvent::Forward);
    const uint32 loop = t.BeginLoop(t.Constant(RigValueType::Int, 2));
    (void)t.Emit(RigOpcode::CallEvent, 0);
    scene.Append(2.0);
    t.EndLoop(loop);
    (void)t.Emit(RigOpcode::End);
    scene.Start();
    (void)scene.Run();
    CHECK(scene.TakeLog(1.0, 2.0, 1.0, 2.0));
    const uint32 step = scene.program.FindEvent(RigEvent::Named, scene.Text("step"));
    CHECK(step == 0);
    CHECK(scene.runner.Execute(step, RigExecuteInput()).isComplete);
    CHECK(scene.TakeLog(1.0));
}

// 한도는 정확히 센다: 이벤트의 길이와 차례마다 몸통의 길이다. 불린 이벤트가 멈추면 부른 쪽도
// 멈춘다.
TEST(RigProgramRun_StopsAtTheInstructionLimit) {
    RigProgramScene scene;
    RigTestTables& t = scene.tables;
    t.Event(RigEvent::Named, scene.Text("step"));
    const uint32 loop = t.BeginLoop(t.Constant(RigValueType::Int, 3));
    scene.Append(1.0);
    t.EndLoop(loop);
    (void)t.Emit(RigOpcode::End);
    t.Event(RigEvent::Forward);
    (void)t.Emit(RigOpcode::CallEvent, 0);
    scene.Append(2.0);
    (void)t.Emit(RigOpcode::End);
    scene.Start();
    // Forward 3, step 4, 차례마다 2다.
    CHECK(scene.Run(RigEvent::Forward, 13).isComplete);
    CHECK(scene.TakeLog(1.0, 1.0, 1.0, 2.0));
    const RigExecuteResult stopped = scene.Run(RigEvent::Forward, 12);
    CHECK(!stopped.isComplete && stopped.failureCount == 0);
    CHECK(scene.TakeLog(1.0, 1.0));
    CHECK(!scene.Run(RigEvent::Forward, 6).isComplete);
    CHECK(!scene.Run(RigEvent::Forward, 0).isComplete);
    CHECK(scene.TakeLog());
}

TEST(RigProgramRun_CopiesComponentsAndConverts) {
    RigProgramScene scene;
    RigTestTables& t = scene.tables;
    const RigOperand transform = t.Variable(
        scene.Text("transform"), t.Constant(RigValueType::Transform, 0, 0, 0, 1, 1, 2, 3, 4, 5, 6));
    const RigOperand vector =
        t.Variable(scene.Text("vector"), t.Constant(RigValueType::Vec3, 0, 0, 0));
    const RigOperand color =
        t.Variable(scene.Text("color"), t.Constant(RigValueType::Color, 0.25, 0, 0, 1));
    const RigOperand number = t.Variable(scene.Text("number"), t.Number(0.5));
    const RigOperand flag = t.Variable(scene.Text("flag"), t.Constant(RigValueType::Bool, 1));
    const RigOperand integer = t.Variable(scene.Text("integer"), t.Constant(RigValueType::Int, 0));
    const RigOperand turn =
        t.Variable(scene.Text("turn"), t.Constant(RigValueType::Rotator, 0, 90, 0));
    const RigOperand back =
        t.Variable(scene.Text("back"), t.Constant(RigValueType::Rotator, 0, 0, 0));
    using Part = RigValueComponent;
    t.Event(RigEvent::Forward);
    t.Copy(transform, vector, Part::Translation);
    t.Copy(vector, vector, Part::X, Part::Z);
    t.Copy(number, transform, Part::Whole, Part::ScaleY);
    t.Copy(turn, transform, Part::Whole, Part::Rotation);
    t.Copy(transform, back, Part::Rotation);
    t.Copy(number, color, Part::Whole, Part::Green);
    t.Copy(color, color, Part::Red, Part::Blue);
    t.Copy(color, number, Part::Red);
    t.Copy(flag, integer);
    t.Copy(integer, color, Part::Whole, Part::Red);
    (void)t.Emit(RigOpcode::End);
    scene.Start();
    CHECK(scene.Run().failureCount == 0);
    CHECK(scene.Variable("vector").Get<Vec3d>() == Vec3d(1.0, 2.0, 1.0));
    const Transform3d& moved = scene.Variable("transform").Get<Transform3d>();
    CHECK(moved.scale == Vec3d(4.0, 0.5, 6.0));
    CHECK(NearRotation(moved.rotation, Rotator<double>(0.0, 90.0, 0.0).ToQuaternion()));
    CHECK(math::Abs(scene.Variable("back").Get<Rotator<double>>().yaw - 90.0) < 1.0e-9);
    const LinearColor& tint = scene.Variable("color").Get<LinearColor>();
    CHECK(tint.r == 1.0f && tint.g == 0.5f && tint.b == 0.25f && tint.a == 1.0f);
    CHECK(scene.Variable("number").Get<double>() == 0.25);
    CHECK(scene.Variable("integer").Get<int32>() == 1);
    // 각도로 바꿀 수 없는 회전은 알리고 0이 된다.
    scene.Variable("turn").Get<Rotator<double>>().yaw = platform::PlatformMath::QuietNaN<double>();
    const RigExecuteResult failed = scene.Run();
    CHECK(failed.failureCount == 1 && failed.firstFailure.node == RigNodeFailure::NoNode &&
          failed.firstFailure.error == RigNodeError::NotFinite);
    CHECK(scene.Variable("back").Get<Rotator<double>>() == Rotator<double>());
}

TEST(RigProgramRun_PassesTheChosenType) {
    RigProgramScene scene;
    RigTestTables& t = scene.tables;
    const RigOperand place =
        t.Variable(scene.Text("place"), t.Constant(RigValueType::Vec3, 0, 0, 0));
    const RigOperand name = t.Variable(scene.Text("name"), t.NameConstant(Name()));
    const RigOperand list = t.Variable(scene.Text("list"), t.NumberArray());
    const RigOperand copied = t.Variable(scene.Text("copied"), t.NumberArray());
    t.Event(RigEvent::Forward);
    (void)t.CallNode(t.Node("Test.Pass", RigValueType::Vec3),
                     t.Constant(RigValueType::Vec3, 1, 2, 3), place);
    (void)t.CallNode(t.Node("Test.Pass", RigValueType::Name), t.NameConstant(scene.Text("hand")),
                     name);
    (void)t.CallNode(t.Node("Test.PassArray"), t.NumberArray(1.0, 2.0), list);
    t.Copy(list, copied);
    (void)t.Emit(RigOpcode::End);
    scene.Start();
    (void)scene.Run();
    CHECK(scene.Run().failureCount == 0);
    CHECK(scene.Variable("place").Get<Vec3d>() == Vec3d(1.0, 2.0, 3.0));
    CHECK(scene.Variable("name").Get<Name>() == scene.Text("hand"));
    const Span<double> values = scene.Variable("copied").Values<double>();
    CHECK(values.Size() == 2 && values[0] == 1.0 && values[1] == 2.0);
}

TEST(RigProgramRun_ReadsPropertiesAndTheirPins) {
    RigProgramScene scene;
    RigTestTables& t = scene.tables;
    const Array<uint8> properties = scene.SumProperties(3, "wrist");
    const RigOperand sum = t.Variable(scene.Text("sum"), t.Number(0.0));
    const RigOperand name = t.Variable(scene.Text("name"), t.NameConstant(Name()));
    const RigOperand empty = t.Variable(scene.Text("empty"), t.Number(5.0));
    t.Event(RigEvent::Forward);
    (void)t.CallNode(t.Node("Test.Sum", RigValueType::Float, properties.View()), sum, name,
                     t.Number(1.0), t.Number(2.0), t.Number(4.0));
    (void)t.CallNode(t.Node("Test.Sum"), empty, t.Work(RigValueType::Name));
    (void)t.Emit(RigOpcode::End);
    scene.Start();
    (void)scene.Run();
    CHECK(scene.Variable("sum").Get<double>() == 307.0);
    CHECK(scene.Variable("name").Get<Name>() == scene.Text("wrist"));
    CHECK(scene.Variable("empty").Get<double>() == 0.0);
}

// 요소는 이름으로 찾고, 계층의 구조가 바뀌면 다시 찾는다.
TEST(RigProgramRun_FindsElementsByName) {
    RigProgramScene scene;
    RigTestTables& t = scene.tables;
    const uint32 first = scene.Bone("first", NoElement, At(0.0, 0.0, 0.0));
    const uint32 hand = scene.Bone("hand", NoElement, At(0.0, 0.0, 0.0));
    const uint32 pivot = scene.Pivot("pivot", NoElement, At(0.0, 0.0, 0.0));
    const RigOperand element =
        t.Variable(scene.Text("element"), t.Element(RigElementKind::Bone, scene.Text("hand")));
    const RigOperand seen = t.Variable(scene.Text("seen"), t.Constant(RigValueType::Vec3, 0, 0, 0));
    t.Event(RigEvent::Forward);
    (void)t.Call("Test.Place", element, t.Constant(RigValueType::Vec3, 1, 2, 3));
    (void)t.Call("Test.ReadPlace", t.Element(RigElementKind::Bone, scene.Text("hand")), seen);
    (void)t.Emit(RigOpcode::End);
    scene.Start();
    CHECK(scene.Run().failureCount == 0);
    CHECK(scene.Global(hand).translation == Vec3d(1.0, 2.0, 3.0));
    CHECK(scene.Variable("seen").Get<Vec3d>() == Vec3d(1.0, 2.0, 3.0));
    scene.builder.Remove(first);
    CHECK(scene.hierarchy.SetTransform(hand - 1, At(0.0, 0.0, 0.0), RigSpace::Global));
    CHECK(scene.Run().failureCount == 0);
    CHECK(scene.Global(hand - 1).translation == Vec3d(1.0, 2.0, 3.0));

    // 없는 요소와 다른 종류의 요소다.
    scene.Variable("element").Get<RigElementRef>() =
        RigElementRef{RigElementKey{RigElementKind::Pivot, scene.Text("pivot")}};
    RigExecuteResult result = scene.Run();
    CHECK(result.failureCount == 1 && result.firstFailure.error == RigNodeError::WrongElementKind);
    CHECK(scene.Global(pivot - 1).translation == Vec3d::Zero());
    scene.builder.Remove(hand - 1);
    scene.Variable("element").Get<RigElementRef>() = RigElementRef();
    result = scene.Run();
    CHECK(result.failureCount == 2 && result.firstFailure.error == RigNodeError::MissingElement);
    CHECK(scene.Variable("seen").Get<Vec3d>() == Vec3d::Zero());
    CHECK(scene.runner.Failures().Size() == 3);
}

// 기억한 번호는 이름과 함께 본다. 이름만 바꾸거나 다른 계층에서 옮겨 온 값도 맞는 요소를 찾는다.
TEST(RigProgramRun_FindsChangedElements) {
    RigProgramScene scene;
    RigTestTables& t = scene.tables;
    (void)scene.Bone("hand", NoElement, At(1.0, 0.0, 0.0));
    (void)scene.Bone("foot", NoElement, At(2.0, 0.0, 0.0));
    (void)scene.Pivot("hand", NoElement, At(3.0, 0.0, 0.0));
    const RigOperand item =
        t.Variable(scene.Text("item"), t.Element(RigElementKind::Bone, scene.Text("hand")));
    const RigOperand place = t.Work(RigValueType::Vec3);
    const RigOperand x = t.Work(RigValueType::Float);
    t.Event(RigEvent::Forward);
    (void)t.Call("Test.ReadPlace", item, place);
    t.Copy(place, x, RigValueComponent::X);
    scene.Append(x);
    (void)t.Emit(RigOpcode::End);
    scene.Start();
    CHECK(scene.Run().failureCount == 0);
    CHECK(scene.TakeLog(1.0));
    RigElementRef& reference = scene.Variable("item").Get<RigElementRef>();
    CHECK(reference.lastFound == 0);
    reference.key.name = scene.Text("foot");
    CHECK(scene.Run().failureCount == 0);
    CHECK(scene.TakeLog(2.0));
    reference.key = RigElementKey{RigElementKind::Pivot, scene.Text("hand")};
    CHECK(scene.Run().failureCount == 0);
    CHECK(scene.TakeLog(3.0));
    // 없는 이름을 찾은 뒤에 있는 이름으로 바꾼다.
    reference.key.name = scene.Text("missing");
    CHECK(scene.Run().firstFailure.error == RigNodeError::MissingElement);
    CHECK(scene.TakeLog(0.0));
    reference.key = RigElementKey{RigElementKind::Bone, scene.Text("foot")};
    CHECK(scene.Run().failureCount == 0);
    CHECK(scene.TakeLog(2.0));

    // 요소의 차례와 수가 다른 계층이다. 구조의 버전은 같을 수 있다.
    RigHierarchy other(scene.allocator);
    REQUIRE(RigHierarchyBuilder(other).AddBone(scene.Text("foot"), NoElement, At(9.0, 0.0, 0.0)));
    RigProgramRunner runner(scene.allocator);
    REQUIRE(runner.Create(scene.program, other));
    runner.Variable(item.Index()).Get<RigElementRef>() = reference;
    CHECK(reference.lastFound == 1);
    CHECK(runner.Execute(0, RigExecuteInput()).failureCount == 0);
    CHECK(runner.Variable(scene.log.Index()).Values<double>()[0] == 9.0);
    CHECK(runner.Variable(item.Index()).Get<RigElementRef>().lastFound == 0);
}

// 큰 배열의 복사는 크기만큼 명령으로 센다.
TEST(RigProgramRun_CountsArrayCopies) {
    RigProgramScene scene;
    RigTestTables& t = scene.tables;
    const RigOperand copied = t.Work(RigValueType::Float, true);
    t.Event(RigEvent::Forward);
    t.Copy(scene.log, copied);
    (void)t.Emit(RigOpcode::End);
    scene.Start();
    REQUIRE(scene.Variable("log").Resize(800));
    // 명령 둘과 6400바이트다.
    CHECK(scene.Run(RigEvent::Forward, 102).isComplete);
    CHECK(!scene.Run(RigEvent::Forward, 101).isComplete);
}

// 색의 성분은 float다. 들어가지 않는 수는 0이 되고 알린다.
TEST(RigProgramRun_ReportsNumbersTooLargeForAColor) {
    RigProgramScene scene;
    RigTestTables& t = scene.tables;
    const RigOperand value = t.Variable(scene.Text("value"), t.Number(2.0));
    const RigOperand color = t.Work(RigValueType::Color);
    const RigOperand read = t.Work(RigValueType::Float);
    t.Event(RigEvent::Forward);
    t.Copy(value, color, RigValueComponent::Whole, RigValueComponent::Green);
    t.Copy(color, read, RigValueComponent::Green);
    scene.Append(read);
    (void)t.Emit(RigOpcode::End);
    scene.Start();
    CHECK(scene.Run().failureCount == 0);
    CHECK(scene.TakeLog(2.0));
    const double tooLarge[] = {1e300, -1e39, platform::PlatformMath::QuietNaN<double>()};
    for (const double each : tooLarge) {
        scene.Variable("value").Get<double>() = each;
        const RigExecuteResult result = scene.Run();
        CHECK(result.failureCount == 1 && result.firstFailure.error == RigNodeError::NotFinite &&
              result.firstFailure.node == RigNodeFailure::NoNode);
        CHECK(scene.TakeLog(0.0));
    }
}

TEST(RigProgramRun_BuildsElementsOnlyInConstruction) {
    RigProgramScene scene;
    RigTestTables& t = scene.tables;
    t.Event(RigEvent::Named, scene.Text("add"));
    (void)t.Call("Test.AddBone", t.NameConstant(scene.Text("added")));
    (void)t.Emit(RigOpcode::End);
    t.Event(RigEvent::Construction);
    (void)t.Emit(RigOpcode::CallEvent, 0);
    (void)t.Emit(RigOpcode::End);
    t.Event(RigEvent::Forward);
    (void)t.Emit(RigOpcode::CallEvent, 0);
    (void)t.Emit(RigOpcode::End);
    scene.Start();
    const RigExecuteResult refused = scene.Run();
    CHECK(refused.failureCount == 1 && refused.firstFailure.error == RigNodeError::NotAllowed);
    CHECK(scene.hierarchy.ElementCount() == 0);
    CHECK(scene.Run(RigEvent::Construction).failureCount == 0);
    CHECK(scene.hierarchy.ElementCount() == 1);
}

TEST(RigProgramRun_RecordsEachFailureOnce) {
    RigProgramScene scene;
    RigTestTables& t = scene.tables;
    const RigOperand error = t.Variable(scene.Text("error"), t.Constant(RigValueType::Int, 3));
    const RigOperand writes = t.Variable(scene.Text("writes"), t.Constant(RigValueType::Bool, 0));
    const RigOperand result = t.Variable(scene.Text("result"), t.Number(5.0));
    t.Event(RigEvent::Forward);
    const uint32 loop = t.BeginLoop(t.Constant(RigValueType::Int, 3));
    const uint32 node = t.Call("Test.Fail", error, writes, result);
    t.EndLoop(loop);
    scene.Append(1.0);
    (void)t.Emit(RigOpcode::End);
    scene.Start();
    const RigNodeFailure expected{node, RigNodeError::IndexOutOfRange, RigElementKey()};
    RigExecuteResult run = scene.Run();
    CHECK(run.isComplete && run.failureCount == 3 && run.firstFailure == expected);
    CHECK(scene.TakeLog(1.0));
    CHECK(scene.Variable("result").Get<double>() == 0.0);
    (void)scene.Run();
    REQUIRE(scene.runner.Failures().Size() == 1);
    CHECK(scene.runner.Failures()[0] == expected);
    // 알린 뒤에 쓴 값은 남는다.
    scene.Variable("writes").Get<bool>() = true;
    scene.Variable("error").Get<int32>() = 8;
    (void)scene.Run();
    CHECK(scene.Variable("result").Get<double>() == 7.0);
    CHECK(scene.runner.Failures().Size() == 2);
    scene.runner.ClearFailures();
    CHECK(scene.runner.Failures().IsEmpty());
    (void)scene.Run();
    CHECK(scene.runner.Failures().Size() == 1);
    scene.Variable("error").Get<int32>() = -1;
    run = scene.Run();
    CHECK(run.failureCount == 0 && run.firstFailure == RigNodeFailure());
}

TEST(RigProgramRun_KeepsABoundedFailureList) {
    RigProgramScene scene;
    RigTestTables& t = scene.tables;
    t.Event(RigEvent::Forward);
    for (uint32 index = 0; index < RigProgramRunner::MaxFailures + 5; ++index) {
        (void)t.Call("Test.Fail", t.Constant(RigValueType::Int, 0),
                     t.Constant(RigValueType::Bool, 0), t.Work(RigValueType::Float));
    }

    (void)t.Emit(RigOpcode::End);
    scene.Start();
    CHECK(scene.Run().failureCount == RigProgramRunner::MaxFailures + 5);
    CHECK(scene.runner.Failures().Size() == RigProgramRunner::MaxFailures);
    CHECK(scene.runner.Failures()[63].node == 63);
}

TEST(RigProgramRun_LimitsArrays) {
    RigProgramScene scene;
    RigTestTables& t = scene.tables;
    const RigOperand count = t.Variable(
        scene.Text("count"), t.Constant(RigValueType::Int, RigNodeContext::MaxArrayCount));
    t.Event(RigEvent::Forward);
    (void)t.Call("Test.Resize", scene.log, count);
    (void)t.Emit(RigOpcode::End);
    scene.Start();
    CHECK(scene.Run().failureCount == 0);
    CHECK(scene.Variable("log").AsArray().Count() == RigNodeContext::MaxArrayCount);
    const int32 badCounts[] = {static_cast<int32>(RigNodeContext::MaxArrayCount + 1), -1};
    for (const int32 bad : badCounts) {
        scene.Variable("count").Get<int32>() = bad;
        CHECK(scene.Run().firstFailure.error == RigNodeError::LimitExceeded);
        CHECK(scene.Variable("log").AsArray().Count() == RigNodeContext::MaxArrayCount);
    }
}
