#include "InteractionScriptTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Math/Shapes.h>
#include <GameplayInteractions/Script/SmartObjectScriptCondition.generated.h>
#include <GameplayInteractions/Script/SmartObjectScriptConditionNode.generated.h>
#include <GameplayInteractions/Script/SmartObjectScriptConditionNode.h>
#include <SmartObjects/SmartObjectConditionSchema.generated.h>
#include <SmartObjects/SmartObjectConditionSchema.h>
#include <SmartObjects/SmartObjectRequestFilter.h>
#include <StateTree/Tests/StateTreeBagTestSupport.h>

// Sparks로 답하는 선택 조건의 시험이다(Docs/Design/SmartObject 7.2절).
namespace rocks::test {

namespace smart_object_script_condition_tests_file {

namespace {

using namespace interaction_test;
using state_tree_parameter_test::BagMember;
using state_tree_parameter_test::MakeBag;
using Node = SmartObjectScriptConditionNode;

constexpr double Around = 1000.0;
// 등록하지 않은 클래스다.
constexpr TypeId MissingClass{0, 0xdead};

constexpr StringView Text =
    R"spark(class IsOpen : SmartObjectScriptCondition {
    // 0은 거짓, 1은 참, 2는 오류다.
    var Mode: int32 = 0;

    override fn ReceiveIsMet(_: Actor?, _: SmartObjectHandle, _: SmartObjectSlotHandle): Result<bool> {
        if (Mode == 2) {
            return Error.Failed;
        }

        return Mode == 1;
    }
}

// 처음 한 번만 참이다. 필드는 다음 평가까지 남는다.
class IsFirst : SmartObjectScriptCondition {
    var Asked: int32 = 0;

    override fn ReceiveIsMet(_: Actor?, _: SmartObjectHandle, _: SmartObjectSlotHandle): Result<bool> {
        Asked = Asked + 1;
        return Asked == 1;
    }
}

class SeesTheSlot : SmartObjectScriptCondition {
    // 0이 아니면 객체 전체의 조건이고 자리는 비었다.
    var Whole: int32 = 0;

    override fn ReceiveIsMet(user: Actor?, object: SmartObjectHandle, slot: SmartObjectSlotHandle): Result<bool> {
        let objects = World.System<SmartObjectSystem>();
        let known = objects.IsSlotValid(slot) && objects.IsSameObject(slot.SmartObject, object);
        return user != null && objects.IsObjectValid(object) && known == (Whole == 0);
    }
}

// 조건 안에서 찾을 수는 있고 고칠 수는 없다.
class Meddler : SmartObjectScriptCondition {
    override fn ReceiveIsMet(user: Actor?, object: SmartObjectHandle, slot: SmartObjectSlotHandle): Result<bool> {
        let objects = World.System<SmartObjectSystem>();
        var search = SmartObjectSearch();
        search.EvaluateConditions = false;
        let found = objects.Find(search, vec3(0.0, 0.0, 0.0), vec3(500.0, 500.0, 500.0), user);
        let changed = objects.AddTag(object, Tag("State.Waiting"));
        let claimed = objects.Claim(slot, user, SmartObjectClaimPriority.High) != null;
        let near = objects.ClaimNearest(search, vec3(0.0, 0.0, 0.0), vec3(500.0, 500.0, 500.0), user) != null;
        return found.Count == 1 && !changed && !claimed && !near;
    }
}

// 자기 자리도 드는 찾기다. 자기 조건은 다시 물을 수 없으므로 그 자리는 빠진다.
class Nosy : SmartObjectScriptCondition {
    override fn ReceiveIsMet(user: Actor?, _: SmartObjectHandle, _: SmartObjectSlotHandle): Result<bool> {
        let found = World.System<SmartObjectSystem>().Find(SmartObjectSearch(), vec3(0.0, 0.0, 0.0), vec3(500.0, 500.0, 500.0), user);
        return found.Count == 0;
    }
}

// 스크립트의 찾기가 스크립트 조건을 부른다.
class Seeker : Actor {
    var Found: int = 0;
    var Claimed: int32 = 0;

    on Start() {
        let objects = World.System<SmartObjectSystem>();
        let search = SmartObjectSearch();
        Found = objects.Find(search, vec3(0.0, 0.0, 0.0), vec3(500.0, 500.0, 500.0), this).Count;
        if (objects.ClaimNearest(search, vec3(0.0, 0.0, 0.0), vec3(500.0, 500.0, 500.0), this) != null) {
            Claimed = 1;
        }
    }
}

class Silent : SmartObjectScriptCondition {
}
)spark";

constexpr StringView Names[] = {
    "IsOpen",  "IsOpen.Mode", "IsFirst", "IsFirst.Asked", "SeesTheSlot",  "SeesTheSlot.Whole",
    "Meddler", "Silent",      "Nosy",    "Seeker",        "Seeker.Found", "Seeker.Claimed"};

constexpr test::script_runtime::NamedProgram Program{Text, Names};

// 자리 하나와 스크립트 조건을 단 World다.
struct ConditionScene : Scripted<InteractionScene> {
    ConditionScene() noexcept : Scripted(Program) {
        state_tree_test::TreeScene& assets = tree.scene;
        const ObjectHandle schema = assets.Sub<SmartObjectConditionSchema>(definition.asset);
        ready =
            ready &&
            asset_test::WithBorrow<SmartObjectDefinition>(
                assets.registry, definition.asset, [&](SmartObjectDefinition& data) noexcept {
                    return assets.registry
                        .SetReference(assets.access, definition.asset, data.conditionSchema, schema)
                        .IsOk();
                });
        static_cast<void>(definition.AddSlot());
    }

    bool OnWorldStarted() noexcept override {
        return attachesLater || Scripted::OnWorldStarted();
    }

    // 조건 식 query의 끝에 scriptClass로 답하는 조건을 더한다. owner는 query를 가진 객체다.
    // 실패하면 Fatal이다.
    template <class Owner>
    Node& Add(ObjectHandle owner, WorldConditionQuery Owner::* query, TypeId scriptClass) noexcept {
        state_tree_test::TreeScene& assets = tree.scene;
        const ObjectHandle made = assets.Sub<Node>(definition.asset);
        Node* const node = tree.Get<Node>(made);
        const bool added =
            asset_test::WithBorrow<Owner>(assets.registry, owner, [&](Owner& data) noexcept {
                return assets.registry
                    .AddReference(assets.access, owner, (data.*query).conditions, made)
                    .IsOk();
            });
        if (node == nullptr || !added) {
            platform::Fatal("Test script condition could not be added");
        }

        node->scriptClass = ClassRef<SmartObjectScriptCondition>(scriptClass);
        return *node;
    }

    Node& ForSlot(TypeId scriptClass) noexcept {
        const ObjectHandle slot = definition.Data().slots[0];
        return Add(slot, &SmartObjectSlotDefinition::selectionConditions, scriptClass);
    }

    Node& ForSlot(StringView className) noexcept {
        return ForSlot(program.ClassId(className));
    }

    Node& ForObject(StringView className) noexcept {
        return Add(definition.asset, &SmartObjectDefinition::preconditions,
                   program.ClassId(className));
    }

    // node에 int32 입력 name을 준다.
    bool Input(Node& node, const char* name, int32 value) noexcept {
        const BagMember members[] = {{name, PropertyBagPropertyType::Int32}};
        return MakeBag(tree.scene.registry.Types(), tree.scene.env.allocator, members,
                       node.inputs) &&
               node.inputs.SetInt64(StringView(name), value).IsOk();
    }

    // 찾은 자리 수다. 찾지 못하면 IndexNone이다.
    usize Find() noexcept {
        SmartObjectRequestFilter filter(world.allocator);
        Array<SmartObjectSlotHandle> found(world.allocator);
        const Vec3d extent(Around, Around, Around);
        return Objects().FindSmartObjects(Box<double>{Vec3d{} - extent, extent}, filter, user,
                                          found)
                   ? found.Size()
                   : IndexNone;
    }

    // 찾는 사용자다.
    InstancedStruct<> user;
    // World를 시작할 때 프로그램을 붙이지 않는다. 시험이 AttachTo를 부른다.
    bool attachesLater = false;
};

} // namespace

// 입력을 필드로 받고, 부를 때마다 답한다.
TEST(SmartObjectScriptCondition_AnswersFromItsInputs) {
    for (const bool open : {true, false}) {
        ConditionScene scene;
        REQUIRE(scene.ready && scene.Input(scene.ForSlot("IsOpen"), "Mode", open ? 1 : 0));
        REQUIRE(scene.Open());
        Logs logs;
        CHECK(scene.Find() == (open ? 1u : 0u) && scene.Find() == (open ? 1u : 0u));
        CHECK(logs.Warnings() == 0);
    }
}

// 객체는 등록된 동안 하나라 필드가 남는다. 다시 등록하면 새로 만든다.
TEST(SmartObjectScriptCondition_KeepsItsFields) {
    ConditionScene scene;
    REQUIRE(scene.ready);
    static_cast<void>(scene.ForSlot("IsFirst"));
    REQUIRE(scene.Open());
    CHECK(scene.Find() == 1 && scene.Find() == 0);

    SmartObjectHandle second;
    REQUIRE(scene.world.Current().DestroyActor(scene.actor) && scene.world.Frames(1));
    REQUIRE(!scene.Seat(Vec3d{}, second).IsNull() && scene.world.Frames(1));
    CHECK(scene.Find() == 1 && scene.Find() == 0);
}

// 사용자와 객체와 자리를 받는다. 객체 전체의 조건이면 자리가 비었다.
TEST(SmartObjectScriptCondition_SeesWhoAsksForWhat) {
    ConditionScene scene;
    REQUIRE(scene.ready && scene.Input(scene.ForObject("SeesTheSlot"), "Whole", 1));
    static_cast<void>(scene.ForSlot("SeesTheSlot"));
    REQUIRE(scene.Open());
    Logs logs;
    CHECK(scene.Find() == 0);
    REQUIRE(MakeActorUser(scene.world, scene.world.Spawn<Actor>(), scene.user));
    CHECK(scene.Find() == 1 && logs.Warnings() == 0);
}

// 오류는 거짓이고 고쳐질 때까지 한 번만 알린다.
TEST(SmartObjectScriptCondition_ErrorIsFalse) {
    ConditionScene scene;
    REQUIRE(scene.ready && scene.Input(scene.ForSlot("IsOpen"), "Mode", 2) && scene.Open());
    Logs logs;
    CHECK(scene.Find() == 0 && scene.Find() == 0);
    CHECK(logs.Warnings() == 1 && logs.Errors() == 0);
    // Sparks의 Error.Failed다.
    CHECK(logs.Contains("failed (DependencyFailed); the condition is false"));
}

// 찾는 동안이라 자리와 태그를 바꾸지 못한다. 바꾸려 할 때마다 Error다.
TEST(SmartObjectScriptCondition_CantChangeSmartObjects) {
    ConditionScene scene;
    REQUIRE(scene.ready);
    static_cast<void>(scene.ForSlot("Meddler"));
    REQUIRE(scene.Open());
    Logs logs;
    CHECK(scene.Find() == 1);
    CHECK(logs.Errors() == 3 && logs.Warnings() == 3);
    CHECK(scene.StateOf(scene.Slot()) == SmartObjectSlotState::Free);
    CHECK(!scene.Objects().HasTag(scene.object, scene.Tag("State.Waiting")));
}

// 자기 자리도 드는 찾기는 그 자리를 빼고, 부를 때마다 Error다.
TEST(SmartObjectScriptCondition_CantAskItself) {
    ConditionScene scene;
    REQUIRE(scene.ready);
    static_cast<void>(scene.ForSlot("Nosy"));
    REQUIRE(scene.Open());
    Logs logs;
    CHECK(scene.Find() == 1);
    CHECK(logs.Errors() == 1 && logs.Contains("was called from a condition of the same state"));
}

// 스크립트가 찾는 동안 같은 VM이 조건을 부른다.
TEST(SmartObjectScriptCondition_AnswersAScriptSearch) {
    for (const bool open : {true, false}) {
        ConditionScene scene;
        REQUIRE(scene.ready && scene.Input(scene.ForSlot("IsOpen"), "Mode", open ? 1 : 0));
        REQUIRE(scene.Open());
        Logs logs;
        const ObjectHandle seeker =
            scene.SpawnScript("Seeker", [](ObjectHandle) noexcept { return true; });
        REQUIRE(!seeker.IsNull() && scene.world.Frames(ScriptStartFrames));
        CHECK(scene.IntIs(seeker, "Seeker.Found", open ? 1 : 0));
        CHECK(scene.IntIs(seeker, "Seeker.Claimed", open ? 1 : 0));
        CHECK((scene.StateOf(scene.Slot()) == SmartObjectSlotState::Claimed) == open);
        CHECK(logs.Warnings() == 0);
    }
}

// 없던 클래스가 등록되면 다시 만들어 본다.
TEST(SmartObjectScriptCondition_TriesAgainWhenTheClassComes) {
    ConditionScene scene;
    scene.attachesLater = true;
    REQUIRE(scene.ready && scene.Input(scene.ForSlot("IsOpen"), "Mode", 1) && scene.Open());
    // 객체를 놓을 때 이미 만들어 보고 Error를 남겼다.
    Logs logs;
    CHECK(scene.Find() == 0 && scene.Find() == 0 && logs.Errors() == 0);
    REQUIRE(scene.AttachTo(scene.world));
    CHECK(scene.Find() == 1 && logs.Errors() == 0);
}

// 만들지 못한 조건은 거짓이고, 클래스가 그대로인 동안 다시 만들지 않는다.
TEST(SmartObjectScriptCondition_WithoutAUsableClass) {
    enum class Problem : uint8 {
        NoOverride,
        NotRegistered,
        UnknownInput
    };
    for (const Problem problem :
         {Problem::NoOverride, Problem::NotRegistered, Problem::UnknownInput}) {
        ConditionScene scene;
        REQUIRE(scene.ready);
        StringView reason = "(Unsupported)";
        uint32 errors = 1;
        if (problem == Problem::NoOverride) {
            static_cast<void>(scene.ForSlot("Silent"));
        } else if (problem == Problem::NotRegistered) {
            static_cast<void>(scene.ForSlot(MissingClass));
            reason = "(NotFound)";
        } else {
            REQUIRE(scene.Input(scene.ForSlot("IsOpen"), "Nowhere", 1));
            reason = "because of the input Nowhere";
            // World도 까닭을 남긴다.
            errors = 2;
        }

        Logs logs;
        REQUIRE(scene.Open());
        CHECK(scene.Find() == 0 && scene.Find() == 0);
        CHECK(logs.Errors() == errors && logs.Warnings() == errors);
        CHECK(logs.Contains("could not create its script condition") && logs.Contains(reason));
    }
}

// 이미 아는 클래스의 문제는 정의를 만들 때 안다.
TEST(SmartObjectScriptCondition_BuildChecksTheClass) {
    struct Case {
        TypeId scriptClass;
        ErrorCode error;
        StringView message;
    };

    const Case cases[] = {{TypeId{}, ErrorCode::InvalidArgument, "without a Sparks class"},
                          {TypeIdOf<SmartObjectScriptCondition>(), ErrorCode::InvalidArgument,
                           "without a Sparks class"},
                          {TypeIdOf<Actor>(), ErrorCode::TypeMismatch,
                           "doesn't derive from SmartObjectScriptCondition"}};
    for (const Case& each : cases) {
        ConditionScene scene;
        REQUIRE(scene.ready);
        static_cast<void>(scene.definition.AddInteraction(scene.tree.tree));
        static_cast<void>(scene.ForSlot(each.scriptClass));
        Logs logs;
        const auto built = scene.definition.Build(scene.tags.dictionary);
        CHECK(!built && built.Error() == each.error && logs.Contains(each.message));
    }
}

} // namespace smart_object_script_condition_tests_file

} // namespace rocks::test
