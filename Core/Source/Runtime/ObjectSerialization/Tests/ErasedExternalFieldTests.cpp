#include <ReflectionTestFixtures/ReflectionTestFixtures.module.generated.h>
#include <ReflectionTestFixtures/AssignFixture.generated.h>
#include <ReflectionTestFixtures/TextFixture.generated.h>
#include <Base/Endian.h>
#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Object/DetachedPath.h>
#include <Object/ExternalFieldOps.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectBatchPublish.h>
#include <Object/ObjectRegistry.h>
#include <Object/PropertyPath.h>
#include <Object/TypeRegistry.h>
#include <ObjectSerialization/ClassDefaults.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <Platform/Memory.h>
#include <TestSupport/Test.h>

// 형식 지움 단일 값 상자(Docs/Design/ExternalFieldStorage.ko.md XF-D15 — XF5)의 시험이다. 가짜
// host(handle별 enum 값 하나·Optional enum 하나 — enumerator 값과 있음 표지)와
// detail::MakeErasedExternalFieldOps로: 등록 규칙(표지와 상자는 함께, 단일 값만), 상자 값 연산(값
// 칸만 복사·교환, 대상 밖 kind의 복사는 Unsupported), 게시 객체 읽기·쓰기(unset 쓰기는 값 칸을
// 비운다), 분리 상자 경로(PathDetach → 상자 읽기·쓰기 → 붙이기), 그래프 왕복, 클래스 기본값
// 레코드(raw load)를 본다. C++ enum 형식(TextQuality)은 대상 레코드로만 쓴다 — 상자는 FieldValue다.
// 형식 지움 struct 상자(XF-D16 — XF6)도 본다: struct 값 연산(StructValueOps)·멤버 경로(중첩)·
// ReadOnly 멤버(경로 쓰기 거부, struct 루트 AcceptingReadOnlyWrites는 허용)·분리 상자·그래프 왕복.
// 형식 지움 Optional<struct> 상자(XF-D17 — XF7)도 본다: 상자 값 연산(inner 없는 Emplace 거부·복사·
// 교환), 등록 규칙(inner 없음 거부), Emplace·Reset·Query·멤버 경로·OptionalUnset, 그래프 왕복.
// 형식 지움 배열 상자(XF-D18 — XF8)도 본다: enum·struct 원소 배열의 등록 규칙, 원소 읽기·쓰기·
// 넣기·빼기·비우기·struct 원소 멤버 경로, 그래프 왕복, 상자 값 연산(복사).
using namespace rocks;
using reflection_fixture::TextQuality;
namespace erased_external_field_tests_file {

namespace {

struct Erased final : Object {};

constexpr TypeId ErasedType{0x584665, 1};
constexpr Guid ToneId{0x584665, 0x10};
constexpr Guid MaybeId{0x584665, 0x11};
constexpr usize MaxInstances = 8;

struct Instance {
    ObjectHandle handle{};
    int64 tone = 0;
    bool maybeSet = false;
    int64 maybe = 0;
};

// 가짜 host다(attach는 Tone = High, Maybe = 없음).
struct Host {
    Instance instances[MaxInstances];
    usize count = 0;
    TypeId quality{};

    Instance* Find(ObjectHandle handle) noexcept {
        for (usize index = 0; index < count; ++index) {
            if (instances[index].handle == handle) {
                return &instances[index];
            }
        }

        return nullptr;
    }
};

// 필드 서술자(context)다.
struct FieldContext {
    Host* host = nullptr;
    bool optional = false;
};

const FieldContext& ContextOf(const RuntimeExternalFieldOps& self) noexcept {
    return *static_cast<const FieldContext*>(self.context);
}

Result<void> Attach(const RuntimeExternalInstanceOps& self, ObjectHandle handle, Object&) noexcept {
    Host& host = *static_cast<Host*>(const_cast<void*>(self.context));
    if (host.count == MaxInstances) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    Instance& instance = host.instances[host.count++];
    instance = Instance{};
    instance.handle = handle;
    instance.tone = static_cast<int64>(TextQuality::High);
    return Result<void>::Success();
}

void Release(const RuntimeExternalInstanceOps& self, ObjectHandle handle) noexcept {
    Host& host = *static_cast<Host*>(const_cast<void*>(self.context));
    for (usize index = 0; index < host.count; ++index) {
        if (host.instances[index].handle == handle) {
            host.instances[index] = host.instances[host.count - 1];
            --host.count;
            return;
        }
    }
}

// 상자 FieldValue를 채운다(kind·type은 늘 채운다 — 형식 지움 진입의 대상 기준).
Result<void> Load(const RuntimeExternalFieldOps& self, const ExternalFieldTarget& target,
                  void* box) noexcept {
    const FieldContext& field = ContextOf(self);
    FieldValue& out = *static_cast<FieldValue*>(box);
    out.kind = ValueKind::Enum;
    out.type = field.host->quality;
    out.present = true;
    out.signedInteger = 0;
    // 원본 모드(클래스 기본값 레코드)는 attach와 같은 초기값이다(XF-D11).
    if (target.registry == nullptr && target.construction == nullptr) {
        out.signedInteger = field.optional ? 0 : static_cast<int64>(TextQuality::High);
        out.present = !field.optional;
        return Result<void>::Success();
    }

    Instance* instance = field.host->Find(target.handle);
    if (instance == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (field.optional) {
        out.present = instance->maybeSet;
        out.signedInteger = instance->maybeSet ? instance->maybe : 0;
    } else {
        out.signedInteger = instance->tone;
    }

    return Result<void>::Success();
}

struct Prepared {
    Instance* target = nullptr;
    bool present = false;
    int64 value = 0;
};

static_assert(sizeof(Prepared) <= PreparedExternalStoreBytes);

Result<void> Prepare(const RuntimeExternalFieldOps& self, const ExternalFieldTarget& target,
                     void* box, PreparedExternalStore& prepared) noexcept {
    const FieldContext& field = ContextOf(self);
    Instance* instance = field.host->Find(target.handle);
    if (instance == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    const FieldValue& value = *static_cast<const FieldValue*>(box);
    if (value.kind != ValueKind::Enum || value.type != field.host->quality) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    Prepared slot{instance, value.present, value.signedInteger};
    platform::MemoryCopy(prepared.bytes, &slot, sizeof(slot));
    return Result<void>::Success();
}

void Commit(const RuntimeExternalFieldOps& self, PreparedExternalStore& prepared) noexcept {
    Prepared slot;
    platform::MemoryCopy(&slot, prepared.bytes, sizeof(slot));
    if (ContextOf(self).optional) {
        slot.target->maybeSet = slot.present;
        slot.target->maybe = slot.present ? slot.value : 0;
    } else {
        slot.target->tone = slot.value;
    }
}

void Discard(const RuntimeExternalFieldOps&, PreparedExternalStore&) noexcept {
}

struct World {
    explicit World(Allocator& allocator) noexcept
        : types(allocator), registration(types, allocator) {
        for (usize index = 0; index < 2; ++index) {
            contexts[index].host = &host;
            contexts[index].optional = index == 1;
            ops[index] = detail::MakeErasedExternalFieldOps(index == 1);
            ops[index].context = &contexts[index];
            ops[index].load = &Load;
            ops[index].prepareStore = &Prepare;
            ops[index].commitStore = &Commit;
            ops[index].discardStore = &Discard;
        }
    }

    // mark·box·aggregate를 바꿔 등록 규칙을 본다.
    Result<TypeRegistrationToken> Register(bool mark = true,
                                           const RuntimeExternalFieldOps* toneOps = nullptr,
                                           bool aggregateTone = false) noexcept {
        host.quality = GeneratedType<TextQuality>::Id();
        fields[0].id = ToneId;
        fields[0].name = {"Tone", 4};
        fields[0].value = aggregateTone ? ValueType{ValueKind::Array, TypeId{}}
                                        : ValueType{ValueKind::Enum, host.quality};
        fields[0].element = aggregateTone ? ValueType{ValueKind::Enum, host.quality} : ValueType{};
        fields[0].maxElements = aggregateTone ? 4 : 0;
        fields[0].flags = static_cast<uint32>(FieldFlags::Notify);
        fields[1].id = MaybeId;
        fields[1].name = {"Maybe", 5};
        fields[1].value = {ValueKind::Optional, TypeId{}};
        fields[1].element = {ValueKind::Enum, host.quality};
        fieldOps[0] = RuntimeFieldOps{};
        fieldOps[1] = RuntimeFieldOps{};
        fieldOps[0].fieldId = ToneId;
        fieldOps[0].external = toneOps ? toneOps : &ops[0];
        fieldOps[0].valueNativeType = mark ? detail::ErasedValueNativeType() : nullptr;
        fieldOps[1].fieldId = MaybeId;
        fieldOps[1].external = &ops[1];
        fieldOps[1].valueNativeType = detail::ErasedValueNativeType();
        auto runtime = MakeRuntimeTypeOps<Erased>();
        runtime.fields = fieldOps;
        runtime.completeFieldLayout = true;
        runtime.generatedFieldCodecs = true;
        runtime.externalInstance.context = &host;
        runtime.externalInstance.attach = &Attach;
        runtime.externalInstance.release = &Release;
        return types.Register({ErasedType, 1, fields, {"Erased", 6}}, Move(runtime));
    }

    TypeRegistry types;
    ModuleRegistration registration;
    Host host;
    FieldContext contexts[2];
    RuntimeExternalFieldOps ops[2];
    FieldSchema fields[2];
    RuntimeFieldOps fieldOps[2];
};

Result<void> ReadField(ObjectRegistry& registry, const PathTarget& target, Guid id,
                       FieldValue& out) noexcept {
    const PathStep step{id};
    return PathRead(registry, registry.OwnerAccess(), target,
                    PropertyPath{Span<const PathStep>(&step, 1)}, out);
}

Result<void> WriteField(ObjectRegistry& registry, const PathTarget& target, Guid id,
                        const FieldValue& value) noexcept {
    const PathStep step{id};
    return PathWrite(registry, registry.OwnerAccess(), target,
                     PropertyPath{Span<const PathStep>(&step, 1)}, value);
}

FieldValue QualityValue(Allocator& allocator, TextQuality value) noexcept {
    FieldValue out(allocator);
    out.kind = ValueKind::Enum;
    out.type = GeneratedType<TextQuality>::Id();
    out.signedInteger = static_cast<int64>(value);
    return out;
}

} // namespace

// 등록: 표지와 형식 지움 상자는 함께, 단일 값 필드만, 표지 없는 형식 지움 enum은 거부.
TEST(ErasedExternalField_RegistrationRules) {
    SystemAllocator allocator;
    {
        World world(allocator);
        REQUIRE(generated::ReflectionTestFixtures::RegisterModuleTypes(world.registration));
        // 표지 없음(상자만): 객체 밖 필드 검사가 거부한다.
        CHECK(world.Register(false).Error() == ErrorCode::InvalidArgument);
        // 표지만(고정 형식 상자에 표지): 거부한다.
        RuntimeExternalFieldOps fixed = detail::MakeExternalFieldOps<int32, ValueKind::Int32>();
        fixed.context = &world.contexts[0];
        fixed.load = &Load;
        fixed.prepareStore = &Prepare;
        fixed.commitStore = &Commit;
        fixed.discardStore = &Discard;
        CHECK(world.Register(true, &fixed).Error() == ErrorCode::InvalidArgument);
        // aggregate(배열) 필드에 표지: 거부한다.
        CHECK(world.Register(true, nullptr, true).Error() == ErrorCode::InvalidArgument);
        // 맞는 등록.
        auto registered = world.Register();
        REQUIRE(registered);
        CHECK(world.types.Unregister(registered.Value()));
        CHECK(world.registration.Unregister());
        CHECK(world.types.Shutdown());
    }
}

// 상자 값 연산: 값 칸만 복사·교환한다(String 칸은 그대로), 대상 밖 kind의 복사는 Unsupported.
TEST(ErasedExternalField_BoxValueOps) {
    SystemAllocator allocator;
    const RuntimeExternalFieldOps ops = detail::MakeErasedExternalFieldOps(false);
    const RuntimeValueOps& value = *ops.slot->value;
    CHECK(value.nativeType == detail::ErasedValueNativeType());
    FieldValue first(allocator);
    FieldValue second(allocator);
    first.kind = ValueKind::Enum;
    first.signedInteger = 3;
    REQUIRE(first.string.TryAssign("first"));
    second.kind = ValueKind::Enum;
    second.signedInteger = 7;
    value.swap(&first, &second);
    CHECK(first.signedInteger == 7 && second.signedInteger == 3);
    CHECK(first.string.View() == StringView("first") && second.string.ByteCount() == 0);
    FieldValue text(allocator);
    text.kind = ValueKind::Utf8String;
    CHECK(value.copy(&first, &text, allocator).Error() == ErrorCode::Unsupported);
    CHECK(first.signedInteger == 7);
    CHECK(ops.enter == &detail::PathEnterErasedValue);
    CHECK(detail::MakeErasedExternalFieldOps(true).enter == &detail::PathEnterErasedOptional);
}

// 게시 객체 읽기·쓰기, unset 쓰기, 분리 상자 경로, 그래프 왕복, 클래스 기본값 레코드.
TEST(ErasedExternalField_PathsGraphAndRecord) {
    SystemAllocator allocator;
    {
        World world(allocator);
        REQUIRE(generated::ReflectionTestFixtures::RegisterModuleTypes(world.registration));
        auto registered = world.Register();
        REQUIRE(registered);
        {
            ObjectRegistry registry(allocator, world.types, {0x584665, 1});
            const ObjectAccessContext access = registry.OwnerAccess();
            {
                auto lease = world.types.Acquire(ErasedType);
                REQUIRE(lease);
                auto status = ClassifyClassDefaults(lease.Value(), allocator);
                REQUIRE(status);
                CHECK(status.Value().availability == ClassDefaultsAvailability::Present);
            }

            {
                auto object = registry.NewObject<Erased>(access, ErasedType);
                REQUIRE(object);
                const ObjectHandle handle = object.Value().Handle();
                Instance* instance = world.host.Find(handle);
                REQUIRE(instance);

                // 읽기: kind Enum·type·enumerator 값, Optional 없음은 present 거짓.
                FieldValue read(allocator);
                REQUIRE(ReadField(registry, handle, ToneId, read));
                CHECK(read.kind == ValueKind::Enum &&
                      read.signedInteger == static_cast<int64>(TextQuality::High));
                REQUIRE(ReadField(registry, handle, MaybeId, read));
                CHECK(!read.present && read.signedInteger == 0);

                // 쓰기: 선언된 값은 host에 들어가고, 선언 안 된 값은 검증이 거부한다.
                REQUIRE(WriteField(registry, handle, ToneId,
                                   QualityValue(allocator, TextQuality::Low)));
                CHECK(instance->tone == static_cast<int64>(TextQuality::Low));
                FieldValue undeclared = QualityValue(allocator, TextQuality::Low);
                undeclared.signedInteger = 77;
                CHECK(!WriteField(registry, handle, ToneId, undeclared));
                CHECK(instance->tone == static_cast<int64>(TextQuality::Low));
                FieldValue maybe = QualityValue(allocator, TextQuality::High);
                REQUIRE(WriteField(registry, handle, MaybeId, maybe));
                CHECK(instance->maybeSet &&
                      instance->maybe == static_cast<int64>(TextQuality::High));

                // 분리 상자: 상자 위 읽기·쓰기(unset은 값 칸을 비운다) 뒤 붙이면 상자 값이
                // 들어간다.
                {
                    const PathStep step{MaybeId};
                    const PropertyPath path{Span<const PathStep>(&step, 1)};
                    DetachedValue box(allocator);
                    REQUIRE(PathDetach(registry, access, handle, path, box));
                    REQUIRE(ReadField(registry, PathTarget::Value(box), MaybeId, read));
                    CHECK(read.present &&
                          read.signedInteger == static_cast<int64>(TextQuality::High));
                    FieldValue unset = QualityValue(allocator, TextQuality::High);
                    unset.present = false;
                    REQUIRE(WriteField(registry, PathTarget::Value(box), MaybeId, unset));
                    REQUIRE(ReadField(registry, PathTarget::Value(box), MaybeId, read));
                    CHECK(!read.present && read.signedInteger == 0);
                    CHECK(read.type == GeneratedType<TextQuality>::Id());
                    PreparedAttach prepared;
                    REQUIRE(PathPrepareAttach(registry, access, handle, path, box, prepared));
                    auto owner = registry.Resolve<Object>(access, handle);
                    REQUIRE(owner);
                    auto stamp = registry.MutationStamp(access, handle);
                    REQUIRE(stamp);
                    auto batch = registry.BeginBatchPublish(access, handle, stamp.Value(), {}, {});
                    REQUIRE(batch);
                    prepared.Publish(batch.Value());
                    batch.Value().End();
                }

                CHECK(!instance->maybeSet);

                // 그래프 왕복: 값과 Optional 없음이 새 객체의 host로 들어간다.
                REQUIRE(WriteField(registry, handle, MaybeId, maybe));
                auto bytes = SaveObjectGraph(allocator, registry, access, handle);
                REQUIRE(bytes);
                {
                    auto loaded = LoadObjectGraph(allocator, registry, world.types, access,
                                                  bytes.Value().View());
                    REQUIRE(loaded);
                    Instance* copy = world.host.Find(loaded.Value().Handle());
                    REQUIRE(copy);
                    CHECK(copy->tone == static_cast<int64>(TextQuality::Low));
                    CHECK(copy->maybeSet && copy->maybe == static_cast<int64>(TextQuality::High));
                }
            }

            REQUIRE(registry.Shutdown(access));
        }

        CHECK(world.types.Unregister(registered.Value()));
        CHECK(world.registration.Unregister());
        CHECK(world.types.Shutdown());
    }
}

namespace {

using reflection_fixture::AssignInner;

constexpr TypeId BundledType{0x584665, 2};
constexpr Guid BundleId{0x584665, 0x20};

// 가짜 struct host다(handle별 AssignInner 값 — attach는 value 1·fixed 9).
struct StructHost {
    struct Slot {
        ObjectHandle handle{};
        AssignInner value;
    };

    Slot slots[MaxInstances];
    usize count = 0;
    RuntimeValueOps valueOps;
    RuntimeParameterOps slot;
    TypeLease structType;

    Slot* Find(ObjectHandle handle) noexcept {
        for (usize index = 0; index < count; ++index) {
            if (slots[index].handle == handle) {
                return &slots[index];
            }
        }

        return nullptr;
    }
};

Result<void> AttachStruct(const RuntimeExternalInstanceOps& self, ObjectHandle handle,
                          Object&) noexcept {
    StructHost& host = *static_cast<StructHost*>(const_cast<void*>(self.context));
    if (host.count == MaxInstances) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    StructHost::Slot& slot = host.slots[host.count++];
    slot.handle = handle;
    slot.value = AssignInner{};
    slot.value.value = 1;
    slot.value.fixed = 9;
    return Result<void>::Success();
}

void ReleaseStruct(const RuntimeExternalInstanceOps& self, ObjectHandle handle) noexcept {
    StructHost& host = *static_cast<StructHost*>(const_cast<void*>(self.context));
    for (usize index = 0; index < host.count; ++index) {
        if (host.slots[index].handle == handle) {
            host.slots[index] = host.slots[host.count - 1];
            --host.count;
            return;
        }
    }
}

StructHost& StructHostOf(const RuntimeExternalFieldOps& self) noexcept {
    return *static_cast<StructHost*>(const_cast<void*>(self.context));
}

Result<void> LoadStruct(const RuntimeExternalFieldOps& self, const ExternalFieldTarget& target,
                        void* box) noexcept {
    StructHost& host = StructHostOf(self);
    AssignInner initial;
    initial.value = 1;
    initial.fixed = 9;
    const bool raw = target.registry == nullptr && target.construction == nullptr;
    StructHost::Slot* slot = raw ? nullptr : host.Find(target.handle);
    if (!raw && slot == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    // 상자는 형식 지움이다 — 값 연산(복사)으로만 채운다.
    SystemAllocator allocator;
    return host.valueOps.copy(box, raw ? &initial : &slot->value, allocator);
}

struct PreparedStruct {
    StructHost::Slot* target = nullptr;
    AssignInner value;
};

static_assert(sizeof(PreparedStruct) <= PreparedExternalStoreBytes);

Result<void> PrepareStruct(const RuntimeExternalFieldOps& self, const ExternalFieldTarget& target,
                           void* box, PreparedExternalStore& prepared) noexcept {
    StructHost::Slot* slot = StructHostOf(self).Find(target.handle);
    if (slot == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    PreparedStruct ready;
    ready.target = slot;
    ready.value = *static_cast<const AssignInner*>(box);
    platform::MemoryCopy(prepared.bytes, &ready, sizeof(ready));
    return Result<void>::Success();
}

void CommitStruct(const RuntimeExternalFieldOps&, PreparedExternalStore& prepared) noexcept {
    PreparedStruct ready;
    platform::MemoryCopy(&ready, prepared.bytes, sizeof(ready));
    ready.target->value = ready.value;
}

struct StructWorld {
    explicit StructWorld(Allocator& allocator) noexcept
        : types(allocator), registration(types, allocator) {
    }

    bool Register() noexcept {
        auto lease = types.AcquireValueType(GeneratedType<AssignInner>::Id(), TypeKind::Struct);
        if (!lease) {
            return false;
        }

        host.structType = Move(lease.Value());
        detail::StructValueOps(host.structType, host.valueOps);
        host.slot = RuntimeParameterOps{};
        host.slot.value = &host.valueOps;
        ops = detail::MakeErasedStructExternalFieldOps(host.slot);
        ops.context = &host;
        ops.load = &LoadStruct;
        ops.prepareStore = &PrepareStruct;
        ops.commitStore = &CommitStruct;
        ops.discardStore = &Discard;
        field.id = BundleId;
        field.name = {"Bundle", 6};
        field.value = {ValueKind::Struct, GeneratedType<AssignInner>::Id()};
        fieldOps.fieldId = BundleId;
        fieldOps.external = &ops;
        fieldOps.valueNativeType = host.valueOps.nativeType;
        auto runtime = MakeRuntimeTypeOps<Erased>();
        runtime.fields = Span<const RuntimeFieldOps>(&fieldOps, 1);
        runtime.completeFieldLayout = true;
        runtime.generatedFieldCodecs = true;
        runtime.externalInstance.context = &host;
        runtime.externalInstance.attach = &AttachStruct;
        runtime.externalInstance.release = &ReleaseStruct;
        auto registered = types.Register(
            {BundledType, 1, Span<const FieldSchema>(&field, 1), {"Bundled", 7}}, Move(runtime));
        if (registered) {
            token = registered.Value();
        }

        return registered.IsOk();
    }

    TypeRegistry types;
    ModuleRegistration registration;
    StructHost host;
    RuntimeExternalFieldOps ops;
    FieldSchema field;
    RuntimeFieldOps fieldOps;
    TypeRegistrationToken token{};
};

Guid MemberId(TypeRegistry& types, TypeId type, StringView name) noexcept {
    auto lease = types.AcquireValueType(type, TypeKind::Struct);
    if (!lease) {
        return Guid{};
    }

    for (const FieldSchema& entry : lease.Value().Schema().fields) {
        if (StringView(entry.name.Data(), entry.name.Size()) == name) {
            return entry.id;
        }
    }

    return Guid{};
}

FieldValue IntValue(Allocator& allocator, int32 value) noexcept {
    FieldValue out(allocator);
    out.kind = ValueKind::Int32;
    out.signedInteger = value;
    return out;
}

} // namespace

// 형식 지움 struct 필드: 멤버 경로(중첩), ReadOnly 멤버, struct 루트 ReadOnly 허용, 분리 상자,
// 그래프 왕복, 레코드.
TEST(ErasedExternalField_StructPathsAndGraph) {
    SystemAllocator allocator;
    {
        StructWorld world(allocator);
        REQUIRE(generated::ReflectionTestFixtures::RegisterModuleTypes(world.registration));
        REQUIRE(world.Register());
        const TypeId inner = GeneratedType<AssignInner>::Id();
        const Guid value = MemberId(world.types, inner, "value");
        const Guid fixedId = MemberId(world.types, inner, "fixed");
        const Guid point = MemberId(world.types, inner, "point");
        const Guid x =
            MemberId(world.types, GeneratedType<reflection_fixture::AssignPoint>::Id(), "x");
        {
            ObjectRegistry registry(allocator, world.types, {0x584665, 2});
            const ObjectAccessContext access = registry.OwnerAccess();
            {
                auto lease = world.types.Acquire(BundledType);
                REQUIRE(lease);
                auto status = ClassifyClassDefaults(lease.Value(), allocator);
                REQUIRE(status);
                CHECK(status.Value().availability == ClassDefaultsAvailability::Present);
            }

            {
                auto object = registry.NewObject<Erased>(access, BundledType);
                REQUIRE(object);
                const ObjectHandle handle = object.Value().Handle();
                StructHost::Slot* slot = world.host.Find(handle);
                REQUIRE(slot);
                const auto path = [](const PathStep* steps, usize count) noexcept {
                    return PropertyPath{Span<const PathStep>(steps, count)};
                };

                // 멤버 읽기·쓰기(중첩 포함 — 형식 지움 진입이 struct로 내려간다).
                FieldValue read(allocator);
                const PathStep valueSteps[] = {{BundleId}, {value}};
                const PathStep fixedSteps[] = {{BundleId}, {fixedId}};
                const PathStep xSteps[] = {{BundleId}, {point}, {x}};
                REQUIRE(PathRead(registry, access, handle, path(valueSteps, 2), read));
                CHECK(read.signedInteger == 1);
                REQUIRE(
                    PathWrite(registry, access, handle, path(xSteps, 3), IntValue(allocator, 4)));
                CHECK(slot->value.point.x == 4);

                // ReadOnly 멤버의 경로 쓰기는 거부한다(값 유지).
                CHECK(!PathWrite(registry, access, handle, path(fixedSteps, 2),
                                 IntValue(allocator, 3)));
                CHECK(slot->value.fixed == 9);

                // struct 루트에서 ReadOnly를 허용한 대상은 ReadOnly 멤버도 쓴다(host 복원 경로).
                {
                    AssignInner local;
                    const PathStep member[] = {{fixedId}};
                    CHECK(!PathWrite(registry, access,
                                     PathTarget::Value(world.host.structType,
                                                       world.host.structType.Struct(), &local,
                                                       allocator),
                                     path(member, 1), IntValue(allocator, 5)));
                    REQUIRE(PathWrite(registry, access,
                                      PathTarget::Value(world.host.structType,
                                                        world.host.structType.Struct(), &local,
                                                        allocator)
                                          .AcceptingReadOnlyWrites(),
                                      path(member, 1), IntValue(allocator, 5)));
                    CHECK(local.fixed == 5);
                }

                // 분리 상자 위 멤버 경로 뒤 붙인다.
                {
                    const PathStep top{BundleId};
                    DetachedValue box(allocator);
                    REQUIRE(PathDetach(registry, access, handle, path(&top, 1), box));
                    REQUIRE(PathWrite(registry, access, PathTarget::Value(box), path(valueSteps, 2),
                                      IntValue(allocator, 7)));
                    PreparedAttach prepared;
                    REQUIRE(
                        PathPrepareAttach(registry, access, handle, path(&top, 1), box, prepared));
                    auto owner = registry.Resolve<Object>(access, handle);
                    REQUIRE(owner);
                    auto stamp = registry.MutationStamp(access, handle);
                    REQUIRE(stamp);
                    auto batch = registry.BeginBatchPublish(access, handle, stamp.Value(), {}, {});
                    REQUIRE(batch);
                    prepared.Publish(batch.Value());
                    batch.Value().End();
                }

                CHECK(slot->value.value == 7);

                // 그래프 왕복.
                auto bytes = SaveObjectGraph(allocator, registry, access, handle);
                REQUIRE(bytes);
                {
                    auto loaded = LoadObjectGraph(allocator, registry, world.types, access,
                                                  bytes.Value().View());
                    REQUIRE(loaded);
                    StructHost::Slot* copy = world.host.Find(loaded.Value().Handle());
                    REQUIRE(copy);
                    CHECK(copy->value.value == 7);
                    CHECK(copy->value.fixed == 9);
                    CHECK(copy->value.point.x == 4);
                }
            }

            REQUIRE(registry.Shutdown(access));
        }

        CHECK(world.types.Unregister(world.token));
        world.host.structType = TypeLease{};
        CHECK(world.registration.Unregister());
        CHECK(world.types.Shutdown());
    }
}

namespace {

constexpr TypeId OptionalBundledType{0x584665, 3};
constexpr Guid MaybeBundleId{0x584665, 0x30};

// 가짜 Optional<struct> host다(handle별 있음 표지와 AssignInner 값 — attach는 없음).
struct OptionalHost {
    struct Slot {
        ObjectHandle handle{};
        bool present = false;
        AssignInner value;
    };

    Slot slots[MaxInstances];
    usize count = 0;
    RuntimeValueOps inner;
    RuntimeParameterOps slot;
    TypeLease structType;

    Slot* Find(ObjectHandle handle) noexcept {
        for (usize index = 0; index < count; ++index) {
            if (slots[index].handle == handle) {
                return &slots[index];
            }
        }

        return nullptr;
    }
};

OptionalHost& OptionalHostOf(const void* context) noexcept {
    return *static_cast<OptionalHost*>(const_cast<void*>(context));
}

Result<void> AttachOptional(const RuntimeExternalInstanceOps& self, ObjectHandle handle,
                            Object&) noexcept {
    OptionalHost& host = OptionalHostOf(self.context);
    if (host.count == MaxInstances) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    OptionalHost::Slot& slot = host.slots[host.count++];
    slot = OptionalHost::Slot{};
    slot.handle = handle;
    return Result<void>::Success();
}

void ReleaseOptional(const RuntimeExternalInstanceOps& self, ObjectHandle handle) noexcept {
    OptionalHost& host = OptionalHostOf(self.context);
    for (usize index = 0; index < host.count; ++index) {
        if (host.slots[index].handle == handle) {
            host.slots[index] = host.slots[host.count - 1];
            --host.count;
            return;
        }
    }
}

Result<void> LoadOptionalStruct(const RuntimeExternalFieldOps& self,
                                const ExternalFieldTarget& target, void* box) noexcept {
    OptionalHost& host = OptionalHostOf(self.context);
    detail::ErasedOptionalStruct& out = *static_cast<detail::ErasedOptionalStruct*>(box);
    out.SetInner(host.inner);
    const bool raw = target.registry == nullptr && target.construction == nullptr;
    OptionalHost::Slot* slot = raw ? nullptr : host.Find(target.handle);
    if (!raw && slot == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (raw || !slot->present) {
        out.Reset();
        return Result<void>::Success();
    }

    auto made = out.Emplace();
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    return host.inner.copy(made.Value(), &slot->value, out.GetAllocator());
}

struct PreparedOptional {
    OptionalHost::Slot* target = nullptr;
    bool present = false;
    AssignInner value;
};

static_assert(sizeof(PreparedOptional) <= PreparedExternalStoreBytes);

Result<void> PrepareOptionalStruct(const RuntimeExternalFieldOps& self,
                                   const ExternalFieldTarget& target, void* box,
                                   PreparedExternalStore& prepared) noexcept {
    OptionalHost::Slot* slot = OptionalHostOf(self.context).Find(target.handle);
    if (slot == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    const detail::ErasedOptionalStruct& value =
        *static_cast<const detail::ErasedOptionalStruct*>(box);
    PreparedOptional ready;
    ready.target = slot;
    ready.present = value.HasValue();
    if (ready.present) {
        ready.value = *static_cast<const AssignInner*>(value.Value());
    }

    platform::MemoryCopy(prepared.bytes, &ready, sizeof(ready));
    return Result<void>::Success();
}

void CommitOptionalStruct(const RuntimeExternalFieldOps&,
                          PreparedExternalStore& prepared) noexcept {
    PreparedOptional ready;
    platform::MemoryCopy(&ready, prepared.bytes, sizeof(ready));
    ready.target->present = ready.present;
    ready.target->value = ready.value;
}

struct OptionalWorld {
    explicit OptionalWorld(Allocator& allocator) noexcept
        : types(allocator), registration(types, allocator) {
    }

    // withInner가 거짓이면 내부 연산 없는 함수표로 등록을 시도한다(거부 시험).
    Result<TypeRegistrationToken> Register(bool withInner = true) noexcept {
        auto lease = types.AcquireValueType(GeneratedType<AssignInner>::Id(), TypeKind::Struct);
        if (!lease) {
            return Result<TypeRegistrationToken>::Failure(lease.Error());
        }

        host.structType = Move(lease.Value());
        detail::StructValueOps(host.structType, host.inner);
        host.slot = RuntimeParameterOps{};
        host.slot.value = &detail::ErasedOptionalStructValueOps();
        ops = detail::MakeErasedOptionalStructExternalFieldOps(host.slot, host.inner);
        if (!withInner) {
            ops.inner = nullptr;
        }

        ops.context = &host;
        ops.load = &LoadOptionalStruct;
        ops.prepareStore = &PrepareOptionalStruct;
        ops.commitStore = &CommitOptionalStruct;
        ops.discardStore = &Discard;
        field = FieldSchema{};
        field.id = MaybeBundleId;
        field.name = {"MaybeBundle", 11};
        field.value = {ValueKind::Optional, TypeId{}};
        field.element = {ValueKind::Struct, GeneratedType<AssignInner>::Id()};
        fieldOps = RuntimeFieldOps{};
        fieldOps.fieldId = MaybeBundleId;
        fieldOps.external = &ops;
        fieldOps.valueNativeType = host.inner.nativeType;
        auto runtime = MakeRuntimeTypeOps<Erased>();
        runtime.fields = Span<const RuntimeFieldOps>(&fieldOps, 1);
        runtime.completeFieldLayout = true;
        runtime.generatedFieldCodecs = true;
        runtime.externalInstance.context = &host;
        runtime.externalInstance.attach = &AttachOptional;
        runtime.externalInstance.release = &ReleaseOptional;
        return types.Register(
            {OptionalBundledType, 1, Span<const FieldSchema>(&field, 1), {"OptionalBundled", 15}},
            Move(runtime));
    }

    TypeRegistry types;
    ModuleRegistration registration;
    OptionalHost host;
    RuntimeExternalFieldOps ops;
    FieldSchema field;
    RuntimeFieldOps fieldOps;
};

} // namespace

// 형식 지움 Optional<struct> 상자: 값 연산, 등록 규칙, Emplace·Reset·Query·멤버 경로, 그래프 왕복.
TEST(ErasedExternalField_OptionalStruct) {
    SystemAllocator allocator;
    {
        OptionalWorld world(allocator);
        REQUIRE(generated::ReflectionTestFixtures::RegisterModuleTypes(world.registration));
        // 내부 연산 없는 함수표는 거부한다.
        CHECK(world.Register(false).Error() == ErrorCode::InvalidArgument);
        auto registered = world.Register();
        REQUIRE(registered);

        // 상자 값 연산: inner 없는 Emplace 거부, 복사는 inner를 옮긴다, 교환은 세 칸.
        {
            detail::ErasedOptionalStruct empty(allocator);
            CHECK(empty.Emplace().Error() == ErrorCode::InvalidArgument);
            detail::ErasedOptionalStruct source(allocator);
            source.SetInner(world.host.inner);
            auto made = source.Emplace();
            REQUIRE(made);
            static_cast<AssignInner*>(made.Value())->value = 42;
            const RuntimeValueOps& ops = detail::ErasedOptionalStructValueOps();
            REQUIRE(ops.copy(&empty, &source, allocator));
            REQUIRE(empty.HasValue());
            CHECK(empty.Inner() == &world.host.inner);
            CHECK(static_cast<AssignInner*>(empty.Value())->value == 42);
            detail::ErasedOptionalStruct other(allocator);
            ops.swap(&empty, &other);
            CHECK(!empty.HasValue() && other.HasValue());
            CHECK(ops.validateTree(&other));
        }

        const Guid value = MemberId(world.types, GeneratedType<AssignInner>::Id(), "value");
        {
            ObjectRegistry registry(allocator, world.types, {0x584665, 3});
            const ObjectAccessContext access = registry.OwnerAccess();
            {
                auto object = registry.NewObject<Erased>(access, OptionalBundledType);
                REQUIRE(object);
                const ObjectHandle handle = object.Value().Handle();
                OptionalHost::Slot* slot = world.host.Find(handle);
                REQUIRE(slot);
                const PathStep top{MaybeBundleId};
                const PropertyPath topPath{Span<const PathStep>(&top, 1)};
                const PathStep member[] = {{MaybeBundleId}, {value}};
                const PropertyPath memberPath{Span<const PathStep>(member, 2)};

                // 없음: Query 0, 멤버 경로는 OptionalUnset.
                auto set = PathIsOptionalSet(registry, access, handle, topPath);
                REQUIRE(set);
                CHECK(!set.Value());
                FieldValue read(allocator);
                CHECK(PathRead(registry, access, handle, memberPath, read).Error() ==
                      ErrorCode::NotFound);

                // Emplace → 멤버 쓰기 → host.
                REQUIRE(PathEmplaceOptional(registry, access, handle, topPath));
                CHECK(slot->present);
                REQUIRE(PathWrite(registry, access, handle, memberPath, IntValue(allocator, 6)));
                CHECK(slot->value.value == 6);

                // 그래프 왕복(있음).
                auto bytes = SaveObjectGraph(allocator, registry, access, handle);
                REQUIRE(bytes);
                {
                    auto loaded = LoadObjectGraph(allocator, registry, world.types, access,
                                                  bytes.Value().View());
                    REQUIRE(loaded);
                    OptionalHost::Slot* copy = world.host.Find(loaded.Value().Handle());
                    REQUIRE(copy);
                    CHECK(copy->present && copy->value.value == 6);
                }

                // Reset → host 없음, 그래프 왕복(없음).
                REQUIRE(PathResetOptional(registry, access, handle, topPath));
                CHECK(!slot->present);
                auto unsetBytes = SaveObjectGraph(allocator, registry, access, handle);
                REQUIRE(unsetBytes);
                {
                    auto loaded = LoadObjectGraph(allocator, registry, world.types, access,
                                                  unsetBytes.Value().View());
                    REQUIRE(loaded);
                    OptionalHost::Slot* copy = world.host.Find(loaded.Value().Handle());
                    REQUIRE(copy);
                    CHECK(!copy->present);
                    // 없음으로 decode된 객체에도 Emplace가 된다(inner 불변식).
                    REQUIRE(
                        PathEmplaceOptional(registry, access, loaded.Value().Handle(), topPath));
                    CHECK(copy->present);
                }
            }

            REQUIRE(registry.Shutdown(access));
        }

        CHECK(world.types.Unregister(registered.Value()));
        world.host.structType = TypeLease{};
        CHECK(world.registration.Unregister());
        CHECK(world.types.Shutdown());
    }
}

namespace {

constexpr TypeId ArrayedType{0x584665, 4};
constexpr Guid GradesId{0x584665, 0x40};
constexpr Guid LayersId{0x584665, 0x41};

// 가짜 배열 host다(handle별 형식 지움 배열 둘 — attach는 [High]·[기본 struct 하나]).
struct ArrayHost {
    explicit ArrayHost(Allocator& allocator) noexcept
        : pendingGrades(allocator), pendingLayers(allocator), allocator(&allocator) {
    }

    struct Slot {
        explicit Slot(Allocator& allocator) noexcept : grades(allocator), layers(allocator) {
        }

        ObjectHandle handle{};
        detail::ErasedArray grades;
        detail::ErasedArray layers;
    };

    Slot* Find(ObjectHandle handle) noexcept {
        for (usize index = 0; index < count; ++index) {
            if (slots[index]->handle == handle) {
                return slots[index];
            }
        }

        return nullptr;
    }

    Slot* slots[MaxInstances] = {};
    usize count = 0;
    TypeId quality{};
    RuntimeValueOps inner;
    TypeLease structType;
    RuntimeParameterOps slot;
    detail::ErasedArray pendingGrades;
    detail::ErasedArray pendingLayers;
    Allocator* allocator;
};

ArrayHost& ArrayHostOf(const void* context) noexcept {
    return *static_cast<ArrayHost*>(const_cast<void*>(context));
}

// 필드 기록(context)이다.
struct ArrayField {
    ArrayHost* host = nullptr;
    bool structure = false;
};

void FillDefaults(ArrayHost& host, detail::ErasedArray& grades,
                  detail::ErasedArray& layers) noexcept {
    grades.SetEnumElements(host.quality);
    layers.SetStructElements(host.inner);
    if (grades.AppendDefault()) {
        grades.SetEnumAt(0, static_cast<int64>(TextQuality::High));
    }

    static_cast<void>(layers.AppendDefault());
}

Result<void> AttachArrays(const RuntimeExternalInstanceOps& self, ObjectHandle handle,
                          Object&) noexcept {
    ArrayHost& host = ArrayHostOf(self.context);
    if (host.count == MaxInstances) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    auto made = host.allocator->Allocate(sizeof(ArrayHost::Slot), alignof(ArrayHost::Slot));
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    auto* slot = ::new (made.Value()) ArrayHost::Slot(*host.allocator);
    slot->handle = handle;
    FillDefaults(host, slot->grades, slot->layers);
    host.slots[host.count++] = slot;
    return Result<void>::Success();
}

void ReleaseArrays(const RuntimeExternalInstanceOps& self, ObjectHandle handle) noexcept {
    ArrayHost& host = ArrayHostOf(self.context);
    for (usize index = 0; index < host.count; ++index) {
        if (host.slots[index]->handle == handle) {
            ArrayHost::Slot* slot = host.slots[index];
            host.slots[index] = host.slots[host.count - 1];
            --host.count;
            slot->~Slot();
            static_cast<void>(host.allocator->Deallocate(slot));
            return;
        }
    }
}

Result<void> LoadArrayField(const RuntimeExternalFieldOps& self, const ExternalFieldTarget& target,
                            void* box) noexcept {
    const ArrayField& field = *static_cast<const ArrayField*>(self.context);
    ArrayHost& host = *field.host;
    const RuntimeValueOps& ops = detail::ErasedArrayValueOps();
    if (target.registry == nullptr && target.construction == nullptr) {
        detail::ErasedArray grades(*host.allocator);
        detail::ErasedArray layers(*host.allocator);
        FillDefaults(host, grades, layers);
        return ops.copy(box, field.structure ? &layers : &grades, *host.allocator);
    }

    ArrayHost::Slot* slot = host.Find(target.handle);
    if (slot == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    return ops.copy(box, field.structure ? &slot->layers : &slot->grades, *host.allocator);
}

struct PreparedArray {
    ArrayHost::Slot* target = nullptr;
};

Result<void> PrepareArrayField(const RuntimeExternalFieldOps& self,
                               const ExternalFieldTarget& target, void* box,
                               PreparedExternalStore& prepared) noexcept {
    const ArrayField& field = *static_cast<const ArrayField*>(self.context);
    ArrayHost& host = *field.host;
    ArrayHost::Slot* slot = host.Find(target.handle);
    if (slot == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    detail::ErasedArray& pending = field.structure ? host.pendingLayers : host.pendingGrades;
    if (auto copied = detail::ErasedArrayValueOps().copy(&pending, box, *host.allocator); !copied) {
        return copied;
    }

    PreparedArray ready{slot};
    platform::MemoryCopy(prepared.bytes, &ready, sizeof(ready));
    return Result<void>::Success();
}

void CommitArrayField(const RuntimeExternalFieldOps& self,
                      PreparedExternalStore& prepared) noexcept {
    const ArrayField& field = *static_cast<const ArrayField*>(self.context);
    PreparedArray ready;
    platform::MemoryCopy(&ready, prepared.bytes, sizeof(ready));
    if (field.structure) {
        ready.target->layers.Swap(field.host->pendingLayers);
    } else {
        ready.target->grades.Swap(field.host->pendingGrades);
    }
}

struct ArrayWorld {
    explicit ArrayWorld(Allocator& allocator) noexcept
        : types(allocator), registration(types, allocator), host(allocator) {
    }

    // withInner가 거짓이면 struct 원소 배열에 inner 없는 함수표로 등록을 시도한다(거부 시험).
    Result<TypeRegistrationToken> Register(bool withInner = true) noexcept {
        auto lease = types.AcquireValueType(GeneratedType<AssignInner>::Id(), TypeKind::Struct);
        if (!lease) {
            return Result<TypeRegistrationToken>::Failure(lease.Error());
        }

        host.quality = GeneratedType<TextQuality>::Id();
        host.structType = Move(lease.Value());
        detail::StructValueOps(host.structType, host.inner);
        host.slot = RuntimeParameterOps{};
        host.slot.value = &detail::ErasedArrayValueOps();
        contexts[0] = ArrayField{&host, false};
        contexts[1] = ArrayField{&host, true};
        ops[0] = detail::MakeErasedArrayExternalFieldOps(host.slot, nullptr);
        ops[1] =
            detail::MakeErasedArrayExternalFieldOps(host.slot, withInner ? &host.inner : nullptr);
        for (usize index = 0; index < 2; ++index) {
            ops[index].context = &contexts[index];
            ops[index].load = &LoadArrayField;
            ops[index].prepareStore = &PrepareArrayField;
            ops[index].commitStore = &CommitArrayField;
            ops[index].discardStore = &Discard;
        }

        fields[0] = FieldSchema{};
        fields[0].id = GradesId;
        fields[0].name = {"Grades", 6};
        fields[0].value = {ValueKind::Array, TypeId{}};
        fields[0].element = {ValueKind::Enum, host.quality};
        fields[0].maxElements = MaxArrayElements;
        fields[1] = FieldSchema{};
        fields[1].id = LayersId;
        fields[1].name = {"Layers", 6};
        fields[1].value = {ValueKind::Array, TypeId{}};
        fields[1].element = {ValueKind::Struct, GeneratedType<AssignInner>::Id()};
        fields[1].maxElements = MaxArrayElements;
        fieldOps[0] = RuntimeFieldOps{};
        fieldOps[0].fieldId = GradesId;
        fieldOps[0].external = &ops[0];
        fieldOps[0].valueNativeType = detail::ErasedValueNativeType();
        fieldOps[1] = RuntimeFieldOps{};
        fieldOps[1].fieldId = LayersId;
        fieldOps[1].external = &ops[1];
        fieldOps[1].valueNativeType = host.inner.nativeType;
        auto runtime = MakeRuntimeTypeOps<Erased>();
        runtime.fields = fieldOps;
        runtime.completeFieldLayout = true;
        runtime.generatedFieldCodecs = true;
        runtime.externalInstance.context = &host;
        runtime.externalInstance.attach = &AttachArrays;
        runtime.externalInstance.release = &ReleaseArrays;
        return types.Register({ArrayedType, 1, fields, {"Arrayed", 7}}, Move(runtime));
    }

    TypeRegistry types;
    ModuleRegistration registration;
    ArrayHost host;
    ArrayField contexts[2];
    RuntimeExternalFieldOps ops[2];
    FieldSchema fields[2];
    RuntimeFieldOps fieldOps[2];
};

// 진단을 받기만 한다.
class IgnoreDiagnostics final : public FieldCodecHooks {};

// bytes 안 필드 id의 wire tag를 바꾼다(한 번만 나와야 한다). 필드 머리는 Guid 뒤에 tag가 온다.
bool Retag(Array<uint8>& bytes, Guid id, WireType wire) noexcept {
    uint8 key[sizeof(uint64) * 2];
    StoreLittleEndian<uint64>(key, id.high);
    StoreLittleEndian<uint64>(key + sizeof(uint64), id.low);
    usize found = 0;
    for (usize at = 0; at + sizeof(key) + sizeof(uint32) <= bytes.Size(); ++at) {
        if (platform::MemoryCompare(bytes.Data() + at, key, sizeof(key)) == 0) {
            StoreLittleEndian<uint32>(bytes.Data() + at + sizeof(key), static_cast<uint32>(wire));
            ++found;
        }
    }

    return found == 1;
}

PropertyPath IndexPath(PathStep& step, Guid field, uint32 index) noexcept {
    step = PathStep{field, index, PathSelector::Index};
    return PropertyPath{Span<const PathStep>(&step, 1)};
}

} // namespace

// 형식 지움 배열: 등록 규칙, enum·struct 원소 연산, 그래프 왕복, 묶음 tag 거부.
TEST(ErasedExternalField_ArrayElements) {
    SystemAllocator allocator;
    {
        ArrayWorld world(allocator);
        REQUIRE(generated::ReflectionTestFixtures::RegisterModuleTypes(world.registration));
        // struct 원소 배열에 inner가 없으면 거부한다.
        CHECK(world.Register(false).Error() == ErrorCode::InvalidArgument);
        auto registered = world.Register();
        REQUIRE(registered);
        const Guid value = MemberId(world.types, GeneratedType<AssignInner>::Id(), "value");
        {
            ObjectRegistry registry(allocator, world.types, {0x584665, 4});
            const ObjectAccessContext access = registry.OwnerAccess();
            {
                auto lease = world.types.Acquire(ArrayedType);
                REQUIRE(lease);
                auto status = ClassifyClassDefaults(lease.Value(), allocator);
                REQUIRE(status);
                CHECK(status.Value().availability == ClassDefaultsAvailability::Present);
            }

            {
                auto object = registry.NewObject<Erased>(access, ArrayedType);
                REQUIRE(object);
                const ObjectHandle handle = object.Value().Handle();
                ArrayHost::Slot* slot = world.host.Find(handle);
                REQUIRE(slot);
                PathStep step;
                FieldValue read(allocator);

                // enum 원소: 읽기·쓰기·넣기·빼기·선언 안 된 값 거부.
                REQUIRE(PathRead(registry, access, handle, IndexPath(step, GradesId, 0), read));
                CHECK(read.kind == ValueKind::Enum &&
                      read.signedInteger == static_cast<int64>(TextQuality::High));
                REQUIRE(PathWrite(registry, access, handle, IndexPath(step, GradesId, 0),
                                  QualityValue(allocator, TextQuality::Low)));
                CHECK(slot->grades.EnumAt(0) == static_cast<int64>(TextQuality::Low));
                FieldValue high = QualityValue(allocator, TextQuality::High);
                REQUIRE(PathInsertElement(registry, access, handle, IndexPath(step, GradesId, 1),
                                          &high));
                CHECK(slot->grades.Size() == 2);
                FieldValue undeclared = QualityValue(allocator, TextQuality::Low);
                undeclared.signedInteger = 77;
                CHECK(
                    !PathWrite(registry, access, handle, IndexPath(step, GradesId, 0), undeclared));
                REQUIRE(PathRemoveElement(registry, access, handle, IndexPath(step, GradesId, 0)));
                CHECK(slot->grades.Size() == 1);
                CHECK(slot->grades.EnumAt(0) == static_cast<int64>(TextQuality::High));

                // struct 원소: 멤버 쓰기, 기본 원소 넣기, 비우기.
                const PathStep member[] = {{LayersId, 0, PathSelector::Index}, {value}};
                REQUIRE(PathWrite(registry, access, handle,
                                  PropertyPath{Span<const PathStep>(member, 2)},
                                  IntValue(allocator, 9)));
                CHECK(static_cast<AssignInner*>(slot->layers.StructAt(0))->value == 9);
                REQUIRE(PathInsertElement(registry, access, handle, IndexPath(step, LayersId, 1),
                                          nullptr));
                CHECK(slot->layers.Size() == 2);

                // 그래프 왕복.
                auto bytes = SaveObjectGraph(allocator, registry, access, handle);
                REQUIRE(bytes);
                {
                    auto loaded = LoadObjectGraph(allocator, registry, world.types, access,
                                                  bytes.Value().View());
                    REQUIRE(loaded);
                    ArrayHost::Slot* copy = world.host.Find(loaded.Value().Handle());
                    REQUIRE(copy);
                    CHECK(copy->grades.Size() == 1);
                    CHECK(copy->grades.EnumAt(0) == static_cast<int64>(TextQuality::High));
                    CHECK(copy->layers.Size() == 2);
                    CHECK(static_cast<AssignInner*>(copy->layers.StructAt(0))->value == 9);
                }

                // 형식 지움 배열은 묶음을 읽지 않는다. schema로는 가릴 수 없어 decode가 tag로
                // 거부한다(Docs/Design/PackedStructArray.ko.md 4.6절).
                REQUIRE(Retag(bytes.Value(), LayersId, WireType::PackedRecords));
                for (RetypedFieldPolicy retyped :
                     {RetypedFieldPolicy::Reject, RetypedFieldPolicy::SkipAndReport}) {
                    ObjectGraphLoadOptions options;
                    // 건너뛰는 정책은 진단을 받을 hook이 있어야 한다.
                    IgnoreDiagnostics hooks;
                    options.hooks = &hooks;
                    options.policy.retypedField = retyped;
                    CHECK(LoadObjectGraph(allocator, registry, world.types, access,
                                          bytes.Value().View(), options)
                              .Error() == ErrorCode::TypeMismatch);
                }

                // 원소 복제(리플렉션 27절): enum 원소는 값, struct 원소는 깊은 사본을 바로 뒤에
                // 넣는다(객체 밖 필드라 상자 경유 — host 준비·확정).
                REQUIRE(
                    PathDuplicateElement(registry, access, handle, IndexPath(step, GradesId, 0)));
                CHECK(slot->grades.Size() == 2);
                CHECK(slot->grades.EnumAt(1) == static_cast<int64>(TextQuality::High));
                REQUIRE(
                    PathDuplicateElement(registry, access, handle, IndexPath(step, LayersId, 0)));
                REQUIRE(slot->layers.Size() == 3);
                CHECK(static_cast<AssignInner*>(slot->layers.StructAt(0))->value == 9);
                CHECK(static_cast<AssignInner*>(slot->layers.StructAt(1))->value == 9);
                CHECK(slot->layers.StructAt(0) != slot->layers.StructAt(1));
                const PathStep copied[] = {{LayersId, 1, PathSelector::Index}, {value}};
                REQUIRE(PathWrite(registry, access, handle,
                                  PropertyPath{Span<const PathStep>(copied, 2)},
                                  IntValue(allocator, 4)));
                CHECK(static_cast<AssignInner*>(slot->layers.StructAt(0))->value == 9);
                CHECK(static_cast<AssignInner*>(slot->layers.StructAt(1))->value == 4);
                PropertyPathFailure outside;
                CHECK(!PathDuplicateElement(registry, access, handle, IndexPath(step, LayersId, 3),
                                            &outside));
                CHECK(outside.reason == PropertyPathError::IndexOutOfRange);
                CHECK(slot->layers.Size() == 3);

                const PathStep layersTop{LayersId};
                REQUIRE(PathClear(registry, access, handle,
                                  PropertyPath{Span<const PathStep>(&layersTop, 1)}));
                CHECK(slot->layers.Size() == 0);
            }

            REQUIRE(registry.Shutdown(access));
        }

        CHECK(world.types.Unregister(registered.Value()));
        world.host.pendingLayers.Release();
        world.host.structType = TypeLease{};
        CHECK(world.registration.Unregister());
        CHECK(world.types.Shutdown());
    }
}

} // namespace erased_external_field_tests_file
