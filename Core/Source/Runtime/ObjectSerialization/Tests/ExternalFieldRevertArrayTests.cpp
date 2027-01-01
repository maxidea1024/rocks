#include <ReflectionTestFixtures/ReflectionTestFixtures.module.generated.h>
#include <ReflectionTestFixtures/WholeValueFixture.generated.h>
#include <Core/Memory/SystemAllocator.h>
#include <Object/ExternalFieldOps.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <Object/PropertyPath.h>
#include <Object/TypeRegistry.h>
#include <ObjectSerialization/ClassDefaults.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <ObjectSerialization/ObjectRecord.h>
#include <Platform/Memory.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include "GraphTestSupport.h"

// 객체 밖 struct 배열 필드와 struct 배열을 담은 struct 필드를 통째로 되돌리는 시험이다
// (Docs/Design/WholeValueRevert.ko.md 4절). 가짜 host는 값을 고정 크기로 둔다: 준비할 때 상자의
// 값을 복사하므로 상자의 버퍼를 쥐지 않는다.
using namespace rocks;
namespace external_field_revert_array_tests_file {

using reflection_fixture::WholeChecked;
using reflection_fixture::WholePoint;

namespace {

struct Listed final : Object {};

constexpr TypeId ListedType{0x58464C, 1};
constexpr Guid PointsId{0x58464C, 0x10};
constexpr Guid CheckedId{0x58464C, 0x11};
constexpr usize MaxInstances = 4;
constexpr usize MaxPoints = 4;

// host가 두는 점 목록이다. limit는 Checked 필드만 쓴다.
struct Stored {
    WholePoint points[MaxPoints];
    usize count = 0;
    int32 limit = 3;
};

struct Instance {
    ObjectHandle handle{};
    Stored points;
    Stored checked;
};

struct Host {
    Instance instances[MaxInstances];
    usize count = 0;
    uint32 commits = 0;
    uint32 discards = 0;
    // 준비하고 아직 확정하지 않은 값이다(한 번에 하나).
    Stored pending;

    Instance* Find(ObjectHandle handle) noexcept {
        for (usize index = 0; index < count; ++index) {
            if (instances[index].handle == handle) {
                return &instances[index];
            }
        }

        return nullptr;
    }
};

Host& HostOf(const void* context) noexcept {
    return *static_cast<Host*>(const_cast<void*>(context));
}

Result<void> Attach(const RuntimeExternalInstanceOps& self, ObjectHandle handle, Object&) noexcept {
    Host& host = HostOf(self.context);
    if (host.count == MaxInstances) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    host.instances[host.count] = Instance{};
    host.instances[host.count++].handle = handle;
    return Result<void>::Success();
}

void Release(const RuntimeExternalInstanceOps& self, ObjectHandle handle) noexcept {
    Host& host = HostOf(self.context);
    if (Instance* instance = host.Find(handle)) {
        *instance = host.instances[host.count - 1];
        --host.count;
    }
}

Result<void> Fill(const Stored& stored, Array<WholePoint>& box) noexcept {
    box.Clear();
    return box.TryAppend(Span<const WholePoint>(stored.points, stored.count));
}

Result<void> Fill(const Stored& stored, WholeChecked& box) noexcept {
    box.limit = stored.limit;
    return Fill(stored, box.points);
}

bool Keep(const Array<WholePoint>& box, Stored& stored) noexcept {
    if (box.Size() > MaxPoints) {
        return false;
    }

    stored.count = box.Size();
    for (usize index = 0; index < box.Size(); ++index) {
        stored.points[index] = box[index];
    }

    return true;
}

bool Keep(const WholeChecked& box, Stored& stored) noexcept {
    stored.limit = box.limit;
    return Keep(box.points, stored);
}

// 원본 모드(클래스 기본값 레코드)는 기본값이다.
template <class Box, Stored Instance::* Field>
Result<void> Load(const RuntimeExternalFieldOps& self, const ExternalFieldTarget& target,
                  void* box) noexcept {
    if (target.registry == nullptr && target.construction == nullptr) {
        return Fill(Stored{}, *static_cast<Box*>(box));
    }

    const Instance* instance = HostOf(self.context).Find(target.handle);
    if (instance == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    return Fill(instance->*Field, *static_cast<Box*>(box));
}

template <class Box, Stored Instance::* Field>
Result<void> PrepareStore(const RuntimeExternalFieldOps& self, const ExternalFieldTarget& target,
                          void* box, PreparedExternalStore& prepared) noexcept {
    Host& host = HostOf(self.context);
    Instance* instance = host.Find(target.handle);
    if (instance == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (!Keep(*static_cast<const Box*>(box), host.pending)) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    Stored* const ready = &(instance->*Field);
    platform::MemoryCopy(prepared.bytes, &ready, sizeof(ready));
    return Result<void>::Success();
}

void CommitStore(const RuntimeExternalFieldOps& self, PreparedExternalStore& prepared) noexcept {
    Host& host = HostOf(self.context);
    Stored* ready = nullptr;
    platform::MemoryCopy(&ready, prepared.bytes, sizeof(ready));
    *ready = host.pending;
    ++host.commits;
}

void DiscardStore(const RuntimeExternalFieldOps& self, PreparedExternalStore&) noexcept {
    ++HostOf(self.context).discards;
}

struct World {
    explicit World(Allocator& allocator) noexcept
        : types(allocator), registration(types, allocator) {
        pointsOps = Ops<Array<WholePoint>, &Instance::points>();
        checkedOps = Ops<WholeChecked, &Instance::checked>();
    }

    template <class Box, Stored Instance::* Field>
    RuntimeExternalFieldOps Ops() noexcept {
        RuntimeExternalFieldOps ops = detail::MakeExternalFieldOps<Box, ValueKind::Struct>();
        ops.context = &host;
        ops.load = &Load<Box, Field>;
        ops.prepareStore = &PrepareStore<Box, Field>;
        ops.commitStore = &CommitStore;
        ops.discardStore = &DiscardStore;
        return ops;
    }

    bool Register() noexcept {
        fields[0].id = PointsId;
        fields[0].name = {"Points", 6};
        fields[0].value = {ValueKind::Array, TypeId{}};
        fields[0].element = {ValueKind::Struct, GeneratedType<WholePoint>::Id()};
        fields[0].maxElements = DefaultMaxElements;
        fieldOps[0].fieldId = PointsId;
        fieldOps[0].external = &pointsOps;
        fieldOps[0].valueNativeType = NativeTypeKey<WholePoint>();
        fields[1].id = CheckedId;
        fields[1].name = {"Checked", 7};
        fields[1].value = {ValueKind::Struct, GeneratedType<WholeChecked>::Id()};
        fieldOps[1].fieldId = CheckedId;
        fieldOps[1].external = &checkedOps;
        fieldOps[1].valueNativeType = NativeTypeKey<WholeChecked>();
        auto runtime = MakeRuntimeTypeOps<Listed>();
        runtime.fields = Span<const RuntimeFieldOps>(fieldOps, 2);
        runtime.completeFieldLayout = true;
        runtime.generatedFieldCodecs = true;
        runtime.externalInstance.context = &host;
        runtime.externalInstance.attach = &Attach;
        runtime.externalInstance.release = &Release;
        auto registered = types.Register(
            {ListedType, 1, Span<const FieldSchema>(fields, 2), {"Listed", 6}}, Move(runtime));
        if (registered) {
            token = registered.Value();
        }

        return registered.IsOk();
    }

    TypeRegistry types;
    ModuleRegistration registration;
    Host host;
    RuntimeExternalFieldOps pointsOps;
    RuntimeExternalFieldOps checkedOps;
    FieldSchema fields[2];
    RuntimeFieldOps fieldOps[2];
    TypeRegistrationToken token{};
};

void Put(Stored& stored, usize count, int32 seed) noexcept {
    stored.count = count;
    for (usize index = 0; index < count; ++index) {
        stored.points[index].x = seed + static_cast<int32>(index);
    }
}

bool Holds(const Stored& stored, usize count, int32 seed) noexcept {
    if (stored.count != count) {
        return false;
    }

    for (usize index = 0; index < count; ++index) {
        if (stored.points[index].x != seed + static_cast<int32>(index)) {
            return false;
        }
    }

    return true;
}

} // namespace

// struct 배열 필드, struct 필드 안의 배열, 그 struct 통째를 되돌린다. host 확정은 되돌리기마다 한
// 번이고, hook이 거부하거나 할당이 실패하면 확정하지 않는다.
TEST(ExternalFieldRevert_StructArrays) {
    SystemAllocator allocator;
    test::NFailAllocator failing(allocator);
    {
        World world(allocator);
        REQUIRE(generated::ReflectionTestFixtures::RegisterModuleTypes(world.registration));
        REQUIRE(world.Register());
        {
            ObjectRegistry registry(failing, world.types, {0x58464C, 1});
            const ObjectAccessContext access = registry.OwnerAccess();
            {
                auto object = registry.NewObject<Listed>(access, ListedType);
                auto source = registry.NewObject<Listed>(access, ListedType);
                REQUIRE(object && source);
                const ObjectHandle handle = object.Value().Handle();
                Instance* authored = world.host.Find(source.Value().Handle());
                Instance* instance = world.host.Find(handle);
                REQUIRE(authored && instance);
                constexpr int32 Wide = 4;
                Put(authored->points, 3, 10);
                Put(authored->checked, static_cast<usize>(Wide), 20);
                authored->checked.limit = Wide;
                Put(instance->points, 1, 70);
                Put(instance->checked, 1, 80);
                auto graph =
                    SaveObjectGraph(allocator, registry, access, source.Value().Handle(), {});
                REQUIRE(graph);
                const auto planTo = [&](StringView text, RevertPlan& plan) noexcept {
                    auto lease = world.types.Acquire(ListedType);
                    PropertyPathBuffer path;
                    if (!lease || !ParsePropertyPath(lease.Value(), text, path)) {
                        return ErrorCode::NotFound;
                    }

                    Guid ids[MaxPropertyPathSteps];
                    for (usize step = 0; step < path.count; ++step) {
                        ids[step] = path.steps[step].fieldId;
                    }

                    RecordUnit unit;
                    bool found = false;
                    auto read = FindRecordUnit(allocator,
                                               test::graph::NodeRecordAt(graph.Value().View(), 0),
                                               Span<const Guid>(ids, path.count), unit, found);
                    if (!read || !found) {
                        return ErrorCode::NotFound;
                    }

                    auto planned =
                        PlanRevertTo(registry, access, handle, path.View(),
                                     RevertBaseline{unit.wireType, unit.payload}, allocator, plan);
                    return planned ? ErrorCode::None : planned.Error();
                };
                const auto revert = [&](StringView text) noexcept {
                    RevertPlan plan(allocator);
                    if (const ErrorCode planned = planTo(text, plan); planned != ErrorCode::None) {
                        return planned;
                    }

                    auto applied = ApplyRevert(registry, access, plan);
                    return applied ? ErrorCode::None : applied.Error();
                };

                // 적용 중 할당이 어디서 실패하든 host 값이 그대로다.
                RevertPlan plan(allocator);
                REQUIRE(planTo("Points", plan) == ErrorCode::None);
                uint32 failures = 0;
                for (uint64 attempt = 1;; ++attempt) {
                    failing.FailOnAttempt(attempt);
                    auto applied = ApplyRevert(registry, access, plan);
                    const bool exhausted = failing.Attempts() < attempt;
                    failing.DisableFailure();
                    if (exhausted) {
                        CHECK(applied);
                        break;
                    }

                    REQUIRE(!applied && applied.Error() == ErrorCode::OutOfMemory);
                    CHECK(Holds(instance->points, 1, 70));
                    CHECK(world.host.commits == 0);
                    ++failures;
                }

                CHECK(failures > 0);
                // 준비한 뒤에 실패한 적용은 준비한 값을 버린다. 아래의 성공은 더 버리지 않는다.
                const uint32 discards = world.host.discards;
                CHECK(Holds(instance->points, 3, 10));
                CHECK(Holds(instance->checked, 1, 80));
                CHECK(world.host.commits == 1);

                // 배열만 되돌리면 지금 상한(3)을 넘는다. struct 통째면 상한도 함께 되돌아간다.
                CHECK(revert("Checked.points") == ErrorCode::InvalidArgument);
                CHECK(Holds(instance->checked, 1, 80) && instance->checked.limit == 3);
                CHECK(world.host.commits == 1);
                CHECK(revert("Checked") == ErrorCode::None);
                CHECK(Holds(instance->checked, static_cast<usize>(Wide), 20));
                CHECK(instance->checked.limit == Wide);
                CHECK(world.host.commits == 2);

                // 상한이 맞으면 struct 안 배열만도 되돌린다.
                Put(instance->checked, 2, 90);
                CHECK(revert("Checked.points") == ErrorCode::None);
                CHECK(Holds(instance->checked, static_cast<usize>(Wide), 20));
                CHECK(world.host.commits == 3);
                CHECK(world.host.discards == discards);
            }

            REQUIRE(registry.Shutdown(access));
        }

        CHECK(world.types.Unregister(world.token));
        CHECK(world.registration.Unregister());
        CHECK(world.types.Shutdown());
    }
}

} // namespace external_field_revert_array_tests_file
