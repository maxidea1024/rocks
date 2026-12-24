#include "SmartObjectWorldTestSupport.h"

#include <Ai/AiModule.h>
#include <AiTestFixtures/AiTestFixtures.module.generated.h>
#include <AiTestFixtures/TestTagOwnerActor.generated.h>
#include <AiTestFixtures/TestTagOwnerActor.h>
#include <AiTestFixtures/TestTagOwnerComponent.generated.h>
#include <AiTestFixtures/TestTagOwnerComponent.h>
#include <Base/Compiler.h>
#include <Platform/Fatal.h>
#include <SmartObjects/Conditions/MatchActorTagsCondition.generated.h>
#include <SmartObjects/Conditions/MatchActorTagsCondition.h>
#include <SmartObjects/Conditions/MatchObjectTagsCondition.generated.h>
#include <SmartObjects/Conditions/MatchObjectTagsCondition.h>
#include <SmartObjects/Conditions/MatchSlotTagsCondition.generated.h>
#include <SmartObjects/Conditions/MatchSlotTagsCondition.h>
#include <SmartObjects/SmartObjectHandle.generated.h>
#include <SmartObjects/SmartObjectSlotHandle.generated.h>
#include <SmartObjectsTestFixtures/TestIntrudingUser.generated.h>
#include <SmartObjectsTestFixtures/TestIntrudingUser.h>
#include <SmartObjectsTestFixtures/TestMoodSchema.generated.h>
#include <SmartObjectsTestFixtures/TestMoodSchema.h>
#include <SmartObjectsTestFixtures/TestMoodUser.generated.h>
#include <SmartObjectsTestFixtures/TestMoodUser.h>
#include <WorldConditions/WorldConditionContext.h>
#include <WorldConditionsTestFixtures/TestMood.generated.h>
#include <WorldConditionsTestFixtures/TestMood.h>

// 선택 조건이다(Docs/Design/SmartObject 4.10절).
namespace rocks::test {

namespace smart_object_condition_tests_file {

namespace {

using namespace smart_object_test;
using ai_fixture::TestTagOwnerActor;
using ai_fixture::TestTagOwnerComponent;
using smart_object_fixture::TestIntrudingUser;
using smart_object_fixture::TestMoodSchema;
using smart_object_fixture::TestMoodUser;
using world_condition_fixture::TestConditionCall;
using world_condition_fixture::TestMood;

using Why = SmartObjectRejection::Reason;

constexpr double Around = 1000.0;
constexpr int32 GoodMood = 5;
// 할당을 몇 번째에서 실패시켜 볼지의 끝이다. 그 전에 성공해야 한다.
constexpr uint64 MaxAttempts = 200;

// 조건을 단 정의와 World다. probe는 World가 끝날 때도 불리므로 이보다 먼저 만든다.
struct ConditionScene : WorldScene {
    static constexpr usize MaxProbes = 8;

    explicit ConditionScene(uint32 slots = 1) noexcept
        : WorldScene(slots), filter(allocator), found(allocator), rejected(allocator) {
        filter.rejections = &rejected;
        prepared = Ready() && definitions.AddSchema();
    }

    ~ConditionScene() {
        // probe는 scene보다 오래 산다. invalidator는 scene의 메모리를 쥐므로 먼저 놓는다.
        for (usize index = 0; index < probeCount; ++index) {
            probes[index]->invalidator = {};
        }
    }

    // probe에 이어진 조건을 만든다.
    ObjectHandle Condition(TestConditionProbe& probe) noexcept {
        if (probeCount == MaxProbes) {
            platform::Fatal("Too many condition probes for the test scene");
        }

        probes[probeCount++] = &probe;
        return definitions.Condition(probe);
    }

    ObjectHandle Slot(usize index) noexcept {
        return definitions.Definition()->slots[index];
    }

    // 객체 전체의 조건을 더한다.
    bool ForObject(ObjectHandle condition) noexcept {
        return definitions.Add(definitions.definition, &SmartObjectDefinition::preconditions,
                               condition);
    }

    bool ForSlot(usize index, ObjectHandle condition) noexcept {
        return definitions.Add(Slot(index), &SmartObjectSlotDefinition::selectionConditions,
                               condition);
    }

    // name 태그가 있어야 참인 조건 T다.
    template <class T>
    ObjectHandle Tagged(StringView name) noexcept {
        const ObjectHandle made = definitions.Sub<T>();
        T* const condition = definitions.Get<T>(made);
        return condition != nullptr && definitions.Require(condition->query, name) ? made
                                                                                   : ObjectHandle{};
    }

    // user로 찾은 자리 수다. 찾지 못하면 큰 값이다.
    usize Find(const InstancedStruct<>& user = {}) noexcept {
        rejected.Clear();
        return Objects().FindSmartObjects(Cube(Around), filter, user, found) ? found.Size()
                                                                             : IndexNone;
    }

    // 하나도 못 찾았고 까닭이 이것 하나인지다.
    bool Refused(Why reason) noexcept {
        if (Find() != 0) {
            return false;
        }

#if ROCKS_BUILD_RELEASE
        static_cast<void>(reason);
        return true;
#else
        return rejected.Size() == 1 && rejected[0].reason == reason;
#endif
    }

    SmartObjectRequestFilter filter;
    Array<SmartObjectSlotHandle> found;
    Array<SmartObjectRejection> rejected;
    TestConditionProbe* probes[MaxProbes] = {};
    usize probeCount = 0;
    bool prepared = false;
};

// 조건이 평가할 때 본 문맥이다.
struct SeenContext {
    // probe가 평가할 때마다 이 값을 채우게 한다.
    void Watch(TestConditionProbe& probe) noexcept {
        probe.hookData = this;
        probe.hook = [](TestConditionProbe& from, TestConditionCall call,
                        WorldConditionContext& context) noexcept {
            auto& seen = *static_cast<SeenContext*>(from.hookData);
            const auto& layout = context.Layout();
            const auto find = [&](StringView name) noexcept { return layout.Find(name); };
            const auto* const slot = context.FindStruct<SmartObjectSlotHandle>(
                find(SmartObjectConditionSchema::SlotHandleName));
            const auto* const object = context.FindStruct<SmartObjectHandle>(
                find(SmartObjectConditionSchema::SmartObjectHandleName));
            seen.hasSlot = slot != nullptr;
            seen.slot = slot != nullptr ? *slot : SmartObjectSlotHandle{};
            seen.object = object != nullptr ? *object : SmartObjectHandle{};
            seen.owner = context.FindObject(find(SmartObjectConditionSchema::SmartObjectActorName));
            seen.services = context.FindService<World>() != nullptr &&
                            context.FindService<SmartObjectSubsystem>() != nullptr;
            if (call == TestConditionCall::Evaluate) {
                seen.user = context.FindObject(find(SmartObjectConditionSchema::UserActorName));
                const auto* const mood =
                    context.FindStruct<TestMood>(find(TestMoodSchema::MoodName));
                seen.mood = mood != nullptr ? mood->happiness : 0;
            }
        };
    }

    SmartObjectHandle object;
    SmartObjectSlotHandle slot;
    ObjectHandle owner;
    ObjectHandle user;
    int32 mood = 0;
    bool hasSlot = false;
    bool services = false;
};

} // namespace

TEST(SmartObjectCondition_ObjectThenSlots) {
    SystemAllocator allocator;
    TestConditionProbe object(allocator);
    TestConditionProbe slot(allocator);
    SeenContext seenObject;
    SeenContext seenSlot;
    seenObject.Watch(object);
    seenSlot.Watch(slot);
    ConditionScene scene(2);
    REQUIRE(scene.prepared);
    REQUIRE(scene.ForObject(scene.Condition(object)));
    REQUIRE(scene.ForSlot(1, scene.Condition(slot)));
    REQUIRE(scene.Open());
    const SmartObjectHandle handle = scene.Put();
    REQUIRE(handle.IsSet());
    CHECK(scene.Find() == 2 && object.evaluations == 1 && slot.evaluations == 1);
    CHECK(seenObject.services && seenObject.object == handle && !seenObject.hasSlot);
    CHECK(seenSlot.slot == SlotAt(handle, 1) && seenSlot.object == handle);
    CHECK(seenSlot.owner.IsNull() && seenSlot.user.IsNull());

    // 조건 없는 자리는 남는다.
    slot.answer = false;
    CHECK(scene.Find() == 1 && scene.found[0] == SlotAt(handle, 0));
#if !ROCKS_BUILD_RELEASE
    REQUIRE(scene.rejected.Size() == 1);
    CHECK(scene.rejected[0].reason == Why::SlotConditions &&
          scene.rejected[0].slot == SlotAt(handle, 1));
#endif

    // 객체의 조건이 거짓이면 자리의 조건은 묻지 않는다.
    object.answer = false;
    const uint32 asked = slot.evaluations;
    CHECK(scene.Refused(Why::ObjectConditions) && slot.evaluations == asked);
    scene.filter.evaluateConditions = false;
    CHECK(scene.Find() == 2 && slot.evaluations == asked);

    // 이미 쓰는 자리의 조건도 묻지 않는다.
    scene.filter.evaluateConditions = true;
    object.answer = true;
    REQUIRE(scene.Claim(SlotAt(handle, 1)).IsSet());
    CHECK(scene.Find() == 1 && slot.evaluations == asked);
}

TEST(SmartObjectCondition_UserValuesFillTheContext) {
    SystemAllocator allocator;
    TestConditionProbe probe(allocator);
    SeenContext seen;
    seen.Watch(probe);
    ConditionScene scene;
    REQUIRE(scene.Ready());
    DefinitionScene& definitions = scene.definitions;
    const ObjectHandle schema = definitions.Sub<TestMoodSchema>();
    REQUIRE(asset_test::WithBorrow<SmartObjectDefinition>(
        definitions.registry, definitions.definition, [&](SmartObjectDefinition& data) noexcept {
            return definitions.registry
                .SetReference(definitions.access, definitions.definition, data.conditionSchema,
                              schema)
                .IsOk();
        }));
    REQUIRE(scene.ForSlot(0, scene.Condition(probe)));
    REQUIRE(scene.Open() && scene.Put().IsSet());
    auto actor = scene.world->SpawnActor<Actor>();
    REQUIRE(actor);
    InstancedStruct<> user;
    REQUIRE(user.Emplace<TestMoodUser>(definitions.env.types, scene.allocator));
    TestMoodUser& values = *user.Get<TestMoodUser>();
    values.userActor = WeakObjectRef<Actor>(actor.Value());
    values.mood.happiness = GoodMood;
    values.otherMood.happiness = GoodMood + 1;
    CHECK(scene.Find(user) == 1);
    CHECK(seen.user == actor.Value() && seen.mood == GoodMood && seen.hasSlot);

    // 형식이 다르거나 비었으면 채우지 않는다.
    CHECK(scene.Find(scene.User(actor.Value())) == 1 && seen.user == actor.Value());
    CHECK(seen.mood == 0);
    CHECK(scene.Find(scene.Data(1)) == 1 && seen.user.IsNull());
    CHECK(scene.Find() == 1 && seen.user.IsNull() && seen.mood == 0);

    // 없어진 Actor도 빈 값이다.
    REQUIRE(scene.world->DestroyActor(actor.Value()) && scene.Frame());
    CHECK(scene.Find(user) == 1 && seen.user.IsNull() && seen.mood == GoodMood);
}

// 사용자 값은 찾는 객체의 것(Persistent data)을 덮지 못한다. 클래스가 다른 객체는 들어가지 않는다.
TEST(SmartObjectCondition_UserCantReplaceTheObject) {
    SystemAllocator allocator;
    TestConditionProbe object(allocator);
    TestConditionProbe slot(allocator);
    SeenContext seenObject;
    SeenContext seenSlot;
    seenObject.Watch(object);
    seenSlot.Watch(slot);
    ConditionScene scene;
    REQUIRE(scene.prepared);
    REQUIRE(scene.ForObject(scene.Condition(object)));
    REQUIRE(scene.ForSlot(0, scene.Condition(slot)));
    REQUIRE(scene.Open());
    ObjectHandle seat;
    const ObjectHandle actor = scene.Seat(Vec3d(10.0 * Around, 0.0, 0.0), seat);
    REQUIRE(!actor.IsNull());
    const SmartObjectHandle handle = scene.Put();
    REQUIRE(handle.IsSet());
    InstancedStruct<> user;
    REQUIRE(user.Emplace<TestIntrudingUser>(scene.definitions.env.types, scene.allocator));
    TestIntrudingUser& values = *user.Get<TestIntrudingUser>();
    values.userActor = WeakObjectRef<Object>(actor);
    values.smartObjectActor = WeakObjectRef<Actor>(actor);
    values.smartObjectHandle = scene.ObjectOf(seat);
    values.slotHandle = SlotAt(values.smartObjectHandle, 0);
    CHECK(scene.Find(user) == 1);
    CHECK(seenObject.object == handle && !seenObject.hasSlot && seenObject.owner.IsNull());
    CHECK(seenSlot.object == handle && seenSlot.slot == SlotAt(handle, 0));
    CHECK(seenSlot.owner.IsNull() && seenSlot.user == actor);

    values.userActor = WeakObjectRef<Object>(seat);
    CHECK(scene.Find(user) == 1 && seenSlot.user.IsNull());
}

// 컴포넌트가 있으면 묶을 때 바로 활성화하고, 없으면 처음 물을 때 한다. 없앨 때 푼다.
TEST(SmartObjectCondition_ActivatesOnce) {
    SystemAllocator allocator;
    TestConditionProbe object(allocator);
    TestConditionProbe slot(allocator);
    SeenContext seen;
    seen.Watch(object);
    ConditionScene scene;
    REQUIRE(scene.prepared);
    const ObjectHandle conditions[] = {scene.Condition(object), scene.Condition(slot)};
    for (const ObjectHandle handle : conditions) {
        auto* const condition = scene.definitions.Get<TestWorldCondition>(handle);
        REQUIRE(condition != nullptr);
        condition->hasState = true;
    }

    REQUIRE(scene.ForObject(conditions[0]) && scene.ForSlot(0, conditions[1]));
    REQUIRE(scene.Open());
    const SmartObjectHandle alone = scene.Put();
    CHECK(object.activations == 0 && slot.activations == 0);
    CHECK(scene.Find() == 1 && scene.Find() == 1);
    CHECK(object.activations == 1 && slot.activations == 1);
    REQUIRE(scene.Objects().Destroy(alone));
    CHECK(object.deactivations == 1 && slot.deactivations == 1);

    ObjectHandle seat;
    const ObjectHandle actor = scene.Seat(Vec3d{}, seat);
    REQUIRE(!actor.IsNull());
    CHECK(object.activations == 2 && slot.activations == 2 && seen.owner == actor);
    CHECK(object.liveStates == 1 && slot.liveStates == 1);
    REQUIRE(scene.world->DestroyActor(actor) && scene.Frame());
    CHECK(object.deactivations == 2 && slot.deactivations == 2 && seen.owner == actor);
    CHECK(object.liveStates == 0 && slot.liveStates == 0);
}

// World가 끝나거나 시작에 실패해도 활성화한 것은 모두 비활성화한다.
TEST(SmartObjectCondition_EndDeactivates) {
    SystemAllocator allocator;
    TestConditionProbe object(allocator);
    TestConditionProbe slot(allocator);
    FailingStart start(1);
    {
        ConditionScene scene;
        REQUIRE(scene.prepared);
        REQUIRE(scene.ForObject(scene.Condition(object)));
        REQUIRE(scene.ForSlot(0, scene.Condition(slot)));
        ObjectHandle seat;
        REQUIRE(!scene.Seat(Vec3d{}, seat).IsNull());
        REQUIRE(scene.world->SetBeginPlayDispatcher(&start));
        CHECK(!scene.world->BeginPlay());
        CHECK(object.activations == 1 && object.deactivations == 1);
        CHECK(slot.activations == 1 && slot.deactivations == 1);
        REQUIRE(scene.Open() && scene.Put().IsSet() && scene.Find() == 2);
        CHECK(object.activations == 3 && slot.activations == 3);
    }

    CHECK(object.deactivations == 3 && slot.deactivations == 3);
}

// 활성화하지 못한 조건은 통과가 아니라 거부다. 다음에 다시 해 본다.
TEST(SmartObjectCondition_FailedActivationRefuses) {
    SystemAllocator allocator;
    TestConditionProbe probe(allocator);
    probe.activates = false;
    ConditionScene scene;
    REQUIRE(scene.prepared);
    REQUIRE(scene.ForObject(scene.Condition(probe)));
    REQUIRE(scene.Open() && scene.Put().IsSet());
    CHECK(scene.Refused(Why::ObjectConditions) && probe.evaluations == 0);
    probe.activates = true;
    CHECK(scene.Find() == 1 && probe.evaluations == 1);
}

// 자리 하나의 조건이 활성이 되지 못해도 다른 자리는 남는다. 실패한 활성화는 앞 조건의 태그 구독을
// 남기지 않는다. 남으면 찾을 때마다 쌓여 할당이 는다.
TEST(SmartObjectCondition_FailedActivationKeepsNothing) {
    SystemAllocator allocator;
    TestConditionProbe probe(allocator);
    probe.activates = false;
    ConditionScene scene(2);
    REQUIRE(scene.prepared);
    REQUIRE(scene.ForSlot(0, scene.Tagged<MatchObjectTagsCondition>("Guard")));
    REQUIRE(scene.ForSlot(0, scene.Condition(probe)));
    REQUIRE(scene.Open());
    const SmartObjectHandle object = scene.Put();
    REQUIRE(scene.Objects().AddTag(object, scene.Tag("Guard")));
    CHECK(scene.Find() == 1 && scene.found[0] == SlotAt(object, 1));
    const auto attempts = [&](uint32 times) noexcept {
        scene.Memory().FailFrom(0);
        for (uint32 index = 0; index < times; ++index) {
            CHECK(scene.Find() == 1);
        }

        return scene.Memory().attempts;
    };
    constexpr uint32 ManySearches = 64;
    const uint64 one = attempts(1);
    CHECK(attempts(ManySearches) == one * ManySearches);
    probe.activates = true;
    CHECK(scene.Find() == 2);
}

// 찾는 중에 할당에 실패하면 결과가 없거나 덜 찾는다. 메모리가 돌아오면 다시 옳다.
TEST(SmartObjectCondition_AllocationFailures) {
    bool searched = false;
    for (uint64 attempt = 1; !searched && attempt < MaxAttempts; ++attempt) {
        ConditionScene scene;
        REQUIRE(scene.prepared);
        REQUIRE(scene.ForObject(scene.Tagged<MatchObjectTagsCondition>("Guard")));
        REQUIRE(scene.ForSlot(0, scene.Tagged<MatchSlotTagsCondition>("Sit")));
        REQUIRE(scene.Open());
        const SmartObjectHandle object = scene.Put();
        REQUIRE(scene.Objects().AddTag(object, scene.Tag("Guard")));
        REQUIRE(scene.Objects().AddSlotTag(SlotAt(object, 0), scene.Tag("Sit")));
        auto actor = scene.world->SpawnActor<Actor>();
        REQUIRE(actor);
        const InstancedStruct<> user = scene.User(actor.Value());
        scene.Memory().FailFrom(attempt);
        const usize found = scene.Find(user);
        searched = scene.Memory().attempts < attempt;
        scene.Memory().FailFrom(0);
        CHECK((found == 1) == searched);
        CHECK(scene.Find(user) == 1);
    }

    CHECK(searched);
}

// 조건 상태를 만들지 못하면 객체도 만들지 않는다.
TEST(SmartObjectCondition_CreateFailsWhole) {
    SystemAllocator allocator;
    TestConditionProbe object(allocator);
    TestConditionProbe slot(allocator);
    ConditionScene scene;
    REQUIRE(scene.prepared);
    REQUIRE(scene.ForObject(scene.Condition(object)));
    REQUIRE(scene.ForSlot(0, scene.Condition(slot)));
    REQUIRE(scene.Open() && scene.Shape());
    REQUIRE(scene.Objects().Destroy(scene.Put()));
    bool made = false;
    for (uint64 attempt = 1; !made && attempt < MaxAttempts; ++attempt) {
        const int64 before = scene.Memory().live;
        scene.Memory().FailFrom(attempt);
        const auto created = scene.Objects().Create(scene.Shape(), Transform{});
        scene.Memory().FailFrom(0);
        made = created.IsOk();
        CHECK(made || (created.Error() == ErrorCode::OutOfMemory &&
                       scene.Objects().ObjectCount() == 0 && scene.Memory().live == before));
    }

    CHECK(made && scene.Find() == 1 && object.evaluations == 1 && slot.evaluations == 1);
}

// 캐시해도 되는 답은 다시 묻지 않는다.
TEST(SmartObjectCondition_CachedAnswersAreKept) {
    SystemAllocator allocator;
    TestConditionProbe probe(allocator);
    probe.canBeCached = true;
    ConditionScene scene;
    REQUIRE(scene.prepared);
    REQUIRE(scene.ForSlot(0, scene.Condition(probe)));
    REQUIRE(scene.Open() && scene.Put().IsSet());
    CHECK(scene.Find() == 1 && scene.Find() == 1 && probe.evaluations == 1);
}

TEST(SmartObjectCondition_TagsChangeTheAnswer) {
    ConditionScene scene(2);
    REQUIRE(scene.prepared);
    REQUIRE(scene.ForObject(scene.Tagged<MatchObjectTagsCondition>("Guard")));
    REQUIRE(scene.ForSlot(1, scene.Tagged<MatchSlotTagsCondition>("Sit")));
    REQUIRE(scene.Open());
    SmartObjectSubsystem& objects = scene.Objects();
    const SmartObjectHandle object = scene.Put();
    const SmartObjectHandle other = scene.Put();
    CHECK(scene.Find() == 0);

    // 알림 안에서 찾아도 새 답이다.
    usize inside = 0;
    REQUIRE(objects.Subscribe(
        object, SmartObjectSubsystem::EventDelegate::CreateLambda(
                    [&](const SmartObjectEvent&) noexcept { inside = scene.Find(); })));
    REQUIRE(objects.AddTag(object, scene.Tag("Guard")));
    CHECK(inside == 1 && scene.Find() == 1 && scene.found[0] == SlotAt(object, 0));
    REQUIRE(objects.AddSlotTag(SlotAt(object, 1), scene.Tag("Sit.Bench")));
    CHECK(inside == 2 && scene.Find() == 2);

    // 다른 객체와 다른 자리의 태그는 관계없다.
    REQUIRE(objects.AddTag(other, scene.Tag("Sit")));
    REQUIRE(objects.AddSlotTag(SlotAt(object, 0), scene.Tag("Guard")));
    CHECK(scene.Find() == 2);
    REQUIRE(objects.RemoveSlotTag(SlotAt(object, 1), scene.Tag("Sit.Bench")));
    CHECK(inside == 1 && scene.Find() == 1);
    REQUIRE(objects.RemoveTag(object, scene.Tag("Guard")));
    CHECK(inside == 0 && scene.Find() == 0);
}

// 없앤 객체의 저장소를 다시 써도 옛 구독이 남아 있지 않다. 남으면 무효화가 Warning을 남긴다.
TEST(SmartObjectCondition_TagWatchEndsWithTheObject) {
    ConditionLogs logs;
    ConditionScene scene;
    REQUIRE(scene.prepared);
    REQUIRE(scene.ForObject(scene.Tagged<MatchObjectTagsCondition>("Guard")));
    REQUIRE(scene.Open());
    SmartObjectSubsystem& objects = scene.Objects();
    const SmartObjectHandle first = scene.Put();
    CHECK(scene.Find() == 0);
    REQUIRE(objects.Destroy(first));
    const SmartObjectHandle second = scene.Put();
    CHECK(second.index == first.index);
    REQUIRE(objects.AddTag(second, scene.Tag("Guard")));
    CHECK(scene.Find() == 1 && logs.Total() == 0);
    CHECK(!objects.MatchesTags(first,
                               scene.definitions
                                   .Get<MatchObjectTagsCondition>(
                                       scene.definitions.Definition()->preconditions.conditions[0])
                                   ->query));
}

TEST(SmartObjectCondition_ActorTags) {
    ConditionLogs logs;
    ConditionScene scene;
    REQUIRE(scene.prepared);
    ModuleRegistration& modules = scene.definitions.env.modules;
    REQUIRE(RegisterAiTypes(modules) && generated::AiTestFixtures::RegisterModuleTypes(modules));
    REQUIRE(scene.ForObject(scene.Tagged<MatchActorTagsCondition>("Guard")));
    REQUIRE(scene.Open());

    // 컴포넌트가 없으면 거부다. 잘못은 아니다.
    const SmartObjectHandle alone = scene.Put();
    CHECK(scene.Find() == 0 && logs.Total() == 0);
    REQUIRE(scene.Objects().Destroy(alone));

    ObjectHandle seat;
    tags::TagIdSet owned = scene.definitions.tags.Set("");
    const ObjectHandle actor = scene.Seat<TestTagOwnerActor>(Vec3d{}, seat);
    REQUIRE(!actor.IsNull());
    CHECK(scene.Find() == 0);
    REQUIRE(scene.world->With<TestTagOwnerActor>(
        actor, [&](TestTagOwnerActor& value) noexcept { value.SetOwnedTags(&owned); }));
    CHECK(scene.Find() == 0);
    REQUIRE(owned.TryAdd(scene.definitions.tags.dictionary.Find("Guard")));
    CHECK(scene.Find() == 1);
    owned.Clear();
    CHECK(scene.Find() == 0 && logs.Total() == 0);

    // 태그가 Actor에 붙은 컴포넌트에 있어도 된다. 등록할 때는 그 컴포넌트가 없었으므로 한 번
    // 알리지만, 나중에 붙이면 찾는다.
    REQUIRE(owned.TryAdd(scene.definitions.tags.dictionary.Find("Guard")));
    const ObjectHandle holder = scene.Seat(Vec3d{}, seat);
    REQUIRE(!holder.IsNull());
    CHECK(logs.Count(LogLevel::Error, "implement ITagOwner") == 1);
    auto part = scene.world->AddComponent<TestTagOwnerComponent>(holder);
    REQUIRE(part && scene.Find() == 1);
    REQUIRE(scene.world->With<TestTagOwnerComponent>(
        part.Value(), [&](TestTagOwnerComponent& value) noexcept { value.SetOwnedTags(&owned); }));
    CHECK(scene.Find() == 2 && logs.Total() == 1);
    owned.Clear();

    // 태그를 가질 수 없는 Actor는 조건마다 한 번 알린다.
    REQUIRE(!scene.Seat(Vec3d{}, seat).IsNull());
    CHECK(scene.Find() == 0 && scene.Find() == 0);
    CHECK(logs.Count(LogLevel::Error, "implement ITagOwner") == 2 && logs.Total() == 2);
}

// 빈 질의는 늘 거짓이라 만들기가 거부한다.
TEST(SmartObjectCondition_EmptyQueryIsAnError) {
    ConditionLogs logs;
    ConditionScene scene;
    REQUIRE(scene.prepared);
    REQUIRE(scene.ForObject(scene.definitions.Sub<MatchObjectTagsCondition>()));
    REQUIRE(scene.ForObject(scene.definitions.Sub<MatchActorTagsCondition>()));
    REQUIRE(scene.ForSlot(0, scene.definitions.Sub<MatchSlotTagsCondition>()));
    CHECK(scene.definitions.Build().Error() == ErrorCode::InvalidArgument);
    CHECK(logs.Count(LogLevel::Error, "has an empty tag query") == 3);
}

// 조건은 subsystem을 읽을 수 있지만 고칠 수 없다.
TEST(SmartObjectCondition_CantChangeTheObjects) {
    ConditionLogs logs;
    SystemAllocator allocator;
    TestConditionProbe probe(allocator);

    struct Attempt {
        WorldScene* scene = nullptr;
        SmartObjectHandle object;
        uint32 busy = 0;
        uint32 calls = 0;
        bool reads = true;
    };

    Attempt attempt;
    probe.hookData = &attempt;
    probe.hook = [](TestConditionProbe& from, TestConditionCall, WorldConditionContext&) noexcept {
        Attempt& self = *static_cast<Attempt*>(from.hookData);
        SmartObjectSubsystem& objects = self.scene->Objects();
        ++self.calls;
        self.busy += objects.Destroy(self.object).Error() == ErrorCode::Busy ? 1u : 0u;
        self.reads = self.reads && objects.SlotCount(self.object).IsOk();
    };
    ConditionScene scene;
    REQUIRE(scene.prepared);
    attempt.scene = &scene;
    REQUIRE(scene.ForObject(scene.Condition(probe)));
    REQUIRE(scene.Open());
    attempt.object = scene.Put();
    CHECK(scene.Find() == 1 && attempt.calls == 2);
    REQUIRE(scene.Objects().Destroy(attempt.object));
    CHECK(attempt.calls == 3 && attempt.busy == 3 && attempt.reads);
    CHECK(logs.Total() == 3);
}

TEST(SmartObjectCondition_FilterKeepsTheOrder) {
    SystemAllocator allocator;
    TestConditionProbe object(allocator);
    ConditionScene scene(3);
    REQUIRE(scene.prepared);
    REQUIRE(scene.ForObject(scene.Condition(object)));
    REQUIRE(scene.ForSlot(1, scene.Tagged<MatchSlotTagsCondition>("Sit")));
    REQUIRE(scene.Open());
    SmartObjectSubsystem& objects = scene.Objects();
    const SmartObjectHandle first = scene.Put();
    const SmartObjectHandle second = scene.Put();
    const SmartObjectHandle gone = scene.Put();
    REQUIRE(objects.AddSlotTag(SlotAt(second, 1), scene.Tag("Sit")) && objects.Destroy(gone));
    Array<SmartObjectSlotHandle> slots(scene.allocator);
    const SmartObjectSlotHandle given[] = {SlotAt(second, 2), SlotAt(second, 1), SlotAt(gone, 0),
                                           SlotAt(first, 1),  SlotAt(first, 0),  SlotAt(first, 3)};
    REQUIRE(slots.TryAppend(Span<const SmartObjectSlotHandle>(given)));

    // 예약과 켜짐은 보지 않는다. 없어진 자리는 뺀다.
    REQUIRE(scene.Claim(SlotAt(second, 2)).IsSet());
    REQUIRE(objects.SetSlotEnabled(SlotAt(second, 1), false) && objects.SetEnabled(first, false));
    object.evaluations = 0;
    REQUIRE(objects.FilterByConditions(slots, {}));
    REQUIRE(slots.Size() == 3);
    CHECK(slots[0] == given[0] && slots[1] == given[1] && slots[2] == given[4]);
    CHECK(object.evaluations == 2);
    object.answer = false;
    REQUIRE(objects.FilterByConditions(slots, {}));
    CHECK(slots.IsEmpty());
}

} // namespace smart_object_condition_tests_file

} // namespace rocks::test
