#include <ReflectionTestFixtures/ReflectionTestFixtures.module.generated.h>
#include <ReflectionTestFixtures/ValidateFixture.generated.h>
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
#include <TestSupport/Test.h>
#include "GraphTestSupport.h"

// 객체 밖 필드를 다른 객체 기준으로 되돌리는 시험이다(Docs/Design/ReflectionExtensions.ko.md 28.6절
// B9n6 — ExternalFieldStorage XF-D7: 객체 밖 값은 최상위 필드째로만 분리하고 넣는다). 가짜 host는
// handle별 ValidSpan(hook 없는 바깥 struct, 멤버 range는 low ≤ high hook struct) 값을 둔다.
using namespace rocks;
namespace external_field_revert_tests_file {

using reflection_fixture::ValidSpan;

namespace {

struct Spanned final : Object {};

constexpr TypeId SpannedType{0x584666, 1};
constexpr Guid SpanId{0x584666, 0x10};
constexpr usize MaxInstances = 4;

struct Instance {
    ObjectHandle handle{};
    ValidSpan value;
};

struct Host {
    Instance instances[MaxInstances];
    usize count = 0;
    uint32 commits = 0;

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

    host.instances[host.count++] = Instance{handle, ValidSpan{}};
    return Result<void>::Success();
}

void Release(const RuntimeExternalInstanceOps& self, ObjectHandle handle) noexcept {
    Host& host = HostOf(self.context);
    if (Instance* instance = host.Find(handle)) {
        *instance = host.instances[host.count - 1];
        --host.count;
    }
}

Result<void> Load(const RuntimeExternalFieldOps& self, const ExternalFieldTarget& target,
                  void* box) noexcept {
    // 원본 모드(클래스 기본값 레코드)는 기본값이다.
    if (target.registry == nullptr && target.construction == nullptr) {
        *static_cast<ValidSpan*>(box) = ValidSpan{};
        return Result<void>::Success();
    }

    const Instance* instance = HostOf(self.context).Find(target.handle);
    if (instance == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    *static_cast<ValidSpan*>(box) = instance->value;
    return Result<void>::Success();
}

struct Prepared {
    Instance* target = nullptr;
    ValidSpan value;
};

static_assert(sizeof(Prepared) <= PreparedExternalStoreBytes);

Result<void> PrepareStore(const RuntimeExternalFieldOps& self, const ExternalFieldTarget& target,
                          void* box, PreparedExternalStore& prepared) noexcept {
    Instance* instance = HostOf(self.context).Find(target.handle);
    if (instance == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    const Prepared ready{instance, *static_cast<const ValidSpan*>(box)};
    platform::MemoryCopy(prepared.bytes, &ready, sizeof(ready));
    return Result<void>::Success();
}

void CommitStore(const RuntimeExternalFieldOps& self, PreparedExternalStore& prepared) noexcept {
    Prepared ready;
    platform::MemoryCopy(&ready, prepared.bytes, sizeof(ready));
    ready.target->value = ready.value;
    ++HostOf(self.context).commits;
}

void DiscardStore(const RuntimeExternalFieldOps&, PreparedExternalStore&) noexcept {
}

struct World {
    explicit World(Allocator& allocator) noexcept
        : types(allocator), registration(types, allocator) {
        ops = detail::MakeExternalFieldOps<ValidSpan, ValueKind::Struct>();
        ops.context = &host;
        ops.load = &Load;
        ops.prepareStore = &PrepareStore;
        ops.commitStore = &CommitStore;
        ops.discardStore = &DiscardStore;
    }

    bool Register() noexcept {
        field.id = SpanId;
        field.name = {"Span", 4};
        field.value = {ValueKind::Struct, GeneratedType<ValidSpan>::Id()};
        fieldOps.fieldId = SpanId;
        fieldOps.external = &ops;
        fieldOps.valueNativeType = NativeTypeKey<ValidSpan>();
        auto runtime = MakeRuntimeTypeOps<Spanned>();
        runtime.fields = Span<const RuntimeFieldOps>(&fieldOps, 1);
        runtime.completeFieldLayout = true;
        runtime.generatedFieldCodecs = true;
        runtime.externalInstance.context = &host;
        runtime.externalInstance.attach = &Attach;
        runtime.externalInstance.release = &Release;
        auto registered = types.Register(
            {SpannedType, 1, Span<const FieldSchema>(&field, 1), {"Spanned", 7}}, Move(runtime));
        if (registered) {
            token = registered.Value();
        }

        return registered.IsOk();
    }

    TypeRegistry types;
    ModuleRegistration registration;
    Host host;
    RuntimeExternalFieldOps ops;
    FieldSchema field;
    RuntimeFieldOps fieldOps;
    TypeRegistrationToken token{};
};

} // namespace

// 바깥 struct 안의 hook struct(Span.range)와 바깥 struct 통째를 되돌린다: 상자는 최상위 필드라 host
// 확정은 한 번이고 형제 멤버는 그대로다. 멤버 하나만 되돌려 규칙을 어기면 거부하고 host 값은
// 그대로다.
TEST(ExternalFieldRevert_NestedValidatedStruct) {
    SystemAllocator allocator;
    {
        World world(allocator);
        REQUIRE(generated::ReflectionTestFixtures::RegisterModuleTypes(world.registration));
        REQUIRE(world.Register());
        {
            ObjectRegistry registry(allocator, world.types, {0x584666, 1});
            const ObjectAccessContext access = registry.OwnerAccess();
            {
                auto object = registry.NewObject<Spanned>(access, SpannedType);
                auto source = registry.NewObject<Spanned>(access, SpannedType);
                REQUIRE(object && source);
                const ObjectHandle handle = object.Value().Handle();
                Instance* authored = world.host.Find(source.Value().Handle());
                Instance* instance = world.host.Find(handle);
                REQUIRE(authored && instance);
                authored->value.range.low = 5;
                authored->value.range.high = 10;
                authored->value.note = 7;
                instance->value.note = 1;
                auto graph =
                    SaveObjectGraph(allocator, registry, access, source.Value().Handle(), {});
                REQUIRE(graph);
                const auto revert = [&](StringView text) noexcept {
                    auto lease = world.types.Acquire(SpannedType);
                    PropertyPathBuffer path;
                    if (!lease || !ParsePropertyPath(lease.Value(), text, path)) {
                        return ErrorCode::NotFound;
                    }

                    Guid fields[MaxPropertyPathSteps];
                    for (usize step = 0; step < path.count; ++step) {
                        fields[step] = path.steps[step].fieldId;
                    }

                    RecordUnit unit;
                    bool found = false;
                    auto read = FindRecordUnit(allocator,
                                               test::graph::NodeRecordAt(graph.Value().View(), 0),
                                               Span<const Guid>(fields, path.count), unit, found);
                    if (!read || !found) {
                        return ErrorCode::NotFound;
                    }

                    RevertPlan plan(allocator);
                    auto planned =
                        PlanRevertTo(registry, access, handle, path.View(),
                                     RevertBaseline{unit.wireType, unit.payload}, allocator, plan);
                    if (!planned) {
                        return planned.Error();
                    }

                    for (const RevertOperation& operation : plan.operations) {
                        CHECK(operation.boxSteps == 1);
                    }

                    auto applied = ApplyRevert(registry, access, plan);
                    return applied ? ErrorCode::None : applied.Error();
                };

                CHECK(revert("Span.range.low") == ErrorCode::InvalidArgument);
                CHECK(instance->value.range.low == 0 && instance->value.range.high == 0);
                CHECK(world.host.commits == 0);
                CHECK(revert("Span.range") == ErrorCode::None);
                CHECK(instance->value.range.low == 5 && instance->value.range.high == 10);
                CHECK(instance->value.note == 1);
                CHECK(world.host.commits == 1);

                instance->value.range.low = 0;
                instance->value.range.high = 0;
                CHECK(revert("Span") == ErrorCode::None);
                CHECK(instance->value.range.low == 5 && instance->value.range.high == 10);
                CHECK(instance->value.note == 7);
                CHECK(world.host.commits == 2);
            }

            REQUIRE(registry.Shutdown(access));
        }

        CHECK(world.types.Unregister(world.token));
        CHECK(world.registration.Unregister());
        CHECK(world.types.Shutdown());
    }
}

} // namespace external_field_revert_tests_file
