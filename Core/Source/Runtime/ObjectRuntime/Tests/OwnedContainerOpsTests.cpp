#include "NetDirtyTestSupport.h"

#include <TestSupport/NFailAllocator.h>
#include <Base/InitializerList.h>
#include <Object/ContainerValueOps.h>
#include <Object/FieldNotifications.h>

// 강한 참조를 형식을 모르고 쓰는 연산의 시험이다(Object/OwnedReference.h,
// RuntimeContainerOps::replaceOwned — Docs/Design/GameNetworking 6.17절). 복제를 지난 결과는
// NetStrongReferenceTests가 본다.
using namespace rocks;
using namespace rocks::net_dirty_test;

namespace owned_container_ops_tests_file {

using reflection_fixture::ReplicatedSlot;

constexpr usize MaxTargets = 4;
constexpr usize NoFailure = ~usize{0};

struct Rig {
    explicit Rig(Allocator& allocator) noexcept : scene(allocator) {
        root = scene.Make<ReplicatedLinks>();
        for (RootRef<ReplicatedWriter>& target : targets) {
            target = scene.Make<ReplicatedWriter>();
        }

        owner = RuntimeReferenceOwner{
            .registry = &scene.registry, .access = &scene.access, .object = root.Handle()};
    }

    // 컨테이너를 쓰는 동안 호출자가 쥐는 것이다.
    Borrow<ReplicatedLinks> Hold() noexcept {
        auto held = scene.registry.Resolve<ReplicatedLinks>(scene.access, root.Handle());
        CHECK(held);
        return Move(held.Value());
    }

    ObjectHandle Target(usize index) const noexcept {
        return targets[index].Handle();
    }

    Scene scene;
    RootRef<ReplicatedLinks> root;
    RootRef<ReplicatedWriter> targets[MaxTargets];
    RuntimeReferenceOwner owner;
};

// 원소마다 쓸 대상이다. 키는 index * keyStep이다.
struct Source {
    const RuntimeReferenceOwner& owner;
    ObjectHandle handles[MaxTargets];
    usize failAt = NoFailure;
    int32 keyStep = 1;
};

Result<void> FillHandle(void* user, usize index, void* key, void* value) noexcept {
    const auto& source = *static_cast<const Source*>(user);
    if (index == source.failAt) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    if (key != nullptr) {
        *static_cast<int32*>(key) = static_cast<int32>(index) * source.keyStep;
    }

    *static_cast<ObjectHandle*>(value) = source.handles[index];
    return Result<void>::Success();
}

Result<void> FillSlot(void* user, usize index, void*, void* value) noexcept {
    const auto& source = *static_cast<const Source*>(user);
    CHECK(source.owner.element != nullptr);
    if (index == source.failAt) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    auto& slot = *static_cast<ReplicatedSlot*>(value);
    slot.count = static_cast<int32>(index) + 1;
    return detail::ReferenceAssignOf<ObjectRef<ReplicatedWriter>>()(source.owner, &slot.item,
                                                                    source.handles[index]);
}

TEST(OwnedContainerOps_ReferencesAreWrittenThroughTheRegistry) {
    SystemAllocator allocator;
    Rig rig(allocator);
    ReplicatedLinks& links = rig.scene.Get(rig.root);
    const auto assign = detail::ReferenceAssignOf<ObjectRef<ReplicatedWriter>>();
    REQUIRE(assign != nullptr);
    CHECK(detail::ReferenceAssignOf<WeakObjectRef<ReplicatedWriter>>() == nullptr);
    CHECK(detail::ReferenceAssignOf<int32>() == nullptr);
    const TypeId type = TypeIdOf<ReplicatedLinks>();
    REQUIRE(rig.scene.registry.SetNetDirtySink(rig.scene.access, &rig.scene.sink));
    REQUIRE(rig.scene.registry.WatchNetDirty(rig.scene.access, rig.root.Handle()));
    REQUIRE(assign(rig.owner, &links.target, rig.Target(0)));
    CHECK(rig.scene.TookOnly(rig.root.Handle(), type, "target"));
    REQUIRE(assign(rig.owner, &links.target, rig.Target(0)));
    CHECK(rig.scene.TookNothing()); // 같은 값이면 쓰지 않는다
    REQUIRE(assign(rig.owner, &links.pair[1], rig.Target(1)));
    REQUIRE(assign(rig.owner, &links.spare.item, rig.Target(2)));

    // 타입이 다른 대상과 고정된 소유 객체다.
    CHECK(!assign(rig.owner, &links.target, rig.root.Handle()));
    {
        auto pin = rig.scene.registry.PinForEncode(rig.scene.access, rig.root.Handle());
        REQUIRE(pin);
        CHECK(assign(rig.owner, &links.target, rig.Target(3)).Error() == ErrorCode::Busy);
        CHECK(assign(rig.owner, &links.target, rig.Target(0))); // 쓸 것이 없다
    }

    CHECK(links.target.Handle() == rig.Target(0));
    // 뿌리를 놓아도 쓴 참조가 붙든다.
    ObjectHandle kept[MaxTargets];
    for (usize index = 0; index < MaxTargets; ++index) {
        kept[index] = rig.Target(index);
        rig.targets[index].Reset();
    }

    REQUIRE(rig.scene.registry.Collect(rig.scene.access));
    for (usize index = 0; index < MaxTargets; ++index) {
        const auto found =
            rig.scene.registry.Resolve<ReplicatedWriter>(rig.scene.access, kept[index]);
        CHECK(static_cast<bool>(found) == (index < 3));
    }
}

TEST(OwnedContainerOps_ArrayIsReplacedAtOnce) {
    SystemAllocator allocator;
    Rig rig(allocator);
    const auto held = rig.Hold();
    ReplicatedLinks& links = rig.scene.Get(rig.root);
    const RuntimeContainerOps& ops = *detail::ContainerOpsOf<ObjectRefArray<ReplicatedWriter>>();
    CHECK((ops.replace == nullptr && ops.assignElement == nullptr));
    Source source{rig.owner, {rig.Target(0), ObjectHandle{}, rig.Target(1)}};
    REQUIRE(ops.replaceOwned(&links.members, rig.owner, 3, allocator, &source, &FillHandle));
    CHECK((links.members.Size() == 3 && ops.count(&links.members) == 3));
    CHECK((links.members[0] == rig.Target(0) && links.members[1].IsNull()));

    usize nulls = 0;
    CHECK(ops.visit(
        &links.members, &nulls, [](void* user, const void* key, const void* value) noexcept {
            CHECK(key == nullptr);
            *static_cast<usize*>(user) += static_cast<const ObjectHandle*>(value)->IsNull() ? 1 : 0;
            return true;
        }));
    CHECK(nulls == 1);

    {
        // 내용이 같으면 쓰지 않으므로 고정된 객체에도 성공한다.
        auto pin = rig.scene.registry.PinForEncode(rig.scene.access, rig.root.Handle());
        REQUIRE(pin);
        CHECK(ops.replaceOwned(&links.members, rig.owner, 3, allocator, &source, &FillHandle));
        CHECK(ops.replaceOwned(&links.members, rig.owner, 2, allocator, &source, &FillHandle)
                  .Error() == ErrorCode::Busy);
    }

    // 원소를 만들다 실패하거나 받지 않는 대상이 있으면 전의 내용이 남는다.
    source.failAt = 1;
    source.handles[0] = rig.Target(2);
    CHECK(ops.replaceOwned(&links.members, rig.owner, 2, allocator, &source, &FillHandle).Error() ==
          ErrorCode::CorruptData);
    source.failAt = NoFailure;
    source.handles[1] = rig.root.Handle();
    CHECK(!ops.replaceOwned(&links.members, rig.owner, 2, allocator, &source, &FillHandle));
    CHECK((links.members.Size() == 3 && links.members[0] == rig.Target(0)));
    REQUIRE(ops.replaceOwned(&links.members, rig.owner, 0, allocator, &source, &FillHandle));
    CHECK(links.members.IsEmpty());
}

TEST(OwnedContainerOps_MapWritesOnlyTheDifference) {
    SystemAllocator allocator;
    Rig rig(allocator);
    const auto held = rig.Hold();
    ReplicatedLinks& links = rig.scene.Get(rig.root);
    const RuntimeContainerOps& ops =
        *detail::ContainerOpsOf<ObjectRefMap<int32, ReplicatedWriter>>();
    Source source{rig.owner, {rig.Target(0), rig.Target(1), rig.Target(2)}};
    REQUIRE(ops.replaceOwned(&links.named, rig.owner, 3, allocator, &source, &FillHandle));
    CHECK((ops.count(&links.named) == 3 && *links.named.Find(2) == rig.Target(2)));

    REQUIRE(rig.scene.registry.SetNetDirtySink(rig.scene.access, &rig.scene.sink));
    REQUIRE(rig.scene.registry.WatchNetDirty(rig.scene.access, rig.root.Handle()));
    REQUIRE(ops.replaceOwned(&links.named, rig.owner, 3, allocator, &source, &FillHandle));
    CHECK(rig.scene.TookNothing());

    // 키가 0·1·2에서 0·2로 바뀐다.
    source.keyStep = 2;
    source.handles[1] = rig.Target(3);
    REQUIRE(ops.replaceOwned(&links.named, rig.owner, 2, allocator, &source, &FillHandle));
    CHECK((links.named.Count() == 2 && links.named.Find(1) == nullptr));
    CHECK((*links.named.Find(0) == rig.Target(0) && *links.named.Find(2) == rig.Target(3)));

    source.keyStep = 0; // 겹치는 키
    CHECK(ops.replaceOwned(&links.named, rig.owner, 2, allocator, &source, &FillHandle).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(links.named.Count() == 2);
}

TEST(OwnedContainerOps_StructElementsStayInPlace) {
    SystemAllocator allocator;
    Rig rig(allocator);
    const auto held = rig.Hold();
    ReplicatedLinks& links = rig.scene.Get(rig.root);
    const RuntimeContainerOps& ops = *detail::ContainerOpsOf<StructRefArray<ReplicatedSlot>>();
    Source source{rig.owner, {rig.Target(0), rig.Target(1), rig.Target(2)}};
    REQUIRE(ops.replaceOwned(&links.slots, rig.owner, 2, allocator, &source, &FillSlot));
    REQUIRE(links.slots.Size() == 2);
    CHECK(rig.owner.element == nullptr);
    const ReplicatedSlot* const first = &links.slots[0];
    source.handles[0] = rig.Target(3);
    REQUIRE(ops.replaceOwned(&links.slots, rig.owner, 3, allocator, &source, &FillSlot));
    CHECK((links.slots.Size() == 3 && &links.slots[0] == first && links.slots[2].count == 3));
    CHECK((links.slots[0].item.Handle() == rig.Target(3) &&
           links.slots[2].item.Handle() == rig.Target(2)));
    CHECK(ops.count(&links.slots) == 3);

    // 앞의 원소는 바뀌고 수는 그대로일 수 있다. 다시 부르면 맞춰진다.
    source.failAt = 1;
    source.handles[0] = ObjectHandle{};
    CHECK(ops.replaceOwned(&links.slots, rig.owner, 2, allocator, &source, &FillSlot).Error() ==
          ErrorCode::CorruptData);
    CHECK((rig.owner.element == nullptr && links.slots[1].item.Handle() == rig.Target(1)));
    source.failAt = NoFailure;
    REQUIRE(ops.replaceOwned(&links.slots, rig.owner, 1, allocator, &source, &FillSlot));
    CHECK((links.slots.Size() == 1 && links.slots[0].item.Handle().IsNull()));
}

// 통지를 받은 코드가 쓰던 원소를 없애면 그 원소를 더 쓰지 않는다.
TEST(OwnedContainerOps_RemovedElementsAreNotWrittenFurther) {
    SystemAllocator allocator;
    Rig rig(allocator);
    const auto held = rig.Hold();
    ReplicatedLinks& links = rig.scene.Get(rig.root);
    const RuntimeContainerOps& ops = *detail::ContainerOpsOf<StructRefArray<ReplicatedSlot>>();
    Source source{rig.owner, {rig.Target(0), rig.Target(1)}};
    REQUIRE(ops.replaceOwned(&links.slots, rig.owner, 1, allocator, &source, &FillSlot));
    {
        auto subscribed = rig.scene.registry.TrySubscribeAll(
            rig.scene.access, rig.root.Handle(),
            FieldChangeDelegate::CreateLambda([&](ObjectHandle, Guid) noexcept {
                if (!links.slots.IsEmpty()) {
                    CHECK(rig.scene.registry.RemoveElementAt(rig.scene.access, rig.root.Handle(),
                                                             links.slots, 0));
                }
            }));
        REQUIRE(subscribed);
        source.handles[0] = rig.Target(2);
        CHECK(ops.replaceOwned(&links.slots, rig.owner, 1, allocator, &source, &FillSlot).Error() ==
              ErrorCode::Busy);
        CHECK((links.slots.IsEmpty() && rig.owner.element == nullptr));
        // 원소를 더할 때의 통지에서 줄이면 남은 자리까지만 쓴다.
        auto added =
            rig.scene.registry.AddElement(rig.scene.access, rig.root.Handle(), links.slots);
        CHECK((added && links.slots.IsEmpty()));
        source.handles[0] = ObjectHandle{};
        CHECK(ops.replaceOwned(&links.slots, rig.owner, 2, allocator, &source, &FillSlot).Error() ==
              ErrorCode::Busy);
        CHECK(rig.scene.registry.Unsubscribe(rig.scene.access, subscribed.Value()));
        source.handles[0] = rig.Target(2);
    }

    REQUIRE(ops.replaceOwned(&links.slots, rig.owner, 2, allocator, &source, &FillSlot));
    CHECK((links.slots.Size() == 2 && links.slots[0].item.Handle() == rig.Target(2)));
}

TEST(OwnedContainerOps_FixedArraysAreWrittenInPlace) {
    SystemAllocator allocator;
    Rig rig(allocator);
    const auto held = rig.Hold();
    ReplicatedLinks& links = rig.scene.Get(rig.root);
    const RuntimeContainerOps& ops = *detail::ContainerOpsOf<ObjectRef<ReplicatedWriter>[2]>();
    REQUIRE((ops.replaceOwned != nullptr && ops.assignElement != nullptr));
    Source source{rig.owner, {rig.Target(0), rig.Target(1)}};
    const auto fill = [](void* user, usize index, void*, void* value) noexcept {
        const auto& from = *static_cast<const Source*>(user);
        return detail::ReferenceAssignOf<ObjectRef<ReplicatedWriter>>()(from.owner, value,
                                                                        from.handles[index]);
    };
    CHECK(ops.replaceOwned(&links.pair, rig.owner, 1, allocator, &source, fill).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(links.pair[0].Handle().IsNull());
    REQUIRE(ops.replaceOwned(&links.pair, rig.owner, 2, allocator, &source, fill));
    CHECK((links.pair[0].Handle() == rig.Target(0) && links.pair[1].Handle() == rig.Target(1)));
}

// 어디서 실패해도 다시 부르면 끝난다.
TEST(OwnedContainerOps_AllocationFailuresRecover) {
    SystemAllocator system;
    rocks::test::NFailAllocator failing(system);
    for (usize shape = 0; shape < 3; ++shape) {
        uint32 failures = 0;
        for (uint32 attempt = 1;; ++attempt) {
            Rig rig(failing);
            const auto held = rig.Hold();
            ReplicatedLinks& links = rig.scene.Get(rig.root);
            const RuntimeContainerOps* const all[] = {
                detail::ContainerOpsOf<ObjectRefArray<ReplicatedWriter>>(),
                detail::ContainerOpsOf<ObjectRefMap<int32, ReplicatedWriter>>(),
                detail::ContainerOpsOf<StructRefArray<ReplicatedSlot>>()};
            void* const containers[] = {&links.members, &links.named, &links.slots};
            const auto fill = shape == 2 ? &FillSlot : &FillHandle;
            Source source{rig.owner, {rig.Target(0), rig.Target(1), rig.Target(2)}};
            const auto write = [&](usize count) noexcept {
                return all[shape]->replaceOwned(containers[shape], rig.owner, count, failing,
                                                &source, fill);
            };
            REQUIRE(write(1));
            failing.FailOnAttempt(attempt);
            const auto written = write(3);
            failing.DisableFailure();
            if (written) {
                break;
            }

            ++failures;
            CHECK(written.Error() == ErrorCode::OutOfMemory);
            CHECK(rig.owner.element == nullptr);
            const usize left = all[shape]->count(containers[shape]);
            CHECK((shape == 1 ? left >= 1 : left == 1));
            REQUIRE(write(3));
            CHECK(all[shape]->count(containers[shape]) == 3);
        }

        CHECK(failures > 0);
    }

    CHECK(system.Stats().liveAllocations == 0);
}

} // namespace owned_container_ops_tests_file
