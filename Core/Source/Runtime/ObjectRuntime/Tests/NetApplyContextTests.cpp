#include <ReflectionTestFixtures/NotifyFixture.generated.h>
#include <Core/Memory/SystemAllocator.h>
#include <Object/FieldNotifications.h>
#include <Object/NetApplyContext.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>
#include <Platform/Thread.h>
#include <TestSupport/Test.h>

// 받은 값의 통지 입구와 통지 막기의 시험이다(Docs/Design/GameNetworking 6.19·6.21절).
using namespace rocks;
using reflection_fixture::NotifyWidget;

namespace net_apply_context_tests_file {

namespace {

constexpr uint32 MaxSeen = 16;

struct Seen {
    Guid field{};
    NetApplyKind kind = NetApplyKind::None;
    bool own = false; // 문맥이 이 통지의 객체와 필드를 가리킨다
};

struct Fixture {
    bool Start() noexcept {
        if (!GeneratedType<reflection_fixture::ValidRange>::Register(types) ||
            !GeneratedType<reflection_fixture::NotifyStyle>::Register(types) ||
            !GeneratedType<reflection_fixture::NotifyCached>::Register(types) ||
            !GeneratedType<NotifyWidget>::Register(types)) {
            return false;
        }

        auto lease = types.Acquire(TypeIdOf<NotifyWidget>());
        if (!lease) {
            return false;
        }

        for (const FieldSchema& field : lease.Value().Schema().fields) {
            const StringView name(field.name.Data(), field.name.Size());
            if (name == StringView("label")) {
                label = field.id;
            } else if (name == StringView("count")) {
                count = field.id;
            }
        }

        auto made = registry.NewObject<NotifyWidget>(access, TypeIdOf<NotifyWidget>(), {}, {});
        if (!made) {
            return false;
        }

        root = Move(made.Value());
        widget = root.Handle();
        return label != Guid{} && count != Guid{};
    }

    void Record(ObjectHandle object, Guid field) noexcept {
        REQUIRE(seenCount < MaxSeen);
        const NetApplyContext& context = NetApplyContext::Current();
        seen[seenCount++] = Seen{field, context.kind, context.IsFor(object, field)};
    }

    NetApplyContext ContextFor(Guid field) const noexcept {
        NetApplyContext context;
        context.kind = NetApplyKind::Update;
        context.object = widget;
        context.field = field;
        return context;
    }

    SystemAllocator allocator;
    TypeRegistry types{allocator};
    ObjectRegistry registry{allocator, types, {0x4e415843, 1}};
    ObjectAccessContext access = registry.OwnerAccess();
    RootRef<NotifyWidget> root;
    ObjectHandle widget{};
    Guid label{};
    Guid count{};
    Seen seen[MaxSeen]{};
    uint32 seenCount = 0;
};

} // namespace

// 구독자는 받은 값의 통지에서만 문맥을 본다. 그 안에서 난 다른 통지는 None이고, 돌아오면 다시
// 보인다.
TEST(NetApplyContext_OnlyTheReceivedFieldSeesItsContext) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    CHECK(NetApplyContext::Current().kind == NetApplyKind::None);
    CHECK(!NetApplyContext::Current().IsFor(ObjectHandle{}, Guid{}));
    auto subscribed = fixture.registry.TrySubscribeAll(
        fixture.access, fixture.widget,
        FieldChangeDelegate::CreateLambda([&fixture](ObjectHandle object, Guid field) noexcept {
            fixture.Record(object, field);
            if (field == fixture.label) {
                CHECK(fixture.registry.Notify(fixture.access, object, NotifyTarget{fixture.count}));
                // 묶음을 열고 닫아 낸 통지도 받은 값의 것이 아니다.
                auto group = fixture.registry.BeginNotifyGroup(fixture.access);
                REQUIRE(group);
                CHECK(fixture.registry.IsInNotifyGroup());
                CHECK(fixture.registry.Notify(fixture.access, object, NotifyTarget{fixture.count}));
                group.Value().End();
                CHECK(!fixture.registry.IsInNotifyGroup());
                CHECK(NetApplyContext::Current().IsFor(object, fixture.label));
            }
        }));
    REQUIRE(subscribed);

    const NetApplyContext context = fixture.ContextFor(fixture.label);
    CHECK(
        fixture.registry.NotifyReplicated(fixture.access, fixture.widget, fixture.label, context));
    REQUIRE(fixture.seenCount == 3);
    CHECK(fixture.seen[0].field == fixture.label);
    CHECK(fixture.seen[0].kind == NetApplyKind::Update);
    CHECK(fixture.seen[0].own);
    for (uint32 index = 1; index < 3; ++index) {
        CHECK(fixture.seen[index].field == fixture.count);
        CHECK(fixture.seen[index].kind == NetApplyKind::None);
        CHECK(!fixture.seen[index].own);
    }

    CHECK(NetApplyContext::Current().kind == NetApplyKind::None);

    // 받은 값의 통지가 다른 필드의 받은 값 통지를 부르면 안쪽 것이 보인다.
    fixture.seenCount = 0;
    const NetApplyContext other = fixture.ContextFor(fixture.count);
    {
        NetApplyScope outer(context);
        CHECK(fixture.registry.NotifyReplicated(fixture.access, fixture.widget, fixture.count,
                                                other));
        CHECK(NetApplyContext::Current().IsFor(fixture.widget, fixture.label));
    }

    REQUIRE(fixture.seenCount == 1);
    CHECK(fixture.seen[0].own);
    fixture.root.Reset();
    REQUIRE(fixture.registry.Shutdown(fixture.access));
}

// 문맥은 스레드마다 따로다.
TEST(NetApplyContext_IsPerThread) {
    NetApplyContext context;
    context.kind = NetApplyKind::Initial;
    NetApplyScope scope(context);
    NetApplyKind other = NetApplyKind::Initial;
    platform::Thread thread;
    const auto read = [](void* kind) noexcept {
        *static_cast<NetApplyKind*>(kind) = NetApplyContext::Current().kind;
    };
    REQUIRE(thread.Start(read, &other) == platform::ThreadStatus::Success);
    REQUIRE(thread.Join() == platform::ThreadStatus::Success);
    CHECK(other == NetApplyKind::None);
    CHECK(NetApplyContext::Current().kind == NetApplyKind::Initial);
}

// 듣는 곳이 있는지는 필드마다 다르고, 구독을 끊거나 객체가 없어지면 거짓이다.
TEST(NetApplyContext_HasSubscribersFollowsSubscriptions) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const auto listens = [&fixture](Guid field) noexcept {
        return fixture.registry.HasSubscribers(fixture.access, fixture.widget, field);
    };
    CHECK(!listens(fixture.label));
    auto one = fixture.registry.TrySubscribe(
        fixture.access, fixture.widget, NotifyTarget{fixture.label},
        FieldChangeDelegate::CreateLambda([](ObjectHandle, Guid) noexcept {}));
    REQUIRE(one);
    CHECK(listens(fixture.label));
    CHECK(!listens(fixture.count));
    auto all = fixture.registry.TrySubscribeAll(
        fixture.access, fixture.widget,
        FieldChangeDelegate::CreateLambda([](ObjectHandle, Guid) noexcept {}));
    REQUIRE(all);
    CHECK(listens(fixture.count));
    CHECK(!listens(Guid{1, 2})); // 통지 대상이 아니다
    CHECK(fixture.registry.Unsubscribe(fixture.access, all.Value()));
    CHECK(listens(fixture.label));
    CHECK(!listens(fixture.count));
    CHECK(!fixture.registry.HasSubscribers(ObjectAccessContext{}, fixture.widget, fixture.label));

    // 통지 대상이 아닌 필드와 구독자가 없는 필드의 받은 값은 아무 일도 하지 않는다.
    const NetApplyContext context = fixture.ContextFor(fixture.count);
    CHECK(fixture.registry.NotifyReplicated(fixture.access, fixture.widget, Guid{1, 2}, context));
    CHECK(
        fixture.registry.NotifyReplicated(fixture.access, fixture.widget, fixture.count, context));
    REQUIRE(fixture.registry.RequestDestroy(fixture.access, fixture.widget));
    CHECK(!listens(fixture.label));
    fixture.root.Reset();
    REQUIRE(fixture.registry.Shutdown(fixture.access));
}

// 막는 동안에는 통지가 나가지 않는다. 쓰는 필드가 아닌 것은 센다. 풀린 뒤에는 막은 통지가 다시
// 나오지 않는다.
TEST(NetApplyContext_SuppressionHoldsNotificationsBack) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    auto subscribed = fixture.registry.TrySubscribeAll(
        fixture.access, fixture.widget,
        FieldChangeDelegate::CreateLambda([&fixture](ObjectHandle object, Guid field) noexcept {
            fixture.Record(object, field);
        }));
    REQUIRE(subscribed);
    const auto notify = [&fixture](Guid field) noexcept {
        CHECK(fixture.registry.Notify(fixture.access, fixture.widget, NotifyTarget{field}));
    };
    {
        auto quiet =
            fixture.registry.SuppressNotifications(fixture.access, fixture.widget, fixture.label);
        notify(fixture.label);
        CHECK(quiet.Unexpected() == 0);
        CHECK(quiet.UnexpectedObject().IsNull());
        notify(fixture.count);
        notify(fixture.count);
        CHECK(quiet.Unexpected() == 2);
        CHECK(quiet.UnexpectedObject() == fixture.widget);
        CHECK(quiet.UnexpectedField() == fixture.count);
        // 묶음을 닫을 때 나오는 통지도 막는다.
        auto group = fixture.registry.BeginNotifyGroup(fixture.access);
        REQUIRE(group);
        notify(fixture.label);
        group.Value().End();
        CHECK(quiet.Unexpected() == 2);
    }

    CHECK(fixture.seenCount == 0);
    notify(fixture.label);
    REQUIRE(fixture.seenCount == 1);
    CHECK(fixture.seen[0].kind == NetApplyKind::None);
    fixture.root.Reset();
    REQUIRE(fixture.registry.Shutdown(fixture.access));
}

} // namespace net_apply_context_tests_file
