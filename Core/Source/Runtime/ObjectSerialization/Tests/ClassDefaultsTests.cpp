#include <ReflectionTestFixtures/ClassDefaultsFixture.generated.h>
#include <ReflectionTestFixtures/ReflectionTestFixtures.module.generated.h>
#include <ReflectionTestFixtures/SubobjectFixture.generated.h>
#include <ReflectionTestFixtures/SubobjectSoftFixture.generated.h>
#include <Base/Compiler.h>
#include <ContentHashing/ContentHasher.h>
#include <Core/Memory/SystemAllocator.h>
#include <Object/DetachedPath.h>
#include <Object/GeneratedFieldAccess.h>
#include <Object/GeneratedFieldCodec.h>
#include <Object/ModuleRegistration.h>
#include <Object/SubobjectDefaultsContext.h>
#include <ObjectSerialization/ClassDefaults.h>
#include <Object/PropertyPath.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <Platform/Fatal.h>
#include <Platform/Thread.h>
#include <Serialization/Record.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include "GraphTestSupport.h"

// 클래스 기본값 레코드 시험이다(Docs/Design/RuntimeClassMetadata.ko.md '클래스 기본값 구현 명세 —
// A5a 레코드', fixture ReflectionTestFixtures/ClassDefaultsFixture.h): 레코드 byte가 같은 객체의
// 그래프 저장 Record와 같음(editor·cooked), 지문 공식, 게시 한 번, 레코드 없는 타입(추상·불완전
// 레이아웃·손 함수표)과 실패 기억, 비결정 생성자, non-null Soft 기본값(클래스·선언 subobject), 할당
// 실패(기억하지 않음), 다른 스레드가 만든 레코드, 경로 조회, 전부 만들기. 런타임 참조 칸이 있는 손
// 함수표 파생의 클래스·subobject 레코드와 Registry 밖 객체 경로 쓰기(PathTarget::Raw —
// Docs/Design/ScriptRuntime/ 28-EI6-Plan.ko.md 32.57절 c5b3-D1·D2·D3).
using namespace rocks;
namespace class_defaults_tests_file {

using reflection_fixture::DefaultsAbstractBase;
using reflection_fixture::DefaultsCounter;
using reflection_fixture::DefaultsHolder;
using reflection_fixture::DefaultsKindPick;
using reflection_fixture::DefaultsPoint;
using reflection_fixture::DefaultsRevert;
using reflection_fixture::DefaultsSoftLink;
using reflection_fixture::DefaultsSoftList;
using reflection_fixture::DefaultsSoftNested;
using reflection_fixture::DefaultsStrangerKind;
using reflection_fixture::DefaultsStrangerType;
using reflection_fixture::DefaultsVirtual;
using reflection_fixture::SubobjectOwner;
using reflection_fixture::SubobjectPart;
using reflection_fixture::SubobjectSoftOwner;
using reflection_fixture::SubobjectSoftPart;

namespace {

// 모듈 집계 등록 묶음이다.
struct DefaultsFixture {
    explicit DefaultsFixture(Allocator& allocator) noexcept
        : types(allocator), registration(types, allocator) {
        REQUIRE(generated::ReflectionTestFixtures::RegisterModuleTypes(registration));
    }

    ~DefaultsFixture() noexcept {
        CHECK(registration.Unregister());
        CHECK(types.Shutdown());
    }

    TypeLease Lease(TypeId type) noexcept {
        auto acquired = types.Acquire(type);
        if (!acquired) {
            platform::Fatal("test type lease failed");
        }

        return Move(acquired.Value());
    }

    TypeRegistry types;
    ModuleRegistration registration;
};

// 노드 하나짜리 저장 그래프의 노드 Record다(NodeTable을 건너뛴다 — GraphTestSupport.h).
Span<const uint8> NodeRecord(Span<const uint8> graph) noexcept {
    return test::graph::NodeRecordAt(graph, 0);
}

// 객체 하나를 policy로 저장한 그래프다.
Array<uint8> SaveOne(Allocator& allocator, ObjectRegistry& objects, ObjectHandle handle,
                     uint32 excludedFlags) noexcept {
    ObjectGraphSaveOptions options;
    options.policy.excludedFlags = excludedFlags;
    auto saved = SaveObjectGraph(allocator, objects, objects.OwnerAccess(), handle, options);
    if (!saved) {
        platform::Fatal("test graph save failed");
    }

    return Move(saved.Value());
}

// 명세의 지문 공식을 시험 쪽에서 따로 계산한다.
ContentHash ExpectedFingerprint(uint8 configuration, Span<const uint8> record) noexcept {
    static constexpr char Domain[] = "RocksClassDefaults";
    ContentHasher hasher;
    hasher.Update(Span<const uint8>(reinterpret_cast<const uint8*>(Domain), sizeof(Domain) - 1));
    hasher.Update(Span<const uint8>(&configuration, 1));
    const uint8 version[] = {static_cast<uint8>(ClassDefaultsFormatVersion), 0, 0, 0};
    hasher.Update(Span<const uint8>(version, 4));
    hasher.Update(record);
    return hasher.Finish();
}

constexpr uint32 EditorOnlyBit = static_cast<uint32>(FieldFlags::EditorOnly);

// fixture 스키마에서 이름으로 찾은 필드 ID다.
template <class T>
Guid FieldNamed(StringView name) noexcept {
    for (const FieldSchema& field : TypeOf<T>().fields) {
        if (StringView(field.name.Data(), field.name.Size()) == name) {
            return field.id;
        }
    }

    platform::Fatal("fixture field missing");
}

// 손 함수표 클래스다(생성 코덱 표지 없음 — ManualFields, completeFieldLayout 거짓이면
// IncompleteLayout). ManualType은 DefaultsStrangerKind의 ClassRef 대상 id와 같다.
constexpr Guid ManualType = DefaultsStrangerType;
constexpr Guid IncompleteType{0x4D414E55414C, 2};
constexpr Guid DirectType{0x4D414E55414C, 3};
constexpr Guid ManualValueId{0x4D414E, 1};

struct ManualThing final : Object {
    uint32 value = 6;
};

// 범용 codec이 아닌 손 encode다(Registry로 읽어 바로 쓴다 — 원본 모드를 모른다).
Result<uint32> DirectEncode(const RuntimeFieldOps&, ObjectRegistry* registry,
                            const ObjectAccessContext& access, ObjectHandle object,
                            ArchiveWriter& out, FieldEncodeContext&) noexcept {
    if (registry == nullptr) {
        return Result<uint32>::Failure(ErrorCode::InvalidArgument);
    }

    auto borrowed = registry->Resolve<ManualThing>(access, object);
    if (!borrowed) {
        return Result<uint32>::Failure(borrowed.Error());
    }

    auto value = borrowed.Value().Get();
    if (!value) {
        return Result<uint32>::Failure(value.Error());
    }

    if (auto written = out.WriteU32(value.Value()->value); !written) {
        return Result<uint32>::Failure(written.Error());
    }

    return Result<uint32>::Success(static_cast<uint32>(WireType::U32));
}

Result<TypeRegistrationToken>
RegisterManual(TypeRegistry& types, TypeId type, bool completeLayout,
               FieldEncodeFunction encode = &detail::EncodeThroughFieldValue) noexcept {
    static constexpr char Name[] = {'v', 'a', 'l', 'u', 'e'};
    FieldSchema field;
    field.id = ManualValueId;
    field.name = {Name, sizeof(Name)};
    field.value.kind = ValueKind::UInt32;
    const FieldSchema fields[] = {field};
    const RuntimeFieldOps accessors[] = {
        {ManualValueId,
         [](const RuntimeFieldOps&, ObjectRegistry& registry, const ObjectAccessContext& access,
            ObjectHandle object, FieldValue& out) noexcept {
             return detail::ReadGeneratedField<ManualThing>(registry, access, object,
                                                            &ManualThing::value, out);
         },
         [](ObjectRegistry& registry, const ObjectAccessContext& access, ObjectHandle object,
            const FieldValue& in) noexcept {
             return detail::WriteGeneratedField<ManualThing>(registry, access, object,
                                                             &ManualThing::value, in);
         },
         [](const RuntimeFieldOps&, ConstructionContext& transaction, ObjectHandle object,
            const FieldValue& in) noexcept {
             return detail::WriteGeneratedStagedField<ManualThing>(transaction, object,
                                                                   &ManualThing::value, in);
         },
         encode, &detail::DecodeThroughFieldValue}};
    auto ops = MakeRuntimeTypeOps<ManualThing>();
    ops.fields = accessors;
    ops.completeFieldLayout = completeLayout;
    static constexpr char TypeName[] = {'M', 'a', 'n', 'u', 'a', 'l'};
    return types.Register({type, 1, fields, {TypeName, sizeof(TypeName)}}, Move(ops));
}

// DefaultsStrangerKind의 ClassRef 대상이다(DefaultsAbstractBase 파생 손 타입 — 시험이 나중에
// 등록한다). base의 펼친 필드와 생성 함수표를 그대로 싣는다(상속 필드 서술 일치 규칙).
struct StrangerThing final : DefaultsAbstractBase {};

Result<TypeRegistrationToken> RegisterStranger(TypeRegistry& types) noexcept {
    auto base = types.Acquire(TypeIdOf<DefaultsAbstractBase>());
    if (!base) {
        return Result<TypeRegistrationToken>::Failure(base.Error());
    }

    static constexpr char Name[] = {'S', 't', 'r', 'a', 'n', 'g', 'e', 'r'};
    TypeSchema schema;
    schema.id = DefaultsStrangerType;
    schema.fields = base.Value().Schema().fields;
    schema.name = Span<const char>(Name, sizeof(Name));
    schema.baseType = TypeIdOf<DefaultsAbstractBase>();
    auto ops = MakeRuntimeTypeOps<StrangerThing>();
    ops.fields = base.Value().Ops().fields;
    ops.completeFieldLayout = true;
    ops.nativeBaseType = NativeTypeKey<DefaultsAbstractBase>();
    return types.Register(schema, Move(ops));
}

// builder 호출 수를 세는 시험 builder다(ResolveClassDefaults 게시 한 번 — 레코드 byte는 고정 값).
struct CountingBuild {
    uint32 calls = 0;
    uint8 bytes[1] = {0x5A};
};

Result<void> CountingBuilder(void* user, const TypeLease&, TypeRegistry&, ClassDefaultsDraft& draft,
                             ClassDefaultsDiagnostic&) noexcept {
    auto& build = *static_cast<CountingBuild*>(user);
    ++build.calls;
    draft.editorRecord = Span<const uint8>(build.bytes, 1);
    draft.cookedRecord = Span<const uint8>(build.bytes, 1);
    return Result<void>::Success();
}

} // namespace

// 레코드 = 같은 객체(생성자 값 그대로)의 그래프 저장 Record. editor는 기본 정책, cooked는
// EditorOnly 제외 정책과 같다(struct 안 EditorOnly 멤버 포함). 가상 함수가 있는 파생(저장소 시작 ≠
// Object 기반일 수 있다)과 상속 필드도 같다. 지문은 명세 공식이고 구성마다 다르다. 두 번째 호출은
// 같은 레코드(게시 한 번)다.
TEST(ClassDefaults_RecordMatchesGraphSave) {
    SystemAllocator allocator;
    DefaultsFixture fixture(allocator);
    {
        ObjectRegistry objects(allocator, fixture.types, {0x4344, 1});
        const TypeId types[] = {TypeIdOf<DefaultsHolder>(), TypeIdOf<DefaultsVirtual>()};
        for (TypeId type : types) {
            TypeLease lease = fixture.Lease(type);
            ClassDefaultsDiagnostic why;
            auto defaults = AcquireClassDefaults(lease, allocator, &why);
            REQUIRE(defaults);
            CHECK(why.reason == ClassDefaultsReason::None);
            auto created = objects.NewObject<DefaultsHolder>(objects.OwnerAccess(), type);
            REQUIRE(created);
            const Array<uint8> editorGraph =
                SaveOne(allocator, objects, created.Value().Handle(), 0);
            const Array<uint8> cookedGraph =
                SaveOne(allocator, objects, created.Value().Handle(), EditorOnlyBit);
            const ClassDefaults& record = *defaults.Value();
            CHECK(test::graph::SameBytes(record.Record(ClassDefaultsConfiguration::Editor),
                                         NodeRecord(editorGraph.View())));
            // 다른 ObjectRegistry(같은 TypeRegistry)의 객체도 같은 기준이다.
            {
                ObjectRegistry other(allocator, fixture.types, {0x4344, 2});
                auto copy = other.NewObject<DefaultsHolder>(other.OwnerAccess(), type);
                REQUIRE(copy);
                const Array<uint8> otherGraph = SaveOne(allocator, other, copy.Value().Handle(), 0);
                CHECK(test::graph::SameBytes(record.Record(ClassDefaultsConfiguration::Editor),
                                             NodeRecord(otherGraph.View())));
                copy.Value().Reset();
                CHECK(other.Shutdown(other.OwnerAccess()));
            }

            CHECK(test::graph::SameBytes(record.Record(ClassDefaultsConfiguration::Cooked),
                                         NodeRecord(cookedGraph.View())));
            CHECK(record.Fingerprint(ClassDefaultsConfiguration::Editor) ==
                  ExpectedFingerprint(0, record.Record(ClassDefaultsConfiguration::Editor)));
            CHECK(record.Fingerprint(ClassDefaultsConfiguration::Cooked) ==
                  ExpectedFingerprint(1, record.Record(ClassDefaultsConfiguration::Cooked)));
            CHECK(!(record.Fingerprint(ClassDefaultsConfiguration::Editor) ==
                    record.Fingerprint(ClassDefaultsConfiguration::Cooked)));
#if ROCKS_WITH_EDITOR_DATA
            // cooked에는 EditorOnly 필드가 없다(에디터 데이터가 없는 빌드는 필드 자체가 없다).
            const TypeSchema& schema = lease.Schema();
            auto cooked =
                RecordReader::Open(allocator, record.Record(ClassDefaultsConfiguration::Cooked),
                                   schema.id, schema.version, schema.version);
            REQUIRE(cooked);
            const usize editorValue = lease.FieldIndex(FieldNamed<DefaultsHolder>("editorValue"));
            REQUIRE(editorValue != TypeLease::NoField);
            CHECK(cooked.Value().Find(schema.fields[editorValue].id).Error() ==
                  ErrorCode::NotFound);
#endif
            // 게시 한 번 — 같은 레코드.
            auto again = AcquireClassDefaults(lease, allocator);
            REQUIRE(again);
            CHECK(again.Value() == defaults.Value());
        }

        CHECK(objects.Shutdown(objects.OwnerAccess()));
    }
}

// 레코드 없는 타입: 추상 Abstract, 불완전 레이아웃 IncompleteLayout, 손 함수표 ManualFields — 모두
// Unsupported이고 기억한다(두 번째 호출도 같은 진단). enum·struct lease는 InvalidArgument.
TEST(ClassDefaults_TypesWithoutRecord) {
    SystemAllocator allocator;
    DefaultsFixture fixture(allocator);
    auto manual = RegisterManual(fixture.types, ManualType, true);
    auto incomplete = RegisterManual(fixture.types, IncompleteType, false);
    REQUIRE(manual && incomplete);
    const auto refuses = [&](TypeId type, ClassDefaultsReason reason) noexcept {
        TypeLease lease = fixture.Lease(type);
        ClassDefaultsDiagnostic first;
        ClassDefaultsDiagnostic second;
        auto a = AcquireClassDefaults(lease, allocator, &first);
        auto b = AcquireClassDefaults(lease, allocator, &second);
        return !a && !b && a.Error() == ErrorCode::Unsupported &&
               b.Error() == ErrorCode::Unsupported && first.reason == reason &&
               second.reason == reason && second.type == type;
    };
    CHECK(refuses(TypeIdOf<DefaultsAbstractBase>(), ClassDefaultsReason::Abstract));
    CHECK(refuses(IncompleteType, ClassDefaultsReason::IncompleteLayout));
    CHECK(refuses(ManualType, ClassDefaultsReason::ManualFields));
    // 범용 codec이 아닌 손 encode도 표지가 없어 ManualFields다(원본 모드로 부르지 않는다).
    auto direct = RegisterManual(fixture.types, DirectType, true, &DirectEncode);
    REQUIRE(direct);
    CHECK(refuses(DirectType, ClassDefaultsReason::ManualFields));
    CHECK(fixture.types.Unregister(Move(direct.Value())));
    CHECK(fixture.types.Unregister(Move(incomplete.Value())));
    CHECK(fixture.types.Unregister(Move(manual.Value())));
}

// 재등록하면 새 슬롯이다(옛 레코드·기억이 따라오지 않는다 — builder 다시 호출).
TEST(ClassDefaults_NewSlotAfterReregistration) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    CountingBuild build;
    {
        auto token = RegisterManual(types, ManualType, true);
        REQUIRE(token);
        {
            auto lease = types.Acquire(ManualType);
            REQUIRE(lease);
            REQUIRE(lease.Value().ResolveClassDefaults(&CountingBuilder, &build));
            REQUIRE(lease.Value().ResolveClassDefaults(&CountingBuilder, &build));
            CHECK(build.calls == 1);
        }

        REQUIRE(types.Unregister(Move(token.Value())));
    }

    auto again = RegisterManual(types, ManualType, true);
    REQUIRE(again);
    {
        auto lease = types.Acquire(ManualType);
        REQUIRE(lease);
        REQUIRE(lease.Value().ResolveClassDefaults(&CountingBuilder, &build));
        CHECK(build.calls == 2);
    }

    CHECK(types.Unregister(Move(again.Value())));
    CHECK(types.Shutdown());
}

// non-null ClassRef 기본값: 등록된 파생(DefaultsKindPick)은 레코드 = 그래프 저장 Record(ClassRef
// 판정은 TypeRegistry). 대상 미등록(DefaultsStrangerKind)은 NotFound이고 기억하지 않는다 — 대상을
// 등록하면 성공한다.
TEST(ClassDefaults_ClassRefDefaults) {
    SystemAllocator allocator;
    DefaultsFixture fixture(allocator);
    {
        TypeLease pick = fixture.Lease(TypeIdOf<DefaultsKindPick>());
        auto defaults = AcquireClassDefaults(pick, allocator);
        REQUIRE(defaults);
        ObjectRegistry objects(allocator, fixture.types, {0x4344, 3});
        auto created = objects.NewObject<DefaultsKindPick>(objects.OwnerAccess(),
                                                           TypeIdOf<DefaultsKindPick>());
        REQUIRE(created);
        const Array<uint8> graph = SaveOne(allocator, objects, created.Value().Handle(), 0);
        CHECK(test::graph::SameBytes(defaults.Value()->Record(ClassDefaultsConfiguration::Editor),
                                     NodeRecord(graph.View())));
        created.Value().Reset();
        CHECK(objects.Shutdown(objects.OwnerAccess()));
    }

    TypeLease stranger = fixture.Lease(TypeIdOf<DefaultsStrangerKind>());
    ClassDefaultsDiagnostic why;
    auto missing = AcquireClassDefaults(stranger, allocator, &why);
    CHECK(!missing && missing.Error() == ErrorCode::NotFound &&
          why.reason == ClassDefaultsReason::EncodeFailed);
    auto token = RegisterStranger(fixture.types);
    REQUIRE(token);
    CHECK(AcquireClassDefaults(stranger, allocator));
    stranger.Reset();
    CHECK(fixture.types.Unregister(Move(token.Value())));
}

// 비결정 생성자는 NonDeterministic(첫 다른 필드 = serial)·InvalidArgument이고 기억한다(다시 불러도
// 생성자를 돌리지 않는다). non-null Soft 기본값은 레코드가 받고 구성마다 Soft 참조 목록(대상·필드
// ID 사슬)에 남는다(Docs/Design/ScriptRuntime/25-EI4-Plan.ko.md 29.27절 c-D3).
TEST(ClassDefaults_ConstructorContractViolations) {
    SystemAllocator allocator;
    DefaultsFixture fixture(allocator);
    TypeLease counter = fixture.Lease(TypeIdOf<DefaultsCounter>());
    ClassDefaultsDiagnostic why;
    auto first = AcquireClassDefaults(counter, allocator, &why);
    CHECK(!first && first.Error() == ErrorCode::InvalidArgument &&
          why.reason == ClassDefaultsReason::NonDeterministic && why.fieldPathSteps == 1 &&
          why.fieldPath[0].fieldId == FieldNamed<DefaultsCounter>("serial"));
    const int32 created = DefaultsCounter::created;
    ClassDefaultsDiagnostic remembered;
    auto second = AcquireClassDefaults(counter, allocator, &remembered);
    CHECK(!second && remembered.reason == ClassDefaultsReason::NonDeterministic &&
          remembered.fieldPathSteps == 1 && DefaultsCounter::created == created);

    const ClassDefaultsConfiguration configurations[] = {ClassDefaultsConfiguration::Editor,
                                                         ClassDefaultsConfiguration::Cooked};
    TypeLease soft = fixture.Lease(TypeIdOf<DefaultsSoftLink>());
    auto link = AcquireClassDefaults(soft, allocator);
    REQUIRE(link);
    for (ClassDefaultsConfiguration configuration : configurations) {
        const Span<const ClassDefaultsSoftReference> references =
            link.Value()->SoftReferences(configuration);
        REQUIRE(references.Size() == 1);
        CHECK((references[0].asset == AssetId{Guid{0x5DEF, 0x1}}));
        CHECK(references[0].FieldIds().Size() == 1);
        CHECK(references[0].fieldIds[0] == FieldNamed<DefaultsSoftLink>("target"));
    }

    // struct 멤버(slot.target)·배열 원소(list[0]) 안의 non-null Soft도 같은 hook이 모은다(원소
    // 단계의 필드 ID는 그 배열 필드다).
    TypeLease nested = fixture.Lease(TypeIdOf<DefaultsSoftNested>());
    auto slot = AcquireClassDefaults(nested, allocator);
    REQUIRE(slot);
    const Span<const ClassDefaultsSoftReference> slotReferences =
        slot.Value()->SoftReferences(ClassDefaultsConfiguration::Editor);
    REQUIRE(slotReferences.Size() == 1);
    CHECK((slotReferences[0].asset == AssetId{Guid{0x5DEF, 0x2}}));
    REQUIRE(slotReferences[0].FieldIds().Size() == 2);
    CHECK(slotReferences[0].fieldIds[0] == FieldNamed<DefaultsSoftNested>("slot"));
    CHECK(slotReferences[0].fieldIds[1] ==
          FieldNamed<reflection_fixture::DefaultsSoftSlot>("target"));
    TypeLease list = fixture.Lease(TypeIdOf<DefaultsSoftList>());
    auto listed = AcquireClassDefaults(list, allocator);
    REQUIRE(listed);
    const Span<const ClassDefaultsSoftReference> listReferences =
        listed.Value()->SoftReferences(ClassDefaultsConfiguration::Editor);
    REQUIRE(listReferences.Size() == 1);
    CHECK((listReferences[0].asset == AssetId{Guid{0x5DEF, 0x3}}));
    REQUIRE(listReferences[0].FieldIds().Size() >= 1);
    CHECK(listReferences[0].fieldIds[0] == FieldNamed<DefaultsSoftList>("list"));

    // Soft가 없는 레코드는 빈 목록이다.
    TypeLease plain = fixture.Lease(TypeIdOf<DefaultsHolder>());
    auto holder = AcquireClassDefaults(plain, allocator);
    REQUIRE(holder);
    CHECK(holder.Value()->SoftReferences(ClassDefaultsConfiguration::Editor).IsEmpty());
}

// 선언 subobject 레코드도 non-null Soft를 목록에 담는다. 소유 클래스가 정한 값의 목록이라 타입
// 레코드의 목록과 다르고, 항목과 구성마다 따로다. 게시한 뒤에도 같은 자리를 돌려준다.
TEST(ClassDefaults_SubobjectSoftReferences) {
    SystemAllocator allocator;
    DefaultsFixture fixture(allocator);
    TypeLease owner = fixture.Lease(TypeIdOf<SubobjectSoftOwner>());
    ClassDefaultsDiagnostic why;
    auto entries = AcquireSubobjectDefaults(owner, allocator, &why);
    REQUIRE(entries);
    CHECK(why.reason == ClassDefaultsReason::None);
    REQUIRE(entries.Value().Size() == 3);
    // 선언 순서(kept, moved, cleared)의 target 값이다.
    const uint64 targets[] = {0x10, 0x12, 0};
    const Guid target = FieldNamed<SubobjectSoftPart>("target");
    for (usize index = 0; index < 3; ++index) {
        const Span<const ClassDefaultsSoftReference> cooked =
            entries.Value()[index].SoftReferences(ClassDefaultsConfiguration::Cooked);
        const Span<const ClassDefaultsSoftReference> editor =
            entries.Value()[index].SoftReferences(ClassDefaultsConfiguration::Editor);
        const usize expected = targets[index] == 0 ? 0 : 1;
        REQUIRE(cooked.Size() == expected);
        if (expected != 0) {
            CHECK((cooked[0].asset == AssetId{Guid{0x5DEF, targets[index]}}));
            REQUIRE(cooked[0].FieldIds().Size() == 1);
            CHECK(cooked[0].fieldIds[0] == target);
        }

#if ROCKS_WITH_EDITOR_DATA
        REQUIRE(editor.Size() == expected + 1);
        const ClassDefaultsSoftReference& preview = editor[expected];
        CHECK((preview.asset == AssetId{Guid{0x5DEF, 0x11}}));
        CHECK(preview.fieldIds[0] == FieldNamed<SubobjectSoftPart>("preview"));
        CHECK((preview.effectiveFlags & static_cast<uint32>(FieldFlags::EditorOnly)) != 0);
        if (expected != 0) {
            CHECK(editor[0].asset == cooked[0].asset);
            CHECK(editor[0].fieldIds[0] == target);
        }
#else
        CHECK(editor.Size() == expected);
#endif
    }

    auto again = AcquireSubobjectDefaults(owner, allocator);
    REQUIRE(again);
    CHECK(again.Value().Data() == entries.Value().Data());
}

// Soft 목록이 있는 선언 subobject 레코드의 할당 실패다. scratch와 TypeRegistry allocator의 어느
// 할당이 실패해도 OutOfMemory이고, 기억하지 않아 다음 호출이 만든다.
TEST(ClassDefaults_SubobjectSoftAllocationFailures) {
    SystemAllocator allocator;
    uint32 failures = 0;
    for (uint64 attempt = 1;; ++attempt) {
        DefaultsFixture fixture(allocator);
        TypeLease owner = fixture.Lease(TypeIdOf<SubobjectSoftOwner>());
        test::NFailAllocator failing(allocator);
        failing.FailOnAttempt(attempt);
        auto entries = AcquireSubobjectDefaults(owner, failing);
        const bool exhausted = failing.Attempts() < attempt;
        failing.DisableFailure();
        if (exhausted) {
            CHECK(entries);
            break;
        }

        CHECK(!entries && entries.Error() == ErrorCode::OutOfMemory);
        auto retried = AcquireSubobjectDefaults(owner, allocator);
        REQUIRE(retried && retried.Value().Size() == 3);
        CHECK(retried.Value()[0].SoftReferences(ClassDefaultsConfiguration::Cooked).Size() == 1);
        ++failures;
    }

    CHECK(failures > 0);

    // 게시는 초안 배열과 한 블록을 TypeRegistry allocator에서 받는다.
    for (uint64 attempt = 1; attempt <= 2; ++attempt) {
        test::NFailAllocator registryAllocator(allocator);
        TypeRegistry types(registryAllocator);
        ModuleRegistration registration(types, registryAllocator);
        REQUIRE(generated::ReflectionTestFixtures::RegisterModuleTypes(registration));
        auto owner = types.Acquire(TypeIdOf<SubobjectSoftOwner>());
        REQUIRE(owner);
        registryAllocator.FailOnAttempt(attempt);
        auto failed = AcquireSubobjectDefaults(owner.Value(), allocator);
        registryAllocator.DisableFailure();
        CHECK(!failed && failed.Error() == ErrorCode::OutOfMemory);
        CHECK(AcquireSubobjectDefaults(owner.Value(), allocator));
        owner.Value().Reset();
        CHECK(registration.Unregister());
        CHECK(types.Shutdown());
    }
}

// 할당 실패: scratch의 모든 할당 실패는 OutOfMemory이고 기억하지 않아 다음 호출이 만든다.
// TypeRegistry allocator(게시 복사)의 실패도 기억하지 않는다.
TEST(ClassDefaults_AllocationFailures) {
    SystemAllocator allocator;
    uint32 failures = 0;
    for (uint64 attempt = 1;; ++attempt) {
        DefaultsFixture fixture(allocator);
        TypeLease lease = fixture.Lease(TypeIdOf<DefaultsHolder>());
        test::NFailAllocator failing(allocator);
        failing.FailOnAttempt(attempt);
        ClassDefaultsDiagnostic why;
        auto defaults = AcquireClassDefaults(lease, failing, &why);
        const bool exhausted = failing.Attempts() < attempt;
        failing.DisableFailure();
        if (exhausted) {
            CHECK(defaults);
            break;
        }

        CHECK(!defaults && defaults.Error() == ErrorCode::OutOfMemory);
        auto retried = AcquireClassDefaults(lease, allocator);
        CHECK(retried);
        ++failures;
    }

    CHECK(failures > 0);

    // 게시 복사(TypeRegistry allocator) 실패 — builder는 끝났지만 게시하지 못한다.
    test::NFailAllocator registryAllocator(allocator);
    {
        TypeRegistry types(registryAllocator);
        ModuleRegistration registration(types, registryAllocator);
        REQUIRE(generated::ReflectionTestFixtures::RegisterModuleTypes(registration));
        auto acquired = types.Acquire(TypeIdOf<DefaultsHolder>());
        REQUIRE(acquired);
        registryAllocator.FailOnAttempt(1);
        auto failed = AcquireClassDefaults(acquired.Value(), allocator);
        registryAllocator.DisableFailure();
        CHECK(!failed && failed.Error() == ErrorCode::OutOfMemory);
        CHECK(AcquireClassDefaults(acquired.Value(), allocator));
        acquired.Value().Reset();
        CHECK(registration.Unregister());
        CHECK(types.Shutdown());
    }
}

// 다른 스레드가 만든 레코드를 이 스레드가 받는다(builder 한 번 — 생성 잠금·다시 보기).
TEST(ClassDefaults_PublishedAcrossThreads) {
    SystemAllocator allocator;
    DefaultsFixture fixture(allocator);
    TypeLease lease = fixture.Lease(TypeIdOf<DefaultsHolder>());
    struct Worker {
        const TypeLease* lease = nullptr;
        CountingBuild* build = nullptr;
        const ClassDefaults* result = nullptr;
    };
    CountingBuild build;
    Worker worker{&lease, &build, nullptr};
    platform::Thread thread;
    auto entry = [](void* user) noexcept {
        auto& self = *static_cast<Worker*>(user);
        auto resolved = self.lease->ResolveClassDefaults(&CountingBuilder, self.build);
        self.result = resolved ? resolved.Value() : nullptr;
    };
    REQUIRE(thread.Start(entry, &worker) == platform::ThreadStatus::Success);
    REQUIRE(thread.Join() == platform::ThreadStatus::Success);
    REQUIRE(worker.result != nullptr);
    auto here = lease.ResolveClassDefaults(&CountingBuilder, &build);
    REQUIRE(here);
    CHECK(here.Value() == worker.result && build.calls == 1);
    CHECK(test::graph::SameBytes(here.Value()->Record(ClassDefaultsConfiguration::Editor),
                                 Span<const uint8>(build.bytes, 1)));
}

// 경로 조회: 필드·비Atomic struct 멤버·두 단계 멤버는 payload, Atomic struct 통째는 payload이고 그
// 멤버는 InvalidArgument, 원소 단계(정적 배열·배열)는 Unsupported, cooked의 EditorOnly 필드·멤버는
// NotFound, struct가 아닌 값 뒤 단계는 TypeMismatch, 빈 경로는 InvalidArgument. 에디터 데이터가
// 없는 빌드에는 EditorOnly 필드·멤버가 없어 경로 해석이 NotFound다.
TEST(ClassDefaults_FindDefaultPayload) {
    SystemAllocator allocator;
    DefaultsFixture fixture(allocator);
    TypeLease lease = fixture.Lease(TypeIdOf<DefaultsHolder>());
    auto defaults = AcquireClassDefaults(lease, allocator);
    REQUIRE(defaults);
    const ClassDefaults& record = *defaults.Value();
    const auto find = [&](StringView text, ClassDefaultsConfiguration configuration) noexcept {
        PropertyPathBuffer path;
        if (!ParsePropertyPath(lease, text, path)) {
            platform::Fatal("test path parse failed");
        }

        return FindDefaultPayload(lease, record, path, configuration, allocator);
    };
    constexpr auto Editor = ClassDefaultsConfiguration::Editor;
    constexpr auto Cooked = ClassDefaultsConfiguration::Cooked;
    // count = 42(부호 있는 정수는 폭과 무관하게 I64 LE — FieldValueWire.h).
    auto count = find("count", Editor);
    REQUIRE(count);
    CHECK(count.Value().wire == static_cast<uint32>(WireType::I64) &&
          count.Value().bytes.Size() == 8 && count.Value().bytes[0] == 42);
    auto member = find("point.x", Editor);
    REQUIRE(member);
    CHECK(member.Value().bytes.Size() == 8 && member.Value().bytes[0] == 3);
    auto deep = find("nest.inner.x", Editor);
    REQUIRE(deep);
    CHECK(deep.Value().bytes[0] == 3);
    auto atomic = find("pair", Editor);
    CHECK(atomic && atomic.Value().wire == static_cast<uint32>(WireType::Record));
    CHECK(find("pair.u", Editor).Error() == ErrorCode::InvalidArgument);
    CHECK(find("fixed[1]", Editor).Error() == ErrorCode::Unsupported);
#if ROCKS_WITH_EDITOR_DATA
    CHECK(find("editorValue", Cooked).Error() == ErrorCode::NotFound);
    CHECK(find("point.note", Cooked).Error() == ErrorCode::NotFound);
    CHECK(find("point.note", Editor));
#else
    const StringView editorOnly[] = {"editorValue", "point.note"};
    for (StringView one : editorOnly) {
        PropertyPathBuffer missing;
        CHECK(ParsePropertyPath(lease, one, missing).Error() == ErrorCode::NotFound);
    }
#endif
    CHECK(find("count", Cooked));
    PropertyPathBuffer empty;
    CHECK(FindDefaultPayload(lease, record, empty, Editor, allocator).Error() ==
          ErrorCode::InvalidArgument);
}

// 전부 만들기: 구체 클래스마다 한 번(추상은 빠진다), 실패도 진단과 함께 넘긴다.
TEST(ClassDefaults_ForEach) {
    SystemAllocator allocator;
    DefaultsFixture fixture(allocator);
    struct Seen {
        bool holder = false;
        bool abstract = false;
        bool counterFailed = false;
        usize total = 0;
    } seen;
    auto visited = ForEachClassDefaults(
        fixture.types, allocator,
        [](void* user, TypeId type, const ClassDefaults* defaults,
           const ClassDefaultsDiagnostic& diagnostic) noexcept {
            auto& state = *static_cast<Seen*>(user);
            ++state.total;
            state.holder = state.holder || (type == TypeIdOf<DefaultsHolder>() && defaults);
            state.abstract = state.abstract || type == TypeIdOf<DefaultsAbstractBase>();
            state.counterFailed = state.counterFailed ||
                                  (type == TypeIdOf<DefaultsCounter>() && defaults == nullptr &&
                                   diagnostic.reason == ClassDefaultsReason::NonDeterministic);
            return Result<void>::Success();
        },
        &seen);
    CHECK(visited);
    CHECK(seen.holder && !seen.abstract && seen.counterFailed && seen.total > 3);
}

// 레코드 유무 분류(A5c — RuntimeClassMetadata 'A5c 지문 연결'): 생성 클래스는 Present(레코드),
// 추상·불완전 레이아웃·손 함수표는 WithoutRecord(이유 그대로), 비결정 생성자는 Failed. 이유
// 이름은 진단 출력용 영어 이름이다. 할당 실패(기억하지 않음)는 분류가 아니라 오류다.
TEST(ClassDefaults_Availability) {
    SystemAllocator allocator;
    DefaultsFixture fixture(allocator);
    auto manual = RegisterManual(fixture.types, ManualType, true);
    auto incomplete = RegisterManual(fixture.types, IncompleteType, false);
    REQUIRE(manual && incomplete);
    const auto classify = [&](TypeId type) noexcept {
        TypeLease lease = fixture.Lease(type);
        return ClassifyClassDefaults(lease, allocator);
    };
    auto holder = classify(TypeIdOf<DefaultsHolder>());
    REQUIRE(holder);
    CHECK(holder.Value().availability == ClassDefaultsAvailability::Present &&
          holder.Value().defaults != nullptr);
    const struct {
        TypeId type;
        ClassDefaultsAvailability availability;
        ClassDefaultsReason reason;
    } cases[] = {
        {TypeIdOf<DefaultsAbstractBase>(), ClassDefaultsAvailability::WithoutRecord,
         ClassDefaultsReason::Abstract},
        {IncompleteType, ClassDefaultsAvailability::WithoutRecord,
         ClassDefaultsReason::IncompleteLayout},
        {ManualType, ClassDefaultsAvailability::WithoutRecord, ClassDefaultsReason::ManualFields},
        {TypeIdOf<DefaultsCounter>(), ClassDefaultsAvailability::Failed,
         ClassDefaultsReason::NonDeterministic},
    };
    for (const auto& one : cases) {
        auto status = classify(one.type);
        REQUIRE(status);
        CHECK(status.Value().availability == one.availability &&
              status.Value().defaults == nullptr && status.Value().diagnostic.reason == one.reason);
        CHECK(IsClassWithoutDefaults(one.reason) ==
              (one.availability == ClassDefaultsAvailability::WithoutRecord));
    }

    CHECK(StringView(ClassDefaultsReasonName(ClassDefaultsReason::ManualFields)) ==
          StringView("ManualFields"));
    CHECK(StringView(ClassDefaultsReasonName(ClassDefaultsReason::NonDeterministic)) ==
          StringView("NonDeterministic"));
    CHECK(StringView(ClassDefaultsReasonName(static_cast<ClassDefaultsReason>(200))) ==
          StringView("Unknown"));

    // 할당 실패는 기억하지 않으므로 분류가 아니라 오류다(DefaultsVirtual은 아직 레코드가 없다).
    {
        TypeLease lease = fixture.Lease(TypeIdOf<DefaultsVirtual>());
        test::NFailAllocator failing(allocator);
        failing.FailOnAttempt(1);
        auto status = ClassifyClassDefaults(lease, failing);
        failing.DisableFailure();
        CHECK(!status && status.Error() == ErrorCode::OutOfMemory);
    }

    CHECK(fixture.types.Unregister(Move(incomplete.Value())));
    CHECK(fixture.types.Unregister(Move(manual.Value())));
}

namespace {

// FindChangedFields 결과를 쉼표로 이은 텍스트 경로로 만든다(실패면 거짓).
bool ChangedText(Allocator& allocator, Allocator& scratch, DefaultsFixture& fixture,
                 ObjectRegistry& objects, ObjectHandle handle, TypeId type, String& out) noexcept {
    Array<PropertyPathBuffer> changed(scratch);
    if (!FindChangedFields(objects, objects.OwnerAccess(), handle, scratch, changed)) {
        return changed.IsEmpty() && false;
    }

    const TypeLease lease = fixture.Lease(type);
    for (const PropertyPathBuffer& path : changed) {
        String one(allocator);
        if (!FormatPropertyPath(lease, path.View(), one) ||
            (!out.IsEmpty() && !out.TryAppend(",")) || !out.TryAppend(one.View())) {
            return false;
        }
    }

    return true;
}

// 기준과 다르게 고친 DefaultsHolder다(값·-0.0 비트·비Atomic 멤버 잎·Atomic 통째·배열·강한 참조·
// weak 참조).
struct ChangedScene {
    ChangedScene(DefaultsFixture& fixture, Allocator& allocator) noexcept
        : objects(allocator, fixture.types, {0x4348, 1}) {
        const auto access = objects.OwnerAccess();
        auto holder = objects.NewObject<DefaultsHolder>(access, TypeIdOf<DefaultsHolder>());
        auto linked = objects.NewObject<DefaultsHolder>(access, TypeIdOf<DefaultsHolder>());
        auto watched = objects.NewObject<DefaultsHolder>(access, TypeIdOf<DefaultsHolder>());
        REQUIRE(holder && linked && watched);
        handle = holder.Value().Handle();
        weakTarget = watched.Value().Handle();
        root = Move(holder.Value());
        link = Move(linked.Value());
        watch = Move(watched.Value());
    }

    void Change() noexcept {
        auto borrowed = objects.ResolveForWrite<DefaultsHolder>(objects.OwnerAccess(), handle);
        REQUIRE(borrowed);
        auto value = borrowed.Value().Get();
        REQUIRE(value);
        DefaultsHolder& holder = *value.Value();
        holder.count = 1;
        holder.precise = 0.0;
        holder.point.x = 30;
        holder.pair.u = 1;
        REQUIRE(holder.values.TryPushBack(5));
        holder.weak = WeakObjectRef<Object>(weakTarget);
        REQUIRE(objects.SetReference(objects.OwnerAccess(), handle, holder.link, link.Handle()));
    }

    void Shutdown() noexcept {
        root.Reset();
        link.Reset();
        watch.Reset();
        CHECK(objects.Shutdown(objects.OwnerAccess()));
    }

    ObjectRegistry objects;
    ObjectHandle handle{};
    ObjectHandle weakTarget{};
    RootRef<DefaultsHolder> root;
    RootRef<DefaultsHolder> link;
    RootRef<DefaultsHolder> watch;
};

constexpr StringView ChangedAll = "count,precise,point.x,pair,values,link,weak";

// 쉼표로 이은 경로 목록 둘이 같은 집합인지다(결과는 TypeSchema 필드 순서 — 선언 순서가 아니라 필드
// id 순서라 집합으로 비교한다).
bool SamePathSet(StringView actual, StringView expected) noexcept {
    const auto count = [](StringView text) noexcept {
        usize items = text.IsEmpty() ? 0 : 1;
        for (usize index = 0; index < text.ByteCount(); ++index) {
            items += text.Data()[index] == ',' ? 1 : 0;
        }

        return items;
    };
    if (count(actual) != count(expected)) {
        return false;
    }

    usize start = 0;
    for (usize index = 0; index <= expected.ByteCount(); ++index) {
        if (index != expected.ByteCount() && expected.Data()[index] != ',') {
            continue;
        }

        const StringView item = expected.SliceBytes(start, index - start);
        bool found = false;
        usize from = 0;
        for (usize at = 0; at <= actual.ByteCount(); ++at) {
            if (at != actual.ByteCount() && actual.Data()[at] != ',') {
                continue;
            }

            found = found || actual.SliceBytes(from, at - from) == item;
            from = at + 1;
        }

        if (!found) {
            return false;
        }

        start = index + 1;
    }

    return true;
}

} // namespace

// 기준과 다른 필드(RuntimeClassMetadata 'A5b2', 그 함수 주석): 새 객체는 없음, 값·-0.0(+0.0은
// 비트가 다르다)·비Atomic 멤버 잎·Atomic 통째·배열·강한 참조·weak 참조가 나오고(TypeSchema 순서),
// 죽은 weak 대상은 null(기준)과 같다. 레코드 실패 타입(NonDeterministic)은 그 오류이고 out은 빈다.
TEST(ClassDefaults_FindChangedFields) {
    SystemAllocator allocator;
    DefaultsFixture fixture(allocator);
    {
        ChangedScene scene(fixture, allocator);
        const TypeId type = TypeIdOf<DefaultsHolder>();
        String fresh(allocator);
        CHECK(ChangedText(allocator, allocator, fixture, scene.objects, scene.handle, type, fresh));
        CHECK(fresh.IsEmpty());
        scene.Change();
        String changed(allocator);
        CHECK(
            ChangedText(allocator, allocator, fixture, scene.objects, scene.handle, type, changed));
        CHECK(SamePathSet(changed.View(), ChangedAll));

        // weak 대상을 놓고 거두면 그 필드는 기준(null)과 같다.
        scene.watch.Reset();
        REQUIRE(scene.objects.Collect(scene.objects.OwnerAccess()));
        String collected(allocator);
        CHECK(ChangedText(allocator, allocator, fixture, scene.objects, scene.handle, type,
                          collected));
        CHECK(SamePathSet(collected.View(), "count,precise,point.x,pair,values,link"));

        auto counter = scene.objects.NewObject<DefaultsCounter>(scene.objects.OwnerAccess(),
                                                                TypeIdOf<DefaultsCounter>());
        REQUIRE(counter);
        Array<PropertyPathBuffer> out(allocator);
        auto failed = FindChangedFields(scene.objects, scene.objects.OwnerAccess(),
                                        counter.Value().Handle(), allocator, out);
        CHECK(!failed && failed.Error() == ErrorCode::InvalidArgument && out.IsEmpty());
        counter.Value().Reset();
        scene.Shutdown();
    }
}

// FindChangedFields 할당 실패 전수: scratch의 n번째 할당이 실패하면 OutOfMemory이고 out은 빈다.
// 실패가 없으면 기준과 같은 목록이다.
TEST(ClassDefaults_FindChangedAllocationFailures) {
    SystemAllocator allocator;
    DefaultsFixture fixture(allocator);
    {
        ChangedScene scene(fixture, allocator);
        scene.Change();
        uint32 failures = 0;
        for (uint64 attempt = 1;; ++attempt) {
            test::NFailAllocator failing(allocator);
            failing.FailOnAttempt(attempt);
            Array<PropertyPathBuffer> out(failing);
            auto found = FindChangedFields(scene.objects, scene.objects.OwnerAccess(), scene.handle,
                                           failing, out);
            const bool exhausted = failing.Attempts() < attempt;
            failing.DisableFailure();
            if (exhausted) {
                CHECK(found && out.Size() == 7);
                break;
            }

            CHECK(!found && found.Error() == ErrorCode::OutOfMemory && out.IsEmpty());
            ++failures;
        }

        CHECK(failures > 0);
        scene.Shutdown();
    }
}

namespace {

// 런타임 참조 칸 필드 하나를 더한 손 함수표 파생이다(Sparks host와 같은 배치 — Docs/Design/
// ExternalFieldStorage.ko.md XF-D35). base의 펼친 필드·함수표와 선언 subobject 표를 그대로 싣는다.
constexpr TypeId SlotHolderType{0x534C4F54, 1};
constexpr TypeId SlotVirtualType{0x534C4F54, 2};
constexpr TypeId SlotOwnerType{0x534C4F54, 3};
constexpr TypeId RefusingOwnerType{0x534C4F54, 4};
constexpr Guid SlotFieldId{0x534C4F54, 0x10};

struct SlotTables {
    explicit SlotTables(Allocator& allocator) noexcept : fields(allocator), fieldOps(allocator) {
    }

    Array<FieldSchema> fields;
    Array<RuntimeFieldOps> fieldOps;
};

using SubobjectHook = Result<void> (*)(SubobjectDefaultsContext&) noexcept;

Result<TypeRegistrationToken> RegisterWithSlot(TypeRegistry& types, TypeId base, TypeId type,
                                               SlotTables& tables,
                                               SubobjectHook hook = nullptr) noexcept {
    using Out = Result<TypeRegistrationToken>;
    auto lease = types.Acquire(base);
    if (!lease) {
        return Out::Failure(lease.Error());
    }

    const TypeSchema& baseSchema = lease.Value().Schema();
    const RuntimeTypeOps& baseOps = lease.Value().Ops();
    for (const FieldSchema& field : baseSchema.fields) {
        if (!tables.fields.TryPushBack(field)) {
            return Out::Failure(ErrorCode::OutOfMemory);
        }
    }

    for (const RuntimeFieldOps& field : baseOps.fields) {
        if (!tables.fieldOps.TryPushBack(field)) {
            return Out::Failure(ErrorCode::OutOfMemory);
        }
    }

    static constexpr char SlotName[] = {'s', 'l', 'o', 't'};
    FieldSchema slot;
    slot.id = SlotFieldId;
    slot.kind = FieldKind::ObjectReference;
    slot.flags = static_cast<uint32>(FieldFlags::ReadOnly);
    slot.name = Span<const char>(SlotName, sizeof(SlotName));
    slot.value = ValueType{ValueKind::ObjectReference, base};
    if (!tables.fields.TryPushBack(slot) ||
        !tables.fieldOps.TryPushBack(MakeReferenceSlotFieldOps(SlotFieldId, 0))) {
        return Out::Failure(ErrorCode::OutOfMemory);
    }

    static constexpr char TypeName[] = {'S', 'l', 'o', 't', 't', 'e', 'd'};
    TypeSchema schema = baseSchema;
    schema.id = type;
    schema.version = 1;
    schema.name = Span<const char>(TypeName, sizeof(TypeName));
    schema.baseType = base;
    schema.fields = tables.fields.View();
    schema.toolName = {};
    schema.functions = {};
    RuntimeTypeOps ops;
    ops.size = baseOps.size;
    ops.alignment = baseOps.alignment;
    ops.nativeType = baseOps.nativeType;
    ops.nativeBaseType = baseOps.nativeType;
    ops.construct = baseOps.construct;
    ops.destroy = baseOps.destroy;
    ops.trace = baseOps.trace;
    ops.referenceLayout = baseOps.referenceLayout;
    ops.parallelTraceSafe = baseOps.parallelTraceSafe;
    ops.fields = tables.fieldOps.View();
    ops.referenceSlotCount = 1;
    ops.hasStrongReferences = true;
    ops.completeFieldLayout = baseOps.completeFieldLayout;
    ops.ancestorFieldLayout = baseOps.ancestorFieldLayout;
    ops.generatedFieldCodecs = true;
    ops.events = baseOps.events;
    ops.subobjects = baseOps.subobjects;
    ops.subobjectListAccess = baseOps.subobjectListAccess;
    ops.subobjectRootAccess = baseOps.subobjectRootAccess;
    ops.subobjectAttachAccess = baseOps.subobjectAttachAccess;
    ops.editHooks = baseOps.editHooks;
    ops.initSubobjectDefaults = hook;
    return types.Register(schema, Move(ops));
}

// 기록 모드 hook이 쓰는 문맥이다(hook 인자로 받을 수 없어 시험이 잠시 맡긴다).
struct RawHookInput {
    Allocator* allocator = nullptr;
    ObjectRegistry* registry = nullptr;
    const TypeLease* part = nullptr;
    const PropertyPathBuffer* path = nullptr;
    uint32 recordCalls = 0;
    bool written = false;
};

RawHookInput* rawHookInput = nullptr;

// 선언 subobject plain(SubobjectPart — 표 세 번째)의 count를 덮는다. 기록 모드(Transaction()
// null)는 Registry 밖 임시 인스턴스라 PathTarget::Raw로 쓰고, instancing 모드는 staged 쓰기다.
Result<void> RawCountHook(SubobjectDefaultsContext& context) noexcept {
    constexpr usize PlainIndex = 2;
    constexpr int32 HookCount = 5;
    RawHookInput& input = *rawHookInput;
    FieldValue value(*input.allocator);
    value.kind = ValueKind::Int32;
    value.signedInteger = HookCount;
    const ObjectAccessContext access = input.registry->OwnerAccess();
    if (context.Transaction() != nullptr) {
        return PathWrite(
            *input.registry, access,
            PathTarget::Staged(*context.Transaction(), context.SubobjectHandle(PlainIndex)),
            input.path->View(), value);
    }

    ++input.recordCalls;
    auto written = PathWrite(*input.registry, access,
                             PathTarget::Raw(*context.Subobject(PlainIndex), *input.part),
                             input.path->View(), value);
    input.written = static_cast<bool>(written);
    return written;
}

// 기록 모드를 쓰지 못하는 hook이다(instancing 모드는 아무것도 하지 않는다).
Result<void> RefusingRecordHook(SubobjectDefaultsContext& context) noexcept {
    return context.Transaction() == nullptr ? Result<void>::Failure(ErrorCode::Unsupported)
                                            : Result<void>::Success();
}

// Registry 밖 객체 하나다(그 타입 함수표로 만들고 지운다).
class RawObject {
public:
    RawObject(Allocator& allocator, const TypeLease& lease) noexcept
        : allocator_(allocator), lease_(lease) {
        const RuntimeTypeOps& ops = lease.Ops();
        auto memory = allocator.Allocate(ops.size, ops.alignment);
        if (!memory) {
            platform::Fatal("test raw object allocation failed");
        }

        memory_ = memory.Value();
        object_ = ops.construct(memory_, allocator);
    }

    RawObject(const RawObject&) = delete;
    RawObject& operator=(const RawObject&) = delete;

    ~RawObject() {
        lease_.Ops().destroy(object_);
        if (!allocator_.Deallocate(memory_)) {
            platform::Fatal("test raw object storage ownership mismatch");
        }
    }

    template <class T>
    T& As() noexcept {
        return *static_cast<T*>(object_);
    }

    Object& Get() noexcept {
        return *object_;
    }

private:
    Allocator& allocator_;
    const TypeLease& lease_;
    void* memory_ = nullptr;
    Object* object_ = nullptr;
};

FieldValue RawInt(Allocator& allocator, int32 number) noexcept {
    FieldValue value(allocator);
    value.kind = ValueKind::Int32;
    value.signedInteger = number;
    return value;
}

FieldValue RawNullReference(Allocator& allocator, ValueKind kind) noexcept {
    FieldValue value(allocator);
    value.kind = kind;
    value.present = true;
    value.reference = ObjectHandle{};
    return value;
}

} // namespace

// 런타임 참조 칸이 있는 손 함수표 파생도 레코드가 있다(32.57절 c5b3-D1·D2): 임시 인스턴스는
// Registry와 같은 저장소 배치(native 크기 뒤 칸)에 칸을 null로 채우고, 칸 필드는 null 참조로 쓴다.
// 레코드는 같은 타입 Registry 객체의 그래프 저장 Record와 같다(editor·cooked). 레코드 만들기는 기반
// 위치를 기록하지 않는다(타입 레코드의 첫 기록은 Registry 첫 생성 몫 — GC 참조 위치 표). vfptr가
// 있는 base(저장소 시작 ≠ Object 기반일 수 있다)도 같다.
TEST(ClassDefaults_ReferenceSlotTypeHasRecord) {
    SystemAllocator allocator;
    DefaultsFixture fixture(allocator);
    const TypeId bases[] = {TypeIdOf<DefaultsHolder>(), TypeIdOf<DefaultsVirtual>()};
    const TypeId derived[] = {SlotHolderType, SlotVirtualType};
    for (usize index = 0; index < 2; ++index) {
        SlotTables tables(allocator);
        auto token = RegisterWithSlot(fixture.types, bases[index], derived[index], tables);
        REQUIRE(token);
        {
            TypeLease lease = fixture.Lease(derived[index]);
            ClassDefaultsDiagnostic why;
            auto defaults = AcquireClassDefaults(lease, allocator, &why);
            REQUIRE(defaults);
            CHECK(why.reason == ClassDefaultsReason::None);
            CHECK(lease.ObjectOffset() == TypeLease::NoObjectOffset);
            const ClassDefaults& record = *defaults.Value();
            const TypeSchema& schema = lease.Schema();
            auto reader =
                RecordReader::Open(allocator, record.Record(ClassDefaultsConfiguration::Editor),
                                   schema.id, schema.version, schema.version);
            REQUIRE(reader);
            CHECK(reader.Value().Find(SlotFieldId).IsOk());
            ObjectRegistry objects(allocator, fixture.types, {0x534C, 1 + uint32(index)});
            {
                auto created =
                    objects.NewObject<DefaultsHolder>(objects.OwnerAccess(), derived[index]);
                REQUIRE(created);
                CHECK(lease.ObjectOffset() != TypeLease::NoObjectOffset);
                const Array<uint8> editorGraph =
                    SaveOne(allocator, objects, created.Value().Handle(), 0);
                const Array<uint8> cookedGraph =
                    SaveOne(allocator, objects, created.Value().Handle(), EditorOnlyBit);
                CHECK(test::graph::SameBytes(record.Record(ClassDefaultsConfiguration::Editor),
                                             NodeRecord(editorGraph.View())));
                CHECK(test::graph::SameBytes(record.Record(ClassDefaultsConfiguration::Cooked),
                                             NodeRecord(cookedGraph.View())));
                created.Value().Reset();
            }

            CHECK(objects.Shutdown(objects.OwnerAccess()));
        }

        CHECK(fixture.types.Unregister(Move(token.Value())));
    }
}

// 칸 있는 소유 클래스도 선언 subobject 레코드가 있다(32.57절 c5b3-D1). 파생 hook은 기록 모드에서
// Registry 밖 subobject에 PathTarget::Raw로 쓰고(c5b3-D3), 그 값이 레코드에 남는다 — 덮지 않은
// 항목은 base 소유 클래스의 레코드와 같다.
TEST(ClassDefaults_ReferenceSlotOwnerSubobjectRecords) {
    SystemAllocator allocator;
    DefaultsFixture fixture(allocator);
    SlotTables tables(allocator);
    auto token = RegisterWithSlot(fixture.types, TypeIdOf<SubobjectOwner>(), SlotOwnerType, tables,
                                  &RawCountHook);
    REQUIRE(token);
    {
        ObjectRegistry objects(allocator, fixture.types, {0x534C, 9});
        TypeLease part = fixture.Lease(TypeIdOf<SubobjectPart>());
        PropertyPathBuffer path;
        REQUIRE(ParsePropertyPath(part, "count", path));
        RawHookInput input;
        input.allocator = &allocator;
        input.registry = &objects;
        input.part = &part;
        input.path = &path;
        rawHookInput = &input;
        TypeLease owner = fixture.Lease(SlotOwnerType);
        TypeLease baseOwner = fixture.Lease(TypeIdOf<SubobjectOwner>());
        ClassDefaultsDiagnostic why;
        auto entries = AcquireSubobjectDefaults(owner, allocator, &why);
        REQUIRE(entries);
        CHECK(why.reason == ClassDefaultsReason::None);
        // 두 벌 대조라 기록 모드 hook이 두 번 불리고 두 번 다 썼다.
        CHECK(input.recordCalls == 2);
        CHECK(input.written);
        auto baseEntries = AcquireSubobjectDefaults(baseOwner, allocator);
        REQUIRE(entries.Value().Size() == 3);
        REQUIRE(baseEntries && baseEntries.Value().Size() == 3);
        const auto editor = ClassDefaultsConfiguration::Editor;
        CHECK(test::graph::SameBytes(entries.Value()[0].Record(editor),
                                     baseEntries.Value()[0].Record(editor)));
        CHECK(test::graph::SameBytes(entries.Value()[1].Record(editor),
                                     baseEntries.Value()[1].Record(editor)));
        CHECK(!test::graph::SameBytes(entries.Value()[2].Record(editor),
                                      baseEntries.Value()[2].Record(editor)));
        // 덮은 레코드는 count 5를 담은 SubobjectPart 객체의 그래프 저장 Record와 같다.
        {
            auto made =
                objects.NewObject<SubobjectPart>(objects.OwnerAccess(), TypeIdOf<SubobjectPart>());
            REQUIRE(made);
            REQUIRE(PathWrite(objects, objects.OwnerAccess(), made.Value().Handle(), path.View(),
                              RawInt(allocator, 5)));
            const Array<uint8> graph = SaveOne(allocator, objects, made.Value().Handle(), 0);
            CHECK(test::graph::SameBytes(entries.Value()[2].Record(editor),
                                         NodeRecord(graph.View())));
            made.Value().Reset();
        }

        rawHookInput = nullptr;
        CHECK(objects.Shutdown(objects.OwnerAccess()));
    }

    CHECK(fixture.types.Unregister(Move(token.Value())));
}

// 기록 모드를 못 쓰는 hook(Unsupported)의 소유 클래스는 선언 subobject 레코드가 없는 정상 타입이다
// (SubobjectHookUnsupported — 진단 타입은 소유 클래스, 32.57절 c5b3-D4). 실패는 기억한다.
TEST(ClassDefaults_RefusingSubobjectHookHasNoRecord) {
    SystemAllocator allocator;
    DefaultsFixture fixture(allocator);
    SlotTables tables(allocator);
    auto token = RegisterWithSlot(fixture.types, TypeIdOf<SubobjectOwner>(), RefusingOwnerType,
                                  tables, &RefusingRecordHook);
    REQUIRE(token);
    {
        TypeLease owner = fixture.Lease(RefusingOwnerType);
        for (uint32 round = 0; round < 2; ++round) {
            ClassDefaultsDiagnostic why;
            auto entries = AcquireSubobjectDefaults(owner, allocator, &why);
            CHECK(!entries && entries.Error() == ErrorCode::Unsupported);
            CHECK(why.reason == ClassDefaultsReason::SubobjectHookUnsupported);
            CHECK(why.type == RefusingOwnerType);
        }

        CHECK(IsClassWithoutDefaults(ClassDefaultsReason::SubobjectHookUnsupported));
        CHECK(StringView(ClassDefaultsReasonName(ClassDefaultsReason::SubobjectHookUnsupported)) ==
              StringView("SubobjectHookUnsupported"));
        // 클래스 레코드는 hook과 무관하게 있다(칸 필드는 null).
        auto defaults = AcquireClassDefaults(owner, allocator);
        CHECK(defaults);
    }

    CHECK(fixture.types.Unregister(Move(token.Value())));
}

// Registry 밖 객체 경로(PathTarget::Raw — 32.57절 c5b3-D3)는 staged와 같은 생성 쓰기다: 단일 값·
// struct 멤버 쓰기와 읽기가 되고 ReadOnly 필드·멤버도 쓴다. 강한·weak 참조와 강한 참조를 담은
// struct 쓰기, 런타임 참조 칸 필드(경로 thunk 없음)는 Unsupported이고 값은 그대로다.
TEST(PropertyPath_RawTargetRules) {
    SystemAllocator allocator;
    DefaultsFixture fixture(allocator);
    SlotTables tables(allocator);
    auto token =
        RegisterWithSlot(fixture.types, TypeIdOf<DefaultsHolder>(), SlotHolderType, tables);
    REQUIRE(token);
    {
        ObjectRegistry objects(allocator, fixture.types, {0x534C, 10});
        const ObjectAccessContext access = objects.OwnerAccess();
        TypeLease holderLease = fixture.Lease(TypeIdOf<DefaultsHolder>());
        TypeLease revertLease = fixture.Lease(TypeIdOf<DefaultsRevert>());
        TypeLease slotLease = fixture.Lease(SlotHolderType);
        RawObject holder(allocator, holderLease);
        RawObject revert(allocator, revertLease);
        const auto write = [&](RawObject& target, const TypeLease& lease, const char* text,
                               const FieldValue& value) noexcept -> Result<void> {
            PropertyPathBuffer path;
            if (auto parsed = ParsePropertyPath(lease, text, path); !parsed) {
                return Result<void>::Failure(parsed.Error());
            }

            return PathWrite(objects, access, PathTarget::Raw(target.Get(), lease), path.View(),
                             value);
        };
        REQUIRE(write(holder, holderLease, "count", RawInt(allocator, 7)));
        REQUIRE(write(holder, holderLease, "point.x", RawInt(allocator, 9)));
        CHECK(holder.As<DefaultsHolder>().count == 7);
        CHECK(holder.As<DefaultsHolder>().point.x == 9);
        {
            PropertyPathBuffer path;
            REQUIRE(ParsePropertyPath(holderLease, "count", path));
            FieldValue read(allocator);
            REQUIRE(PathRead(objects, access, PathTarget::Raw(holder.Get(), holderLease),
                             path.View(), read));
            CHECK(read.signedInteger == 7);
        }

        REQUIRE(write(revert, revertLease, "sealed", RawInt(allocator, 4)));
        REQUIRE(write(revert, revertLease, "guarded.locked", RawInt(allocator, 6)));
        CHECK(revert.As<DefaultsRevert>().sealed == 4);
        CHECK(revert.As<DefaultsRevert>().guarded.locked == 6);
        const auto unsupported = [](const Result<void>& result) noexcept {
            return !result && result.Error() == ErrorCode::Unsupported;
        };
        CHECK(unsupported(write(holder, holderLease, "link",
                                RawNullReference(allocator, ValueKind::ObjectReference))));
        CHECK(unsupported(write(holder, holderLease, "weak",
                                RawNullReference(allocator, ValueKind::WeakObjectReference))));
        CHECK(unsupported(write(revert, revertLease, "bag.anchor",
                                RawNullReference(allocator, ValueKind::ObjectReference))));
        {
            RawObject slotted(allocator, slotLease);
            CHECK(unsupported(write(slotted, slotLease, "slot",
                                    RawNullReference(allocator, ValueKind::ObjectReference))));
        }

        // 상자 붙이기도 쓰기다: 값 struct 상자는 붙고, weak 참조 상자는 Unsupported다.
        const auto attach = [&](const char* text) noexcept -> Result<void> {
            PropertyPathBuffer path;
            if (auto parsed = ParsePropertyPath(holderLease, text, path); !parsed) {
                return Result<void>::Failure(parsed.Error());
            }

            const PathTarget target = PathTarget::Raw(holder.Get(), holderLease);
            DetachedValue box(allocator);
            if (auto detached = PathDetach(objects, access, target, path.View(), box); !detached) {
                return detached;
            }

            PreparedAttach prepared;
            if (auto located =
                    PathPrepareAttach(objects, access, target, path.View(), box, prepared);
                !located) {
                return located;
            }

            return prepared.Publish();
        };
        CHECK(attach("point"));
        CHECK(holder.As<DefaultsHolder>().point.x == 9);
        CHECK(unsupported(attach("weak")));
        // InstancedStruct 통째 상자는 담긴 타입을 경로가 모른다.
        CHECK(unsupported(attach("payload")));

        CHECK(holder.As<DefaultsHolder>().count == 7);
        CHECK(objects.Shutdown(access));
    }

    CHECK(fixture.types.Unregister(Move(token.Value())));
}

} // namespace class_defaults_tests_file
