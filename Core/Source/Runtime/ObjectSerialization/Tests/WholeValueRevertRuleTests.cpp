#include <ReflectionTestFixtures/AssignFixture.generated.h>
#include <ReflectionTestFixtures/BytesFixture.generated.h>
#include <ReflectionTestFixtures/ClassDefaultsFixture.generated.h>
#include <ReflectionTestFixtures/StructFixture.generated.h>
#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Base/NumericLimits.h>
#include <Core/Memory/SystemAllocator.h>
#include <Object/FieldNotifications.h>
#include <Serialization/Record.h>
#include <TestSupport/NFailAllocator.h>
#include "WholeValueTestSupport.h"

// 값 통째 되돌리기의 규칙 시험이다(Docs/Design/WholeValueRevert.ko.md 4절): 원자성, 상자 자리와
// 통지, 계획 다시 쓰기, 거부, 옛 버전 원소, 큰 배열. 값 종류별 결과는 WholeValueRevertTests.cpp다.
using namespace rocks;
namespace whole_value_revert_rule_tests_file {

using namespace test::whole_value;
using reflection_fixture::AssignHolder;
using reflection_fixture::AssignTarget;
using reflection_fixture::BytesHolder;
using reflection_fixture::DefaultsRevert;
using reflection_fixture::StructLeaf;

namespace {

// 원소마다 필드 셋을 저장하므로 그래프의 기본 필드 수 한도(ObjectGraphLimits::maxTotalFields)를
// 넘는 원소 수다.
constexpr int32 LargeCount = 350000;
static_assert(uint32{LargeCount} * 3 > ObjectGraphLimits{}.maxTotalFields);

// object의 필드 하나의 통지 수를 센다(소멸하면 구독을 푼다).
struct FieldCount {
    FieldCount(ObjectRegistry& objects, ObjectHandle object, Guid field) noexcept
        : objects_(objects) {
        auto subscribed = objects.TrySubscribe(
            objects.OwnerAccess(), object, NotifyTarget{field},
            FieldChangeDelegate::CreateLambda([this](ObjectHandle, Guid) noexcept { ++count; }));
        CHECK(subscribed);
        if (subscribed) {
            handle_ = subscribed.Value();
        }
    }

    ~FieldCount() {
        (void)objects_.Unsubscribe(objects_.OwnerAccess(), handle_);
    }

    FieldCount(const FieldCount&) = delete;
    FieldCount& operator=(const FieldCount&) = delete;

    uint32 count = 0;

private:
    ObjectRegistry& objects_;
    FieldNotifyHandle handle_;
};

// bytes에서 struct type의 Record를 모두 찾아 header의 schema 버전을 version으로 바꾼다(Record
// header: magic 8, 형식 버전 4, 형식 ID 16, 버전 4 — 정수는 little-endian). 바꾼 수를 돌려준다.
uint32 PatchRecordVersions(Array<uint8>& bytes, TypeId type, uint32 version) noexcept {
    constexpr usize SchemaBytes = 16;
    uint8 schema[SchemaBytes];
    for (usize index = 0; index < sizeof(uint64); ++index) {
        schema[index] = static_cast<uint8>(type.high >> (index * 8));
        schema[sizeof(uint64) + index] = static_cast<uint8>(type.low >> (index * 8));
    }

    uint32 patched = 0;
    for (usize at = 0; at + SchemaBytes + sizeof(uint32) <= bytes.Size(); ++at) {
        if (test::graph::SameBytes(bytes.View().Slice(at, SchemaBytes),
                                   Span<const uint8>(schema, SchemaBytes))) {
            test::graph::PatchU32(bytes, at + SchemaBytes, version);
            ++patched;
        }
    }

    return patched;
}

Array<uint8> CopyBytes(Allocator& allocator, Span<const uint8> bytes) noexcept {
    Array<uint8> copied(allocator);
    CHECK(copied.TryAppend(bytes));
    return copied;
}

} // namespace

// 적용 중 할당이 어디서 실패하든 값이 그대로다: struct 배열, InstancedStruct, 정적 배열, 지금
// unset인 Optional<struct>(반쯤 채운 값이 남지 않는다), 검증 hook struct. 마지막 시도는 성공한다.
TEST(ClassDefaultsRevert_WholeValueIsAtomic) {
    SystemAllocator allocator;
    test::NFailAllocator failing(allocator);
    WholeWorld world(allocator, failing, 1);
    {
        auto source = world.New<WholeHolder>();
        auto target = world.New<WholeHolder>();
        ObjectHandle handle = target.Handle();
        FillHolder(world, source.Handle(), 2, 10);
        const SavedObject baseline(allocator, world.objects, source.Handle());
        for (const StringView text :
             {StringView("items"), StringView("payload"), StringView("corners"),
              StringView("maybe"), StringView("checked")}) {
            FillHolder(world, handle, 1, 70);
            EditNative<WholeHolder>(world.objects, handle,
                                    [](WholeHolder& value) noexcept { value.maybe.Reset(); });
            const SavedObject before(allocator, world.objects, handle);
            const PropertyPathBuffer path = world.types.Path(TypeIdOf<WholeHolder>(), text);
            RevertPlan plan(failing);
            REQUIRE(PlanTo(failing, world.objects, handle, baseline, path, plan));
            uint32 failures = 0;
            for (uint64 attempt = 1;; ++attempt) {
                failing.FailOnAttempt(attempt);
                const auto applied = ApplyRevert(world.objects, world.objects.OwnerAccess(), plan);
                const bool exhausted = failing.Attempts() < attempt;
                failing.DisableFailure();
                if (exhausted) {
                    CHECK(applied);
                    break;
                }

                REQUIRE(!applied);
                CHECK(applied.Error() == ErrorCode::OutOfMemory);
                const SavedObject after(allocator, world.objects, handle);
                CHECK(test::graph::SameBytes(after.Record(), before.Record()));
                ++failures;
            }

            CHECK(failures > 0);
            const SavedObject after(allocator, world.objects, handle);
            CHECK(test::graph::SameBytes(after.Unit(path).payload, baseline.Unit(path).payload));
        }

        source.Reset();
        target.Reset();
        CHECK(world.objects.Shutdown(world.objects.OwnerAccess()));
    }
}

// 계획할 때의 할당 실패는 모두 OutOfMemory이고 계획은 비어 있다.
TEST(ClassDefaultsRevert_WholeValuePlanAllocationFailures) {
    SystemAllocator allocator;
    WholeWorld world(allocator, 2);
    {
        auto source = world.New<WholeHolder>();
        auto target = world.New<WholeHolder>();
        ObjectHandle handle = target.Handle();
        FillHolder(world, source.Handle(), 2, 10);
        const SavedObject baseline(allocator, world.objects, source.Handle());
        const PropertyPathBuffer path = world.types.Path(TypeIdOf<WholeHolder>(), "items");
        uint32 failures = 0;
        for (uint64 attempt = 1;; ++attempt) {
            test::NFailAllocator failing(allocator);
            failing.FailOnAttempt(attempt);
            RevertPlan plan(failing);
            const auto planned = PlanTo(failing, world.objects, handle, baseline, path, plan);
            const bool exhausted = failing.Attempts() < attempt;
            failing.DisableFailure();
            if (exhausted) {
                CHECK(planned);
                break;
            }

            CHECK(!planned && planned.Error() == ErrorCode::OutOfMemory);
            CHECK(plan.operations.IsEmpty());
            ++failures;
        }

        CHECK(failures > 0);
        source.Reset();
        target.Reset();
        CHECK(world.objects.Shutdown(world.objects.OwnerAccess()));
    }
}

// 검증 hook은 되돌린 값이 든 가장 바깥 hook struct를 다 쓴 뒤 한 번 본다. 배열만 되돌려 지금
// 상한을 넘으면 거부하고 값이 그대로다. struct 통째면 상한도 함께 되돌아가므로 된다.
TEST(ClassDefaultsRevert_WholeValueHookRejects) {
    SystemAllocator allocator;
    WholeWorld world(allocator, 3);
    {
        constexpr int32 Many = 4;
        auto source = world.New<WholeHolder>();
        auto target = world.New<WholeHolder>();
        const ObjectHandle handle = target.Handle();
        EditNative<WholeHolder>(world.objects, source.Handle(), [&](WholeHolder& value) noexcept {
            value.checked.limit = Many;
            for (int32 index = 0; index < Many; ++index) {
                REQUIRE(value.checked.points.TryPushBack(MakePoint(index)));
            }
        });
        FillHolder(world, handle, 1, 70);
        const SavedObject baseline(allocator, world.objects, source.Handle());
        const SavedObject before(allocator, world.objects, handle);
        PropertyPathFailure failure;
        const auto rejected =
            RevertPath(allocator, world.objects, handle, baseline,
                       world.types.Path(TypeIdOf<WholeHolder>(), "checked.points"), &failure);
        CHECK(!rejected && rejected.Error() == ErrorCode::InvalidArgument);
        CHECK(failure.reason == PropertyPathError::StructValidation);
        const SavedObject after(allocator, world.objects, handle);
        CHECK(test::graph::SameBytes(after.Record(), before.Record()));

        CHECK(RevertPath(allocator, world.objects, handle, baseline,
                         world.types.Path(TypeIdOf<WholeHolder>(), "checked")));
        EditNative<WholeHolder>(world.objects, handle, [&](WholeHolder& value) noexcept {
            CHECK(value.checked.limit == Many);
            CHECK(value.checked.points.Size() == static_cast<usize>(Many));
        });
        source.Reset();
        target.Reset();
        CHECK(world.objects.Shutdown(world.objects.OwnerAccess()));
    }
}

// setter 필드와 getter 필드의 struct 배열이다: setter를 한 번 부르고 통지도 한 번이다. getter 필드
// (spots)는 getter가 내는 값(shown)을 저장하고, 되돌리면 그 값을 메모리에 쓴다.
TEST(ClassDefaultsRevert_WholeValueBoxed) {
    SystemAllocator allocator;
    WholeWorld world(allocator, 4);
    {
        const TypeId type = TypeIdOf<WholeWidget>();
        auto source = world.New<WholeWidget>();
        auto target = world.New<WholeWidget>();
        const ObjectHandle handle = target.Handle();
        const auto fill = [&](ObjectHandle owner, int32 count, int32 seed) noexcept {
            EditNative<WholeWidget>(world.objects, owner, [&](WholeWidget& value) noexcept {
                for (int32 index = 0; index < count; ++index) {
                    REQUIRE(value.points.TryPushBack(MakePoint(seed + index)));
                    REQUIRE(value.spots.TryPushBack(MakePoint(seed + index)));
                }
            });
        };
        fill(source.Handle(), 3, 10);
        fill(handle, 1, 70);
        EditNative<WholeWidget>(world.objects, source.Handle(), [](WholeWidget& value) noexcept {
            REQUIRE(value.shown.TryPushBack(MakePoint(20)));
            REQUIRE(value.shown.TryPushBack(MakePoint(21)));
        });
        const SavedObject baseline(allocator, world.objects, source.Handle());
        const PropertyPathBuffer points = world.types.Path(type, "points");
        const PropertyPathBuffer spots = world.types.Path(type, "spots");
        {
            FieldCount notices(world.objects, handle, points.steps[0].fieldId);
            REQUIRE(RevertPath(allocator, world.objects, handle, baseline, points));
            CHECK(notices.count == 1);
        }

        {
            FieldCount notices(world.objects, handle, spots.steps[0].fieldId);
            REQUIRE(RevertPath(allocator, world.objects, handle, baseline, spots));
            CHECK(notices.count == 1);
        }

        EditNative<WholeWidget>(world.objects, handle, [](WholeWidget& value) noexcept {
            CHECK(value.applies == 1);
            REQUIRE(value.points.Size() == 3);
            CHECK(value.points[0].x == 10 && value.points[2].x == 12);
            CHECK(value.shown.IsEmpty());
            REQUIRE(value.spots.Size() == 2);
            CHECK(value.spots[0].x == 20 && value.spots[1].x == 21);
        });
        source.Reset();
        target.Reset();
        CHECK(world.objects.Shutdown(world.objects.OwnerAccess()));
    }
}

// 계획 하나를 객체 둘에, 그리고 두 번 쓴다(InstancedStruct·Name·weak 참조 포함). 계획 뒤 파괴된
// weak 대상은 null이 된다.
TEST(ClassDefaultsRevert_WholeValuePlanIsReusable) {
    SystemAllocator allocator;
    WholeWorld world(allocator, 5);
    {
        auto source = world.New<WholeHolder>();
        auto first = world.New<WholeHolder>();
        auto second = world.New<WholeHolder>();
        auto pointee = world.New<WholeHolder>();
        ObjectHandle reference = pointee.Handle();
        FillHolder(world, source.Handle(), 2, 10);
        FillHolder(world, first.Handle(), 1, 70);
        const SavedObject baseline(allocator, world.objects, source.Handle());
        const ObjectAccessContext access = world.objects.OwnerAccess();
        const auto expect = [&](ObjectHandle handle, ObjectHandle referenced) noexcept {
            EditNative<WholeHolder>(world.objects, handle, [&](WholeHolder& value) noexcept {
                REQUIRE(value.items.Size() == 2 && value.targets.Size() == 2);
                CHECK(value.items[0].tag == world.Tag("Even"));
                CHECK(value.items[1].tag == world.Tag("Odd"));
                REQUIRE(value.payloads.Size() == 4 && !value.payloads[0].IsEmpty());
                CHECK(value.payloads[0].Get<WholePoint>()->x == 10 && value.payloads[1].IsEmpty());
                for (usize index = 0; index < 2; ++index) {
                    CHECK(value.items[index].target.Handle() == referenced);
                    CHECK(value.targets[index].Handle() == referenced);
                }
            });
        };
        const auto apply = [&](ObjectHandle handle, const RevertPlan(&plans)[3]) noexcept {
            for (const RevertPlan& plan : plans) {
                CHECK(ApplyRevert(world.objects, access, handle, plan));
            }
        };
        RevertPlan plans[] = {RevertPlan(allocator), RevertPlan(allocator), RevertPlan(allocator)};
        const StringView paths[] = {"items", "payloads", "targets"};
        for (usize index = 0; index < 3; ++index) {
            REQUIRE(PlanTo(allocator, world.objects, reference, baseline,
                           world.types.Path(TypeIdOf<WholeHolder>(), paths[index]), plans[index]));
        }

        apply(first.Handle(), plans);
        expect(first.Handle(), reference);
        apply(second.Handle(), plans);
        expect(second.Handle(), reference);
        apply(first.Handle(), plans);
        expect(first.Handle(), reference);

        REQUIRE(world.objects.RequestDestroy(access, reference));
        apply(first.Handle(), plans);
        expect(first.Handle(), ObjectHandle{});
        source.Reset();
        first.Reset();
        second.Reset();
        pointee.Reset();
        CHECK(world.objects.Shutdown(access));
    }
}

// 계획이 거부하고 아무것도 쓰지 않는 것들이다: ReadOnly 배열, 등록되지 않은 형식을 담은
// InstancedStruct, 바깥·안쪽 배열의 MaxElements 초과, 잘린 payload, resolver 없는 참조 번호.
TEST(ClassDefaultsRevert_WholeValueRejections) {
    SystemAllocator allocator;
    WholeWorld world(allocator, 6);
    {
        const TypeId type = TypeIdOf<WholeHolder>();
        auto source = world.New<WholeHolder>();
        auto target = world.New<WholeHolder>();
        ObjectHandle handle = target.Handle();
        FillHolder(world, source.Handle(), 1, 10);
        EditNative<WholeHolder>(world.objects, source.Handle(), [&](WholeHolder& value) noexcept {
            REQUIRE(value.locked.TryPushBack(MakePoint(1)));
            // 형식이 같고 상한이 없는 배열이다. few의 상한(2)보다 많다.
            value.seeded.Clear();
            for (int32 index = 0; index < 3; ++index) {
                REQUIRE(value.seeded.TryPushBack(MakePoint(index)));
            }
        });
        FillHolder(world, handle, 1, 70);
        const SavedObject before(allocator, world.objects, handle);

        const SavedObject baseline(allocator, world.objects, source.Handle());
        const auto refused = [&](StringView text, uint32 wire, Span<const uint8> payload,
                                 RevertReferenceResolver resolve, ErrorCode expected) noexcept {
            RevertPlan plan(allocator);
            const auto planned =
                PlanRevertTo(world.objects, world.objects.OwnerAccess(), handle,
                             world.types.Path(type, text).View(),
                             RevertBaseline{wire, payload, resolve, &handle}, allocator, plan);
            CHECK(plan.operations.IsEmpty());
            CHECK(!planned && planned.Error() == expected);
        };
        const auto path = [&](StringView text) noexcept { return world.types.Path(type, text); };

        const RecordUnit locked = baseline.Unit(path("locked"));
        refused("locked", locked.wireType, locked.payload, nullptr, ErrorCode::Unsupported);

        const RecordUnit payload = baseline.Unit(path("payload"));
        Array<uint8> unknown = CopyBytes(allocator, payload.payload);
        // 담긴 struct의 형식 ID 첫 byte(header 위치 12)를 바꾼다.
        constexpr usize SchemaOffset = 12;
        REQUIRE(unknown.Size() > SchemaOffset);
        unknown[SchemaOffset] = static_cast<uint8>(unknown[SchemaOffset] ^ 0xff);
        refused("payload", payload.wireType, unknown.View(), nullptr, ErrorCode::Unsupported);

        // 저장은 상한을 넘은 값을 쓰지 않으므로 상한이 없는 배열의 저장 값을 빌린다. 안쪽 배열은
        // InstancedStruct에 담긴 WholeLimited의 Record다.
        const RecordUnit many = baseline.Unit(path("seeded"));
        refused("few", many.wireType, many.payload, nullptr, ErrorCode::CapacityExceeded);
        RecordBuilder limited(allocator, TypeIdOf<WholeLimited>(), 1);
        REQUIRE(limited.AddField(world.types.Path(TypeIdOf<WholeLimited>(), "few").steps[0].fieldId,
                                 many.wireType, many.payload));
        auto inner = limited.Build();
        REQUIRE(inner);
        refused("payload", payload.wireType, inner.Value().View(), nullptr,
                ErrorCode::CapacityExceeded);

        const RecordUnit items = baseline.Unit(path("items"));
        refused("items", items.wireType, items.payload, nullptr, ErrorCode::InvalidArgument);
        for (const usize cut : {usize{1}, items.payload.Size() / 2}) {
            refused("items", items.wireType, items.payload.Slice(0, items.payload.Size() - cut),
                    &ResolveFirst, ErrorCode::CorruptData);
        }

        refused("items", payload.wireType, payload.payload, nullptr, ErrorCode::TypeMismatch);

        const SavedObject after(allocator, world.objects, handle);
        CHECK(test::graph::SameBytes(after.Record(), before.Record()));
        source.Reset();
        target.Reset();
        CHECK(world.objects.Shutdown(world.objects.OwnerAccess()));
    }
}

// 바이트 배열도 지금 필드의 상한을 지킨다: 필드 자신과 InstancedStruct에 담긴 struct의 멤버다.
// 상한이 더 큰 필드의 저장 값을 빌려, 저장한 뒤 상한을 낮춘 필드를 흉내 낸다.
TEST(ClassDefaultsRevert_WholeValueByteArrayLimit) {
    SystemAllocator allocator;
    WholeWorld world(allocator, 11);
    {
        constexpr uint8 Bytes[] = {1, 2, 3, 4, 5, 6, 7, 8, 9};
        auto source = world.New<BytesHolder>();
        auto target = world.New<BytesHolder>();
        auto holder = world.New<WholeHolder>();
        const TypeId type = TypeIdOf<BytesHolder>();
        const ObjectAccessContext access = world.objects.OwnerAccess();
        const PropertyPathBuffer small = world.types.Path(type, "small");
        // payload(상한 없음과 같다)에 count byte를 넣고 그 저장 값을 small(상한 8)의 기준으로 쓴다.
        const auto plan = [&](usize count, RevertPlan& out) noexcept {
            EditNative<BytesHolder>(
                world.objects, source.Handle(), [&](BytesHolder& value) noexcept {
                    value.payload.Clear();
                    REQUIRE(value.payload.TryAppend(Span<const uint8>(Bytes, count)));
                });
            const SavedObject saved(allocator, world.objects, source.Handle());
            const RecordUnit unit = saved.Unit(world.types.Path(type, "payload"));
            return PlanRevertTo(world.objects, access, target.Handle(), small.View(),
                                RevertBaseline{unit.wireType, unit.payload}, allocator, out);
        };
        RevertPlan refused(allocator);
        const auto over = plan(sizeof(Bytes), refused);
        CHECK(!over && over.Error() == ErrorCode::CapacityExceeded);
        CHECK(refused.operations.IsEmpty());
        RevertPlan fits(allocator);
        REQUIRE(plan(sizeof(Bytes) - 1, fits));
        REQUIRE(ApplyRevert(world.objects, access, fits));
        EditNative<BytesHolder>(world.objects, target.Handle(), [&](BytesHolder& value) noexcept {
            CHECK(test::graph::SameBytes(value.small.View(),
                                         Span<const uint8>(Bytes, sizeof(Bytes) - 1)));
        });

        // 안쪽: WholeLimited::bytes(상한 2)에 8 byte를 담은 Record다.
        const SavedObject saved(allocator, world.objects, source.Handle());
        const RecordUnit eight = saved.Unit(world.types.Path(type, "payload"));
        RecordBuilder limited(allocator, TypeIdOf<WholeLimited>(), 1);
        REQUIRE(
            limited.AddField(world.types.Path(TypeIdOf<WholeLimited>(), "bytes").steps[0].fieldId,
                             eight.wireType, eight.payload));
        auto inner = limited.Build();
        REQUIRE(inner);
        FillHolder(world, holder.Handle(), 1, 10);
        const SavedObject held(allocator, world.objects, holder.Handle());
        const PropertyPathBuffer payload = world.types.Path(TypeIdOf<WholeHolder>(), "payload");
        RevertPlan nested(allocator);
        const auto deep = PlanRevertTo(
            world.objects, access, holder.Handle(), payload.View(),
            RevertBaseline{held.Unit(payload).wireType, inner.Value().View()}, allocator, nested);
        CHECK(!deep && deep.Error() == ErrorCode::CapacityExceeded);
        CHECK(nested.operations.IsEmpty());
        source.Reset();
        target.Reset();
        holder.Reset();
        CHECK(world.objects.Shutdown(access));
    }
}

// 강한 참조를 담은 struct의 배열 멤버는 되돌린다(배열 자리만 상자에 담으므로 강한 참조가 막지
// 않는다).
TEST(ClassDefaultsRevert_WholeValueBesideStrongReference) {
    SystemAllocator allocator;
    WholeWorld world(allocator, 7);
    {
        auto source = world.New<DefaultsRevert>();
        auto target = world.New<DefaultsRevert>();
        auto pointee = world.New<DefaultsRevert>();
        const ObjectHandle handle = target.Handle();
        EditNative<DefaultsRevert>(world.objects, source.Handle(),
                                   [](DefaultsRevert& value) noexcept {
                                       REQUIRE(value.bag.items.TryPushBack(4));
                                       REQUIRE(value.bag.items.TryPushBack(5));
                                   });
        EditNative<DefaultsRevert>(world.objects, handle, [&](DefaultsRevert& value) noexcept {
            REQUIRE(world.objects.SetReference(world.objects.OwnerAccess(), handle,
                                               value.bag.anchor, pointee.Handle()));
        });
        const SavedObject baseline(allocator, world.objects, source.Handle());
        CHECK(RevertPath(allocator, world.objects, handle, baseline,
                         world.types.Path(TypeIdOf<DefaultsRevert>(), "bag.items")));
        EditNative<DefaultsRevert>(world.objects, handle, [&](DefaultsRevert& value) noexcept {
            REQUIRE(value.bag.items.Size() == 2);
            CHECK(value.bag.items[0] == 4 && value.bag.items[1] == 5);
            CHECK(value.bag.anchor.Handle() == pointee.Handle());
        });
        source.Reset();
        target.Reset();
        pointee.Reset();
        CHECK(world.objects.Shutdown(world.objects.OwnerAccess()));
    }
}

// 강한 참조를 담은 컨테이너와 정적 배열은 아직 되돌리지 않는다(B9n8): 계획이 거부하고 지금 참조가
// 그대로다.
TEST(ClassDefaultsRevert_WholeValueRejectsStrongReferences) {
    SystemAllocator allocator;
    WholeWorld world(allocator, 10);
    {
        const TypeId type = TypeIdOf<AssignHolder>();
        auto source = world.New<AssignHolder>();
        auto target = world.New<AssignHolder>();
        auto pointee = world.New<AssignTarget>();
        ObjectHandle handle = target.Handle();
        const ObjectAccessContext access = world.objects.OwnerAccess();
        EditNative<AssignHolder>(world.objects, handle, [&](AssignHolder& value) noexcept {
            REQUIRE(world.objects.SetReference(access, handle, value.slots[0], pointee.Handle()));
        });
        const SavedObject baseline(allocator, world.objects, source.Handle());
        for (const StringView text :
             {StringView("slots"), StringView("group"), StringView("named"), StringView("items")}) {
            RevertPlan plan(allocator);
            const auto planned = PlanTo(allocator, world.objects, handle, baseline,
                                        world.types.Path(type, text), plan);
            CHECK(!planned && planned.Error() == ErrorCode::Unsupported);
            CHECK(plan.operations.IsEmpty());
        }

        EditNative<AssignHolder>(world.objects, handle, [&](AssignHolder& value) noexcept {
            CHECK(value.slots[0].Handle() == pointee.Handle());
        });
        source.Reset();
        target.Reset();
        pointee.Reset();
        CHECK(world.objects.Shutdown(access));
    }
}

// 원소가 옛 버전 struct면 그 형식의 Migrate를 거친다(InstancedStruct에 담긴 StructLeaf 버전 1).
// Migrate가 거부하는 버전이면 계획이 실패한다.
TEST(ClassDefaultsRevert_WholeValueMigratesElements) {
    SystemAllocator allocator;
    WholeWorld world(allocator, 8);
    {
        auto source = world.New<WholeHolder>();
        auto target = world.New<WholeHolder>();
        const ObjectHandle handle = target.Handle();
        EditNative<WholeHolder>(world.objects, source.Handle(), [&](WholeHolder& value) noexcept {
            for (uint32 index = 0; index < 2; ++index) {
                InstancedStruct<> held;
                REQUIRE(
                    held.Emplace<StructLeaf>(world.types.types, world.objects.ObjectAllocator()));
                held.Get<StructLeaf>()->count = 30 + index;
                REQUIRE(value.payloads.TryPushBack(Move(held)));
            }
        });
        const SavedObject baseline(allocator, world.objects, source.Handle());
        const PropertyPathBuffer path = world.types.Path(TypeIdOf<WholeHolder>(), "payloads");
        const RecordUnit unit = baseline.Unit(path);
        Array<uint8> old = CopyBytes(allocator, unit.payload);
        REQUIRE(PatchRecordVersions(old, TypeIdOf<StructLeaf>(), 1) == 2);
        const ObjectAccessContext access = world.objects.OwnerAccess();
        const uint32 migrations = StructLeaf::migrations;
        RevertPlan plan(allocator);
        REQUIRE(PlanRevertTo(world.objects, access, handle, path.View(),
                             RevertBaseline{unit.wireType, old.View()}, allocator, plan));
        REQUIRE(ApplyRevert(world.objects, access, plan));
        CHECK(StructLeaf::migrations > migrations);
        EditNative<WholeHolder>(world.objects, handle, [](WholeHolder& value) noexcept {
            REQUIRE(value.payloads.Size() == 2);
            for (uint32 index = 0; index < 2; ++index) {
                const StructLeaf* held = value.payloads[index].Get<StructLeaf>();
                REQUIRE(held != nullptr);
                CHECK(held->count == 30 + index);
            }
        });

        // 지금보다 새 버전은 읽지 못한다.
        REQUIRE(PatchRecordVersions(old, TypeIdOf<StructLeaf>(), 9) == 2);
        CHECK(!PlanRevertTo(world.objects, access, handle, path.View(),
                            RevertBaseline{unit.wireType, old.View()}, allocator, plan));
        CHECK(plan.operations.IsEmpty());
        source.Reset();
        target.Reset();
        CHECK(world.objects.Shutdown(access));
    }
}

// 그래프의 기본 필드 수 한도를 넘는 배열도 비교하고 되돌린다(값은 이미 메모리에 있고, 크기는
// 필드마다 MaxElements가 막는다).
TEST(ClassDefaultsRevert_WholeValueLargeValue) {
    SystemAllocator allocator;
    WholeWorld world(allocator, 9);
    {
        auto source = world.New<WholeHolder>();
        auto target = world.New<WholeHolder>();
        const ObjectHandle handle = target.Handle();
        EditNative<WholeHolder>(world.objects, source.Handle(), [](WholeHolder& value) noexcept {
            value.seeded.Clear();
            REQUIRE(value.seeded.TryReserve(static_cast<usize>(LargeCount)));
            for (int32 index = 0; index < LargeCount; ++index) {
                REQUIRE(value.seeded.TryPushBack(MakePoint(index)));
            }
        });
        const ObjectAccessContext access = world.objects.OwnerAccess();
        ObjectGraphSaveOptions options;
        options.limits.maxTotalFields = NumericLimits<uint32>::Max();
        options.limits.maxBytes = NumericLimits<usize>::Max();
        options.limits.maxValueBytes = NumericLimits<usize>::Max();
        options.limits.maxWork = NumericLimits<uint64>::Max();
        auto graph = SaveObjectGraph(allocator, world.objects, access, source.Handle(), options);
        REQUIRE(graph);
        const PropertyPathBuffer path = world.types.Path(TypeIdOf<WholeHolder>(), "seeded");
        const Guid fields[] = {path.steps[0].fieldId};
        REQUIRE(
            RevertTo(allocator, world.objects, handle, NodeRecord(graph.Value().View()), fields));
        EditNative<WholeHolder>(world.objects, handle, [](WholeHolder& value) noexcept {
            REQUIRE(value.seeded.Size() == static_cast<usize>(LargeCount));
            CHECK(value.seeded[LargeCount - 1].x == LargeCount - 1);
        });

#if ROCKS_WITH_EDITOR_DATA
        Array<PropertyPathBuffer> changed(allocator);
        REQUIRE(FindChangedFields(world.objects, access, handle, allocator, changed));
        CHECK(ChangedFieldsTouch(changed.View(), path.View()));
#endif
        source.Reset();
        target.Reset();
        CHECK(world.objects.Shutdown(access));
    }
}

} // namespace whole_value_revert_rule_tests_file
