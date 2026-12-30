#include "NetDirtyTestSupport.h"

#include <CoreTypeBindings/CoreTypeBindings.module.generated.h>
#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Object/EditObjects.h>
#include <Object/FieldNotifications.h>
#include <Platform/Thread.h>

// 복제 필드의 변경 표시 시험이다(Docs/Design/GameNetworking 6.4·6.16절): 쓰기 경로마다 켠 객체의
// 복제 필드만 표시가 서고, 같은 값·실패한 쓰기·끈 객체에는 서지 않는다.
using namespace rocks;
using namespace rocks::net_dirty_test;

namespace rocks::net_dirty_test {

void RegisterNetDirtyCoreTypes(ModuleRegistration& bindings) noexcept {
    REQUIRE(generated::CoreTypeBindings::RegisterModuleTypes(bindings));
}

} // namespace rocks::net_dirty_test

namespace net_dirty_tests_file {

TEST(NetDirty_SettersMarkChangedFields) {
    SystemAllocator allocator;
    Scene scene(allocator);
    REQUIRE(scene.registry.SetNetDirtySink(scene.access, &scene.sink));
    auto root = scene.Make<ReplicatedWriter>();
    ReplicatedWriter& writer = scene.Get(root);
    const ObjectHandle object = root.Handle();
    const TypeId type = TypeIdOf<ReplicatedWriter>();

    // 켜기 전에는 서지 않는다.
    REQUIRE(writer.SetSpeed(1) && writer.SetGold(1) && writer.PutRank(1) && writer.AddMark(1));
    CHECK(scene.TookNothing());

    REQUIRE(scene.registry.WatchNetDirty(scene.access, object));
    CHECK(scene.registry.IsNetDirtyWatched(object));
    CHECK(scene.registry.Stats().netWatchedObjects == 1);
    REQUIRE(writer.SetSpeed(2));
    CHECK(scene.TookOnly(object, type, "speed"));
    REQUIRE(writer.SetGold(2)); // Notify 필드
    CHECK(scene.TookOnly(object, type, "gold"));
    REQUIRE(writer.SetHeight(2)); // Apply 필드
    CHECK(scene.TookOnly(object, type, "height"));
    REQUIRE(writer.PutRank(2)); // SetAndNotify
    CHECK(scene.TookOnly(object, type, "rank"));
    REQUIRE(writer.TouchRank()); // NotifyChanged
    CHECK(scene.TookOnly(object, type, "rank"));
    REQUIRE(writer.AddMark(2)); // ROCKS_NET_DIRTY
    CHECK(scene.TookOnly(object, type, "marks"));

    // 같은 값과 복제하지 않는 필드다.
    REQUIRE(writer.SetSpeed(2) && writer.SetGold(2) && writer.SetHeight(2) && writer.PutRank(2));
    CHECK(scene.TookNothing());
    REQUIRE(writer.SetLocal(5));
    CHECK(scene.TookNothing());

    // Apply가 객체를 파괴 요청해도 표시는 남는다.
    writer.destroyOnSettle = true;
    REQUIRE(writer.SetHeight(9));
    CHECK(scene.TookOnly(object, type, "height"));

    REQUIRE(scene.registry.UnwatchNetDirty(scene.access, object));
    CHECK(!scene.registry.IsNetDirtyWatched(object));
    CHECK(scene.registry.Stats().netWatchedObjects == 0);
    writer.destroyOnSettle = false;
    REQUIRE(writer.SetSpeed(7));
    CHECK(scene.TookNothing());
}

TEST(NetDirty_InheritedFieldsKeepTheirNumbers) {
    SystemAllocator allocator;
    Scene scene(allocator);
    REQUIRE(scene.registry.SetNetDirtySink(scene.access, &scene.sink));
    auto root = scene.Make<ReplicatedWriterChild>();
    ReplicatedWriterChild& writer = scene.Get(root);
    const ObjectHandle object = root.Handle();
    const TypeId type = TypeIdOf<ReplicatedWriterChild>();
    REQUIRE(scene.registry.WatchNetDirty(scene.access, object));
    REQUIRE(writer.SetSpeed(4));
    CHECK(scene.TookOnly(object, type, "speed"));
    writer.AddSpeed(3); // 파생 이름으로 기반 멤버를 표시한다
    CHECK(scene.TookOnly(object, type, "speed"));
    writer.AddBonus(3);
    CHECK(scene.TookOnly(object, type, "bonus"));
    CHECK(scene.Number(type, "speed") == scene.Number(TypeIdOf<ReplicatedWriter>(), "speed"));
}

TEST(NetDirty_ReflectionAndPathWritesMark) {
    SystemAllocator allocator;
    Scene scene(allocator);
    REQUIRE(scene.registry.SetNetDirtySink(scene.access, &scene.sink));
    auto root = scene.Make<ReplicatedWriter>();
    const ObjectHandle object = root.Handle();
    const TypeId type = TypeIdOf<ReplicatedWriter>();
    REQUIRE(scene.registry.WatchNetDirty(scene.access, object));
    // setter가 있는 필드, setter와 통지가 있는 필드, 통지만 있는 필드, 둘 다 없는 필드다.
    for (const char* name : {"speed", "gold", "rank"}) {
        REQUIRE(scene.WriteField(object, type, StringView(name), scene.Int(11)));
        CHECK(scene.TookOnly(object, type, StringView(name)));
        REQUIRE(scene.Write(object, type, StringView(name), scene.Int(12)));
        CHECK(scene.TookOnly(object, type, StringView(name)));
    }

    FieldValue text(allocator);
    text.kind = ValueKind::Utf8String;
    REQUIRE(text.string.TryAssign("Ann"));
    REQUIRE(scene.WriteField(object, type, "title", text));
    CHECK(scene.TookOnly(object, type, "title"));

    // 하위 경로는 최상위 필드를 표시한다.
    REQUIRE(scene.Write(object, type, "hit.damage", scene.Int(30)));
    CHECK(scene.TookOnly(object, type, "hit"));
    REQUIRE(scene.Write(object, type, "local", scene.Int(3)));
    REQUIRE(scene.Write(object, type, "watched", scene.Int(3))); // Notify이지만 복제하지 않는다
    CHECK(scene.TookNothing());

    // 실패한 쓰기다.
    CHECK(!scene.WriteField(object, type, "speed", text));
    CHECK(scene.TookNothing());

    // 구독자가 있어도 표시는 한 번 이상 서고 통지 묶음과 무관하게 바로 선다.
    uint32 notices = 0;
    auto subscribed = scene.registry.TrySubscribeAll(
        scene.access, object,
        FieldChangeDelegate::CreateLambda([&notices](ObjectHandle, Guid) noexcept { ++notices; }));
    REQUIRE(subscribed);
    {
        auto group = scene.registry.BeginNotifyGroup(scene.access);
        REQUIRE(group);
        REQUIRE(scene.Write(object, type, "rank", scene.Int(40)));
        CHECK(notices == 0);
        CHECK(scene.TookOnly(object, type, "rank"));
        group.Value().End();
        CHECK(notices == 1);
        CHECK(scene.TookNothing());
    }
}

TEST(NetDirty_ReferenceAndContainerWritesMark) {
    SystemAllocator allocator;
    Scene scene(allocator);
    REQUIRE(scene.registry.SetNetDirtySink(scene.access, &scene.sink));
    auto target = scene.Make<ReplicatedWriter>();
    auto root = scene.Make<ReplicatedLinks>();
    ReplicatedLinks& links = scene.Get(root);
    const ObjectHandle object = root.Handle();
    const TypeId type = TypeIdOf<ReplicatedLinks>();
    REQUIRE(scene.registry.SetReference(scene.access, object, links.target, target.Handle()));
    CHECK(scene.TookNothing());
    REQUIRE(scene.registry.WatchNetDirty(scene.access, object));
    REQUIRE(scene.registry.SetReference(scene.access, object, links.target, target.Handle()));
    CHECK(scene.TookNothing()); // 같은 대상
    REQUIRE(scene.registry.SetReference(scene.access, object, links.target, ObjectHandle{}));
    CHECK(scene.TookOnly(object, type, "target"));
    {
        // 컨테이너 함수는 owner를 빌린 채로 부른다.
        auto borrow = scene.registry.Resolve<ReplicatedLinks>(scene.access, object);
        REQUIRE(borrow);
        REQUIRE(scene.registry.AddReference(scene.access, object, links.members, target.Handle()));
        CHECK(scene.TookOnly(object, type, "members"));
        REQUIRE(
            scene.registry.SetMapReference(scene.access, object, links.named, 3, target.Handle()));
        CHECK(scene.TookOnly(object, type, "named"));
        REQUIRE(scene.registry.EraseMapReference(scene.access, object, links.named, 3));
        CHECK(scene.TookOnly(object, type, "named"));
        REQUIRE(scene.registry.AddElement(scene.access, object, links.slots));
        CHECK(scene.TookOnly(object, type, "slots"));
        REQUIRE(scene.registry.SetElementReference(scene.access, object, links.slots, 0,
                                                   links.slots[0].item, target.Handle()));
        CHECK(scene.TookOnly(object, type, "slots"));
        REQUIRE(scene.registry.RemoveElementAt(scene.access, object, links.slots, 0));
        CHECK(scene.TookOnly(object, type, "slots"));
    }

    REQUIRE(scene.registry.SetReference(scene.access, object, links.hidden, target.Handle()));
    CHECK(scene.TookNothing());
}

TEST(NetDirty_ExplicitMarksNeedAReplicatedField) {
    SystemAllocator allocator;
    Scene scene(allocator);
    REQUIRE(scene.registry.SetNetDirtySink(scene.access, &scene.sink));
    auto root = scene.Make<ReplicatedWriter>();
    const ObjectHandle object = root.Handle();
    auto lease = scene.types.Acquire(TypeIdOf<ReplicatedWriter>());
    REQUIRE(lease);
    const Guid speed = Scene::IdOf(lease.Value(), "speed");
    REQUIRE(scene.registry.MarkNetDirty(scene.access, object, speed)); // 꺼져 있다
    CHECK(scene.TookNothing());
    REQUIRE(scene.registry.WatchNetDirty(scene.access, object));
    REQUIRE(scene.registry.MarkNetDirty(scene.access, object, speed));
    CHECK(scene.TookOnly(object, TypeIdOf<ReplicatedWriter>(), "speed"));
    REQUIRE(scene.registry.MarkNetDirty(scene.access, object, Scene::IdOf(lease.Value(), "local")));
    REQUIRE(scene.registry.MarkNetDirty(scene.access, object, Guid{1, 1}));
    REQUIRE(scene.registry.MarkNetDirty(scene.access, ObjectHandle{}, speed));
    CHECK(scene.TookNothing());
}

TEST(NetDirty_WatchFollowsTheObjectLife) {
    SystemAllocator allocator;
    Scene scene(allocator);
    ObjectRegistry& registry = scene.registry;
    auto root = scene.Make<ReplicatedWriter>();
    const ObjectHandle object = root.Handle();
    // sink가 없으면 켤 수 없다.
    CHECK(ErrorOf(registry.WatchNetDirty(scene.access, object)) == ErrorCode::InvalidArgument);
    REQUIRE(registry.SetNetDirtySink(scene.access, &scene.sink));
    REQUIRE(registry.SetNetDirtySink(scene.access, &scene.sink));
    REQUIRE(registry.WatchNetDirty(scene.access, object));
    REQUIRE(registry.WatchNetDirty(scene.access, object));
    CHECK(registry.Stats().netWatchedObjects == 1);

    // 켠 객체가 남아 있으면 바꾸거나 뗄 수 없고, 한 sink는 한 Registry에만 건다.
    {
        Recording other;
        CHECK(ErrorOf(registry.SetNetDirtySink(scene.access, &other)) == ErrorCode::Busy);
        CHECK(ErrorOf(registry.SetNetDirtySink(scene.access, nullptr)) == ErrorCode::Busy);
        ObjectRegistry second(allocator, scene.types, {0x4e444952, 2});
        CHECK(ErrorOf(second.SetNetDirtySink(second.OwnerAccess(), &scene.sink)) ==
              ErrorCode::InvalidArgument);
    }

    root.Reset();
    REQUIRE(registry.Collect(scene.access));
    CHECK(scene.sink.reclaimed == 1 && scene.sink.last == object);
    CHECK(registry.Stats().netWatchedObjects == 0);
    CHECK(!registry.IsNetDirtyWatched(object));
    CHECK(ErrorOf(registry.UnwatchNetDirty(scene.access, object)) == ErrorCode::StaleHandle);
    CHECK(ErrorOf(registry.WatchNetDirty(scene.access, object)) == ErrorCode::StaleHandle);

    // 슬롯을 다시 쓴 객체는 꺼져 있다.
    auto next = scene.Make<ReplicatedWriter>();
    CHECK(next.Handle().slot == object.slot);
    REQUIRE(scene.Get(next).SetSpeed(3));
    CHECK(scene.TookNothing());

    // 끈 객체의 회수는 알리지 않는다.
    REQUIRE(registry.WatchNetDirty(scene.access, next.Handle()));
    REQUIRE(registry.UnwatchNetDirty(scene.access, next.Handle()));
    next.Reset();
    REQUIRE(registry.Collect(scene.access));
    CHECK(scene.sink.reclaimed == 1);
}

TEST(NetDirty_TypeReplacementIsReported) {
    SystemAllocator allocator;
    Scene scene(allocator);
    REQUIRE(scene.registry.SetNetDirtySink(scene.access, &scene.sink));
    auto root = scene.Make<ReplicatedWriterChild>();
    const ObjectHandle object = root.Handle();
    REQUIRE(scene.registry.WatchNetDirty(scene.access, object));
    REQUIRE(scene.types.RegisterRevision(scene.childToken,
                                         GeneratedType<ReplicatedWriterChild>::Schema(),
                                         GeneratedType<ReplicatedWriterChild>::Ops()));
    auto next = scene.types.Acquire(TypeIdOf<ReplicatedWriterChild>());
    REQUIRE(next);
    REQUIRE(scene.registry.ReplaceRevision(scene.access, object, next.Value()));
    CHECK(scene.sink.replaced == 1 && scene.sink.last == object);
    CHECK(scene.registry.IsNetDirtyWatched(object));
    REQUIRE(scene.Get(root).SetSpeed(8));
    CHECK(scene.TookOnly(object, TypeIdOf<ReplicatedWriterChild>(), "speed"));
}

TEST(NetDirty_RestoredAndAssignedValuesMark) {
    SystemAllocator allocator;
    Scene scene(allocator);
    REQUIRE(scene.registry.SetNetDirtySink(scene.access, &scene.sink));
    auto root = scene.Make<ReplicatedWriter>();
    const ObjectHandle object = root.Handle();
    const TypeId type = TypeIdOf<ReplicatedWriter>();
    REQUIRE(scene.registry.WatchNetDirty(scene.access, object));
    auto lease = scene.types.Acquire(type);
    REQUIRE(lease);
    const Guid gold = Scene::IdOf(lease.Value(), "gold");

    // 로드 복원은 통지하지 않지만 표시는 한다.
    uint32 notices = 0;
    REQUIRE(scene.registry.TrySubscribeAll(
        scene.access, object,
        FieldChangeDelegate::CreateLambda([&notices](ObjectHandle, Guid) noexcept { ++notices; })));
    const PathStep steps[] = {{gold}};
    const PropertyPath path{Span<const PathStep>(steps, 1)};
    REQUIRE(PathRestoreValue(scene.registry, scene.access, object, path, scene.Int(21)));
    CHECK(notices == 0 && scene.TookOnly(object, type, "gold"));

#if ROCKS_WITH_EDITOR_DATA
    // 분리한 값을 다른 객체에 쓰기와 undo다.
    Allocator& objects = scene.registry.ObjectAllocator();
    DetachedValue box(objects);
    REQUIRE(CaptureUndoValue(scene.registry, scene.access, object, gold, box));
    CHECK(scene.TookNothing());
    auto otherRoot = scene.Make<ReplicatedWriter>();
    const ObjectHandle other = otherRoot.Handle();
    REQUIRE(scene.registry.WatchNetDirty(scene.access, other));
    const Guid fields[] = {gold};
    DetachedValue* const boxes[] = {&box};
    REQUIRE(AssignDetachedValues(scene.registry, scene.access,
                                 UndoTarget{other, fields, boxes, {}, {}}));
    CHECK(scene.Get(otherRoot).gold == 21 && scene.TookOnly(other, type, "gold"));
    const UndoTarget back[] = {{other, fields, boxes, {}, {}}};
    REQUIRE(ApplyUndo(scene.registry, scene.access, back));
    CHECK(scene.Get(otherRoot).gold == 0 && scene.TookOnly(other, type, "gold"));
#endif
}

struct WorkerCall {
    ReplicatedWriter* writer = nullptr;
    ErrorCode error = ErrorCode::None;
};

// 복제하지 않는 필드의 통지다. 표시할 것이 없으므로 멈추지 않고 오류만 받는다.
TEST(NetDirty_OtherThreadsOnlyFailForPlainFields) {
    SystemAllocator allocator;
    Scene scene(allocator);
    REQUIRE(scene.registry.SetNetDirtySink(scene.access, &scene.sink));
    auto root = scene.Make<ReplicatedWriter>();
    REQUIRE(scene.registry.WatchNetDirty(scene.access, root.Handle()));
    WorkerCall call{&scene.Get(root)};
    platform::Thread thread;
    REQUIRE(thread.Start(
                [](void* raw) noexcept {
                    auto& worker = *static_cast<WorkerCall*>(raw);
                    worker.error = ErrorOf(worker.writer->TouchWatched());
                },
                &call) == platform::ThreadStatus::Success);
    REQUIRE(thread.Join() == platform::ThreadStatus::Success);
    CHECK(call.error == ErrorCode::WrongThread);
    CHECK(scene.TookNothing());
}

} // namespace net_dirty_tests_file
