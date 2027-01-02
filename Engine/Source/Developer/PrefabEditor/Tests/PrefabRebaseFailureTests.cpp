#include <Base/InitializerList.h>
#include <PrefabEditor/PrefabRebase.h>
#include "PrefabLayeredTestScene.h"

// 전파가 중간에 실패해도 옛 객체가 handle 표에서 빠지지 않는지 보는 시험이다(Docs/Design/Prefab/
// 40-Pf10cPropagation.ko.md). 표에서 빠진 죽은 handle은 undo 기록과 선택에 그대로 남는다.
namespace rocks::prefab_placement_test::rebase_failure_file {

using namespace layered_test;

namespace {

constexpr uint64 FailureSalt = 63;
// 실패 자리를 더 늘려도 끝나지 않으면 멈추는 한도다.
constexpr uint32 AttemptLimit = 4000;
// 시도마다 저장하는 값의 시작이다. 처음 값과 같으면 바뀐 것이 없어 전파하지 않는다.
constexpr int32 FirstSetting = SubobjectActor::DefaultPartSetting + 1;

// 켠 뒤 skip번의 할당은 넘기고 그다음을 실패시키는 allocator다. lasting이면 끌 때까지 모두
// 실패시킨다.
class CountdownAllocator final : public Allocator {
public:
    explicit CountdownAllocator(Allocator& inner) noexcept : inner_(inner) {
    }

    Result<void*> Allocate(usize bytes, usize alignment, uint32 tag = 0) noexcept override {
        if (armed_) {
            if (skip_ == 0) {
                fired_ = true;
                armed_ = lasting_;
                return Result<void*>::Failure(ErrorCode::OutOfMemory);
            }

            --skip_;
        }

        return inner_.Allocate(bytes, alignment, tag);
    }

    Result<void> Deallocate(void* address) noexcept override {
        return inner_.Deallocate(address);
    }

    void Arm(uint32 skip, bool lasting) noexcept {
        skip_ = skip;
        lasting_ = lasting;
        fired_ = false;
        armed_ = true;
    }

    void Disarm() noexcept {
        armed_ = false;
    }

    bool HasFired() const noexcept {
        return fired_;
    }

private:
    Allocator& inner_;
    uint32 skip_ = 0;
    bool armed_ = false;
    bool lasting_ = false;
    bool fired_ = false;
};

// 인스턴스의 Actor와 그 안의 객체 전부다.
bool ListObjects(EditorSide& side, PrefabInstanceId id, Array<ObjectHandle>& out) noexcept {
    const PrefabInstanceRecord* record = side.prefabs->FindInstance(id);
    if (record == nullptr) {
        return false;
    }

    World& world = *side.world;
    for (const ObjectHandle actor : record->actors) {
        if (!out.TryPushBack(actor) ||
            !world.Objects().CollectInners(world.Access(), actor, InnerOrder::DepthFirst, out)) {
            return false;
        }
    }

    return !out.IsEmpty();
}

bool IsAlive(World& world, ObjectHandle object) noexcept {
    auto state = world.Objects().InspectLifecycle(world.Access(), object);
    return state && state.Value() == ObjectLifecycle::Alive;
}

// 옛 객체가 표에 꼭 한 번 나오는지, 짝의 새 객체가 살아 있는지다.
bool IsAccounted(World& world, Span<const ObjectHandle> old,
                 const PrefabRebaseResult& result) noexcept {
    for (const ObjectHandle object : old) {
        usize seen = 0;
        for (const ObjectReplacement& entry : result.replaced) {
            seen += entry.from == object ? 1 : 0;
        }

        for (const ObjectHandle ended : result.ended) {
            seen += ended == object ? 1 : 0;
        }

        if (seen != 1) {
            return false;
        }
    }

    for (const ObjectReplacement& entry : result.replaced) {
        if (!IsAlive(world, entry.to)) {
            return false;
        }
    }

    return result.replaced.Size() + result.ended.Size() == old.Size();
}

// 할당 자리마다 한 번씩 실패시키며 전파한다. lasting이면 그 뒤의 할당도 모두 실패해 되돌리지
// 못한다. 잃은 횟수를 돌려준다.
uint32 SweepFailures(const char* name, bool lasting) noexcept {
    PlacementScene scene(name);
    CHECK(scene.ready);
    CountdownAllocator allocator(scene.env.allocator);
    EditorSide side(scene);
    side.prefabAllocator = &allocator;
    if (!scene.ready || !side.Start(FailureSalt) || !side.Open()) {
        CHECK(false);
        return 0;
    }

    World& world = *side.world;
    auto placed = side.Place(FirstInstance, At(FirstX, 0.0, 0.0));
    CHECK(placed);
    PrefabInstanceId id = placed ? placed.Value() : PrefabInstanceId{};
    PrefabRebaseOptions options;
    options.respawnOnly = true;
    options.replaced = true;
    uint32 lost = 0;
    for (uint32 attempt = 0; attempt < AttemptLimit; ++attempt) {
        Array<ObjectHandle> old(scene.env.allocator);
        if (!ListObjects(side, id, old) ||
            !SetPartSetting(*scene.author, scene.authored,
                            FirstSetting + static_cast<int32>(attempt)) ||
            !scene.SaveAuthored()) {
            CHECK(false);
            return lost;
        }

        PrefabRebaseResult result(allocator);
        allocator.Arm(attempt, lasting);
        auto rebased = RebasePrefabInstance(*side.sync, {}, id, options, result);
        allocator.Disarm();
        CHECK(rebased || rebased.Error() == ErrorCode::OutOfMemory);
        const bool untouched = result.current == id;
        const bool accounted = untouched ? result.replaced.IsEmpty() && result.ended.IsEmpty()
                                         : IsAccounted(world, old.View(), result);
        CHECK(accounted);
        if (!accounted) {
            return lost;
        }

        for (const ObjectHandle object : old) {
            CHECK(IsAlive(world, object) == untouched);
        }

        if (!allocator.HasFired()) {
            CHECK(rebased && result.rebased);
            return lost;
        }

        id = result.current;
        if (id.IsValid()) {
            continue;
        }

        // 잃은 인스턴스는 보관되고, 메모리가 돌아오면 다시 펼쳐진다.
        ++lost;
        CHECK(result.replaced.IsEmpty());
        CHECK(result.key != Guid{} && result.level == side.level);
        CHECK(side.placements->FailedCount(side.level) == 1);
        auto retried = RetryFailedPrefabPlacements(*side.placements, side.level);
        CHECK(retried && retried.Value() == 0);
        id = side.prefabs->FindInstanceByGuid(FirstInstance);
        if (!id.IsValid()) {
            CHECK(false);
            return lost;
        }
    }

    CHECK(false);
    return lost;
}

// 첫 인스턴스에 더한 Actor를 sync에 알린다.
struct AddedActorFill {
    static Result<void> Fill(PrefabInstanceId, const PrefabInstanceRecord& record,
                             PrefabPlacementCaptureInput& input, void* user) noexcept {
        const auto* self = static_cast<const AddedActorFill*>(user);
        if (record.instanceGuid == FirstInstance) {
            input.addedRoots = Span<const ObjectHandle>(&self->actor, 1);
        }

        return Result<void>::Success();
    }

    ObjectHandle actor;
};

} // namespace

// 할당 하나가 실패하면 그대로 두거나 되돌린다. 어느 쪽이든 인스턴스를 잃지 않는다.
TEST(PrefabRebase_AnyFailedAllocationKeepsTheInstance) {
    CHECK(SweepFailures("prefab-rebase-one-failure", false) == 0);
}

// 메모리가 돌아오지 않아 되돌리지도 못하면 인스턴스를 잃는다. 옛 객체는 모두 ended에 들고, 배치는
// 보관되어 다시 펼칠 수 있다.
TEST(PrefabRebase_LostInstanceReportsEveryObject) {
    CHECK(SweepFailures("prefab-rebase-lost", true) > 0);
}

// 인스턴스에 더한 Actor도 부수고 다시 만들므로 짝을 준다.
TEST(PrefabRebase_ReportsAddedActors) {
    PlacementScene scene("prefab-rebase-added");
    REQUIRE(scene.ready);
    EditorSide side(scene);
    REQUIRE(side.Start(FailureSalt) && side.Open());
    auto placed = side.Place(FirstInstance, At(FirstX, 0.0, 0.0));
    REQUIRE(placed);
    World& world = *side.world;
    SpawnParams params;
    params.level = side.level;
    auto added = world.SpawnActor<SaveActor>(params);
    REQUIRE(added);
    AddedActorFill fill{added.Value()};
    side.sync.Reset();
    auto synced = PrefabPlacementSync::Create(scene.env.allocator, *side.placements,
                                              PrefabPlacementInputs{&AddedActorFill::Fill, &fill});
    REQUIRE(synced);
    side.sync = Move(synced.Value());

    Array<ObjectHandle> old(scene.env.allocator);
    REQUIRE(ListObjects(side, placed.Value(), old));
    const usize instanceObjects = old.Size();
    REQUIRE(old.TryPushBack(added.Value()));
    REQUIRE(
        world.Objects().CollectInners(world.Access(), added.Value(), InnerOrder::DepthFirst, old));
    REQUIRE(instanceObjects < old.Size());

    REQUIRE(SetPartSetting(*scene.author, scene.authored, 1) && scene.SaveAuthored());
    PrefabRebaseOptions options;
    options.respawnOnly = true;
    options.replaced = true;
    PrefabRebaseResult result(scene.env.allocator);
    REQUIRE(RebasePrefabInstance(*side.sync, {}, placed.Value(), options, result));
    REQUIRE(result.rebased && !result.inPlace);
    CHECK(IsAccounted(world, old.View(), result));
    CHECK(!IsAlive(world, added.Value()));
    bool paired = false;
    for (const ObjectReplacement& entry : result.replaced) {
        paired = paired || entry.from == added.Value();
    }

    CHECK(paired);
}

} // namespace rocks::prefab_placement_test::rebase_failure_file
