#include "InteractionQueryTestSupport.h"

#include <Ai/Eqs/Contexts/EnvQueryContextRegistry.h>
#include <Ai/Eqs/EnvQueryInstance.h>
#include <Ai/Eqs/EnvQueryRequest.h>
#include <Ai/Eqs/EnvQueryResult.h>
#include <Ai/Eqs/Items/EnvQueryItemTypePoint.h>
#include <AiTestFixtures/AiTestFixtures.module.generated.h>
#include <AiTestFixtures/TestEqsContext.generated.h>
#include <AiTestFixtures/TestEqsContext.h>
#include <AiTestFixtures/TestTagOwnerActor.generated.h>
#include <AiTestFixtures/TestTagOwnerActor.h>
#include <AiTestFixtures/TestTagOwnerComponent.generated.h>
#include <AiTestFixtures/TestTagOwnerComponent.h>
#include <Base/InitializerList.h>
#include <GameplayInteractions/Eqs/EnvQueryGeneratorSmartObjects.generated.h>
#include <GameplayInteractions/Eqs/EnvQueryGeneratorSmartObjects.h>
#include <GameplayInteractions/Eqs/EnvQueryItemTypeSmartObject.h>
#include <SmartObjectsTestFixtures/TestOtherBehavior.generated.h>
#include <SmartObjectsTestFixtures/TestOtherBehavior.h>
#include <Tags/TagQueryBuilder.h>
#include <Tags/TagValues.h>

// Smart Object 자리의 EQS 생성기의 시험이다(Docs/Design/SmartObject 7.1절).
namespace rocks::test {

namespace env_query_generator_smart_objects_tests_file {

namespace {

using namespace interaction_test;
using ItemType = EnvQueryItemTypeSmartObject;
using Priority = SmartObjectClaimPriority;

constexpr uint64 QueryId = 0x6400;
constexpr const char* ExtentError =
    "Query [{Query}] node [{Node}] queryBoxExtent is invalid: each axis must be finite and "
    "greater than 0";
constexpr const char* TagQueryError =
    "Query [{Query}] node [{Node}] has a broken activity tag query";
constexpr Vec3d QueryBox(500.0, 500.0, 100.0);
// 시험 context의 두 점이다. 원점의 객체는 두 상자에 모두 든다.
constexpr Vec3d TwoOrigins[] = {Vec3d(0.0, 0.0, 0.0), Vec3d(400.0, 0.0, 0.0)};

class TwoOriginsRuntime final : public EnvQueryRuntimeContext {
public:
    void ProvideContext(EnvQueryInstance&, EnvQueryContextData& out) const noexcept override {
        CHECK(EnvQueryItemTypePoint::SetContextHelper(out, Span<const Vec3d>(TwoOrigins)));
    }
};

Result<UniquePtr<EnvQueryRuntimeContext>> MakeTwoOrigins(Allocator& allocator) noexcept {
    using Made = Result<UniquePtr<EnvQueryRuntimeContext>>;
    auto made = UniquePtr<TwoOriginsRuntime>::TryMake(allocator);
    return made ? Made::Success(UniquePtr<EnvQueryRuntimeContext>(Move(made.Value())))
                : Made::Failure(made.Error());
}

// 시험 동안 TwoOrigins를 내는 context를 둔다.
struct TwoOriginsScope {
    TwoOriginsScope() noexcept {
        CHECK(RegisterEnvQueryContext(Id(), &MakeTwoOrigins));
    }

    ~TwoOriginsScope() {
        CHECK(UnregisterEnvQueryContext(Id()));
    }

    static TypeId Id() noexcept {
        return GeneratedType<ai_fixture::TestEqsContext>::Id();
    }
};

// World에 시험 Actor의 형식을 더한다.
Result<void> RegisterTestActors(ModuleRegistration& modules) noexcept {
    return generated::AiTestFixtures::RegisterModuleTypes(modules);
}

// 원점에 객체가 있고, 자리 생성기의 질의를 돌리는 장면이다.
struct QueryScene : InteractionScene {
    QueryScene() noexcept : query(tree, QueryId) {
        ready = ready && !query.asset.IsNull();
        if (ready) {
            Generator().queryBoxExtent = QueryBox;
        }
    }

    EnvQueryGeneratorSmartObjects& Generator() noexcept {
        return *query.generator;
    }

    // owner로 돌린 질의의 자리다. 질의를 만들지 못했으면 거짓이다.
    bool Run(ObjectHandle owner) noexcept {
        found.Clear();
        auto built = query.Build();
        if (!built) {
            return false;
        }

        EnvQueryRequest request(world.allocator, built.Value(), owner);
        const SharedPtr<EnvQueryResult> result =
            world.Current().GetSubsystem<EnvQueryManager>()->RunInstantQuery(
                request, EnvQueryRunMode::AllMatching);
        if (!result) {
            return false;
        }

        CHECK(result->items.IsEmpty() || result->itemType == &ItemType::Get());
        for (usize index = 0; index < result->items.Size(); ++index) {
            const ItemType::ValueType item = ItemType::Value(result->ItemRawMemory(index));
            const auto place = Objects().SlotTransform(item.slot);
            CHECK(place && place.Value().translation == item.location);
            CHECK(found.TryPushBack(item.slot));
        }

        return true;
    }

    // 찾은 자리가 순서와 관계없이 expected인지다. 점수가 같은 항목의 순서는 정해져 있지 않다.
    template <usize N>
    bool Found(const SmartObjectSlotHandle (&expected)[N]) const noexcept {
        bool same = found.Size() == N;
        for (usize index = 0; same && index < N; ++index) {
            same = found.Contains(expected[index]);
        }

        return same;
    }

    InteractionQuery<EnvQueryGeneratorSmartObjects> query;
    Array<SmartObjectSlotHandle> found{world.allocator};
};

} // namespace

// 상자 안 객체의 자리를 모두 낸다.
TEST(EnvQueryGeneratorSmartObjects_SlotsInTheBox) {
    QueryScene scene;
    REQUIRE(scene.ready);
    static_cast<void>(scene.definition.AddSlot());
    static_cast<void>(scene.definition.AddSlot(Vec3d(0.0, 80.0, 0.0)));
    REQUIRE(scene.Open());
    SmartObjectHandle near;
    SmartObjectHandle far;
    REQUIRE(!scene.Seat(Vec3d(450.0, 0.0, 50.0), near).IsNull());
    REQUIRE(!scene.Seat(Vec3d(550.0, 0.0, 0.0), far).IsNull() && scene.world.Frames(1));
    const ObjectHandle user = scene.world.SpawnAt(Vec3d{});
    REQUIRE(scene.Run(user));
    CHECK(scene.Found({scene.Slot(0), scene.Slot(1), SlotAt(near, 0), SlotAt(near, 1)}));

    // 상자는 사용자를 따라간다.
    const ObjectHandle away = scene.world.SpawnAt(Vec3d(900.0, 0.0, 0.0));
    REQUIRE(scene.Run(away));
    CHECK(scene.Found({SlotAt(near, 0), SlotAt(near, 1), SlotAt(far, 0), SlotAt(far, 1)}));
}

// 원점이 여럿이면 겹친 자리는 한 번만 낸다.
TEST(EnvQueryGeneratorSmartObjects_ManyOriginsMergeTheSlots) {
    const TwoOriginsScope origins;
    QueryScene scene;
    REQUIRE(scene.ready);
    scene.Generator().originContext = TwoOriginsScope::Id();
    REQUIRE(scene.Open());
    SmartObjectHandle second;
    REQUIRE(!scene.Seat(Vec3d(800.0, 0.0, 0.0), second).IsNull() && scene.world.Frames(1));
    REQUIRE(scene.Run(scene.world.SpawnAt(Vec3d{})));
    CHECK(scene.Found({scene.Slot(), SlotAt(second, 0)}));
}

TEST(EnvQueryGeneratorSmartObjects_OnlyClaimableSlots) {
    struct Case {
        bool onlyClaimable;
        bool includeClaimed;
        // Normal로 예약한 0번 자리도 나오는지다.
        bool taken;
    };

    for (const Case& each : {Case{true, false, false}, Case{true, true, false},
                             Case{false, false, false}, Case{false, true, true}}) {
        QueryScene scene;
        REQUIRE(scene.ready);
        for (int count = 0; count < 3; ++count) {
            static_cast<void>(scene.definition.AddSlot());
        }

        scene.Generator().onlyClaimable = each.onlyClaimable;
        scene.Generator().filter.includeClaimedSlots = each.includeClaimed;
        REQUIRE(scene.Open());
        REQUIRE(scene.Claim(scene.Slot(0), Priority::Normal).IsSet());
        REQUIRE(scene.Claim(scene.Slot(1), Priority::Low).IsSet());
        REQUIRE(scene.Run(scene.world.SpawnAt(Vec3d{})));
        CHECK(each.taken ? scene.Found({scene.Slot(0), scene.Slot(1), scene.Slot(2)})
                         : scene.Found({scene.Slot(1), scene.Slot(2)}));

        // Low로 찾으면 Low 예약도 남의 것이다.
        scene.Generator().filter.claimPriority = Priority::Low;
        REQUIRE(scene.Run(scene.world.SpawnAt(Vec3d{})));
        CHECK(each.taken ? scene.Found({scene.Slot(0), scene.Slot(1), scene.Slot(2)})
                         : scene.Found({scene.Slot(2)}));
    }
}

TEST(EnvQueryGeneratorSmartObjects_FiltersTheSlots) {
    QueryScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.definition.AddSlot().activityTags.tags.TryPushBack(scene.Tag("Activity.Sleep")));
    REQUIRE(
        scene.definition.AddSlot().activityTags.tags.TryPushBack(scene.Tag("Activity.Sit.Bench")));
    const tags::Tag sit = scene.Tag("Activity.Sit");
    SmartObjectRequestFilter& filter = scene.Generator().filter;
    REQUIRE(tags::TryMakeTagQuery(tags::TagQueryExpressionType::AllTagsMatch,
                                  Span<const tags::Tag>(&sit, 1), filter.activityRequirements));
    REQUIRE(scene.Open());
    const ObjectHandle user = scene.world.SpawnAt(Vec3d{});
    REQUIRE(scene.Run(user));
    CHECK(scene.Found({scene.Slot(1)}));

    using Behavior = ClassRef<SmartObjectBehaviorDefinition>;
    REQUIRE(filter.behaviorClasses.TryPushBack(
        Behavior(TypeIdOf<smart_object_fixture::TestOtherBehavior>())));
    REQUIRE(scene.Run(user) && scene.found.IsEmpty());
    REQUIRE(filter.behaviorClasses.TryPushBack(Behavior(TypeIdOf<StateTreeInteractionBehavior>())));
    REQUIRE(scene.Run(user));
    CHECK(scene.Found({scene.Slot(1)}));
}

// 사용자 태그는 filter의 것이 먼저고, 비었으면 사용자가 가진 것이다.
TEST(EnvQueryGeneratorSmartObjects_UsesTheTagsOfTheUser) {
    QueryScene scene;
    REQUIRE(scene.ready);
    tags::TagIdSet owned(scene.tags.dictionary, scene.tags.allocator);
    const tags::Tag sitting = scene.Tag("State.Sitting");
    REQUIRE(tags::TryMakeTagQuery(tags::TagQueryExpressionType::AllTagsMatch,
                                  Span<const tags::Tag>(&sitting, 1),
                                  scene.definition.Data().userTagFilter));
    scene.world.config.registerModuleTypes = &RegisterTestActors;
    REQUIRE(scene.Open());
    const ObjectHandle user = scene.world.Spawn<ai_fixture::TestTagOwnerActor>();
    REQUIRE(scene.world.Current().With<ai_fixture::TestTagOwnerActor>(
        user, [&](ai_fixture::TestTagOwnerActor& value) noexcept { value.SetOwnedTags(&owned); }));
    REQUIRE(scene.Run(user) && scene.found.IsEmpty());
    REQUIRE(owned.TryAdd(tags::Resolve(scene.tags.dictionary, sitting)));
    REQUIRE(scene.Run(user));
    CHECK(scene.Found({scene.Slot()}));

    // 태그가 Actor에 붙은 컴포넌트에 있어도 된다.
    const ObjectHandle holder = scene.world.Spawn<Actor>();
    REQUIRE(scene.Run(holder) && scene.found.IsEmpty());
    auto part = scene.world.Current().AddComponent<ai_fixture::TestTagOwnerComponent>(holder);
    REQUIRE(part);
    REQUIRE(scene.world.Current().With<ai_fixture::TestTagOwnerComponent>(
        part.Value(),
        [&](ai_fixture::TestTagOwnerComponent& value) noexcept { value.SetOwnedTags(&owned); }));
    REQUIRE(scene.Run(holder));
    CHECK(scene.Found({scene.Slot()}));

    REQUIRE(scene.Generator().filter.userTags.tags.TryPushBack(scene.Tag("State.Waiting")));
    REQUIRE(scene.Run(user) && scene.found.IsEmpty());
    CHECK(scene.world.Current().With<ai_fixture::TestTagOwnerActor>(
        user, [](ai_fixture::TestTagOwnerActor& value) noexcept { value.SetOwnedTags(nullptr); }));
}

// owner가 Controller면 그 Pawn이 사용자다. Pawn이 없으면 쓸 사람이 없다.
TEST(EnvQueryGeneratorSmartObjects_ControllerUsesItsPawn) {
    const TwoOriginsScope origins;
    QueryScene scene;
    REQUIRE(scene.ready);
    scene.Generator().originContext = TwoOriginsScope::Id();
    REQUIRE(scene.Open());
    const ObjectHandle pawn = scene.world.Spawn<Pawn>();
    REQUIRE(scene.Run(scene.world.SpawnController(pawn)));
    CHECK(scene.Found({scene.Slot()}));
    REQUIRE(scene.Run(scene.world.Spawn<AiController>()));
    CHECK(scene.found.IsEmpty());
}

TEST(EnvQueryGeneratorSmartObjects_WorldWithoutSmartObjects) {
    const WorldSubsystemType queriesOnly[] = {AiSystem::Type(), EnvQueryManager::Type()};
    QueryScene scene;
    REQUIRE(scene.ready);
    scene.world.game.worldSubsystems = Span<const WorldSubsystemType>(queriesOnly);
    REQUIRE(scene.world.Start());
    TreeLogs logs(LogLevel::Warning);
    LogInstallScope installed(logs.logs);
    REQUIRE(scene.Run(scene.world.SpawnAt(Vec3d{})));
    CHECK(scene.found.IsEmpty() && logs.logs.Pump() == 0);
}

TEST(EnvQueryGeneratorSmartObjects_BrokenSettingsDoNotBuild) {
    QueryScene scene;
    REQUIRE(scene.ready);
    TreeLogs logs(LogLevel::Warning);
    LogInstallScope installed(logs.logs);
    usize errors = 0;
    for (const Vec3d& extent : {Vec3d(0.0, 500.0, 100.0), Vec3d(500.0, -1.0, 100.0),
                                Vec3d(500.0, 500.0, platform::PlatformMath::Infinity<double>()),
                                Vec3d(500.0, 500.0, platform::PlatformMath::QuietNaN<double>())}) {
        scene.Generator().queryBoxExtent = extent;
        CHECK(!scene.query.Build());
        CHECK(logs.Count(LogLevel::Error, ExtentError) == ++errors);
    }

    // 식이 없는데 태그가 있다.
    scene.Generator().queryBoxExtent = QueryBox;
    CHECK(scene.query.Build());
    REQUIRE(
        scene.Generator().filter.activityRequirements.tags.TryPushBack(scene.Tag("Activity.Sit")));
    CHECK(!scene.query.Build() && logs.Count(LogLevel::Error, TagQueryError) == 1);
}

} // namespace env_query_generator_smart_objects_tests_file

} // namespace rocks::test
