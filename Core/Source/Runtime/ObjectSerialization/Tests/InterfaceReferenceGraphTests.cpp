#include <ReflectionTestFixtures/InterfaceFixture.generated.h>
#include <Core/Memory/SystemAllocator.h>
#include <Object/ConstructionContext.h>
#include <Object/ObjectRegistry.h>
#include <Object/PropertyPath.h>
#include <Object/TypeRegistry.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <TestSupport/Test.h>

// interface 대상 참조의 그래프 저장·로드 시험이다(Docs/Design/ScriptRuntime/09-EI2f10.ko.md
// f10-D1·D3): 손 함수표 런타임 타입(InterfaceFree 파생)의 참조 칸 필드가
// interface(IFixtureRanked)를 기대한다. 칸 쓰기는 구현 객체(기반이 구현한 파생 포함)만 받고, 그래프
// 저장·로드(내부 대상)가 구현 객체를 왕복하며, 외부 import는 선언 타입이 interface를 구현해야
// 연결된다(구현하지 않는 선언 타입은 1단계 양립 검사가 TypeMismatch).
using namespace rocks;
using reflection_fixture::IFixtureRanked;
using reflection_fixture::IFixtureScored;
using reflection_fixture::InterfaceFree;
using reflection_fixture::ScoreKeeper;
using reflection_fixture::ScoreKeeperChild;

namespace interface_reference_graph_tests_file {

namespace {

constexpr TypeId HolderType{0x49524748, 1};
constexpr Guid RankedField{0x49524746, 1};
constexpr char RankedName[] = "ranked";

// InterfaceFree를 손 함수표로 베끼고 IFixtureRanked 대상 참조 칸 필드 하나를 더한 타입이다.
struct HolderTables {
    explicit HolderTables(Allocator& allocator) noexcept : fields(allocator), fieldOps(allocator) {
    }

    Array<FieldSchema> fields;
    Array<RuntimeFieldOps> fieldOps;
    TypeSchema schema;
    RuntimeTypeOps ops;
};

bool MakeHolder(const TypeLease& base, HolderTables& out) noexcept {
    const TypeSchema& baseSchema = base.Schema();
    const RuntimeTypeOps& baseOps = base.Ops();
    for (const FieldSchema& field : baseSchema.fields) {
        if (!out.fields.TryPushBack(field)) {
            return false;
        }
    }

    for (const RuntimeFieldOps& field : baseOps.fields) {
        if (!out.fieldOps.TryPushBack(field)) {
            return false;
        }
    }

    FieldSchema ranked;
    ranked.id = RankedField;
    ranked.kind = FieldKind::ObjectReference;
    ranked.flags = static_cast<uint32>(FieldFlags::ReadOnly);
    ranked.name = Span<const char>(RankedName, sizeof(RankedName) - 1);
    ranked.value = ValueType{ValueKind::ObjectReference, TypeIdOf<IFixtureRanked>()};
    if (!out.fields.TryPushBack(ranked) ||
        !out.fieldOps.TryPushBack(MakeReferenceSlotFieldOps(RankedField, 0))) {
        return false;
    }

    out.schema.id = HolderType;
    out.schema.version = 1;
    out.schema.name = Span<const char>("RankedHolder", 12);
    out.schema.baseType = baseSchema.id;
    out.schema.fields = out.fields.View();
    out.ops.size = baseOps.size;
    out.ops.alignment = baseOps.alignment;
    out.ops.nativeType = baseOps.nativeType;
    out.ops.nativeBaseType = baseOps.nativeType;
    out.ops.construct = baseOps.construct;
    out.ops.destroy = baseOps.destroy;
    out.ops.trace = baseOps.trace;
    out.ops.referenceLayout = baseOps.referenceLayout;
    // 저장 가능한 배치 선언은 기반 그대로다(Sparks host와 같다 — 그래프 저장·복원 ValidateLayout).
    out.ops.completeFieldLayout = baseOps.completeFieldLayout;
    out.ops.ancestorFieldLayout = baseOps.ancestorFieldLayout;
    out.ops.hasStrongReferences = true;
    out.ops.referenceSlotCount = 1;
    out.ops.fields = out.fieldOps.View();
    return true;
}

struct Fixture {
    explicit Fixture(Allocator& allocator) noexcept
        : allocator(allocator), types(allocator), registry(allocator, types, {0x49524754, 1}) {
    }

    bool Start() noexcept {
        if (!GeneratedType<IFixtureScored>::Register(types) ||
            !GeneratedType<IFixtureRanked>::Register(types) ||
            !GeneratedType<ScoreKeeper>::Register(types) ||
            !GeneratedType<ScoreKeeperChild>::Register(types) ||
            !GeneratedType<InterfaceFree>::Register(types)) {
            return false;
        }

        auto base = types.Acquire(TypeIdOf<InterfaceFree>());
        HolderTables tables(allocator);
        return base && MakeHolder(base.Value(), tables) &&
               static_cast<bool>(types.Register(tables.schema, Move(tables.ops)));
    }

    Allocator& allocator;
    TypeRegistry types;
    ObjectRegistry registry;
    ObjectAccessContext access = registry.OwnerAccess();
};

// 외부 참조를 모두 import로 쓰는 hook이다(Admit 정책은 hook이 없으면 Reject다).
struct ImportAll final : FieldCodecHooks {
    Result<ExternalAdmission>
    AdmitExternalReference(const ExternalReferenceInfo&) noexcept override {
        return Result<ExternalAdmission>::Success(ExternalAdmission::Import);
    }
};

const RuntimeFieldOps* RankedOps(const TypeLease& lease) noexcept {
    for (const RuntimeFieldOps& ops : lease.Ops().fields) {
        if (ops.fieldId == RankedField) {
            return &ops;
        }
    }

    return nullptr;
}

Result<ObjectHandle> ReadRanked(Fixture& fixture, ObjectHandle holder) noexcept {
    FieldValue value(fixture.allocator);
    const PathStep step{RankedField};
    auto read = PathRead(fixture.registry, fixture.access, holder,
                         PropertyPath{Span<const PathStep>(&step, 1)}, value);
    if (!read) {
        return Result<ObjectHandle>::Failure(read.Error());
    }

    return Result<ObjectHandle>::Success(value.reference);
}

// 단계형 복원으로 bytes를 읽는다(importTypes·imports를 직접 준다). 실패 오류를 돌려준다.
ErrorCode StageLoad(Fixture& fixture, Span<const uint8> bytes, Span<const TypeId> importTypes,
                    Span<const ObjectHandle> imports, RootRef<Object>& out) noexcept {
    ObjectGraphLoadOptions options;
    ObjectGraphStage stage(fixture.allocator, fixture.registry, fixture.types, fixture.access,
                           options);
    ObjectGraphInput input;
    input.bytes = bytes;
    input.importTypes = importTypes;
    if (auto valid = stage.Validate(input); !valid) {
        return valid.Error();
    }

    ConstructionContext transaction(fixture.registry, fixture.access);
    if (auto created = stage.CreateObjects(transaction); !created) {
        return created.Error();
    }

    if (auto applied = stage.ApplyFields(transaction, imports); !applied) {
        return applied.Error();
    }

    auto committed = transaction.Commit();
    if (!committed) {
        return committed.Error();
    }

    out = Move(committed.Value());
    return ErrorCode::None;
}

} // namespace

// 칸 쓰기의 interface 기대, 내부 대상 그래프 왕복, 외부 import 선언 타입의 구현 검사.
TEST(InterfaceReferenceGraph_SavesLoadsAndChecksImports) {
    SystemAllocator allocator;
    {
        Fixture fixture(allocator);
        REQUIRE(fixture.Start());
        RootRef<Object> holder;
        // 대상은 root 없이 둔다(시험 중 수집하지 않는다 — 강한 import는 생존 대상이어야 한다).
        ObjectHandle keeperHandle;
        {
            ConstructionContext transaction(fixture.registry, fixture.access);
            auto made = transaction.Create<InterfaceFree>(HolderType);
            auto target = transaction.Create<ScoreKeeper>(TypeIdOf<ScoreKeeper>());
            auto child = transaction.Create<ScoreKeeperChild>(TypeIdOf<ScoreKeeperChild>());
            auto stranger = transaction.Create<InterfaceFree>(TypeIdOf<InterfaceFree>());
            REQUIRE(made && target && child && stranger);
            auto type = transaction.AcquireType(made.Value());
            REQUIRE(type);
            const RuntimeFieldOps* ops = RankedOps(type.Value());
            REQUIRE(ops != nullptr);
            FieldValue value(allocator);
            value.kind = ValueKind::ObjectReference;
            value.present = true;
            // 칸 쓰기: 미구현은 TypeMismatch, 기반이 구현한 파생과 구현 객체는 받는다.
            value.reference = stranger.Value();
            auto mismatch = ops->WriteStaged(transaction, made.Value(), value);
            CHECK(!mismatch && mismatch.Error() == ErrorCode::TypeMismatch);
            value.reference = child.Value();
            CHECK(ops->WriteStaged(transaction, made.Value(), value));
            value.reference = target.Value();
            REQUIRE(ops->WriteStaged(transaction, made.Value(), value));
            auto committed = transaction.Commit();
            REQUIRE(committed);
            holder = Move(committed.Value());
            keeperHandle = target.Value();
        }

        // 내부 대상: 저장·로드가 구현 객체를 왕복한다(저장 판정·2b 판정).
        {
            ObjectGraphSaveOptions options;
            options.writeNodeTable = true;
            const ObjectHandle set[] = {holder.Handle(), keeperHandle};
            auto saved = SaveObjectGraphSet(allocator, fixture.registry, fixture.access,
                                            Span<const ObjectHandle>(set, 2), options);
            if (!saved) {
                ::rocks::test::RecordFailure(ErrorCodeName(saved.Error()), "save", 0);
            }

            REQUIRE(saved);
            auto loaded = LoadObjectGraph(allocator, fixture.registry, fixture.types,
                                          fixture.access, saved.Value().Bytes());
            if (!loaded) {
                ::rocks::test::RecordFailure(ErrorCodeName(loaded.Error()), "load", 0);
            }

            REQUIRE(loaded);
            auto copied = ReadRanked(fixture, loaded.Value().Handle());
            REQUIRE(copied);
            REQUIRE(!copied.Value().IsNull());
            CHECK(copied.Value() != keeperHandle);
            auto copiedType = fixture.registry.AcquireType(fixture.access, copied.Value());
            REQUIRE(copiedType);
            CHECK(copiedType.Value().Id() == TypeIdOf<ScoreKeeper>());
        }

        // 외부 대상: 선언 타입이 구현하면 연결되고, 구현하지 않으면 1단계가 거부한다.
        {
            ObjectGraphSaveOptions options;
            ImportAll hooks;
            options.externals = GraphExternalPolicy::Admit;
            options.hooks = &hooks;
            options.writeNodeTable = true;
            const ObjectHandle set[] = {holder.Handle()};
            auto saved = SaveObjectGraphSet(allocator, fixture.registry, fixture.access,
                                            Span<const ObjectHandle>(set, 1), options);
            if (!saved) {
                ::rocks::test::RecordFailure(ErrorCodeName(saved.Error()), "save", 0);
            }

            REQUIRE(saved);
            REQUIRE(saved.Value().Externals().Size() == 1);
            CHECK(saved.Value().Externals()[0].type == TypeIdOf<ScoreKeeper>());
            const ObjectHandle imports[] = {keeperHandle};
            const TypeId implementing[] = {TypeIdOf<ScoreKeeper>()};
            const TypeId foreign[] = {TypeIdOf<InterfaceFree>()};
            RootRef<Object> out;
            CHECK(StageLoad(fixture, saved.Value().Bytes(), Span<const TypeId>(implementing, 1),
                            Span<const ObjectHandle>(imports, 1), out) == ErrorCode::None);
            if (!out.Handle().IsNull()) {
                auto linked = ReadRanked(fixture, out.Handle());
                REQUIRE(linked);
                CHECK(linked.Value() == keeperHandle);
            }

            out = {};
            CHECK(StageLoad(fixture, saved.Value().Bytes(), Span<const TypeId>(foreign, 1),
                            Span<const ObjectHandle>(imports, 1), out) == ErrorCode::TypeMismatch);
        }

        holder = {};
        REQUIRE(fixture.registry.Shutdown(fixture.access));
    }
}

} // namespace interface_reference_graph_tests_file
