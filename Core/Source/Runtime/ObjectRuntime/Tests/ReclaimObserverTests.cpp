#include <ReflectionTestFixtures/NotifyFixture.generated.h>
#include <Core/Memory/SystemAllocator.h>
#include <Object/ConstructionContext.h>
#include <Object/FieldNotifications.h>
#include <Object/ObjectRegistry.h>
#include <Object/ReclaimObserver.h>
#include <Object/TypeRegistry.h>
#include <Platform/Clock.h>
#include <TestSupport/Test.h>

// 회수 관찰자 시험이다(Docs/Design/ReclaimObserver.ko.md RO-D1–RO-D8): 표지한 객체만 회수 직전에 한
// 번씩, 콜백 안의 객체·handle 상태, Unwatch·DestroyRequested·시간 한도로 미뤄진
// 회수·Shutdown(클러스터 포함)·생성 롤백, 거부(관찰자 없음·Busy·다른 Registry·StaleHandle·cutoff
// Destroyed·Reserved), 콜백 안에서 할 수 있는 것(다른 객체 Watch·Unwatch, 같은 묶음 Unwatch 실패와
// 콜백, 자기 구독 해제, Collect Busy), 표지·해제가 할당하지 않음.
using namespace rocks;
using reflection_fixture::NotifyModel;

namespace reclaim_observer_tests_file {

namespace {

uint32 nodeDestructions = 0;
// 참이면 소멸자가 시계가 앞으로 갈 때까지 기다린다(시간 한도를 결정적으로 넘기는 시험용 — 잠이나
// 경쟁 없이 시계 값이 바뀌는 것만 본다).
bool advanceClockInDestructor = false;

struct WatchNode final : Object {
    int32 value = 0;

    ~WatchNode() noexcept {
        ++nodeDestructions;
        if (advanceClockInDestructor) {
            const uint64 entered = platform::MonotonicNanoseconds();
            while (platform::MonotonicNanoseconds() <= entered + 1) {
            }
        }
    }

    void Trace(TraceVisitor&) const noexcept {
    }
};

constexpr Guid WatchNodeType{0x52434c4f425356ULL, 1};

bool RegisterWatchTypes(TypeRegistry& types) noexcept {
    return types.Register(TypeSchema{WatchNodeType, 1, {}, {}}, MakeRuntimeTypeOps<WatchNode>())
        .IsOk();
}

// 받은 콜백을 기록하고, 있으면 hook을 부른다.
struct Recording final : ReclaimObserver {
    using Hook = void (*)(Recording&, ObjectHandle, Object&) noexcept;

    void OnObjectReclaimed(ObjectHandle handle, Object& object) noexcept override {
        ++calls;
        last = handle;
        lastValue = static_cast<WatchNode&>(object).value;
        destructionsAtCall = nodeDestructions;
        if (hook != nullptr) {
            hook(*this, handle, object);
        }
    }

    uint32 calls = 0;
    ObjectHandle last{};
    int32 lastValue = 0;
    uint32 destructionsAtCall = 0;
    Hook hook = nullptr;
    ObjectRegistry* registry = nullptr;
    ObjectHandle other{};
    ErrorCode first = ErrorCode::None;
    ErrorCode second = ErrorCode::None;
    ErrorCode third = ErrorCode::None;
};

template <class T>
ErrorCode ErrorOf(const Result<T>& result) noexcept {
    return result ? ErrorCode::None : result.Error();
}

RootRef<WatchNode> MakeNode(ObjectRegistry& registry, int32 value) noexcept {
    auto created = registry.NewObject<WatchNode>(registry.OwnerAccess(), WatchNodeType);
    if (!created) {
        return RootRef<WatchNode>();
    }

    if (auto borrow = registry.Resolve<WatchNode>(registry.OwnerAccess(), created.Value().Handle());
        borrow) {
        if (auto pointer = borrow.Value().Get(); pointer) {
            pointer.Value()->value = value;
        }
    }

    return Move(created.Value());
}

} // namespace

// 표지한 객체만 회수 직전에 한 번 부른다: handle은 원래 세대이고 이미 살아 있지 않으며(Watch가
// Destroyed), 객체는 소멸 전이라 필드를 읽는다. 표지 수는 Stats에 보이고, 다시 Collect해도 더
// 부르지 않으며 슬롯을 다시 쓴 새 객체는 표지가 없다.
TEST(ReclaimObserver_CallsOnceForWatchedObjectsOnly) {
    SystemAllocator allocator;
    {
        Recording observer;
        TypeRegistry types(allocator);
        REQUIRE(RegisterWatchTypes(types));
        ObjectRegistry registry(allocator, types, Guid{0x524f, 1});
        const auto access = registry.OwnerAccess();
        REQUIRE(registry.SetReclaimObserver(access, &observer));
        RootRef<WatchNode> watched = MakeNode(registry, 7);
        RootRef<WatchNode> plain = MakeNode(registry, 3);
        REQUIRE(watched.IsValid() && plain.IsValid());
        const ObjectHandle handle = watched.Handle();
        REQUIRE(registry.WatchReclaim(access, handle));
        REQUIRE(registry.WatchReclaim(access, handle)); // 이미 표지 — 같은 상태
        CHECK(registry.IsReclaimWatched(handle));
        CHECK(!registry.IsReclaimWatched(plain.Handle()));
        CHECK(registry.Stats().reclaimWatchedObjects == 1);

        observer.registry = &registry;
        observer.hook = [](Recording& self, ObjectHandle object, Object&) noexcept {
            self.first = ErrorOf(self.registry->WatchReclaim(self.registry->OwnerAccess(), object));
        };
        nodeDestructions = 0;
        watched.Reset();
        plain.Reset();
        REQUIRE(registry.Collect(access));
        CHECK(observer.calls == 1);
        CHECK(observer.last == handle);
        CHECK(observer.lastValue == 7);
        CHECK(observer.first == ErrorCode::Destroyed);
        CHECK(nodeDestructions == 2);
        CHECK(registry.Stats().reclaimWatchedObjects == 0);
        CHECK(!registry.IsReclaimWatched(handle));

        REQUIRE(registry.Collect(access));
        CHECK(observer.calls == 1);
        RootRef<WatchNode> reused = MakeNode(registry, 1);
        REQUIRE(reused.IsValid());
        CHECK(!registry.IsReclaimWatched(reused.Handle()));
        if (reused.Handle().slot == handle.slot) {
            CHECK(reused.Handle().generation > handle.generation);
        }

        CHECK(registry.WatchReclaim(access, handle).Error() == ErrorCode::StaleHandle);
        reused.Reset();
        REQUIRE(registry.Shutdown(access));
        REQUIRE(types.Shutdown());
    }
    CHECK(allocator.Stats().liveAllocations == 0);
}

// 콜백은 소멸 전이다(콜백 때까지 그 객체의 소멸자가 돌지 않았다). Unwatch한 객체는 부르지 않고,
// 파괴 요청된 객체도 표지할 수 있으며 회수 때 부른다.
TEST(ReclaimObserver_UnwatchAndDestroyRequested) {
    SystemAllocator allocator;
    {
        Recording observer;
        TypeRegistry types(allocator);
        REQUIRE(RegisterWatchTypes(types));
        ObjectRegistry registry(allocator, types, Guid{0x524f, 2});
        const auto access = registry.OwnerAccess();
        REQUIRE(registry.SetReclaimObserver(access, &observer));
        RootRef<WatchNode> dropped = MakeNode(registry, 1);
        RootRef<WatchNode> requested = MakeNode(registry, 2);
        REQUIRE(dropped.IsValid() && requested.IsValid());
        REQUIRE(registry.WatchReclaim(access, dropped.Handle()));
        REQUIRE(registry.UnwatchReclaim(access, dropped.Handle()));
        REQUIRE(registry.UnwatchReclaim(access, dropped.Handle())); // 표지가 없어도 성공
        REQUIRE(registry.RequestDestroy(access, requested.Handle()));
        REQUIRE(registry.WatchReclaim(access, requested.Handle()));
        nodeDestructions = 0;
        dropped.Reset();
        requested.Reset();
        REQUIRE(registry.Collect(access));
        CHECK(observer.calls == 1);
        CHECK(observer.lastValue == 2);
        CHECK(observer.destructionsAtCall < 2);
        CHECK(nodeDestructions == 2);
        REQUIRE(registry.Shutdown(access));
        REQUIRE(types.Shutdown());
    }
    CHECK(allocator.Stats().liveAllocations == 0);
}

// 시간 한도로 소멸하지 못하고 되돌아간 work(ReturnUnreclaimedLocked)는 표지가 남아 다음 회수에서
// 부른다 — 모두 회수하면 표지한 객체마다 정확히 한 번이다.
TEST(ReclaimObserver_DeferredReclaimCallsEachOnce) {
    SystemAllocator allocator;
    {
        Recording observer;
        TypeRegistry types(allocator);
        REQUIRE(RegisterWatchTypes(types));
        ObjectRegistry registry(allocator, types, Guid{0x524f, 3});
        const auto access = registry.OwnerAccess();
        REQUIRE(registry.SetReclaimObserver(access, &observer));
        constexpr uint32 Count = 5;
        for (uint32 index = 0; index < Count; ++index) {
            RootRef<WatchNode> node = MakeNode(registry, int32(index));
            REQUIRE(node.IsValid());
            REQUIRE(registry.WatchReclaim(access, node.Handle()));
        }

        REQUIRE(registry.Collect(access, nullptr, GcReclaim::Deferred));
        CHECK(observer.calls == 0);
        advanceClockInDestructor = true;
        uint32 drained = 0;
        for (uint32 call = 0; call < Count * 2 && registry.HasPendingReclaim(); ++call) {
            auto step = registry.DrainRetired(access, GcBudget{GcBudget::DefaultMaxObjects, 1});
            REQUIRE(step);
            drained += step.Value();
            CHECK(observer.calls == drained);
        }

        advanceClockInDestructor = false;
        CHECK(drained == Count);
        CHECK(observer.calls == Count);
        CHECK(registry.Stats().reclaimWatchedObjects == 0);
        REQUIRE(registry.Shutdown(access));
        REQUIRE(types.Shutdown());
    }
    CHECK(allocator.Stats().liveAllocations == 0);
}

// Shutdown은 남은 객체를 모두 회수하므로 루트가 남은 표지 객체도 한 번씩 부른다(클러스터를 켠
// Registry 포함). 그 뒤 Registry 소멸이 관찰자를 뗀다.
TEST(ReclaimObserver_ShutdownCallsRemainingWatched) {
    SystemAllocator allocator;
    constexpr bool ClusterModes[] = {false, true};
    for (const bool clusters : ClusterModes) {
        Recording observer;
        TypeRegistry types(allocator);
        REQUIRE(RegisterWatchTypes(types));
        RegistryOptions options;
        options.clusters = clusters;
        {
            ObjectRegistry registry(allocator, types, Guid{0x524f, clusters ? 5u : 4u}, options);
            const auto access = registry.OwnerAccess();
            REQUIRE(registry.SetReclaimObserver(access, &observer));
            RootRef<WatchNode> first = MakeNode(registry, 1);
            RootRef<WatchNode> second = MakeNode(registry, 2);
            REQUIRE(first.IsValid() && second.IsValid());
            REQUIRE(registry.WatchReclaim(access, first.Handle()));
            REQUIRE(registry.WatchReclaim(access, second.Handle()));
            first.Reset();
            second.Reset();
            REQUIRE(registry.Shutdown(access));
            CHECK(observer.calls == 2);
            CHECK(registry.Stats().reclaimWatchedObjects == 0);
        }

        REQUIRE(types.Shutdown());
    }
    CHECK(allocator.Stats().liveAllocations == 0);
}

// 거부: 관찰자 없는 Watch, 표지가 남은 채 관찰자 바꾸기·떼기, 다른 Registry에 붙은 관찰자, 공개 전
// (Reserved) 객체, GC cutoff로 하얗게 된 객체. 생성 롤백은 부르지 않는다. 표지가 풀리면 뗄 수 있다.
TEST(ReclaimObserver_Rejections) {
    SystemAllocator allocator;
    {
        Recording observer;
        Recording otherObserver;
        Recording spareObserver;
        TypeRegistry types(allocator);
        REQUIRE(RegisterWatchTypes(types));
        ObjectRegistry registry(allocator, types, Guid{0x524f, 6});
        ObjectRegistry other(allocator, types, Guid{0x524f, 7});
        const auto access = registry.OwnerAccess();
        RootRef<WatchNode> node = MakeNode(registry, 1);
        REQUIRE(node.IsValid());
        CHECK(registry.WatchReclaim(access, node.Handle()).Error() == ErrorCode::InvalidArgument);
        REQUIRE(registry.UnwatchReclaim(access, node.Handle())); // 관찰자 없이도 된다
        REQUIRE(registry.SetReclaimObserver(access, &observer));
        REQUIRE(registry.SetReclaimObserver(access, &observer)); // 같은 관찰자
        REQUIRE(other.SetReclaimObserver(other.OwnerAccess(), &otherObserver));
        CHECK(registry.SetReclaimObserver(access, &otherObserver).Error() ==
              ErrorCode::InvalidArgument);
        REQUIRE(registry.WatchReclaim(access, node.Handle()));
        CHECK(registry.SetReclaimObserver(access, nullptr).Error() == ErrorCode::Busy);
        CHECK(registry.SetReclaimObserver(access, &spareObserver).Error() == ErrorCode::Busy);
        REQUIRE(registry.UnwatchReclaim(access, node.Handle()));
        REQUIRE(registry.SetReclaimObserver(access, nullptr));
        REQUIRE(registry.SetReclaimObserver(access, &observer));

        // 공개 전 객체는 handle이 공개되지 않았다(StaleHandle) — 롤백은 관찰자를 부르지 않는다.
        {
            ConstructionContext construction(registry, access);
            auto staged = construction.Create<WatchNode>(WatchNodeType);
            REQUIRE(staged);
            CHECK(registry.WatchReclaim(access, staged.Value()).Error() == ErrorCode::StaleHandle);
        }

        CHECK(observer.calls == 0);

        // GC cutoff로 하얗게 된 객체(살아 있는 상태지만 회수가 정해졌다)는 Destroyed다.
        RootRef<WatchNode> white = MakeNode(registry, 2);
        RootRef<WatchNode> spare = MakeNode(registry, 3);
        REQUIRE(white.IsValid() && spare.IsValid());
        const ObjectHandle whiteHandle = white.Handle();
        white.Reset();
        // 한 slice에 하나씩 표시해 cutoff를 게시한 slice(Sweeping, 아직 분류 전)에서 멈춘다.
        REQUIRE(registry.BeginCollection(access));
        GcPhase phase = GcPhase::Marking;
        for (uint32 step = 0; step < 16 && phase != GcPhase::Sweeping; ++step) {
            auto progress = registry.StepCollection(access, {1, 0});
            REQUIRE(progress);
            phase = progress.Value().phase;
        }

        CHECK(phase == GcPhase::Sweeping);
        CHECK(registry.Stats().retiredObjects == 0);
        CHECK(registry.WatchReclaim(access, whiteHandle).Error() == ErrorCode::Destroyed);
        for (uint32 step = 0; step < 64 && registry.CollectionPhase() != GcPhase::Idle; ++step) {
            REQUIRE(registry.StepCollection(access, {GcBudget::DefaultMaxObjects, 0}));
        }

        CHECK(registry.CollectionPhase() == GcPhase::Idle);
        CHECK(observer.calls == 0);
        node.Reset();
        spare.Reset();
        REQUIRE(registry.Shutdown(access));
        REQUIRE(other.Shutdown(other.OwnerAccess()));
        REQUIRE(types.Shutdown());
    }
    CHECK(allocator.Stats().liveAllocations == 0);
}

// 콜백 안: 다른 살아 있는 객체의 Watch·Unwatch는 되고, Collect는 Busy다. 같은 회수 묶음에서 이미
// 회수 중인 객체도 Unwatch할 수 있고 그러면 그 객체의 콜백은 오지 않는다(이중 정리 없음).
TEST(ReclaimObserver_InsideCallback) {
    SystemAllocator allocator;
    {
        Recording observer;
        TypeRegistry types(allocator);
        REQUIRE(RegisterWatchTypes(types));
        ObjectRegistry registry(allocator, types, Guid{0x524f, 8});
        const auto access = registry.OwnerAccess();
        REQUIRE(registry.SetReclaimObserver(access, &observer));
        RootRef<WatchNode> alive = MakeNode(registry, 10);
        RootRef<WatchNode> first = MakeNode(registry, 1);
        RootRef<WatchNode> second = MakeNode(registry, 2);
        REQUIRE(alive.IsValid() && first.IsValid() && second.IsValid());
        REQUIRE(registry.WatchReclaim(access, first.Handle()));
        REQUIRE(registry.WatchReclaim(access, second.Handle()));
        observer.registry = &registry;
        observer.other = alive.Handle();
        // 첫 콜백에서: 살아 있는 객체 Watch·Unwatch, Collect, 같은 묶음의 다른 객체 Unwatch.
        static ObjectHandle pair[2];
        pair[0] = first.Handle();
        pair[1] = second.Handle();
        observer.hook = [](Recording& self, ObjectHandle object, Object&) noexcept {
            if (self.calls != 1) {
                return;
            }

            ObjectRegistry& registry = *self.registry;
            const auto inside = registry.OwnerAccess();
            const bool watched = registry.WatchReclaim(inside, self.other).IsOk() &&
                                 registry.IsReclaimWatched(self.other) &&
                                 registry.UnwatchReclaim(inside, self.other).IsOk();
            self.first = watched ? ErrorCode::None : ErrorCode::InvalidArgument;
            self.second = ErrorOf(registry.Collect(inside));
            const ObjectHandle sibling = object == pair[0] ? pair[1] : pair[0];
            self.third = ErrorOf(registry.UnwatchReclaim(inside, sibling));
        };
        first.Reset();
        second.Reset();
        REQUIRE(registry.Collect(access));
        CHECK(observer.calls == 1);
        CHECK(observer.first == ErrorCode::None);
        CHECK(observer.second == ErrorCode::Busy);
        CHECK(observer.third == ErrorCode::None);
        CHECK(!registry.IsReclaimWatched(alive.Handle()));
        CHECK(registry.Stats().reclaimWatchedObjects == 0);
        alive.Reset();
        REQUIRE(registry.Shutdown(access));
        REQUIRE(types.Shutdown());
    }
    CHECK(allocator.Stats().liveAllocations == 0);
}

// 콜백 안에서 그 객체의 통지 구독을 Unsubscribe로 풀 수 있다(RO-D4 — 통지 상태 반환보다 앞).
TEST(ReclaimObserver_UnsubscribeInsideCallback) {
    SystemAllocator allocator;
    {
        struct Unsubscriber final : ReclaimObserver {
            void OnObjectReclaimed(ObjectHandle, Object&) noexcept override {
                removed = registry->Unsubscribe(registry->OwnerAccess(), *handle);
                ++calls;
            }

            ObjectRegistry* registry = nullptr;
            const FieldNotifyHandle* handle = nullptr;
            bool removed = false;
            uint32 calls = 0;
        } observer;
        TypeRegistry types(allocator);
        REQUIRE(GeneratedType<NotifyModel>::Register(types));
        ObjectRegistry registry(allocator, types, Guid{0x524f, 9});
        const auto access = registry.OwnerAccess();
        REQUIRE(registry.SetReclaimObserver(access, &observer));
        auto created = registry.NewObject<NotifyModel>(access, TypeIdOf<NotifyModel>(), {}, {});
        REQUIRE(created);
        RootRef<NotifyModel> model = Move(created.Value());
        auto subscribed = registry.TrySubscribeAll(
            access, model.Handle(),
            FieldChangeDelegate::CreateLambda([](ObjectHandle, Guid) noexcept {}));
        REQUIRE(subscribed);
        const FieldNotifyHandle handle = subscribed.Value();
        observer.registry = &registry;
        observer.handle = &handle;
        REQUIRE(registry.WatchReclaim(access, model.Handle()));
        CHECK(registry.Stats().notifiedObjects == 1);
        model.Reset();
        REQUIRE(registry.Collect(access));
        CHECK(observer.calls == 1);
        CHECK(observer.removed);
        CHECK(registry.Stats().notifiedObjects == 0);
        REQUIRE(registry.Shutdown(access));
        REQUIRE(types.Shutdown());
    }
    CHECK(allocator.Stats().liveAllocations == 0);
}

// 표지·해제는 할당하지 않는다(hot byte의 bit와 계수뿐 — RO-D2). 표지하지 않은 객체만 있는 회수는
// 관찰자를 부르지 않는다.
TEST(ReclaimObserver_WatchDoesNotAllocate) {
    SystemAllocator allocator;
    {
        Recording observer;
        TypeRegistry types(allocator);
        REQUIRE(RegisterWatchTypes(types));
        ObjectRegistry registry(allocator, types, Guid{0x524f, 10});
        const auto access = registry.OwnerAccess();
        REQUIRE(registry.SetReclaimObserver(access, &observer));
        RootRef<WatchNode> node = MakeNode(registry, 1);
        REQUIRE(node.IsValid());
        const uint64 before = allocator.Stats().totalAllocations;
        for (uint32 round = 0; round < 100; ++round) {
            REQUIRE(registry.WatchReclaim(access, node.Handle()));
            REQUIRE(registry.UnwatchReclaim(access, node.Handle()));
        }

        CHECK(allocator.Stats().totalAllocations == before);
        node.Reset();
        REQUIRE(registry.Collect(access));
        CHECK(observer.calls == 0);
        REQUIRE(registry.Shutdown(access));
        REQUIRE(types.Shutdown());
    }
    CHECK(allocator.Stats().liveAllocations == 0);
}

// 회수 대기(Retired) 객체의 Unwatch는 되고 그 객체는 부르지 않는다. Discard 뒤 DrainRetired 회수도
// 표지한 객체를 부른다. Stats의 표지 수가 Watch·Unwatch·회수를 따라간다.
TEST(ReclaimObserver_RetiredUnwatchAndDiscardDrain) {
    SystemAllocator allocator;
    {
        Recording observer;
        TypeRegistry types(allocator);
        REQUIRE(RegisterWatchTypes(types));
        ObjectRegistry registry(allocator, types, Guid{0x524f, 11});
        const auto access = registry.OwnerAccess();
        REQUIRE(registry.SetReclaimObserver(access, &observer));
        RootRef<WatchNode> retired = MakeNode(registry, 1);
        RootRef<WatchNode> kept = MakeNode(registry, 2);
        RootRef<WatchNode> discarded = MakeNode(registry, 3);
        REQUIRE(retired.IsValid() && kept.IsValid() && discarded.IsValid());
        const ObjectHandle retiredHandle = retired.Handle();
        REQUIRE(registry.WatchReclaim(access, retiredHandle));
        REQUIRE(registry.WatchReclaim(access, kept.Handle()));
        CHECK(registry.Stats().reclaimWatchedObjects == 2);
        retired.Reset();
        kept.Reset();
        REQUIRE(registry.Collect(access, nullptr, GcReclaim::Deferred));
        CHECK(registry.Stats().retiredObjects == 2);
        REQUIRE(registry.UnwatchReclaim(access, retiredHandle));
        CHECK(registry.Stats().reclaimWatchedObjects == 1);
        auto drained = registry.DrainRetired(access);
        REQUIRE(drained);
        CHECK(drained.Value() == 2);
        CHECK(observer.calls == 1);
        CHECK(observer.lastValue == 2);
        CHECK(registry.Stats().reclaimWatchedObjects == 0);

        REQUIRE(registry.WatchReclaim(access, discarded.Handle()));
        REQUIRE(registry.Discard(access, discarded.Handle()));
        discarded.Reset();
        REQUIRE(registry.Collect(access, nullptr, GcReclaim::Deferred));
        REQUIRE(registry.DrainRetired(access));
        CHECK(observer.calls == 2);
        CHECK(observer.lastValue == 3);
        CHECK(registry.Stats().reclaimWatchedObjects == 0);
        REQUIRE(registry.Shutdown(access));
        REQUIRE(types.Shutdown());
    }
    CHECK(allocator.Stats().liveAllocations == 0);
}

// 종료가 시작되면 새 표지는 ShuttingDown이다(Shutdown 회수 콜백 안 포함). 마지막 표지 콜백 안에서
// 관찰자가 자신을 떼도 된다(호출 뒤 관찰자를 다시 만지지 않는다).
TEST(ReclaimObserver_ShutdownRejectsWatchAndSelfDetach) {
    SystemAllocator allocator;
    {
        Recording observer;
        TypeRegistry types(allocator);
        REQUIRE(RegisterWatchTypes(types));
        ObjectRegistry registry(allocator, types, Guid{0x524f, 12});
        const auto access = registry.OwnerAccess();
        REQUIRE(registry.SetReclaimObserver(access, &observer));
        RootRef<WatchNode> watched = MakeNode(registry, 1);
        RootRef<WatchNode> other = MakeNode(registry, 2);
        REQUIRE(watched.IsValid() && other.IsValid());
        REQUIRE(registry.WatchReclaim(access, watched.Handle()));
        observer.registry = &registry;
        observer.other = other.Handle();
        observer.hook = [](Recording& self, ObjectHandle, Object&) noexcept {
            ObjectRegistry& registry = *self.registry;
            self.first = ErrorOf(registry.WatchReclaim(registry.OwnerAccess(), self.other));
            self.second = ErrorOf(registry.SetReclaimObserver(registry.OwnerAccess(), nullptr));
        };
        watched.Reset();
        other.Reset();
        REQUIRE(registry.Shutdown(access));
        CHECK(observer.calls == 1);
        CHECK(observer.first == ErrorCode::ShuttingDown);
        CHECK(observer.second == ErrorCode::None);
        CHECK(registry.WatchReclaim(access, observer.other).Error() == ErrorCode::InvalidArgument);
        REQUIRE(types.Shutdown());
    }
    CHECK(allocator.Stats().liveAllocations == 0);
}

} // namespace reclaim_observer_tests_file
