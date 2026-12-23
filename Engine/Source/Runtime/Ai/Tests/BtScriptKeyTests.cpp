#include "BtScriptTestSupport.h"

#include <Ai/BehaviorTree/Composites/BtSequence.generated.h>
#include <Ai/BehaviorTree/Composites/BtSequence.h>
#include <Ai/BehaviorTree/Tasks/BtTaskScriptNode.generated.h>
#include <Ai/BehaviorTree/Tasks/BtTaskScriptNode.h>
#include <Ai/Blackboard/BlackboardScriptKey.generated.h>
#include <Ai/Blackboard/BlackboardScriptKey.h>
#include <Core/Math/Rotator.h>
#include <Core/Math/Vector3.h>
#include <Core/Move.h>
#include <Object/PropertyBag.h>
#include <Object/PropertyBagTypes.h>
#include <TestSupport/Test.h>

// 스크립트 노드의 blackboard key와 함수 시험이다(Docs/Design/AiRuntime 14.9절 AI7c2–c4): key 이름
// 풀기, 노드 함수의 읽기·쓰기·비우기, 쓰기 실패의 Warning, BlackboardComponent의 이름 함수. 트리는
// Sequence [스크립트 task "Script", "Next"]이고 Next는 늘 실행 중으로 남는다.
using namespace rocks;
using namespace rocks::test::ai_bt_run;
using namespace rocks::test::ai_bt_script;
namespace bt_script_key_tests_file {

namespace {

using Kind = BlackboardKeyKind;

constexpr StringView KeyNodeName = "Script";
constexpr StringView NextName = "Next";
// 여러 번 써도 Warning이 한 번임을 보는 frame 수다.
constexpr int RepeatFrames = 5;
constexpr int32 GivenAmmo = 12;
constexpr float GivenRatio = 0.75f;

// 정수 필드 값은 맞은 검사의 bit 합이다(실패한 검사가 보이게).
constexpr StringView KeyText = R"(class Resolve : BtScriptTask {
    @edit var Given = BlackboardScriptKey(KeyName: "ammo");
    @edit var Empty: BlackboardScriptKey;
    @edit var Loose = BlackboardScriptKey(NoneIsAllowed: true);
    @edit var Lost = BlackboardScriptKey(KeyName: "Nowhere");
    var Hidden: BlackboardScriptKey;
    var Passed: int = 0;

    override fn ReceiveExecute(_: Actor?) {
        if (Given.KeyName == "ammo") {
            Passed = Passed + 1;
        }
        if (Empty.KeyName == "Flag") {
            Passed = Passed + 2;
        }
        if (Loose.KeyName == "") {
            Passed = Passed + 4;
        }
        if (Lost.KeyName == "Nowhere") {
            Passed = Passed + 8;
        }
        if (Hidden.KeyName == "Flag") {
            Passed = Passed + 16;
        }
        FinishExecute(true);
    }
}

// 트리에 blackboard가 없다: 읽기는 기본값이고 쓰기는 Warning이다.
class Boardless : BtScriptTask {
    @edit var Empty: BlackboardScriptKey;
    var Passed: int = 0;

    override fn ReceiveExecute(_: Actor?) {
        if (Empty.KeyName == "") {
            Passed = Passed + 1;
        }
        if (OwnerBlackboard() == null) {
            Passed = Passed + 2;
        }
        if (OwnerComponent() != null) {
            Passed = Passed + 4;
        }
        if (BlackboardValueAsInt(Empty) == 0) {
            Passed = Passed + 8;
        }
        let name = BlackboardValueAsString(Empty);
        if (name.Value == "") {
            Passed = Passed + 16;
        }
        SetBlackboardValueAsInt(Empty, 1);
        ClearBlackboardValue(Empty);
        FinishExecute(true);
    }
}

// 모든 종류를 쓰고 읽는다. Kind는 시험이 C++로 준 클래스를 OtherKind로 옮긴다.
class Everything : BtScriptTask {
    @edit var Flag = BlackboardScriptKey(KeyName: "Flag");
    @edit var Ammo = BlackboardScriptKey(KeyName: "Ammo");
    @edit var Ratio = BlackboardScriptKey(KeyName: "Ratio");
    @edit var Mode = BlackboardScriptKey(KeyName: "Mode");
    @edit var Label = BlackboardScriptKey(KeyName: "Label");
    @edit var Note = BlackboardScriptKey(KeyName: "Note");
    @edit var Spot = BlackboardScriptKey(KeyName: "Spot");
    @edit var Facing = BlackboardScriptKey(KeyName: "Facing");
    @edit var Target = BlackboardScriptKey(KeyName: "Target");
    @edit var Kind = BlackboardScriptKey(KeyName: "Kind");
    @edit var OtherKind = BlackboardScriptKey(KeyName: "OtherKind");
    @edit var Gone = BlackboardScriptKey(KeyName: "Gone");
    var Passed: int = 0;

    override fn ReceiveExecute(owner: Actor?) {
        SetBlackboardValueAsBool(Flag, true);
        SetBlackboardValueAsInt(Ammo, 12);
        SetBlackboardValueAsFloat(Ratio, 0.75);
        SetBlackboardValueAsEnum(Mode, 2);
        SetBlackboardValueAsName(Label, "Guard_Post");
        SetBlackboardValueAsString(Note, "Patrol Route");
        SetBlackboardValueAsVector(Spot, vec3(1.0, 2.0, 3.0));
        SetBlackboardValueAsRotator(Facing, Rotator(Yaw: 90.0));
        SetBlackboardValueAsObject(Target, owner);
        SetBlackboardValueAsClass(OtherKind, BlackboardValueAsClass(Kind));

        if (BlackboardValueAsBool(Flag)) {
            Passed = Passed + 1;
        }
        if (BlackboardValueAsInt(Ammo) == 12) {
            Passed = Passed + 2;
        }
        if (Math.NearlyEqual(float(BlackboardValueAsFloat(Ratio)), 0.75, 0.001)) {
            Passed = Passed + 4;
        }
        if (BlackboardValueAsEnum(Mode) == 2) {
            Passed = Passed + 8;
        }
        let readLabel = BlackboardValueAsName(Label);
        if (readLabel.Value == "Guard_Post") {
            Passed = Passed + 16;
        }
        let readNote = BlackboardValueAsString(Note);
        if (readNote.Value == "Patrol Route") {
            Passed = Passed + 32;
        }
        if (Math.NearlyEqual(BlackboardValueAsVector(Spot), vec3(1.0, 2.0, 3.0), 0.001)) {
            Passed = Passed + 64;
        }
        let readFacing = BlackboardValueAsRotator(Facing);
        if (Math.NearlyEqual(readFacing.Yaw, 90.0, 0.001) &&
            Math.NearlyEqual(readFacing.Pitch, 0.0, 0.001)) {
            Passed = Passed + 128;
        }
        if (BlackboardValueAsObject(Target) == owner && BlackboardValueAsActor(Target) == owner) {
            Passed = Passed + 256;
        }
        if (BlackboardValueAsClass(OtherKind) != null) {
            Passed = Passed + 512;
        }
        // 종류가 다른 key와 비운 key는 기본값이다.
        ClearBlackboardValue(Gone);
        if (BlackboardValueAsInt(Gone) == 0 && BlackboardValueAsInt(Flag) == 0) {
            Passed = Passed + 1024;
        }
        // Actor가 아닌 객체는 객체로만 보인다.
        SetBlackboardValueAsObject(Target, OwnerComponent());
        if (BlackboardValueAsObject(Target) != null && BlackboardValueAsActor(Target) == null) {
            Passed = Passed + 2048;
        }
        FinishExecute(true);
    }
}

// tick마다 종류가 다른 key와 없는 key에 쓴다. 이름을 바꾸면 다음 호출부터 새 key다.
class Wrong : BtScriptTask {
    @edit var Flag = BlackboardScriptKey(KeyName: "Flag");
    var Ticks: int = 0;

    override fn ReceiveTick(_: Actor?, _: float32) {
        Ticks = Ticks + 1;
        SetBlackboardValueAsInt(Flag, 1);
        SetBlackboardValueAsInt(BlackboardScriptKey(KeyName: "Nowhere"), 1);
        if (Ticks == 3) {
            Flag.KeyName = "Ammo";
            SetBlackboardValueAsInt(Flag, 7);
        }
    }
}

class ByName : BtScriptTask {
    var Passed: int = 0;

    override fn ReceiveExecute(owner: Actor?) {
        if (let board = OwnerBlackboard()) {
            try board.SetValueAsBool("Flag", true);
            try board.SetValueAsInt("AMMO", 12);
            try board.SetValueAsFloat("Ratio", 0.75);
            try board.SetValueAsEnum("Mode", 2);
            try board.SetValueAsName("Label", "Guard_Post");
            try board.SetValueAsString("Note", "Patrol Route");
            try board.SetValueAsRotator("Facing", Rotator(Yaw: 90.0));
            try board.SetValueAsObject("Target", owner);
            try board.SetValueAsClass("OtherKind", board.ValueAsClass("Kind"));
            if (board.ValueAsBool("Flag") && board.ValueAsInt("ammo") == 12) {
                Passed = Passed + 1;
            }
            if (Math.NearlyEqual(float(board.ValueAsFloat("Ratio")), 0.75, 0.001) &&
                board.ValueAsEnum("Mode") == 2) {
                Passed = Passed + 2;
            }
            let label = board.ValueAsName("Label");
            let note = board.ValueAsString("Note");
            if (label.Value == "Guard_Post" && note.Value == "Patrol Route") {
                Passed = Passed + 4;
            }
            if (board.ValueAsObject("Target") == owner && board.ValueAsActor("Target") == owner) {
                Passed = Passed + 8;
            }
            if (board.ValueAsClass("OtherKind") != null) {
                Passed = Passed + 16;
            }

            // 위치: 값이 없으면 놓이지 않았고, 놓으면 뽑을 수 있다.
            let before = board.LocationFromEntry("Spot");
            if (!board.IsVectorValueSet("Spot") && before.Error == Error.NotFound) {
                Passed = Passed + 32;
            }
            try board.SetValueAsVector("Spot", vec3(1.0, 2.0, 3.0));
            let after = board.LocationFromEntry("Spot");
            if (let spot = after.Value) {
                if (board.IsVectorValueSet("Spot") &&
                    Math.NearlyEqual(spot, vec3(1.0, 2.0, 3.0), 0.001) &&
                    Math.NearlyEqual(board.ValueAsVector("Spot"), vec3(1.0, 2.0, 3.0), 0.001)) {
                    Passed = Passed + 64;
                }
            }
            board.ClearValue("Spot");
            if (!board.IsVectorValueSet("Spot")) {
                Passed = Passed + 128;
            }
            let turned = board.RotationFromEntry("Facing");
            if (let rotation = turned.Value) {
                if (Math.NearlyEqual(rotation.Yaw, 90.0, 0.001) &&
                    Math.NearlyEqual(board.ValueAsRotator("Facing").Yaw, 90.0, 0.001)) {
                    Passed = Passed + 256;
                }
            }

            // 없는 이름과 다른 종류다.
            let missing = board.SetValueAsInt("Nowhere", 1);
            let missingName = board.SetValueAsName("Nowhere", "Unseen");
            if (missing.Error == Error.NotFound && missingName.Error == Error.NotFound) {
                Passed = Passed + 512;
            }
            let mismatched = board.SetValueAsInt("Flag", 1);
            if (mismatched.Error == Error.InvalidArgument && board.ValueAsInt("Flag") == 0) {
                Passed = Passed + 1024;
            }
        }
        FinishExecute(true);
    }
}
)";

constexpr StringView KeyNames[] = {
    "Resolve",         "Resolve.Given",        "Resolve.Empty",     "Resolve.Loose",
    "Resolve.Lost",    "Resolve.Hidden",       "Resolve.Passed",    "Boardless",
    "Boardless.Empty", "Boardless.Passed",     "Everything",        "Everything.Flag",
    "Everything.Ammo", "Everything.Ratio",     "Everything.Mode",   "Everything.Label",
    "Everything.Note", "Everything.Spot",      "Everything.Facing", "Everything.Target",
    "Everything.Kind", "Everything.OtherKind", "Everything.Gone",   "Everything.Passed",
    "Wrong",           "Wrong.Flag",           "Wrong.Ticks",       "ByName",
    "ByName.Passed",
};

constexpr ScriptProgram KeyProgram{KeyText, KeyNames};

// 검사 bit가 모두 맞은 값이다.
constexpr int64 ResolvePassed = 31;
// Resolve에서 Lost의 이름이 선언 그대로인 검사의 bit다.
constexpr int64 LostUnchanged = 8;
constexpr int64 BoardlessPassed = 31;
constexpr int64 EverythingPassed = 4095;
constexpr int64 ByNamePassed = 2047;

struct KeyEntry {
    StringView name;
    Kind kind;
};

constexpr KeyEntry BoardKeys[] = {
    {"Flag", Kind::Bool},   {"Ammo", Kind::Int},        {"Ratio", Kind::Float},
    {"Mode", Kind::Enum},   {"Label", Kind::Name},      {"Note", Kind::String},
    {"Spot", Kind::Vector}, {"Facing", Kind::Rotator},  {"Target", Kind::Object},
    {"Kind", Kind::Class},  {"OtherKind", Kind::Class}, {"Gone", Kind::Int},
};

struct KeyTree {
    KeyTree(ai_bt_test::TreeEnv& scene, StringView scriptClass, bool withBoard = true,
            const PropertyBag* values = nullptr) noexcept {
        const ObjectHandle tree = scene.Tree(1);
        const ObjectHandle root = scene.Node<BtSequence>(tree);
        const ObjectHandle script = scene.Node<BtTaskScriptNode>(tree, KeyNodeName);
        const ObjectHandle next = MakeTask(scene, tree, NextName);
        scene.control.For(NextName).result = BtNodeResult::InProgress;
        BtTaskScriptNode* const data = scene.Get<BtTaskScriptNode>(script);
        if (data == nullptr || !scene.SetRoot(tree, root) || !scene.AddChild(root, script) ||
            !scene.AddChild(root, next)) {
            return;
        }

        data->scriptClass = ClassRef<BtScriptTask>(KeyProgram.ClassId(scriptClass));
        if (values != nullptr) {
            auto copied = values->TryClone(scene.registry.ObjectAllocator());
            if (!copied) {
                return;
            }

            data->scriptValues = Move(copied.Value());
        }

        if (withBoard) {
            const ObjectHandle board = scene.Board(1);
            for (const KeyEntry& entry : BoardKeys) {
                if (!scene.AddKey(board, entry.name, entry.kind)) {
                    return;
                }
            }

            if (!scene.SetBoard(tree, board)) {
                return;
            }
        }

        auto built = scene.Build(tree);
        ready = built.IsOk() || FailWith("build", ErrorCodeName(built.Error()));
        if (ready) {
            set = built.Value();
        }
    }

    BlackboardKey Key(StringView name) const noexcept {
        return set->Template(0)->Blackboard()->KeyIdByText(name);
    }

    SharedPtr<const BehaviorTreeTemplateSet> set;
    bool ready = false;
};

} // namespace

// 객체를 만들 때 key 필드를 모두 푼다: 적힌 이름은 그대로, 빈 이름은 첫 key, None 허용이면 빈
// 그대로, 없는 이름은 Warning. `@edit`이 아닌 필드도 푼다.
TEST(BtScriptKeys_ResolveNames) {
    Logs logs;
    ai_bt_test::TreeEnv scene;
    REQUIRE(scene.registered);
    KeyTree tree(scene, "Resolve");
    REQUIRE(tree.ready);
    ScriptBtWorld world(KeyProgram);
    REQUIRE(world.prepared);
    REQUIRE(world.Start());
    const ObjectHandle brain = world.BoardBrain(tree.set);
    REQUIRE(!brain.IsNull());
    REQUIRE(world.StartTree(brain, tree.set));
    REQUIRE(world.RunUntil([&] { return ExecuteRuns(scene, NextName) == 1; }));
    CHECK(world.IntIs(world.NodeObject(brain), "Resolve.Passed", ResolvePassed));
    CHECK(logs.Contains("Failed to find key 'Nowhere' in BB asset"));
    CHECK(logs.Warnings() == 1);
    CHECK(logs.Errors() == 0);
}

// 노드별 값의 key가 필드 초기값을 덮은 뒤에 푼다.
TEST(BtScriptKeys_ResolveGivenValue) {
    Logs logs;
    ai_bt_test::TreeEnv scene;
    REQUIRE(scene.registered);
    Allocator& allocator = scene.registry.ObjectAllocator();
    PropertyBag values;
    PropertyBagPropertyDesc desc(allocator);
    REQUIRE(desc.name.TryAssign("Lost"));
    desc.valueType = PropertyBagPropertyType::Struct;
    desc.valueTypeId = TypeIdOf<BlackboardScriptKey>();
    REQUIRE(values.AddProperties(scene.registry.Types(), allocator,
                                 Span<const PropertyBagPropertyDesc>(&desc, 1)));
    BlackboardScriptKey key(allocator);
    REQUIRE(key.keyName.TryAssign("Ratio"));
    REQUIRE(values.SetStruct("Lost", TypeIdOf<BlackboardScriptKey>(), &key));

    KeyTree tree(scene, "Resolve", true, &values);
    REQUIRE(tree.ready);
    ScriptBtWorld world(KeyProgram);
    REQUIRE(world.prepared);
    REQUIRE(world.Start());
    const ObjectHandle brain = world.BoardBrain(tree.set);
    REQUIRE(!brain.IsNull());
    REQUIRE(world.StartTree(brain, tree.set));
    REQUIRE(world.RunUntil([&] { return ExecuteRuns(scene, NextName) == 1; }));
    CHECK(world.IntIs(world.NodeObject(brain), "Resolve.Passed", ResolvePassed - LostUnchanged));
    CHECK(logs.Warnings() == 0);
    CHECK(logs.Errors() == 0);
}

// 트리에 blackboard가 없으면 풀지 않고, 읽기는 기본값, 쓰기는 Warning이다.
TEST(BtScriptKeys_WithoutBlackboard) {
    Logs logs;
    ai_bt_test::TreeEnv scene;
    REQUIRE(scene.registered);
    KeyTree tree(scene, "Boardless", false);
    REQUIRE(tree.ready);
    ScriptBtWorld world(KeyProgram);
    REQUIRE(world.prepared);
    REQUIRE(world.Start());
    const ObjectHandle brain = world.ActorBrain();
    REQUIRE(world.StartTree(brain, tree.set));
    REQUIRE(world.RunUntil([&] { return ExecuteRuns(scene, NextName) == 1; }));
    CHECK(world.IntIs(world.NodeObject(brain), "Boardless.Passed", BoardlessPassed));
    CHECK(
        logs.Contains("Behavior tree script node Script could not set blackboard key  (NotReady)"));
    CHECK(logs.Warnings() == 1);
    CHECK(logs.Errors() == 0);
}

// 노드 함수가 모든 종류를 쓰고 읽는다. 쓴 값은 C++에서도 같다.
TEST(BtScriptKeys_NodeFunctions) {
    Logs logs;
    ai_bt_test::TreeEnv scene;
    REQUIRE(scene.registered);
    KeyTree tree(scene, "Everything");
    REQUIRE(tree.ready);
    ScriptBtWorld world(KeyProgram);
    REQUIRE(world.prepared);
    REQUIRE(world.Start());
    const ObjectHandle brain = world.BoardBrain(tree.set);
    REQUIRE(!brain.IsNull());
    REQUIRE(world.OnBoard(brain, [&](BlackboardComponent& board) noexcept {
        CHECK(board.SetValueAsClass(tree.Key("Kind"), TypeIdOf<Pawn>()));
        CHECK(board.SetValueAsInt(tree.Key("Gone"), GivenAmmo));
    }));
    REQUIRE(world.StartTree(brain, tree.set));
    REQUIRE(world.RunUntil([&] { return ExecuteRuns(scene, NextName) == 1; }));
    CHECK(world.IntIs(world.NodeObject(brain), "Everything.Passed", EverythingPassed));
    CHECK(world.OnBoard(brain, [&](BlackboardComponent& board) noexcept {
        CHECK(board.GetValueAsBool(tree.Key("Flag")));
        CHECK(board.GetValueAsInt(tree.Key("Ammo")) == GivenAmmo);
        CHECK(board.GetValueAsFloat(tree.Key("Ratio")) == GivenRatio);
        CHECK(board.GetValueAsEnum(tree.Key("Mode")) == 2);
        CHECK(board.GetValueAsName(tree.Key("Label")) == scene.N("Guard_Post"));
        CHECK(board.GetValueAsString(tree.Key("Note")) == "Patrol Route");
        CHECK(board.GetValueAsVector(tree.Key("Spot")) == Vec3d(1.0, 2.0, 3.0));
        CHECK(board.GetValueAsRotator(tree.Key("Facing")).yaw == 90.0);
        CHECK(board.GetValueAsObject(tree.Key("Target")) == brain);
        CHECK(board.GetValueAsClass(tree.Key("OtherKind")) == TypeIdOf<Pawn>());
    }));
    CHECK(logs.Warnings() == 0);
    CHECK(logs.Errors() == 0);
}

// 실패한 쓰기의 Warning은 객체마다 한 번이고 첫 실패를 보인다. 바꾼 이름은 다음 호출부터 쓴다.
TEST(BtScriptKeys_WriteFailureWarnsOnce) {
    Logs logs;
    ai_bt_test::TreeEnv scene;
    REQUIRE(scene.registered);
    KeyTree tree(scene, "Wrong");
    REQUIRE(tree.ready);
    ScriptBtWorld world(KeyProgram);
    REQUIRE(world.prepared);
    REQUIRE(world.Start());
    const ObjectHandle first = world.BoardBrain(tree.set);
    const ObjectHandle second = world.BoardBrain(tree.set);
    REQUIRE(!first.IsNull());
    REQUIRE(!second.IsNull());
    REQUIRE(world.StartTree(first, tree.set));
    REQUIRE(world.RunUntil(
        [&] { return world.IntAtLeast(world.NodeObject(first), "Wrong.Ticks", RepeatFrames); }));
    CHECK(logs.Contains(
        "Behavior tree script node Script could not set blackboard key Flag (TypeMismatch)"));
    CHECK(logs.Warnings() == 1);

    REQUIRE(world.StartTree(second, tree.set));
    REQUIRE(world.RunUntil(
        [&] { return world.IntAtLeast(world.NodeObject(second), "Wrong.Ticks", RepeatFrames); }));
    CHECK(logs.Warnings() == 2);
    CHECK(logs.Errors() == 0);
    // 셋째 tick의 7 뒤로 1을 쓴다.
    CHECK(world.OnBoard(first, [&](BlackboardComponent& board) noexcept {
        CHECK(!board.GetValueAsBool(tree.Key("Flag")));
        CHECK(board.GetValueAsInt(tree.Key("Ammo")) == 1);
    }));
}

// BlackboardComponent의 함수는 문자열 이름으로 고르고 실패를 Result로 준다.
TEST(BtScriptKeys_ComponentFunctions) {
    Logs logs;
    ai_bt_test::TreeEnv scene;
    REQUIRE(scene.registered);
    KeyTree tree(scene, "ByName");
    REQUIRE(tree.ready);
    ScriptBtWorld world(KeyProgram);
    REQUIRE(world.prepared);
    REQUIRE(world.Start());
    const ObjectHandle brain = world.BoardBrain(tree.set);
    REQUIRE(!brain.IsNull());
    REQUIRE(world.OnBoard(brain, [&](BlackboardComponent& board) noexcept {
        CHECK(board.SetValueAsClass(tree.Key("Kind"), TypeIdOf<Pawn>()));
    }));
    REQUIRE(world.StartTree(brain, tree.set));
    REQUIRE(world.RunUntil([&] { return ExecuteRuns(scene, NextName) == 1; }));
    CHECK(world.IntIs(world.NodeObject(brain), "ByName.Passed", ByNamePassed));
    CHECK(world.OnBoard(brain, [&](BlackboardComponent& board) noexcept {
        CHECK(board.GetValueAsInt(tree.Key("Ammo")) == GivenAmmo);
        CHECK(board.GetValueAsObject(tree.Key("Target")) == world.OwnerOf(brain));
        CHECK(board.GetValueAsClass(tree.Key("OtherKind")) == TypeIdOf<Pawn>());
    }));
    // 없는 key에 쓰려던 이름은 pool에 남지 않는다.
    CHECK(!scene.env.names.TryFind("Unseen"));
    CHECK(logs.Warnings() == 0);
    CHECK(logs.Errors() == 0);
}

} // namespace bt_script_key_tests_file
