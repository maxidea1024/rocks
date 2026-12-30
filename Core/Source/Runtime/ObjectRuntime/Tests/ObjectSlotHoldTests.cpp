#include <Core/Memory/SystemAllocator.h>
#include <Object/ConstructionContext.h>
#include <Object/TypeRegistry.h>
#include <Platform/Thread.h>
#include <TestSupport/HostFailure.h>
#include <TestSupport/Test.h>

// 슬롯 묶음(ObjectSlotHold) 시험이다(Docs/Design/RocksStrata/17-StructuralChanges.ko.md 17.4절):
// 회수 뒤 같은 generation으로 붙잡기, 같은 handle로 되살리기, 되살리기 Rollback, 놓기, 등록 오류,
// generation 끝, Registry 소멸 계약(음성 대조).
using namespace rocks;

namespace object_slot_hold_tests_file {

namespace {

constexpr TypeId HoldNodeType{0x484f4c444e4f4445ULL, 1};

struct HoldNode final : Object {
    ObjectRef<Object> link;

    void Trace(TraceVisitor& visitor) const noexcept {
        visitor.Visit(link);
    }
};

bool RegisterTypes(TypeRegistry& types) noexcept {
    auto node = MakeRuntimeTypeOps<HoldNode>();
    node.completeFieldLayout = true;
    return types.Register({HoldNodeType, 1, {}, {}}, Move(node)).IsOk();
}

Result<ObjectHandle> NewNode(ObjectRegistry& registry, ObjectHandle outer, StringView name,
                             RootRef<Object>* root = nullptr) noexcept {
    auto made = registry.NewObject<Object>(registry.OwnerAccess(), HoldNodeType, outer, name);
    if (!made) {
        return Result<ObjectHandle>::Failure(made.Error());
    }

    const ObjectHandle handle = made.Value().Handle();
    if (root != nullptr) {
        *root = Move(made.Value());
    }

    return Result<ObjectHandle>::Success(handle);
}

ErrorCode LifecycleError(ObjectRegistry& registry, ObjectHandle handle) noexcept {
    auto state = registry.InspectLifecycle(registry.OwnerAccess(), handle);
    return state ? ErrorCode::None : state.Error();
}

bool Is(ObjectRegistry& registry, ObjectHandle handle, ObjectLifecycle expected) noexcept {
    auto state = registry.InspectLifecycle(registry.OwnerAccess(), handle);
    return state && state.Value() == expected;
}

bool Finds(ObjectRegistry& registry, ObjectHandle outer, StringView name,
           ObjectHandle expected) noexcept {
    auto found = registry.FindChild(registry.OwnerAccess(), outer, name);
    return found && found.Value() == expected;
}

bool Collect(ObjectRegistry& registry) noexcept {
    return registry.Collect(registry.OwnerAccess()).IsOk();
}

// level 아래 "Chair"(Outer level)와 그 Inner "Leg"를 만들어 부분 트리를 Discard·회수한다. 묶음은
// 그 전에 둘을 등록한다.
struct DeletedChair {
    ObjectHandle chair{};
    ObjectHandle leg{};
    ObjectSlotHold hold;
};

bool DeleteChair(ObjectRegistry& registry, ObjectHandle level, DeletedChair& out) noexcept {
    RootRef<Object> chairRoot;
    RootRef<Object> legRoot;
    auto chair = NewNode(registry, level, "Chair", &chairRoot);
    auto leg = chair ? NewNode(registry, chair.Value(), "Leg", &legRoot)
                     : Result<ObjectHandle>::Failure(chair.Error());
    if (!leg) {
        return false;
    }

    out.chair = chair.Value();
    out.leg = leg.Value();
    const ObjectHandle handles[] = {out.chair, out.leg};
    auto hold = registry.HoldSlots(registry.OwnerAccess(), Span<const ObjectHandle>(handles, 2));
    if (!hold) {
        return false;
    }

    out.hold = Move(hold.Value());
    chairRoot.Reset();
    legRoot.Reset();
    return registry.Discard(registry.OwnerAccess(), out.chair).IsOk() && Collect(registry);
}

// 되살리기 트랜잭션으로 Chair·Leg를 다시 만든다(둘 다 root로 공개한다).
Result<void> Revive(ObjectRegistry& registry, const ObjectSlotHold& hold, ObjectHandle level,
                    ObjectHandle (&made)[2], RootRef<Object> (&roots)[2]) noexcept {
    ConstructionContext transaction(registry, registry.OwnerAccess());
    if (auto revive = transaction.ReviveFrom(hold); !revive) {
        return revive;
    }

    auto chair = transaction.Create<Object>(HoldNodeType, level, "Chair");
    if (!chair) {
        return Result<void>::Failure(chair.Error());
    }

    auto leg = transaction.Create<Object>(HoldNodeType, chair.Value(), "Leg");
    if (!leg) {
        return Result<void>::Failure(leg.Error());
    }

    made[0] = chair.Value();
    made[1] = leg.Value();
    return transaction.Commit(Span<const ObjectHandle>(made, 2), Span<RootRef<Object>>(roots, 2));
}

} // namespace

// 회수된 등록 슬롯은 같은 generation으로 붙잡히고(Retired·이름 없음), 되살리기는 옛 handle 그대로
// 객체를 만든다. 등록은 되살린 뒤에도 남아 다시 파괴하면(redo) 또 붙잡힌다.
TEST(ObjectSlotHold_RevivesTheSameHandleAfterReclaim) {
    SystemAllocator allocator;
    {
        TypeRegistry types(allocator);
        REQUIRE(RegisterTypes(types));
        ObjectRegistry registry(allocator, types, {0x484f01, 1});
        RootRef<Object> levelRoot;
        auto level = NewNode(registry, {}, "Level", &levelRoot);
        REQUIRE(level);
        DeletedChair deleted;
        REQUIRE(DeleteChair(registry, level.Value(), deleted));
        CHECK(deleted.hold.Size() == 2);
        CHECK(Is(registry, deleted.chair, ObjectLifecycle::Retired));
        CHECK(Is(registry, deleted.leg, ObjectLifecycle::Retired));
        CHECK(registry.Stats().heldSlots == 2);
        CHECK(registry.Stats().liveObjects == 1);
        CHECK(registry.FindChild(registry.OwnerAccess(), level.Value(), "Chair").Error() ==
              ErrorCode::NotFound);
        // 붙잡힌 handle의 파괴 요청은 이미 파괴된 객체와 같다(무동작 성공).
        CHECK(registry.RequestDestroy(registry.OwnerAccess(), deleted.chair).IsOk());
        CHECK(registry.Discard(registry.OwnerAccess(), deleted.chair).Error() ==
              ErrorCode::Destroyed);
        // 붙잡힌 슬롯은 빈 목록에 없다: 새 객체는 다른 슬롯에 생긴다.
        RootRef<Object> otherRoot;
        auto other = NewNode(registry, level.Value(), "Other", &otherRoot);
        REQUIRE(other);
        CHECK(other.Value().slot != deleted.chair.slot);
        CHECK(other.Value().slot != deleted.leg.slot);

        ObjectHandle made[2];
        RootRef<Object> roots[2];
        REQUIRE(Revive(registry, deleted.hold, level.Value(), made, roots));
        CHECK(made[0] == deleted.chair);
        CHECK(made[1] == deleted.leg);
        CHECK(Is(registry, deleted.chair, ObjectLifecycle::Alive));
        CHECK(Is(registry, deleted.leg, ObjectLifecycle::Alive));
        CHECK(Finds(registry, level.Value(), "Chair", deleted.chair));
        CHECK(Finds(registry, deleted.chair, "Leg", deleted.leg));
        CHECK(registry.Stats().heldSlots == 0);

        // redo: 같은 객체를 다시 지우면 등록이 남아 있어 또 붙잡힌다.
        roots[0].Reset();
        roots[1].Reset();
        REQUIRE(registry.Discard(registry.OwnerAccess(), deleted.chair));
        REQUIRE(Collect(registry));
        CHECK(Is(registry, deleted.chair, ObjectLifecycle::Retired));
        CHECK(registry.Stats().heldSlots == 2);
        REQUIRE(Revive(registry, deleted.hold, level.Value(), made, roots));
        CHECK(made[0] == deleted.chair);
        CHECK(made[1] == deleted.leg);

        // 살아 있는 슬롯의 놓기는 등록만 지운다: 그 뒤의 파괴는 보통 회수(generation +1)다.
        deleted.hold.Release();
        CHECK(deleted.hold.IsEmpty());
        roots[0].Reset();
        roots[1].Reset();
        REQUIRE(registry.Discard(registry.OwnerAccess(), deleted.chair));
        REQUIRE(Collect(registry));
        CHECK(LifecycleError(registry, deleted.chair) == ErrorCode::StaleHandle);
        CHECK(LifecycleError(registry, deleted.leg) == ErrorCode::StaleHandle);
        CHECK(registry.Stats().heldSlots == 0);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 되살린 생성이 Rollback되면 슬롯은 같은 generation으로 다시 붙잡혀 다시 되살릴 수 있다.
TEST(ObjectSlotHold_RollbackReturnsTheSlotToTheHold) {
    SystemAllocator allocator;
    {
        TypeRegistry types(allocator);
        REQUIRE(RegisterTypes(types));
        ObjectRegistry registry(allocator, types, {0x484f01, 2});
        RootRef<Object> levelRoot;
        auto level = NewNode(registry, {}, "Level", &levelRoot);
        REQUIRE(level);
        DeletedChair deleted;
        REQUIRE(DeleteChair(registry, level.Value(), deleted));
        {
            ConstructionContext transaction(registry, registry.OwnerAccess());
            REQUIRE(transaction.ReviveFrom(deleted.hold));
            auto chair = transaction.Create<Object>(HoldNodeType, level.Value(), "Chair");
            REQUIRE(chair);
            CHECK(chair.Value() == deleted.chair);
            CHECK(registry.Stats().heldSlots == 1);
            transaction.Rollback();
        }

        CHECK(Is(registry, deleted.chair, ObjectLifecycle::Retired));
        CHECK(registry.Stats().heldSlots == 2);
        ObjectHandle made[2];
        RootRef<Object> roots[2];
        REQUIRE(Revive(registry, deleted.hold, level.Value(), made, roots));
        CHECK(made[0] == deleted.chair);
        CHECK(made[1] == deleted.leg);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 아직 붙잡히지 않은 등록 슬롯(파괴 요청됐지만 root가 남아 회수 전)의 열쇠와 같은 생성은 새
// 슬롯으로 대신하지 않고 InvalidArgument다. 묶음에 없는 열쇠는 보통 생성이다.
TEST(ObjectSlotHold_ReviveRejectsSlotsThatAreNotHeldYet) {
    SystemAllocator allocator;
    {
        TypeRegistry types(allocator);
        REQUIRE(RegisterTypes(types));
        ObjectRegistry registry(allocator, types, {0x484f01, 3});
        RootRef<Object> levelRoot;
        auto level = NewNode(registry, {}, "Level", &levelRoot);
        REQUIRE(level);
        RootRef<Object> chairRoot;
        auto chair = NewNode(registry, level.Value(), "Chair", &chairRoot);
        REQUIRE(chair);
        const ObjectHandle handles[] = {chair.Value()};
        auto hold =
            registry.HoldSlots(registry.OwnerAccess(), Span<const ObjectHandle>(handles, 1));
        REQUIRE(hold);
        REQUIRE(registry.Discard(registry.OwnerAccess(), chair.Value()));
        REQUIRE(Collect(registry));
        CHECK(Is(registry, chair.Value(), ObjectLifecycle::DestroyRequested));
        {
            ConstructionContext transaction(registry, registry.OwnerAccess());
            REQUIRE(transaction.ReviveFrom(hold.Value()));
            auto fresh = transaction.Create<Object>(HoldNodeType, level.Value(), "Table");
            REQUIRE(fresh);
            CHECK(fresh.Value().slot != chair.Value().slot);
            CHECK(transaction.Create<Object>(HoldNodeType, level.Value(), "Chair").Error() ==
                  ErrorCode::InvalidArgument);
        }

        // 다른 Registry의 묶음은 받지 않는다(빈 묶음은 받는다).
        ObjectRegistry second(allocator, types, {0x484f01, 4});
        {
            ConstructionContext transaction(second, second.OwnerAccess());
            CHECK(transaction.ReviveFrom(hold.Value()).Error() == ErrorCode::InvalidArgument);
            ObjectSlotHold empty;
            CHECK(transaction.ReviveFrom(empty));
        }

        chairRoot.Reset();
        REQUIRE(Collect(registry));
        CHECK(Is(registry, chair.Value(), ObjectLifecycle::Retired));
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 붙잡힌 슬롯의 놓기는 generation을 올려 빈 목록으로 돌린다(옛 handle은 StaleHandle, 슬롯은 새
// 객체가 다시 쓴다). 묶음 소멸·이동 대입도 놓는다.
TEST(ObjectSlotHold_ReleaseRecyclesHeldSlots) {
    SystemAllocator allocator;
    {
        TypeRegistry types(allocator);
        REQUIRE(RegisterTypes(types));
        ObjectRegistry registry(allocator, types, {0x484f01, 5});
        RootRef<Object> levelRoot;
        auto level = NewNode(registry, {}, "Level", &levelRoot);
        REQUIRE(level);
        DeletedChair first;
        REQUIRE(DeleteChair(registry, level.Value(), first));
        ObjectSlotHold moved = Move(first.hold);
        CHECK(first.hold.IsEmpty());
        CHECK(moved.Size() == 2);
        CHECK(registry.Stats().heldSlots == 2);
        moved = ObjectSlotHold{};
        CHECK(registry.Stats().heldSlots == 0);
        CHECK(LifecycleError(registry, first.chair) == ErrorCode::StaleHandle);
        CHECK(LifecycleError(registry, first.leg) == ErrorCode::StaleHandle);

        // 빈 목록은 마지막에 돌아온 슬롯부터 쓴다 — 놓은 슬롯이 다음 generation으로 다시 쓰인다.
        RootRef<Object> nextRoot;
        auto next = NewNode(registry, level.Value(), "Chair", &nextRoot);
        REQUIRE(next);
        const bool reused =
            next.Value().slot == first.chair.slot || next.Value().slot == first.leg.slot;
        CHECK(reused);
        CHECK(!(next.Value() == first.chair));
        CHECK(!(next.Value() == first.leg));

        {
            DeletedChair scoped;
            nextRoot.Reset();
            REQUIRE(registry.Discard(registry.OwnerAccess(), next.Value()));
            REQUIRE(Collect(registry));
            REQUIRE(DeleteChair(registry, level.Value(), scoped));
            CHECK(registry.Stats().heldSlots == 2);
        }

        CHECK(registry.Stats().heldSlots == 0);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 등록 오류: 무효 handle StaleHandle, 공개 전·이미 등록·같은 호출의 중복 handle InvalidArgument,
// 실패는 아무것도 등록하지 않는다. 빈 목록은 빈 묶음이다.
TEST(ObjectSlotHold_HoldSlotsRejectsInvalidRegistrations) {
    SystemAllocator allocator;
    {
        TypeRegistry types(allocator);
        REQUIRE(RegisterTypes(types));
        ObjectRegistry registry(allocator, types, {0x484f01, 6});
        const auto access = registry.OwnerAccess();
        RootRef<Object> aRoot;
        RootRef<Object> bRoot;
        auto a = NewNode(registry, {}, "A", &aRoot);
        auto b = NewNode(registry, {}, "B", &bRoot);
        REQUIRE(a);
        REQUIRE(b);

        auto empty = registry.HoldSlots(access, {});
        REQUIRE(empty);
        CHECK(empty.Value().IsEmpty());

        const ObjectHandle stale[] = {
            a.Value(), ObjectHandle{a.Value().registry, a.Value().slot, a.Value().generation + 1}};
        CHECK(registry.HoldSlots(access, Span<const ObjectHandle>(stale, 2)).Error() ==
              ErrorCode::StaleHandle);

        const ObjectHandle twice[] = {a.Value(), b.Value(), a.Value()};
        CHECK(registry.HoldSlots(access, Span<const ObjectHandle>(twice, 3)).Error() ==
              ErrorCode::InvalidArgument);

        const ObjectHandle both[] = {a.Value(), b.Value()};
        auto hold = registry.HoldSlots(access, Span<const ObjectHandle>(both, 2));
        REQUIRE(hold);
        const ObjectHandle again[] = {b.Value()};
        CHECK(registry.HoldSlots(access, Span<const ObjectHandle>(again, 1)).Error() ==
              ErrorCode::InvalidArgument);
        hold.Value().Release();
        auto rehold = registry.HoldSlots(access, Span<const ObjectHandle>(again, 1));
        CHECK(rehold);

        {
            ConstructionContext transaction(registry, access);
            auto pending = transaction.Create<Object>(HoldNodeType, ObjectHandle{}, "Pending");
            REQUIRE(pending);
            const ObjectHandle reserved[] = {pending.Value()};
            CHECK(registry.HoldSlots(access, Span<const ObjectHandle>(reserved, 1)).Error() ==
                  ErrorCode::InvalidArgument);
        }
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// generation 끝 슬롯도 붙잡고 되살린다(되살리기는 generation을 올리지 않는다). 놓으면 Exhausted로
// 격리된다.
TEST(ObjectSlotHold_ExhaustedGenerationIsIsolatedOnRelease) {
    SystemAllocator allocator;
    {
        TypeRegistry types(allocator);
        REQUIRE(RegisterTypes(types));
        RegistryOptions options;
        options.maxGeneration = 1;
        ObjectRegistry registry(allocator, types, {0x484f01, 7}, options);
        RootRef<Object> levelRoot;
        auto level = NewNode(registry, {}, "Level", &levelRoot);
        REQUIRE(level);
        DeletedChair deleted;
        REQUIRE(DeleteChair(registry, level.Value(), deleted));
        ObjectHandle made[2];
        RootRef<Object> roots[2];
        REQUIRE(Revive(registry, deleted.hold, level.Value(), made, roots));
        CHECK(made[0] == deleted.chair);
        roots[0].Reset();
        roots[1].Reset();
        REQUIRE(registry.Discard(registry.OwnerAccess(), deleted.chair));
        REQUIRE(Collect(registry));
        deleted.hold.Release();
        CHECK(LifecycleError(registry, deleted.chair) == ErrorCode::StaleHandle);
        RootRef<Object> nextRoot;
        auto next = NewNode(registry, level.Value(), "Next", &nextRoot);
        REQUIRE(next);
        CHECK(next.Value().slot != deleted.chair.slot);
        CHECK(next.Value().slot != deleted.leg.slot);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 스펙 17.3절 순서(Discard 뒤 등록)도 된다: Discard는 이름 기록을 회수까지 남긴다. 되살린 객체의
// 변경 표지는 옛 객체에서 읽은 값과 다르다(같은 handle이라 표지로 준비한 쓰기가 통과하지 않게).
TEST(ObjectSlotHold_HoldAfterDiscardAndFreshMutationStamp) {
    SystemAllocator allocator;
    {
        TypeRegistry types(allocator);
        REQUIRE(RegisterTypes(types));
        ObjectRegistry registry(allocator, types, {0x484f01, 8});
        const auto access = registry.OwnerAccess();
        RootRef<Object> levelRoot;
        auto level = NewNode(registry, {}, "Level", &levelRoot);
        REQUIRE(level);
        RootRef<Object> chairRoot;
        RootRef<Object> legRoot;
        auto chair = NewNode(registry, level.Value(), "Chair", &chairRoot);
        REQUIRE(chair);
        auto leg = NewNode(registry, chair.Value(), "Leg", &legRoot);
        REQUIRE(leg);
        auto stamp = registry.MutationStamp(access, chair.Value());
        REQUIRE(stamp);
        REQUIRE(registry.Discard(access, chair.Value()));
        const ObjectHandle handles[] = {leg.Value(), chair.Value()};
        auto hold = registry.HoldSlots(access, Span<const ObjectHandle>(handles, 2));
        REQUIRE(hold);
        chairRoot.Reset();
        legRoot.Reset();
        REQUIRE(Collect(registry));
        CHECK(registry.Stats().heldSlots == 2);
        ObjectHandle made[2];
        RootRef<Object> roots[2];
        REQUIRE(Revive(registry, hold.Value(), level.Value(), made, roots));
        CHECK(made[0] == chair.Value());
        CHECK(made[1] == leg.Value());
        auto revived = registry.MutationStamp(access, chair.Value());
        REQUIRE(revived);
        CHECK(revived.Value() != stamp.Value());
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 열쇠: Outer도 이름도 없는 객체는 열쇠 없이 등록 순서로 되살리고, Commit하지 않은 되살리기는
// Rollback으로 다시 붙잡힌다. 같은 (Outer, 열쇠) 둘(Discard된 옛 Chair와 새 Chair)은
// InvalidArgument다. 되살릴 이름을 다른 객체가 차지했으면 AlreadyExists가 먼저다.
TEST(ObjectSlotHold_KeysRejectAmbiguityAndNameCollision) {
    SystemAllocator allocator;
    {
        TypeRegistry types(allocator);
        REQUIRE(RegisterTypes(types));
        ObjectRegistry registry(allocator, types, {0x484f01, 9});
        const auto access = registry.OwnerAccess();
        RootRef<Object> levelRoot;
        auto level = NewNode(registry, {}, "Level", &levelRoot);
        REQUIRE(level);

        auto loose = NewNode(registry, {}, {});
        REQUIRE(loose);
        const ObjectHandle looseHandles[] = {loose.Value()};
        auto looseHold = registry.HoldSlots(access, Span<const ObjectHandle>(looseHandles, 1));
        REQUIRE(looseHold);
        REQUIRE(Collect(registry));
        CHECK(Is(registry, loose.Value(), ObjectLifecycle::Retired));
        {
            ConstructionContext transaction(registry, access);
            REQUIRE(transaction.ReviveFrom(looseHold.Value()));
            auto revived = transaction.Create<Object>(HoldNodeType);
            REQUIRE(revived);
            CHECK(revived.Value() == loose.Value());
        }

        CHECK(Is(registry, loose.Value(), ObjectLifecycle::Retired));

        RootRef<Object> oldRoot;
        auto old = NewNode(registry, level.Value(), "Chair", &oldRoot);
        REQUIRE(old);
        REQUIRE(registry.Discard(access, old.Value()));
        RootRef<Object> newRoot;
        auto replacement = NewNode(registry, level.Value(), "Chair", &newRoot);
        REQUIRE(replacement);
        const ObjectHandle same[] = {old.Value(), replacement.Value()};
        CHECK(registry.HoldSlots(access, Span<const ObjectHandle>(same, 2)).Error() ==
              ErrorCode::InvalidArgument);
        CHECK(registry.Stats().heldSlots == 1); // 이름 없는 객체 하나만

        const ObjectHandle oldOnly[] = {old.Value()};
        auto hold = registry.HoldSlots(access, Span<const ObjectHandle>(oldOnly, 1));
        REQUIRE(hold);
        oldRoot.Reset();
        REQUIRE(Collect(registry));
        CHECK(Is(registry, old.Value(), ObjectLifecycle::Retired));
        {
            ConstructionContext transaction(registry, access);
            REQUIRE(transaction.ReviveFrom(hold.Value()));
            CHECK(transaction.Create<Object>(HoldNodeType, level.Value(), "Chair").Error() ==
                  ErrorCode::AlreadyExists);
        }

        CHECK(Is(registry, old.Value(), ObjectLifecycle::Retired));
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 되살린 생성이 공개 전일 때 묶음을 놓고 Rollback하면 슬롯은 붙잡히지 않고 다음 generation으로
// 돌아간다. ReviveFrom 뒤 놓인 묶음으로 하는 Create는 새 슬롯으로 넘어가지 않고 InvalidArgument다.
TEST(ObjectSlotHold_ReleaseDuringReviveAndReleasedHoldCreate) {
    SystemAllocator allocator;
    {
        TypeRegistry types(allocator);
        REQUIRE(RegisterTypes(types));
        ObjectRegistry registry(allocator, types, {0x484f01, 10});
        const auto access = registry.OwnerAccess();
        RootRef<Object> levelRoot;
        auto level = NewNode(registry, {}, "Level", &levelRoot);
        REQUIRE(level);
        DeletedChair deleted;
        REQUIRE(DeleteChair(registry, level.Value(), deleted));
        {
            ConstructionContext transaction(registry, access);
            REQUIRE(transaction.ReviveFrom(deleted.hold));
            auto chair = transaction.Create<Object>(HoldNodeType, level.Value(), "Chair");
            REQUIRE(chair);
            CHECK(chair.Value() == deleted.chair);
            deleted.hold.Release();
            // Leg 슬롯(Held)은 놓기로 빈 목록에 갔다.
            CHECK(LifecycleError(registry, deleted.leg) == ErrorCode::StaleHandle);
            CHECK(transaction.Create<Object>(HoldNodeType, chair.Value(), "Leg").Error() ==
                  ErrorCode::InvalidArgument);
        }

        CHECK(LifecycleError(registry, deleted.chair) == ErrorCode::StaleHandle);
        CHECK(registry.Stats().heldSlots == 0);
        CHECK(registry.Stats().reservedObjects == 0);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 증분 GC Marking 중에도 되살린다(새 객체 게시 장벽은 보통 생성과 같다). 되살린 객체는 cycle을 마친
// 뒤에도 root로 산다.
TEST(ObjectSlotHold_ReviveDuringIncrementalMarking) {
    SystemAllocator allocator;
    {
        TypeRegistry types(allocator);
        REQUIRE(RegisterTypes(types));
        ObjectRegistry registry(allocator, types, {0x484f01, 11});
        const auto access = registry.OwnerAccess();
        RootRef<Object> levelRoot;
        auto level = NewNode(registry, {}, "Level", &levelRoot);
        REQUIRE(level);
        DeletedChair deleted;
        REQUIRE(DeleteChair(registry, level.Value(), deleted));
        REQUIRE(registry.BeginCollection(access));
        CHECK(registry.CollectionPhase() == GcPhase::Marking);
        ObjectHandle made[2];
        RootRef<Object> roots[2];
        REQUIRE(Revive(registry, deleted.hold, level.Value(), made, roots));
        CHECK(made[0] == deleted.chair);
        for (uint32 iteration = 0;
             iteration < 100000 && registry.CollectionPhase() != GcPhase::Idle; ++iteration) {
            REQUIRE(registry.StepCollection(access, {1, 0}));
        }

        CHECK(registry.CollectionPhase() == GcPhase::Idle);
        CHECK(Is(registry, deleted.chair, ObjectLifecycle::Alive));
        CHECK(Is(registry, deleted.leg, ObjectLifecycle::Alive));
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// Outer도 이름도 없는 객체(World의 Actor)는 열쇠가 없어 등록 순서로 되살린다: 그 트랜잭션의 열쇠
// 없는 Create가 열쇠 없는 항목을 HoldSlots에 준 순서대로 받고(열쇠 있는 Inner는 열쇠로), 남은
// 항목이 없으면 보통 생성이다. 받을 슬롯이 붙잡히지 않았으면 InvalidArgument다.
TEST(ObjectSlotHold_RevivesUnkeyedObjectsInHoldOrder) {
    constexpr usize UnkeyedCount = 9;
    SystemAllocator allocator;
    {
        TypeRegistry types(allocator);
        REQUIRE(RegisterTypes(types));
        ObjectRegistry registry(allocator, types, {0x484f01, 11});
        const auto access = registry.OwnerAccess();
        ObjectHandle actors[UnkeyedCount];
        ObjectHandle parts[UnkeyedCount];
        // 등록 목록은 Actor 뒤에 그 Inner가 오는 스냅샷 노드 순서다(순서를 섞어 정렬이 열쇠 없는
        // 항목의 순서를 지키는지 본다 — 역순으로 만든다).
        ObjectHandle listed[UnkeyedCount * 2];
        for (usize index = 0; index < UnkeyedCount; ++index) {
            RootRef<Object> actorRoot;
            RootRef<Object> partRoot;
            auto actor = NewNode(registry, {}, "", &actorRoot);
            REQUIRE(actor);
            auto part = NewNode(registry, actor.Value(), "Part", &partRoot);
            REQUIRE(part);
            actors[index] = actor.Value();
            parts[index] = part.Value();
            REQUIRE(registry.Discard(access, actors[index]));
        }

        for (usize index = 0; index < UnkeyedCount; ++index) {
            const usize source = UnkeyedCount - 1 - index;
            listed[index * 2] = actors[source];
            listed[index * 2 + 1] = parts[source];
        }

        auto hold = registry.HoldSlots(access, Span<const ObjectHandle>(listed, UnkeyedCount * 2));
        REQUIRE(hold);
        REQUIRE(Collect(registry));
        CHECK(registry.Stats().heldSlots == UnkeyedCount * 2);

        {
            ConstructionContext transaction(registry, access);
            REQUIRE(transaction.ReviveFrom(hold.Value()));
            ObjectHandle made[UnkeyedCount * 2 + 1];
            for (usize index = 0; index < UnkeyedCount; ++index) {
                auto actor = transaction.Create<Object>(HoldNodeType, ObjectHandle{}, "");
                REQUIRE(actor);
                CHECK(actor.Value() == listed[index * 2]);
                auto part = transaction.Create<Object>(HoldNodeType, actor.Value(), "Part");
                REQUIRE(part);
                CHECK(part.Value() == listed[index * 2 + 1]);
                made[index * 2] = actor.Value();
                made[index * 2 + 1] = part.Value();
            }

            // 열쇠 없는 항목을 다 쓴 뒤의 열쇠 없는 Create는 보통 생성이다.
            auto extra = transaction.Create<Object>(HoldNodeType, ObjectHandle{}, "");
            REQUIRE(extra);
            for (const ObjectHandle handle : listed) {
                CHECK(extra.Value() != handle);
            }

            made[UnkeyedCount * 2] = extra.Value();
            RootRef<Object> roots[UnkeyedCount * 2 + 1];
            REQUIRE(transaction.Commit(Span<const ObjectHandle>(made, UnkeyedCount * 2 + 1),
                                       Span<RootRef<Object>>(roots, UnkeyedCount * 2 + 1)));
            CHECK(registry.Stats().heldSlots == 0);
        }

        // 되살린 Actor를 다시 지우되 첫 Actor만 root로 붙잡아 회수를 막는다: 첫 열쇠 없는 Create가
        // 그 슬롯(회수 대기)을 받으므로 InvalidArgument이고 새 슬롯으로 대신하지 않는다.
        auto blocker = registry.TryPin<Object>(access, listed[0]);
        REQUIRE(blocker);
        for (usize index = 0; index < UnkeyedCount; ++index) {
            REQUIRE(registry.Discard(access, listed[index * 2]));
        }

        REQUIRE(Collect(registry));
        {
            ConstructionContext transaction(registry, access);
            REQUIRE(transaction.ReviveFrom(hold.Value()));
            CHECK(transaction.Create<Object>(HoldNodeType, ObjectHandle{}, "").Error() ==
                  ErrorCode::InvalidArgument);
        }

        blocker.Value().Reset();
        hold.Value().Release();
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 되살리기는 옛 생성 출처를 되살린다(Docs/Design/Prefab 14.2절 PF5a): PrefabNode로 만든 객체를
// Default 트랜잭션에서 되살려도 PrefabNode, 되살린 생성을 Rollback한 뒤 다시 되살려도 같고, 열쇠
// 없는 객체도 같다. 묶음에 없는 새 생성은 트랜잭션 출처다.
TEST(ObjectSlotHold_ReviveRestoresCreationOrigin) {
    SystemAllocator allocator;
    {
        TypeRegistry types(allocator);
        REQUIRE(RegisterTypes(types));
        ObjectRegistry registry(allocator, types, {0x484f01, 12});
        const auto access = registry.OwnerAccess();
        auto origin = [&](ObjectHandle handle) noexcept {
            auto read = registry.GetOrigin(access, handle);
            CHECK(read);
            return read ? read.Value() : ObjectOrigin::ClassSubobject;
        };
        RootRef<Object> levelRoot;
        auto level = NewNode(registry, {}, "Level", &levelRoot);
        REQUIRE(level);
        ObjectHandle made[2];
        {
            ConstructionContext transaction(registry, access);
            REQUIRE(transaction.SetCreationOrigin(ObjectOrigin::PrefabNode));
            auto chair = transaction.Create<Object>(HoldNodeType, level.Value(), "Chair");
            REQUIRE(chair);
            auto actor = transaction.Create<Object>(HoldNodeType, ObjectHandle{}, "");
            REQUIRE(actor);
            made[0] = chair.Value();
            made[1] = actor.Value();
            RootRef<Object> roots[2];
            REQUIRE(transaction.Commit(Span<const ObjectHandle>(made, 2),
                                       Span<RootRef<Object>>(roots, 2)));
            CHECK(origin(made[0]) == ObjectOrigin::PrefabNode);
            auto hold = registry.HoldSlots(access, Span<const ObjectHandle>(made, 2));
            REQUIRE(hold);
            roots[0].Reset();
            roots[1].Reset();
            REQUIRE(registry.Discard(access, made[0]));
            REQUIRE(registry.Discard(access, made[1]));
            REQUIRE(Collect(registry));

            // 되살린 생성을 Rollback해도 슬롯은 옛 출처로 다시 붙잡힌다.
            {
                ConstructionContext revive(registry, access);
                REQUIRE(revive.ReviveFrom(hold.Value()));
                auto again = revive.Create<Object>(HoldNodeType, level.Value(), "Chair");
                REQUIRE(again);
                CHECK(again.Value() == made[0]);
                revive.Rollback();
            }

            REQUIRE(Collect(registry));
            ConstructionContext revive(registry, access);
            REQUIRE(revive.ReviveFrom(hold.Value()));
            auto chairAgain = revive.Create<Object>(HoldNodeType, level.Value(), "Chair");
            REQUIRE(chairAgain);
            auto actorAgain = revive.Create<Object>(HoldNodeType, ObjectHandle{}, "");
            REQUIRE(actorAgain);
            auto fresh = revive.Create<Object>(HoldNodeType, level.Value(), "Table");
            REQUIRE(fresh);
            CHECK(chairAgain.Value() == made[0]);
            CHECK(actorAgain.Value() == made[1]);
            const ObjectHandle revived[] = {chairAgain.Value(), actorAgain.Value(), fresh.Value()};
            RootRef<Object> revivedRoots[3];
            REQUIRE(revive.Commit(Span<const ObjectHandle>(revived, 3),
                                  Span<RootRef<Object>>(revivedRoots, 3)));
            // 출처는 게시된 객체에서 읽는다(Rollback한 앞 되살리기가 슬롯 출처를 바꾸지 않았다).
            CHECK(origin(revived[0]) == ObjectOrigin::PrefabNode);
            CHECK(origin(revived[1]) == ObjectOrigin::PrefabNode);
            CHECK(origin(revived[2]) == ObjectOrigin::Default);
            hold.Value().Release();
        }
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

} // namespace object_slot_hold_tests_file

namespace rocks::test {

void RegisterObjectSlotHoldNegativeControl(int (*function)(uint32) noexcept) noexcept;

namespace {

void ReleaseHoldOnWorker(void* raw) noexcept {
    static_cast<ObjectSlotHold*>(raw)->Release();
}

} // namespace

// 전용 child process에서 실행한다. Fatal이 없으면 0으로 돌아가 도구 시험이 실패한다.
// 0: 살아 있는 묶음을 둔 채 Registry 소멸, 1: 다른 스레드에서 묶음 놓기.
int RunObjectSlotHoldNegativeControl(uint32 operation) noexcept {
    PrepareFatalTestProcess();
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    if (!object_slot_hold_tests_file::RegisterTypes(types)) {
        return 0;
    }

    alignas(ObjectRegistry) unsigned char storage[sizeof(ObjectRegistry)];
    auto* registry = ::new (storage) ObjectRegistry(allocator, types, {0x484f02, 1});
    auto node = object_slot_hold_tests_file::NewNode(*registry, {}, "Node");
    if (!node) {
        return 0;
    }

    const ObjectHandle handles[] = {node.Value()};
    auto hold = registry->HoldSlots(registry->OwnerAccess(), Span<const ObjectHandle>(handles, 1));
    if (!hold) {
        return 0;
    }

    if (operation == 0) {
        registry->~ObjectRegistry();
        return 0;
    }

    platform::Thread worker;
    if (worker.Start(ReleaseHoldOnWorker, &hold.Value()) != platform::ThreadStatus::Success ||
        worker.WaitForCompletion(10000) != platform::WaitResult::Signaled) {
        return 0;
    }

    return 0;
}

namespace {

struct ObjectSlotHoldNegativeRegistration {
    ObjectSlotHoldNegativeRegistration() noexcept {
        RegisterObjectSlotHoldNegativeControl(&RunObjectSlotHoldNegativeControl);
    }
};

ObjectSlotHoldNegativeRegistration objectSlotHoldNegativeRegistration;

} // namespace

} // namespace rocks::test
