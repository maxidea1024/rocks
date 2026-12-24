#include <Base/NumericLimits.h>
#include <Core/Math/RandomStream.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Meta/GeneratedType.h>
#include <Meta/TypeSchema.h>
#include <Object/PathTarget.h>
#include <Object/PropertyPath.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <World/WorldTypes.h>
#include <WorldIntegration/Actors/StaticMeshActor.generated.h>
#include <WorldIntegration/Actors/StaticMeshActor.h>
#include <WorldIntegration/Components/InstanceIdTable.h>
#include <WorldIntegration/Components/InstancedStaticMeshComponent.generated.h>
#include <WorldIntegration/Components/InstancedStaticMeshComponent.h>
#include <WorldIntegration/Components/InstancedStaticMeshInstanceData.generated.h>
#include <WorldIntegration/Components/MeshComponent.generated.h>
#include <WorldIntegration/Components/StaticMeshComponent.generated.h>
#include <WorldIntegration/WorldIntegrationTypes.h>

// 안정 인스턴스 id 시험이다(Docs/Design/EngineRuntime 43.11절 CM6a2 — 43.12절 끝 시험 1·2).
namespace instanced_static_mesh_id_tests_file {

using namespace rocks;

namespace {

Transform IdAtX(double x) noexcept {
    return Transform(Quatd::Identity(), Vec3d(x, 0.0, 0.0), Vec3d::One());
}

// 통지마다 instanceId와, 콜백 안에서 본 그 id의 번호를 적는다.
class IdRecorder final : public InstanceIndexListener {
public:
    struct Entry {
        InstanceIndexUpdate update;
        // 콜백 안 FindInstance의 답이다(StaleHandle이면 −1).
        int32 found = -1;
    };

    void OnInstanceIndicesUpdated(const InstancedStaticMeshComponent& component,
                                  Span<const InstanceIndexUpdate> updates) noexcept override {
        for (const InstanceIndexUpdate& update : updates) {
            if (size == MaxEntries) {
                break;
            }

            auto found = component.FindInstance(update.instanceId);
            entries[size] = Entry{update, found ? found.Value() : -1};
            ++size;
        }
    }

    static constexpr usize MaxEntries = 32;
    Entry entries[MaxEntries];
    usize size = 0;
};

struct IdFixture {
    IdFixture() noexcept : types(allocator), modules(types, allocator), gate(allocator) {
        const bool registered = RegisterWorldIntegrationTypes(modules).IsOk();
        WorldDesc desc;
        desc.name = "InstanceIds";
        desc.context = {0x49534944ull, 1};
        desc.timeStep = {1.0 / 60.0, 0.25, 8};
        auto created = UniquePtr<World>::TryMake(allocator, gate, types, desc);
        if (registered && created) {
            world = Move(created.Value());
        }
    }

    ~IdFixture() {
        world.Reset();
        CHECK(modules.Unregister().IsOk());
    }

    ObjectHandle Start() noexcept {
        if (!world || !world->Initialize()) {
            return {};
        }

        auto actor = world->SpawnActor<StaticMeshActor>();
        if (!actor) {
            return {};
        }

        auto added = world->AddComponent<InstancedStaticMeshComponent>(actor.Value());
        return added ? added.Value() : ObjectHandle{};
    }

    // setter를 거치지 않고 앞에 인스턴스 하나를 넣는다(저장 데이터를 읽은 것과 같다).
    Result<void> RawPrepend(InstancedStaticMeshComponent& component) noexcept {
        auto lease = types.Acquire(ObjectTypeIdOf<InstancedStaticMeshComponent>());
        if (!lease) {
            return Result<void>::Failure(lease.Error());
        }

        PropertyPathBuffer path;
        if (auto parsed = ParsePropertyPath(lease.Value(), "perInstanceSmData[0]", path); !parsed) {
            return parsed;
        }

        return PathInsertElement(world->Objects(), world->Access(),
                                 PathTarget::Raw(component, lease.Value()), path.View(), nullptr);
    }

    enum class PathEdit {
        Write,
        Insert,
        Remove
    };

    // 편집기처럼 경로로 고친다(생성 setter를 거친다).
    Result<void> EditPath(ObjectHandle component, const char* text, PathEdit kind,
                          const FieldValue* value) noexcept {
        auto lease = types.Acquire(ObjectTypeIdOf<InstancedStaticMeshComponent>());
        if (!lease) {
            return Result<void>::Failure(lease.Error());
        }

        PropertyPathBuffer path;
        if (auto parsed = ParsePropertyPath(lease.Value(), text, path); !parsed) {
            return parsed;
        }

        ObjectRegistry& objects = world->Objects();
        if (kind == PathEdit::Write) {
            return PathWrite(objects, world->Access(), component, path.View(), *value);
        }

        return kind == PathEdit::Insert
                   ? PathInsertElement(objects, world->Access(), component, path.View(), value)
                   : PathRemoveElement(objects, world->Access(), component, path.View());
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    test::NFailAllocator gate;
    UniquePtr<World> world;
};

bool SameId(PrimitiveInstanceId left, PrimitiveInstanceId right) noexcept {
    return left == right;
}

} // namespace

// 지우기 전에는 배열이 없고 slot이 번호와 같다.
TEST(InstanceIdTable_IdentityUntilFirstRemove) {
    SystemAllocator system;
    test::NFailAllocator gate(system);
    InstanceIdTable table(gate);
    // 지운 적이 없으면 할당하지 않는다.
    gate.FailOnAttempt(1);
    REQUIRE(table.TryReserveAdd(3));
    const PrimitiveInstanceId first = table.Add();
    const PrimitiveInstanceId second = table.Add();
    const PrimitiveInstanceId third = table.Add();
    CHECK(!table.HasArrays() && table.Count() == 3 && table.SlotCount() == 3);
    CHECK(first.slot == 0 && second.slot == 1 && third.slot == 2 && !first.IsNull());
    CHECK(table.Find(second) == 1);
    CHECK(table.Find(PrimitiveInstanceId{}) == InstanceIdTable::InvalidIndex);
    CHECK(table.Find(PrimitiveInstanceId{3, first.generation}) == InstanceIdTable::InvalidIndex);

    // 배열 만들기가 어디서 실패해도 바뀌지 않는다.
    uint32 failures = 0;
    for (uint64 attempt = 1; attempt < 16; ++attempt) {
        gate.FailOnAttempt(attempt);
        auto prepared = table.TryPrepareRemove();
        gate.DisableFailure();
        if (prepared) {
            break;
        }

        ++failures;
        CHECK(prepared.Error() == ErrorCode::OutOfMemory && !table.HasArrays());
        CHECK(table.Find(third) == 2);
    }

    // 앞 시도가 확보한 배열은 남으므로 배열 수(4)보다 적게 실패할 수 있다.
    CHECK(failures >= 2);
    REQUIRE(table.HasArrays());
    CHECK(table.RemoveAt(0) == first);
    CHECK(table.Find(first) == InstanceIdTable::InvalidIndex);
    CHECK(table.Find(second) == 0 && table.Find(third) == 1);
    // 빈 slot을 다시 준다. 옛 id와는 다르다.
    REQUIRE(table.TryReserveAdd(1));
    const PrimitiveInstanceId reused = table.Add();
    CHECK(reused.slot == first.slot && reused.generation != first.generation);
    CHECK(table.Find(first) == InstanceIdTable::InvalidIndex && table.Find(reused) == 2);
    CHECK(table.SlotCount() == 3);
}

TEST(InstanceIdTable_ResetInvalidatesEveryId) {
    SystemAllocator allocator;
    InstanceIdTable table(allocator);
    REQUIRE(table.TryReserveAdd(2));
    const PrimitiveInstanceId kept = table.Add();
    const PrimitiveInstanceId removed = table.Add();
    table.Reset(2);
    CHECK(table.Count() == 2 && !table.HasArrays());
    CHECK(table.Find(kept) == InstanceIdTable::InvalidIndex);
    const PrimitiveInstanceId again = table.IdAt(1);
    CHECK(again.slot == removed.slot && !SameId(again, removed));

    // 지운 slot이 받을 다음 세대와도 겹치지 않는다.
    REQUIRE(table.TryPrepareRemove());
    CHECK(table.RemoveAt(1) == again);
    REQUIRE(table.TryReserveAdd(1));
    const PrimitiveInstanceId reused = table.Add();
    table.Reset(2);
    CHECK(table.Find(reused) == InstanceIdTable::InvalidIndex);
    CHECK(table.Find(table.IdAt(1)) == 1);
}

// 세대가 끝에 닿은 slot은 다시 주지 않는다.
TEST(InstanceIdTable_RetiresExhaustedSlots) {
    SystemAllocator allocator;
    InstanceIdTable table(allocator, NumericLimits<uint32>::Max());
    REQUIRE(table.TryReserveAdd(1));
    const PrimitiveInstanceId last = table.Add();
    REQUIRE(table.TryPrepareRemove());
    CHECK(table.RemoveAtSwap(0) == last);
    REQUIRE(table.TryReserveAdd(1));
    const PrimitiveInstanceId next = table.Add();
    CHECK(next.slot == 1 && table.SlotCount() == 2);
    CHECK(table.Find(last) == InstanceIdTable::InvalidIndex && table.Find(next) == 0);
    // 비우기는 세대를 1부터 다시 센다.
    table.Reset(1);
    CHECK((table.IdAt(0) == PrimitiveInstanceId{0, 1}));
    CHECK(table.Find(next) == InstanceIdTable::InvalidIndex);
}

// 무작위로 더하고 지우며 순서대로 id만 적은 목록과 견준다.
TEST(InstanceIdTable_MatchesReferenceModel) {
    SystemAllocator allocator;
    InstanceIdTable table(allocator);
    Array<PrimitiveInstanceId> live(allocator);
    Array<PrimitiveInstanceId> dead(allocator);
    RandomStream random(test::CurrentSeed() ^ 0x1d7ab1eull);
    constexpr int32 Steps = 10000;
    constexpr int32 Largest = 96;
    usize mostLive = 0;
    for (int32 step = 0; step < Steps; ++step) {
        const bool adds =
            live.IsEmpty() || (live.Size() < Largest && random.NextUInt32Below(2) == 0);
        if (adds) {
            REQUIRE(table.TryReserveAdd(1));
            REQUIRE(live.TryPushBack(table.Add()));
        } else {
            const uint32 at = random.NextUInt32Below(static_cast<uint32>(live.Size()));
            REQUIRE(table.TryPrepareRemove());
            REQUIRE(dead.TryPushBack(live[at]));
            if (random.NextUInt32Below(2) == 0) {
                REQUIRE(table.RemoveAt(static_cast<int32>(at)) == live[at]);
                REQUIRE(live.TryRemoveAt(at));
            } else {
                REQUIRE(table.RemoveAtSwap(static_cast<int32>(at)) == live[at]);
                REQUIRE(live.TryRemoveAtSwap(at));
            }
        }

        mostLive = live.Size() > mostLive ? live.Size() : mostLive;
        REQUIRE(table.Count() == static_cast<int32>(live.Size()));
        for (usize at = 0; at < live.Size(); ++at) {
            REQUIRE(table.Find(live[at]) == static_cast<int32>(at));
            REQUIRE(table.IdAt(static_cast<int32>(at)) == live[at]);
        }
    }

    // 자리는 가장 많았을 때의 수를 넘지 않고, 지운 id는 모두 무효다.
    CHECK(table.SlotCount() == mostLive);
    for (const PrimitiveInstanceId id : dead) {
        REQUIRE(table.Find(id) == InstanceIdTable::InvalidIndex);
    }
}

TEST(InstancedStaticMesh_IdsFollowInstances) {
    IdFixture fixture;
    const ObjectHandle handle = fixture.Start();
    REQUIRE(!handle.IsNull());
    World& world = *fixture.world;
    CHECK(world.With<InstancedStaticMeshComponent>(
        handle, [&](InstancedStaticMeshComponent& ism) noexcept {
            PrimitiveInstanceId ids[6];
            for (int32 index = 0; index < 6; ++index) {
                REQUIRE(ism.AddInstance(IdAtX(index)));
                auto id = ism.GetInstanceId(index);
                REQUIRE(id);
                ids[index] = id.Value();
            }

            CHECK(ism.GetInstanceId(6).Error() == ErrorCode::InvalidArgument);
            CHECK(ism.GetInstanceId(-1).Error() == ErrorCode::InvalidArgument);
            const auto xOf = [&](PrimitiveInstanceId id) noexcept {
                auto index = ism.FindInstance(id);
                auto transform = ism.GetInstanceTransform(index ? index.Value() : -1);
                return transform ? transform.Value().translation.x : -1.0;
            };

            // 당기기와 끝 옮기기 뒤에도 남은 id는 같은 인스턴스다.
            REQUIRE(ism.RemoveInstance(1));
            ism.SetSupportRemoveAtSwap(true);
            REQUIRE(ism.RemoveInstance(0));
            CHECK(xOf(ids[2]) == 2.0 && xOf(ids[3]) == 3.0 && xOf(ids[4]) == 4.0 &&
                  xOf(ids[5]) == 5.0);
            CHECK(ism.FindInstance(ids[0]).Error() == ErrorCode::StaleHandle);
            CHECK(ism.FindInstance(ids[1]).Error() == ErrorCode::StaleHandle);
            CHECK(ism.FindInstance(PrimitiveInstanceId{}).Error() == ErrorCode::StaleHandle);
            // 새 인스턴스가 빈 자리를 받아도 옛 id는 무효다.
            REQUIRE(ism.AddInstance(IdAtX(9.0)));
            CHECK(ism.FindInstance(ids[0]).Error() == ErrorCode::StaleHandle);
            CHECK(ism.FindInstance(ids[1]).Error() == ErrorCode::StaleHandle);

            // id로 바꾸기.
            REQUIRE(ism.SetNumCustomDataFloats(2));
            REQUIRE(ism.UpdateInstanceTransformById(ids[4], IdAtX(40.0)));
            CHECK(xOf(ids[4]) == 40.0 && xOf(ids[5]) == 5.0);
            const float values[] = {1.5f, 2.5f};
            REQUIRE(ism.SetCustomDataById(ids[3], Span<const float>(values, 2)));
            REQUIRE(ism.SetCustomDataValueById(ids[3], 1, 7.0f));
            auto at = ism.FindInstance(ids[3]);
            REQUIRE(at);
            CHECK(ism.CustomDataValue(at.Value(), 0).Value() == 1.5f);
            CHECK(ism.CustomDataValue(at.Value(), 1).Value() == 7.0f);
            CHECK(ism.UpdateInstanceTransformById(ids[0], IdAtX(0.0)).Error() ==
                  ErrorCode::StaleHandle);
            CHECK(ism.SetCustomDataById(ids[0], Span<const float>(values, 2)).Error() ==
                  ErrorCode::StaleHandle);
            CHECK(ism.SetCustomDataValueById(ids[0], 0, 1.0f).Error() == ErrorCode::StaleHandle);

            // 무효나 중복이 섞이면 아무것도 지우지 않는다.
            const PrimitiveInstanceId stale[] = {ids[2], ids[0]};
            CHECK(ism.RemoveInstancesById(Span<const PrimitiveInstanceId>(stale, 2)).Error() ==
                  ErrorCode::StaleHandle);
            const PrimitiveInstanceId twice[] = {ids[2], ids[2]};
            CHECK(ism.RemoveInstancesById(Span<const PrimitiveInstanceId>(twice, 2)).Error() ==
                  ErrorCode::InvalidArgument);
            CHECK(ism.GetInstanceCount() == 5 && xOf(ids[2]) == 2.0);
            const PrimitiveInstanceId pair[] = {ids[2], ids[5]};
            REQUIRE(ism.RemoveInstancesById(Span<const PrimitiveInstanceId>(pair, 2)));
            CHECK(ism.GetInstanceCount() == 3 && xOf(ids[3]) == 3.0 && xOf(ids[4]) == 40.0);

            // 비우기는 모든 id를 무효로 만든다.
            REQUIRE(ism.ClearInstances());
            REQUIRE(ism.AddInstance(IdAtX(1.0)));
            for (const PrimitiveInstanceId id : ids) {
                CHECK(ism.FindInstance(id).Error() == ErrorCode::StaleHandle);
            }
        }));
    REQUIRE(world.Shutdown());
}

TEST(InstancedStaticMesh_NotificationsCarryIds) {
    IdFixture fixture;
    const ObjectHandle handle = fixture.Start();
    REQUIRE(!handle.IsNull());
    World& world = *fixture.world;
    IdRecorder recorder;
    using Type = InstanceIndexUpdateType;
    CHECK(world.With<InstancedStaticMeshComponent>(handle, [&](InstancedStaticMeshComponent&
                                                                   ism) noexcept {
        auto listener = ism.AddInstanceIndexListener(recorder);
        REQUIRE(listener);
        const Transform three[] = {IdAtX(0.0), IdAtX(1.0), IdAtX(2.0)};
        REQUIRE(ism.AddInstances(Span<const Transform>(three, 3)));
        REQUIRE(recorder.size == 3);
        PrimitiveInstanceId ids[3];
        for (usize at = 0; at < 3; ++at) {
            ids[at] = recorder.entries[at].update.instanceId;
            CHECK(recorder.entries[at].found == static_cast<int32>(at));
            CHECK(ism.GetInstanceId(static_cast<int32>(at)).Value() == ids[at]);
        }

        // Removed의 id는 이미 무효이고, Relocated는 옮겨진 뒤의 번호를 찾는다.
        recorder.size = 0;
        REQUIRE(ism.RemoveInstance(0));
        REQUIRE(recorder.size == 3);
        CHECK(recorder.entries[0].update.type == Type::Removed &&
              recorder.entries[0].update.instanceId == ids[0] && recorder.entries[0].found == -1);
        CHECK(recorder.entries[1].update.instanceId == ids[1] && recorder.entries[1].found == 0);
        CHECK(recorder.entries[2].update.instanceId == ids[2] && recorder.entries[2].found == 1);

        recorder.size = 0;
        REQUIRE(ism.BatchUpdateInstancesTransform(0, 2, IdAtX(5.0)));
        REQUIRE(ism.UpdateInstanceTransform(1, IdAtX(6.0)));
        REQUIRE(recorder.size == 3);
        CHECK(recorder.entries[0].update.instanceId == ids[1] &&
              recorder.entries[1].update.instanceId == ids[2] &&
              recorder.entries[2].update.instanceId == ids[2]);

        recorder.size = 0;
        ism.SetSupportRemoveAtSwap(true);
        REQUIRE(ism.RemoveInstance(0));
        REQUIRE(ism.ClearInstances());
        REQUIRE(recorder.size == 3);
        CHECK(recorder.entries[0].update.instanceId == ids[1]);
        CHECK(recorder.entries[1].update.type == Type::Relocated &&
              recorder.entries[1].update.instanceId == ids[2] && recorder.entries[1].found == 0);
        CHECK(recorder.entries[2].update.type == Type::Cleared &&
              recorder.entries[2].update.instanceId.IsNull());
        REQUIRE(ism.RemoveInstanceIndexListener(listener.Value()));
    }));
    REQUIRE(world.Shutdown());
}

// 저장 데이터처럼 setter를 거치지 않고 들어온 인스턴스도 id를 갖는다.
TEST(InstancedStaticMesh_IdsMatchRawData) {
    IdFixture fixture;
    const ObjectHandle handle = fixture.Start();
    REQUIRE(!handle.IsNull());
    World& world = *fixture.world;
    CHECK(world.With<InstancedStaticMeshComponent>(
        handle, [&](InstancedStaticMeshComponent& ism) noexcept {
            REQUIRE(ism.AddInstance(IdAtX(1.0)));
            const PrimitiveInstanceId before = ism.GetInstanceId(0).Value();
            REQUIRE(fixture.RawPrepend(ism));
            REQUIRE(ism.GetInstanceCount() == 2);
            CHECK(ism.FindInstance(before).Error() == ErrorCode::StaleHandle);
            const PrimitiveInstanceId second = ism.GetInstanceId(1).Value();
            REQUIRE(ism.AddInstance(IdAtX(3.0)));
            REQUIRE(ism.RemoveInstance(0));
            CHECK(ism.FindInstance(second).Value() == 0);
        }));
    REQUIRE(world.Shutdown());
}

// 필드를 경로로 바꾸면 전체를 다시 만든다. 인스턴스 수가 그대로여도 옛 id는 무효다.
TEST(InstancedStaticMesh_FieldEditsInvalidateIds) {
    IdFixture fixture;
    const ObjectHandle handle = fixture.Start();
    REQUIRE(!handle.IsNull());
    World& world = *fixture.world;
    CHECK(world.With<InstancedStaticMeshComponent>(
        handle, [&](InstancedStaticMeshComponent& ism) noexcept {
            const Transform three[] = {IdAtX(0.0), IdAtX(1.0), IdAtX(2.0)};
            REQUIRE(ism.AddInstances(Span<const Transform>(three, 3)));
        }));

    // edit 앞의 id 하나를 쥐고 고친 뒤, 옛 id가 무효이고 새 id가 모두 답하는지 본다.
    const auto invalidates = [&](auto&& edit, int32 countAfter) noexcept {
        PrimitiveInstanceId old;
        const bool edited = world
                                .With<InstancedStaticMeshComponent>(
                                    handle,
                                    [&](InstancedStaticMeshComponent& ism) noexcept {
                                        old = ism.GetInstanceId(1).Value();
                                    })
                                .IsOk() &&
                            edit().IsOk();
        bool good = false;
        const bool looked = world
                                .With<InstancedStaticMeshComponent>(
                                    handle,
                                    [&](InstancedStaticMeshComponent& ism) noexcept {
                                        auto stale = ism.FindInstance(old);
                                        good = !stale && stale.Error() == ErrorCode::StaleHandle &&
                                               ism.GetInstanceCount() == countAfter;
                                        for (int32 at = 0; at < ism.GetInstanceCount(); ++at) {
                                            auto now =
                                                ism.FindInstance(ism.GetInstanceId(at).Value());
                                            good = good && now && now.Value() == at;
                                        }
                                    })
                                .IsOk();
        return edited && looked && good;
    };

    FieldValue number(fixture.allocator);
    number.kind = ValueKind::Float64;
    number.float64 = 25.0;
    CHECK(invalidates(
        [&]() noexcept {
            return fixture.EditPath(handle, "perInstanceSmData[1].transform.translation.x",
                                    IdFixture::PathEdit::Write, &number);
        },
        3));
    FieldValue two(fixture.allocator);
    two.kind = ValueKind::Int32;
    two.signedInteger = 2;
    CHECK(invalidates(
        [&]() noexcept {
            return fixture.EditPath(handle, "numCustomDataFloats", IdFixture::PathEdit::Write,
                                    &two);
        },
        3));
    CHECK(invalidates(
        [&]() noexcept {
            return fixture.EditPath(handle, "perInstanceSmData[0]", IdFixture::PathEdit::Insert,
                                    nullptr);
        },
        4));
    CHECK(invalidates(
        [&]() noexcept {
            return fixture.EditPath(handle, "perInstanceSmData[2]", IdFixture::PathEdit::Remove,
                                    nullptr);
        },
        3));
    REQUIRE(world.Shutdown());
}

// 배열이 있는 테이블의 확보가 어디서 실패해도 테이블은 그대로다.
TEST(InstanceIdTable_ReserveFailureChangesNothing) {
    SystemAllocator system;
    test::NFailAllocator gate(system);
    InstanceIdTable table(gate);
    REQUIRE(table.TryReserveAdd(4));
    for (int32 index = 0; index < 4; ++index) {
        (void)table.Add();
    }

    REQUIRE(table.TryPrepareRemove());
    (void)table.RemoveAt(1);
    const PrimitiveInstanceId kept = table.IdAt(2);
    uint32 failures = 0;
    for (uint64 attempt = 1; attempt < 16; ++attempt) {
        gate.FailOnAttempt(attempt);
        auto reserved = table.TryReserveAdd(1000);
        gate.DisableFailure();
        if (reserved) {
            break;
        }

        ++failures;
        CHECK(reserved.Error() == ErrorCode::OutOfMemory);
        CHECK(table.Count() == 3 && table.SlotCount() == 4 && table.Find(kept) == 2);
    }

    CHECK(failures >= 2);
    CHECK(table.Add().slot == 1 && table.Find(kept) == 2);
}

// 확보가 실패한 지우기와 더하기는 id를 바꾸지 않는다.
TEST(InstancedStaticMesh_IdsSurviveAllocationFailure) {
    IdFixture fixture;
    const ObjectHandle handle = fixture.Start();
    REQUIRE(!handle.IsNull());
    World& world = *fixture.world;
    CHECK(world.With<InstancedStaticMeshComponent>(
        handle, [&](InstancedStaticMeshComponent& ism) noexcept {
            const Transform three[] = {IdAtX(0.0), IdAtX(1.0), IdAtX(2.0)};
            REQUIRE(ism.AddInstances(Span<const Transform>(three, 3)));
            const PrimitiveInstanceId kept = ism.GetInstanceId(2).Value();
            uint32 failures = 0;
            for (uint64 attempt = 1; attempt < 32; ++attempt) {
                fixture.gate.FailOnAttempt(attempt);
                auto removed = ism.RemoveInstance(0);
                fixture.gate.DisableFailure();
                if (removed) {
                    break;
                }

                ++failures;
                CHECK(removed.Error() == ErrorCode::OutOfMemory);
                CHECK(ism.GetInstanceCount() == 3 && ism.FindInstance(kept).Value() == 2);
            }

            CHECK(failures >= 2);
            REQUIRE(ism.GetInstanceCount() == 2);
            CHECK(ism.FindInstance(kept).Value() == 1);
            // 남은 용량을 넘게 더해야 확보가 할당한다.
            constexpr usize Many = 300;
            Array<Transform> many(fixture.allocator);
            REQUIRE(many.TryResize(Many));
            failures = 0;
            for (uint64 attempt = 1; attempt < 32; ++attempt) {
                fixture.gate.FailOnAttempt(attempt);
                auto added = ism.AddInstances(many.View());
                fixture.gate.DisableFailure();
                if (added) {
                    break;
                }

                ++failures;
                CHECK(ism.GetInstanceCount() == 2 && ism.FindInstance(kept).Value() == 1);
            }

            CHECK(failures >= 2);
            CHECK(ism.GetInstanceCount() == static_cast<int32>(Many) + 2 &&
                  ism.FindInstance(kept).Value() == 1);
        }));
    REQUIRE(world.Shutdown());
}

} // namespace instanced_static_mesh_id_tests_file
