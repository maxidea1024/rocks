#include "LevelCellLoadTestSupport.h"

#include <Base/InitializerList.h>
#include <Object/PropertyBag.h>
#include <Object/PropertyBagLayouts.h>
#include <Platform/Atomics.h>
#include <ReflectionTestFixtures/ClassDefaultsFixture.generated.h>
#include <WorldTestFixtures/CommandBagFixture.generated.h>

// PropertyBag이 든 레벨을 읽는 시험이다(Docs/Design/LevelPackage/03-SaveLoad.ko.md 3.3절). 묶음
// 배치는 TypeRegistry를 만든 스레드만 등록할 수 있는데 본문 검증은 worker에서 돈다.
using namespace rocks;
using namespace rocks::level_cell_load_test;
using reflection_fixture::DefaultsPair;
using world_fixture::CommandBagProbeComponent;
namespace level_property_bag_load_tests_file {

namespace {

constexpr Guid CountId{0x4c5042, 1};
constexpr Guid SpeedId{0x4c5042, 2};
constexpr Guid PairId{0x4c5042, 3};
constexpr int64 CountValue = 17;
constexpr double SpeedValue = 2.5;
constexpr int32 PairValue = 23;
// Actor 하나의 묶음 배치 수다(Count·Speed).
constexpr usize LayoutCount = 2;

// bag에 속성 하나를 더한다.
bool Describe(DescriptorScene& scene, PropertyBag& bag, Guid id, StringView name,
              PropertyBagPropertyType type, TypeId typeId = {}) noexcept {
    PropertyBagPropertyDesc desc(scene.env.allocator);
    desc.id = id;
    desc.valueType = type;
    desc.valueTypeId = typeId;
    return desc.name.TryAssign(name).IsOk() &&
           bag.AddProperties(scene.env.types, scene.env.allocator,
                             Span<const PropertyBagPropertyDesc>(&desc, 1))
               .IsOk();
}

// 필드와 배열 원소에 배치가 다른 묶음을 하나씩 둔다.
bool AddBags(DescriptorScene& scene, ObjectHandle actor) noexcept {
    auto made = scene.world->AddComponent<CommandBagProbeComponent>(actor);
    return made && Done(scene.world->With<CommandBagProbeComponent>(
                       made.Value(), [&](CommandBagProbeComponent& value) noexcept {
                           return value.bags.TryEmplaceBack().IsOk() &&
                                  Describe(scene, value.bag, CountId, "Count",
                                           PropertyBagPropertyType::Int32) &&
                                  Describe(scene, value.bags[0], SpeedId, "Speed",
                                           PropertyBagPropertyType::Float32) &&
                                  value.bag.SetInt64("Count", CountValue).IsOk() &&
                                  value.bags[0].SetFloat64("Speed", SpeedValue).IsOk();
                       }));
}

// 등록을 지울 수 있는 struct를 담은 묶음과 그렇지 않은 묶음을 둔다.
bool AddPairBag(DescriptorScene& scene, ObjectHandle actor) noexcept {
    auto made = scene.world->AddComponent<CommandBagProbeComponent>(actor);
    return made &&
           Done(scene.world->With<CommandBagProbeComponent>(
               made.Value(), [&](CommandBagProbeComponent& value) noexcept {
                   DefaultsPair pair;
                   pair.u = PairValue;
                   return value.bags.TryEmplaceBack().IsOk() &&
                          Describe(scene, value.bags[0], SpeedId, "Speed",
                                   PropertyBagPropertyType::Float32) &&
                          value.bags[0].SetFloat64("Speed", SpeedValue).IsOk() &&
                          Describe(scene, value.bag, PairId, "Pair",
                                   PropertyBagPropertyType::Struct,
                                   GeneratedType<DefaultsPair>::Id()) &&
                          value.bag.SetStruct("Pair", GeneratedType<DefaultsPair>::Id(), &pair)
                              .IsOk();
               }));
}

// 저장하고 쿠킹한 쪽이 등록한 배치를 거둔다. 실제 게임처럼 묶음을 처음 보는 상태가 된다.
bool ForgetLayouts(CellLoadScene& scene) noexcept {
    scene.source.StopWorld();
    PropertyBagLayouts& layouts = scene.source.env.types.PropertyBags();
    return layouts.Collect().IsOk() && layouts.Count() == 0;
}

usize HeldLayouts(CellLoadScene& scene) noexcept {
    PropertyBagLayouts& layouts = scene.source.env.types.PropertyBags();
    CHECK(layouts.Collect());
    return layouts.Count();
}

// level에서 check가 참인 CommandBagProbeComponent의 수다.
template <class Check>
usize CountComponents(World& world, ObjectHandle level, Check&& check) noexcept {
    usize found = 0;
    world.ForEachActor([&](ObjectHandle actor) noexcept {
        const ObjectHandle component = world.FindComponent<CommandBagProbeComponent>(actor);
        auto owner = world.GetActorLevel(actor);
        if (!component.IsNull() && owner && owner.Value() == level &&
            Done(world.With<CommandBagProbeComponent>(component, check))) {
            ++found;
        }
    });
    return found;
}

bool HasSpeed(const CommandBagProbeComponent& value) noexcept {
    if (value.bags.Size() != 1) {
        return false;
    }

    auto speed = value.bags[0].GetFloat64("Speed");
    return speed && speed.Value() == SpeedValue;
}

// AddBags가 둔 값을 가진 Component 수다.
usize BagsIn(World& world, ObjectHandle level) noexcept {
    return CountComponents(world, level, [](CommandBagProbeComponent& value) noexcept {
        auto count = value.bag.GetInt64("Count");
        return count && count.Value() == CountValue && HasSpeed(value);
    });
}

// AddPairBag이 둔 것 가운데 형식이 사라진 묶음만 빈 Component 수다.
usize ClearedIn(World& world, ObjectHandle level) noexcept {
    return CountComponents(world, level, [](CommandBagProbeComponent& value) noexcept {
        return value.bag.IsEmpty() && HasSpeed(value);
    });
}

LevelLoadOptions MapOptions(CellLoadScene& scene, bool cell) noexcept {
    LevelLoadOptions options;
    options.main = !cell;
    options.streamingCell = cell ? scene.CellAt(BareCellX) : NoStreamingCell;
    return options;
}

// 열릴 때까지 하나뿐인 worker를 붙든다.
struct WorkerGate {
    bool Hold(CellLoadScene& scene) noexcept {
        auto body = Function<void(WorkerTaskContext&)>::TryCreate(
            scene.source.env.allocator, [this](WorkerTaskContext& context) noexcept {
                while (!open.Load<platform::MemoryOrder::Acquire>() &&
                       !context.IsCancellationRequested()) {
                }
            });
        return body && scene.scheduler.Submit(Move(body.Value())).IsOk();
    }

    void Open() noexcept {
        open.Store<platform::MemoryOrder::Release>(true);
    }

    platform::Atomic<bool> open{false};
};

// 지금까지 낸 작업이 모두 끝나기를 기다린다(worker가 하나라 낸 순서로 돈다).
bool DrainWorker(CellLoadScene& scene) noexcept {
    auto body = Function<void(WorkerTaskContext&)>::TryCreate(scene.source.env.allocator,
                                                              [](WorkerTaskContext&) noexcept {});
    if (!body) {
        return false;
    }

    auto marker = scene.scheduler.Submit(Move(body.Value()));
    return marker && marker.Value().Wait().IsOk();
}

// 등록을 지울 수 있는 struct를 pair로 등록하고 AddPairBag으로 꾸미는 장면이다.
CellSceneOptions PairOptions(TypeRegistrationToken& pair) noexcept {
    CellSceneOptions options;
    options.decorate = &AddPairBag;
    options.prepare = [](DescriptorScene& scene, void* user) noexcept {
        auto registered = GeneratedType<DefaultsPair>::Register(scene.env.types);
        if (registered) {
            *static_cast<TypeRegistrationToken*>(user) = registered.Value();
        }

        return registered.IsOk();
    };
    options.prepareUser = &pair;
    return options;
}

} // namespace

// 배치를 아직 등록하지 않은 묶음이 든 주 레벨과 셀을, 검증을 worker에 맡겨도 그 자리에서 해도
// 읽는다. 레벨을 내리면 쥔 배치가 남지 않는다.
TEST(LevelPropertyBagLoad_OpensUnseenLayouts) {
    for (const bool worker : {false, true}) {
        for (const bool cell : {false, true}) {
            CellSceneOptions options;
            options.workerValidation = worker;
            options.decorate = &AddBags;
            // 셀이 있는 주 레벨은 스트리밍이 있는 World에서만 열린다.
            options.streaming = !cell;
            CellLoadScene scene("level-bag-load", options);
            REQUIRE(scene.ready);
            REQUIRE(ForgetLayouts(scene));
            const LevelLoadOptions load = MapOptions(scene, cell);
            PrepareRecord record;
            auto ticket = scene.loader->RequestPreparedLevel(
                scene.Map(), load, RecordPrepared(scene.source.env.allocator, record));
            REQUIRE(ticket);
            REQUIRE(scene.loader->FinishRequest(ticket.Value()));
            REQUIRE(record.calls == 1 && record.error == ErrorCode::None);
            auto adopted = AdoptPreparedLevel(*scene.world, Move(*record.prepared));
            REQUIRE(adopted);
            CHECK(BagsIn(*scene.world, adopted.Value().level) == 1);
            CHECK(HeldLayouts(scene) == LayoutCount);

            REQUIRE(scene.world->Shutdown());
            scene.world.Reset();
            CHECK(HeldLayouts(scene) == 0);
        }
    }
}

// 배치를 등록하고 다시 검증하는 동안 티켓을 놓거나 World를 끝내도 쥔 배치가 남지 않는다.
TEST(LevelPropertyBagLoad_ReleasesLayoutsWhenStopped) {
    for (const bool shutdown : {false, true}) {
        for (const bool cell : {false, true}) {
            CellSceneOptions options;
            options.workerValidation = true;
            options.decorate = &AddBags;
            // 셀이 있는 주 레벨은 스트리밍이 있는 World에서만 열린다.
            options.streaming = !cell;
            // scene이 worker를 멈춘 뒤에 사라진다.
            WorkerGate gate;
            CellLoadScene scene("level-bag-stop", options);
            REQUIRE(scene.ready);
            REQUIRE(ForgetLayouts(scene));
            PrepareRecord record;
            auto ticket = scene.loader->RequestPreparedLevel(
                scene.Map(), MapOptions(scene, cell),
                RecordPrepared(scene.source.env.allocator, record));
            REQUIRE(ticket);
            REQUIRE(scene.Run());
            REQUIRE(DrainWorker(scene));
            REQUIRE(gate.Hold(scene));
            // 첫 검증의 결과를 보고 배치를 등록한 뒤 둘째 검증을 건다.
            scene.loader->Advance();
            CHECK(record.calls == 0 && scene.loader->Stats().live == 1);
            CHECK(HeldLayouts(scene) == LayoutCount);
            if (shutdown) {
                gate.Open();
                REQUIRE(scene.world->Shutdown());
                CHECK(record.calls == 1 && record.error == ErrorCode::ShuttingDown);
            } else {
                ticket.Value().Release();
                scene.loader->Advance();
                CHECK(scene.loader->Stats().live == 1);
                gate.Open();
                REQUIRE(DrainWorker(scene));
                scene.loader->Advance();
                CHECK(record.calls == 0 && scene.loader->Stats().live == 0);
            }

            CHECK(HeldLayouts(scene) == 0);
            scene.StopScheduler();
        }
    }
}

// 담긴 struct의 형식이 사라진 묶음만 비우고 레벨은 연다. 검증을 worker에 맡겨도 같다.
TEST(LevelPropertyBagLoad_MissingTypeClearsOnlyItsBag) {
    for (const bool worker : {false, true}) {
        for (const bool cell : {false, true}) {
            TypeRegistrationToken pair{};
            CellSceneOptions options = PairOptions(pair);
            options.workerValidation = worker;
            options.streaming = !cell;
            CellLoadScene scene("level-bag-missing", options);
            REQUIRE(scene.ready);
            REQUIRE(ForgetLayouts(scene));
            REQUIRE(scene.source.env.types.Unregister(pair));
            PrepareRecord record;
            auto ticket = scene.loader->RequestPreparedLevel(
                scene.Map(), MapOptions(scene, cell),
                RecordPrepared(scene.source.env.allocator, record));
            REQUIRE(ticket);
            REQUIRE(scene.loader->FinishRequest(ticket.Value()));
            REQUIRE(record.calls == 1 && record.error == ErrorCode::None);
            auto adopted = AdoptPreparedLevel(*scene.world, Move(*record.prepared));
            REQUIRE(adopted);
            CHECK(ClearedIn(*scene.world, adopted.Value().level) == 1);
        }
    }
}

// 편집기도 그 묶음만 비우고 연다. 저장하면 값을 잃으므로 읽기 전용이다. 쿠킹은 거부한다.
TEST(LevelPropertyBagLoad_MissingTypeOpensReadOnlyInTheEditor) {
    TypeRegistrationToken pair{};
    const CellSceneOptions options = PairOptions(pair);
    CellLoadScene scene("level-bag-missing-editor", options);
    REQUIRE(scene.ready);
    REQUIRE(ForgetLayouts(scene));
    const EditorPackageInfo* before = scene.source.set.Find(FixedId(MainId));
    REQUIRE(before != nullptr && !before->readOnly);
    REQUIRE(scene.source.env.types.Unregister(pair));
    CellCook refused(scene.source.env.allocator);
    CHECK(!CookMain(scene.source, refused, options.cook));
    REQUIRE(scene.source.StartWorld(2));
    CHECK(ClearedIn(*scene.source.world, scene.source.level) == 2);
    const EditorPackageInfo* after = scene.source.set.Find(FixedId(MainId));
    CHECK(after != nullptr && after->readOnly);
    CHECK(!scene.source.Save());
}

} // namespace level_property_bag_load_tests_file
