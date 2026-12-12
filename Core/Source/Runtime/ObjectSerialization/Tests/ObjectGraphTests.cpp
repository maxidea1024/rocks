#include <Object/GeneratedFieldCodec.h>
#include <TestSupport/Test.h>
#include <TestSupport/NFailAllocator.h>
#include <Core/Memory/SystemAllocator.h>
#include <Object/GeneratedFieldAccess.h>
#include <ObjectSerialization/ObjectGraph.h>
#include "GraphTestSupport.h"

using namespace rocks;
namespace object_graph_tests_file {

using test::graph::SameBytes;

namespace {

constexpr Guid NodeType{0x53455249414cULL, 1};
constexpr Guid NumberId{1, 1};
constexpr Guid TextFieldId{1, 2};
constexpr Guid LeftId{1, 3};
constexpr Guid RightId{1, 4};
constexpr Guid SmallId{1, 5};
constexpr Guid KeyId{1, 6};
constexpr Guid SignedId{1, 7};
constexpr Guid FloatId{1, 8};
constexpr Guid DoubleId{1, 9};
constexpr Guid BoolId{1, 10};
uint32 LiveNodes = 0;
// 단조 증가 생성 횟수다(rollback으로 줄지 않는다 — 생성자가 실행됐는지 확인한다).
uint32 ConstructedNodes = 0;

struct GraphNode final : Object {
    explicit GraphNode(Allocator& allocator) noexcept : text(allocator) {
        ++LiveNodes;
        ++ConstructedNodes;
    }

    ~GraphNode() noexcept {
        --LiveNodes;
    }

    void Trace(TraceVisitor& visitor) const noexcept {
        visitor.Visit(left);
        visitor.Visit(right);
    }

    uint32 number = 7;
    String text;
    ObjectRef<GraphNode> left;
    ObjectRef<GraphNode> right;
    uint8 small = 3;
    Guid key{};
    int64 signedNumber = -1;
    float weight = 1.25f;
    double precision = 2.5;
    bool enabled = false;
};

template <auto Member>
RuntimeFieldOps FieldOps(Guid id) noexcept {
    return {
        id,
        [](const RuntimeFieldOps&, ObjectRegistry& registry, const ObjectAccessContext& access,
           ObjectHandle object, FieldValue& value) noexcept {
            return detail::ReadGeneratedField<GraphNode>(registry, access, object, Member, value);
        },
        [](ObjectRegistry& registry, const ObjectAccessContext& access, ObjectHandle object,
           const FieldValue& value) noexcept {
            return detail::WriteGeneratedField<GraphNode>(registry, access, object, Member, value);
        },
        [](const RuntimeFieldOps&, ConstructionContext& transaction, ObjectHandle object,
           const FieldValue& value) noexcept {
            return detail::WriteGeneratedStagedField<GraphNode>(transaction, object, Member, value);
        },
        &detail::EncodeThroughFieldValue,
        &detail::DecodeThroughFieldValue};
}

// 필드 이름은 타입 안에서 유일해야 한다(TypeRegistry가 도구 이름의 대소문자 무시 유일성을
// 검사한다).
FieldSchema SchemaField(Guid id, ValueKind kind) noexcept {
    static constexpr const char* Names[] = {"number", "text",   "left",  "right",  "small",
                                            "key",    "signed", "float", "double", "flag"};
    FieldSchema field;
    field.id = id;
    const char* name = id.high == 1 && id.low >= 1 && id.low <= 10 ? Names[id.low - 1] : "extra";
    usize size = 0;
    while (name[size] != '\0') {
        ++size;
    }

    field.name = {name, size};
    field.value.kind = kind;
    if (kind == ValueKind::ObjectReference) {
        field.kind = FieldKind::ObjectReference;
        field.value.type = NodeType;
    }
    return field;
}

Result<TypeRegistrationToken> RegisterNode(TypeRegistry& types, uint32 version = 1,
                                           bool complete = true,
                                           RecordMigration migrate = nullptr) noexcept {
    const FieldSchema fields[] = {SchemaField(NumberId, ValueKind::UInt32),
                                  SchemaField(TextFieldId, ValueKind::Utf8String),
                                  SchemaField(LeftId, ValueKind::ObjectReference),
                                  SchemaField(RightId, ValueKind::ObjectReference),
                                  SchemaField(SmallId, ValueKind::UInt8),
                                  SchemaField(KeyId, ValueKind::Guid),
                                  SchemaField(SignedId, ValueKind::Int64),
                                  SchemaField(FloatId, ValueKind::Float32),
                                  SchemaField(DoubleId, ValueKind::Float64),
                                  SchemaField(BoolId, ValueKind::Bool)};
    const RuntimeFieldOps accessors[] = {
        FieldOps<&GraphNode::number>(NumberId),       FieldOps<&GraphNode::text>(TextFieldId),
        FieldOps<&GraphNode::left>(LeftId),           FieldOps<&GraphNode::right>(RightId),
        FieldOps<&GraphNode::small>(SmallId),         FieldOps<&GraphNode::key>(KeyId),
        FieldOps<&GraphNode::signedNumber>(SignedId), FieldOps<&GraphNode::weight>(FloatId),
        FieldOps<&GraphNode::precision>(DoubleId),    FieldOps<&GraphNode::enabled>(BoolId)};
    auto ops = MakeRuntimeTypeOps<GraphNode>();
    ops.fields = accessors;
    ops.completeFieldLayout = complete;
    ops.migrate = migrate;
    return types.Register({NodeType, version, fields, {"GraphNode", 9}}, Move(ops));
}

struct SourceGraph {
    SystemAllocator allocator;
    TypeRegistry types{allocator};
    ObjectRegistry registry{allocator, types, {88, 99}};
    RootRef<GraphNode> root;
    RootRef<GraphNode> child;

    Result<void> Initialize() noexcept {
        auto registered = RegisterNode(types);
        if (!registered) {
            return Result<void>::Failure(registered.Error());
        }
        auto first = registry.NewObject<GraphNode>(registry.OwnerAccess(), NodeType);
        if (!first) {
            return Result<void>::Failure(first.Error());
        }
        root = Move(first.Value());
        auto second = registry.NewObject<GraphNode>(registry.OwnerAccess(), NodeType);
        if (!second) {
            return Result<void>::Failure(second.Error());
        }
        child = Move(second.Value());
        auto a = registry.Resolve<GraphNode>(registry.OwnerAccess(), root.Handle());
        if (!a) {
            return Result<void>::Failure(a.Error());
        }
        auto b = registry.Resolve<GraphNode>(registry.OwnerAccess(), child.Handle());
        if (!b) {
            return Result<void>::Failure(b.Error());
        }
        auto av = a.Value().Get();
        auto bv = b.Value().Get();
        if (!av || !bv) {
            return Result<void>::Failure(ErrorCode::DependencyFailed);
        }
        av.Value()->number = 42;
        av.Value()->small = 255;
        av.Value()->key = {0x11223344, 0xaabbccdd};
        av.Value()->signedNumber = -9223372036854775807LL - 1;
        av.Value()->enabled = true;
        auto text = av.Value()->text.TryAssign("\xED\x95\x9C\xEA\xB8\x80 \xF0\x9F\x8E\xAE");
        if (!text) {
            return text;
        }
        auto edge = registry.SetReference(registry.OwnerAccess(), root.Handle(), av.Value()->left,
                                          child.Handle());
        if (!edge) {
            return edge;
        }
        edge = registry.SetReference(registry.OwnerAccess(), root.Handle(), av.Value()->right,
                                     child.Handle());
        if (!edge) {
            return edge;
        }
        edge = registry.SetReference(registry.OwnerAccess(), child.Handle(), bv.Value()->left,
                                     root.Handle());
        if (!edge) {
            return edge;
        }
        return registry.SetReference(registry.OwnerAccess(), child.Handle(), bv.Value()->right,
                                     child.Handle());
    }
};

Result<Array<uint8>> MigrateVersion(Allocator& allocator, TypeId type, uint32 sourceVersion,
                                    uint32 targetVersion, Span<const uint8> source,
                                    void* user) noexcept {
    ++*static_cast<uint32*>(user);
    auto reader = RecordReader::Open(allocator, source, type, sourceVersion, sourceVersion);
    if (!reader) {
        return Result<Array<uint8>>::Failure(reader.Error());
    }
    RecordBuilder builder(allocator, type, targetVersion);
    for (usize index = 0; index < reader.Value().FieldCount(); ++index) {
        auto field = reader.Value().Next();
        if (!field) {
            return Result<Array<uint8>>::Failure(field.Error());
        }
        auto added =
            builder.AddField(field.Value().id, field.Value().wireType, field.Value().payload);
        if (!added) {
            return Result<Array<uint8>>::Failure(added.Error());
        }
    }
    return builder.Build();
}

// 등록 마이그레이션 호출 수다(RecordMigration에는 user 인자가 없다).
uint32 RegisteredMigrations = 0;

// 등록 마이그레이션이다(필드를 옮기고 버전만 올린다).
Result<Array<uint8>> RegisteredMigrate(Allocator& allocator, TypeId type, uint32 sourceVersion,
                                       uint32 targetVersion, Span<const uint8> source) noexcept {
    ++RegisteredMigrations;
    uint32 ignored = 0;
    return MigrateVersion(allocator, type, sourceVersion, targetVersion, source, &ignored);
}

// 버전을 올리지 않은 Record를 돌려주는 잘못된 등록 마이그레이션이다(재검증이 거부한다).
Result<Array<uint8>> StaleMigrate(Allocator& allocator, TypeId type, uint32 sourceVersion, uint32,
                                  Span<const uint8> source) noexcept {
    ++RegisteredMigrations;
    uint32 ignored = 0;
    return MigrateVersion(allocator, type, sourceVersion, sourceVersion, source, &ignored);
}

// 로드 옵션 override가 이 타입을 맡지 않는다고 답한다(등록 마이그레이션으로 넘어간다).
Result<Array<uint8>> DeclineMigrate(Allocator&, TypeId, uint32, uint32, Span<const uint8>,
                                    void* user) noexcept {
    ++*static_cast<uint32*>(user);
    return Result<Array<uint8>>::Failure(ErrorCode::Unsupported);
}

// 로드 옵션 override가 실패한다(대체하지 않고 그 로드가 실패한다).
Result<Array<uint8>> CorruptMigrate(Allocator&, TypeId, uint32, uint32, Span<const uint8>,
                                    void* user) noexcept {
    ++*static_cast<uint32*>(user);
    return Result<Array<uint8>>::Failure(ErrorCode::CorruptData);
}

Result<void> LoadWithFailure(test::NFailAllocator& allocator, TypeRegistry& types,
                             Span<const uint8> bytes, uint64* attempts = nullptr) noexcept {
    ObjectRegistry registry(allocator, types, {123, 456});
    auto result = LoadObjectGraph(allocator, registry, types, registry.OwnerAccess(), bytes);
    if (attempts != nullptr) {
        *attempts = allocator.Attempts();
    }
    if (!result) {
        if (registry.Stats().liveObjects != 0 || registry.Stats().reservedObjects != 0) {
            return Result<void>::Failure(ErrorCode::DependencyFailed);
        }
        return Result<void>::Failure(result.Error());
    }
    result.Value().Reset();
    auto collected = registry.Collect(registry.OwnerAccess());
    return collected ? Result<void>::Success() : Result<void>::Failure(collected.Error());
}

} // namespace

TEST(ObjectGraphRoundTripPreservesCycleSharedIdentityAndTypedValues) {
    SourceGraph source;
    REQUIRE(source.Initialize());
    auto bytes = SaveObjectGraph(source.allocator, source.registry, source.registry.OwnerAccess(),
                                 source.root.Handle());
    REQUIRE(bytes);
    ObjectRegistry target(source.allocator, source.types, {100, 200});
    auto loaded = LoadObjectGraph(source.allocator, target, source.types, target.OwnerAccess(),
                                  bytes.Value().View());
    REQUIRE(loaded);
    CHECK(loaded.Value().Handle().registry != source.root.Handle().registry);
    CHECK(target.Stats().liveObjects == 2);
    {
        auto root = target.Resolve<GraphNode>(target.OwnerAccess(), loaded.Value().Handle());
        REQUIRE(root);
        auto value = root.Value().Get();
        REQUIRE(value);
        CHECK(value.Value()->number == 42);
        CHECK(value.Value()->small == 255);
        CHECK((value.Value()->key == Guid{0x11223344, 0xaabbccdd}));
        CHECK(value.Value()->signedNumber == -9223372036854775807LL - 1);
        CHECK(value.Value()->enabled);
        CHECK(value.Value()->weight == 1.25f);
        CHECK(value.Value()->precision == 2.5);
        CHECK(value.Value()->text.View() ==
              StringView("\xED\x95\x9C\xEA\xB8\x80 \xF0\x9F\x8E\xAE"));
        CHECK(value.Value()->left.Handle() == value.Value()->right.Handle());
        auto child = target.Resolve<GraphNode>(target.OwnerAccess(), value.Value()->left.Handle());
        REQUIRE(child);
        auto childValue = child.Value().Get();
        REQUIRE(childValue);
        CHECK(childValue.Value()->left.Handle() == loaded.Value().Handle());
        CHECK(childValue.Value()->right.Handle() == childValue.Value()->Handle());
    }
    auto second =
        SaveObjectGraph(source.allocator, target, target.OwnerAccess(), loaded.Value().Handle());
    REQUIRE(second);
    CHECK(SameBytes(bytes.Value().View(), second.Value().View()));
    loaded.Value().Reset();
    auto gc = target.Collect(target.OwnerAccess());
    REQUIRE(gc);
    CHECK(gc.Value().reclaimed == 2);
}

// 모르는 필드는 건너뛰고, Record에 없는 필드는 정책 없이 생성자 값(기준)을 유지한다(누락 = 기준 —
// Docs/Design/ObjectFoundations.ko.md 4절, NotFound 없음).
TEST(ObjectGraphUnknownFieldsSkipAndMissingFieldsKeepConstructorValues) {
    SourceGraph source;
    REQUIRE(source.Initialize());
    ArchiveWriter value(source.allocator);
    REQUIRE(value.WriteU32(99));
    RecordBuilder record(source.allocator, NodeType, 1);
    REQUIRE(record.AddField(NumberId, WireType::U32, value.View()));
    const uint8 unknown[] = {0xff, 0xff};
    REQUIRE(record.AddField({99, 99}, 0xf00du, unknown));
    auto recordBytes = record.Build();
    REQUIRE(recordBytes);
    auto bytes = test::graph::Single(source.allocator, NodeType, recordBytes.Value().View());
    REQUIRE(bytes);
    ObjectRegistry target(source.allocator, source.types, {101, 201});
    auto permissive = LoadObjectGraph(source.allocator, target, source.types, target.OwnerAccess(),
                                      bytes.Value().View());
    REQUIRE(permissive);
    auto object = target.Resolve<GraphNode>(target.OwnerAccess(), permissive.Value().Handle());
    REQUIRE(object);
    auto data = object.Value().Get();
    REQUIRE(data);
    CHECK(data.Value()->number == 99);
    CHECK(data.Value()->small == 3);
    CHECK(data.Value()->text.IsEmpty());
    CHECK(data.Value()->left.Handle().IsNull());
}

TEST(ObjectGraphSchemaMigrationIsExplicitAndOutputIsRevalidated) {
    SourceGraph source;
    REQUIRE(source.Initialize());
    auto bytes = SaveObjectGraph(source.allocator, source.registry, source.registry.OwnerAccess(),
                                 source.root.Handle());
    REQUIRE(bytes);
    TypeRegistry newTypes(source.allocator);
    REQUIRE(RegisterNode(newTypes, 2));
    ObjectRegistry target(source.allocator, newTypes, {102, 202});
    auto old = LoadObjectGraph(source.allocator, target, newTypes, target.OwnerAccess(),
                               bytes.Value().View());
    CHECK(!old);
    CHECK(old.Error() == ErrorCode::Unsupported);
    uint32 calls = 0;
    ObjectGraphLoadOptions options;
    options.migrate = &MigrateVersion;
    options.migrationUser = &calls;
    auto migrated = LoadObjectGraph(source.allocator, target, newTypes, target.OwnerAccess(),
                                    bytes.Value().View(), options);
    REQUIRE(migrated);
    CHECK(calls == 2);
    CHECK(target.Stats().liveObjects == 2);
    migrated.Value().Reset();
    REQUIRE(target.Collect(target.OwnerAccess()));
    options.limits.maxMigrationBytes = 0;
    auto bounded = LoadObjectGraph(source.allocator, target, newTypes, target.OwnerAccess(),
                                   bytes.Value().View(), options);
    CHECK(!bounded);
    CHECK(bounded.Error() == ErrorCode::CapacityExceeded);
    CHECK(target.Stats().liveObjects == 0);
}

// 클래스 등록 마이그레이션이다(Docs/Design/Prefab/27-Pf7g0ClassMigrate.ko.md G5): 옵션 override가
// 먼저이고, Unsupported거나 없으면 등록 칸을 쓰며, 다른 실패는 대체하지 않는다.
TEST(ObjectGraph_ClassMigrationUsesRegisteredMigrate) {
    SourceGraph source;
    REQUIRE(source.Initialize());
    auto bytes = SaveObjectGraph(source.allocator, source.registry, source.registry.OwnerAccess(),
                                 source.root.Handle());
    REQUIRE(bytes);
    TypeRegistry newTypes(source.allocator);
    REQUIRE(RegisterNode(newTypes, 2, true, &RegisteredMigrate));
    ObjectRegistry target(source.allocator, newTypes, {104, 204});
    const auto load = [&](const ObjectGraphLoadOptions& options) noexcept {
        return LoadObjectGraph(source.allocator, target, newTypes, target.OwnerAccess(),
                               bytes.Value().View(), options);
    };
    const auto release = [&](auto& loaded) noexcept {
        loaded.Value().Reset();
        return static_cast<bool>(target.Collect(target.OwnerAccess()));
    };

    // 옵션 없이 등록 칸으로 노드마다 한 번 올린다.
    RegisteredMigrations = 0;
    {
        auto loaded = load({});
        REQUIRE(loaded);
        CHECK(RegisteredMigrations == 2);
        {
            auto object = target.Resolve<GraphNode>(target.OwnerAccess(), loaded.Value().Handle());
            REQUIRE(object);
            auto data = object.Value().Get();
            REQUIRE(data);
            CHECK(data.Value()->number == 42);
        }

        REQUIRE(release(loaded));
    }

    // override가 성공하면 등록 칸을 부르지 않는다.
    uint32 calls = 0;
    ObjectGraphLoadOptions options;
    options.migrate = &MigrateVersion;
    options.migrationUser = &calls;
    RegisteredMigrations = 0;
    {
        auto loaded = load(options);
        REQUIRE(loaded);
        CHECK(calls == 2);
        CHECK(RegisteredMigrations == 0);
        REQUIRE(release(loaded));
    }

    // override가 Unsupported면 등록 칸으로 넘어간다.
    calls = 0;
    options.migrate = &DeclineMigrate;
    {
        auto loaded = load(options);
        REQUIRE(loaded);
        CHECK(calls == 2);
        CHECK(RegisteredMigrations == 2);
        REQUIRE(release(loaded));
    }

    // override의 다른 실패는 그대로 실패다.
    calls = 0;
    RegisteredMigrations = 0;
    options.migrate = &CorruptMigrate;
    auto corrupt = load(options);
    CHECK(!corrupt);
    CHECK(corrupt.Error() == ErrorCode::CorruptData);
    CHECK(calls == 1);
    CHECK(RegisteredMigrations == 0);
    CHECK(target.Stats().liveObjects == 0);

    // 등록 칸의 결과도 다시 검증한다(버전을 올리지 않은 Record는 거부).
    TypeRegistry staleTypes(source.allocator);
    REQUIRE(RegisterNode(staleTypes, 2, true, &StaleMigrate));
    ObjectRegistry staleTarget(source.allocator, staleTypes, {105, 205});
    auto stale = LoadObjectGraph(source.allocator, staleTarget, staleTypes,
                                 staleTarget.OwnerAccess(), bytes.Value().View());
    CHECK(!stale);
    CHECK(RegisteredMigrations == 1);
    CHECK(staleTarget.Stats().liveObjects == 0);
}

TEST(ObjectGraphRejectsForeignTypeRegistryAndIncompleteMetadata) {
    SourceGraph source;
    REQUIRE(source.Initialize());
    auto bytes = SaveObjectGraph(source.allocator, source.registry, source.registry.OwnerAccess(),
                                 source.root.Handle());
    REQUIRE(bytes);
    TypeRegistry incomplete(source.allocator);
    REQUIRE(RegisterNode(incomplete, 1, false));
    ObjectRegistry target(source.allocator, incomplete, {103, 203});
    auto wrong = LoadObjectGraph(source.allocator, target, source.types, target.OwnerAccess(),
                                 bytes.Value().View());
    CHECK(!wrong);
    CHECK(wrong.Error() == ErrorCode::WrongContext);
    auto missingLayout = LoadObjectGraph(source.allocator, target, incomplete, target.OwnerAccess(),
                                         bytes.Value().View());
    CHECK(!missingLayout);
    CHECK(missingLayout.Error() == ErrorCode::Unsupported);
    auto object = target.NewObject<GraphNode>(target.OwnerAccess(), NodeType);
    REQUIRE(object);
    auto save =
        SaveObjectGraph(source.allocator, target, target.OwnerAccess(), object.Value().Handle());
    CHECK(!save);
    CHECK(save.Error() == ErrorCode::Unsupported);
}

TEST(ObjectGraphMalformedKnownFieldsNeverPublishObjects) {
    SourceGraph source;
    REQUIRE(source.Initialize());
    ObjectRegistry target(source.allocator, source.types, {104, 204});

    struct Case {
        Guid id;
        WireType type;
        uint8 bytes[8];
        usize size;
        ErrorCode error;
    };

    const Case cases[] = {{NumberId, WireType::U64, {1}, 8, ErrorCode::TypeMismatch},
                          {NumberId, WireType::U32, {1}, 5, ErrorCode::CorruptData},
                          {SmallId, WireType::U32, {0, 1}, 4, ErrorCode::Overflow},
                          {BoolId, WireType::Bool, {2}, 1, ErrorCode::CorruptData},
                          // 강한 참조는 U32 local ID다(graph v2): 범위 밖 번호는 InvalidArgument,
                          // U64 wire는 TypeMismatch다.
                          {LeftId, WireType::U32, {2}, 4, ErrorCode::CorruptData},
                          {LeftId, WireType::U64, {1}, 8, ErrorCode::TypeMismatch}};
    ObjectGraphLoadOptions options;
    for (const auto& example : cases) {
        RecordBuilder record(source.allocator, NodeType, 1);
        REQUIRE(record.AddField(example.id, example.type, {example.bytes, example.size}));
        auto recordBytes = record.Build();
        REQUIRE(recordBytes);
        auto bytes = test::graph::Single(source.allocator, NodeType, recordBytes.Value().View());
        REQUIRE(bytes);
        auto loaded = LoadObjectGraph(source.allocator, target, source.types, target.OwnerAccess(),
                                      bytes.Value().View(), options);
        CHECK(!loaded);
        CHECK(loaded.Error() == example.error);
        CHECK(target.Stats().liveObjects == 0);
        CHECK(target.Stats().reservedObjects == 0);
    }
}

TEST(ObjectGraphLimitsAreAppliedBeforePublication) {
    SourceGraph source;
    REQUIRE(source.Initialize());
    ObjectGraphSaveOptions limited;
    limited.limits.maxObjects = 1;
    auto tooMany = SaveObjectGraph(source.allocator, source.registry, source.registry.OwnerAccess(),
                                   source.root.Handle(), limited);
    CHECK(!tooMany);
    CHECK(tooMany.Error() == ErrorCode::CapacityExceeded);
    limited = {};
    limited.limits.maxValueBytes = 1;
    auto tooLong = SaveObjectGraph(source.allocator, source.registry, source.registry.OwnerAccess(),
                                   source.root.Handle(), limited);
    CHECK(!tooLong);
    CHECK(tooLong.Error() == ErrorCode::CapacityExceeded);
    auto bytes = SaveObjectGraph(source.allocator, source.registry, source.registry.OwnerAccess(),
                                 source.root.Handle());
    REQUIRE(bytes);
    ObjectRegistry target(source.allocator, source.types, {105, 205});
    ObjectGraphLoadOptions options;
    options.limits.maxWork = 0;
    auto noWork = LoadObjectGraph(source.allocator, target, source.types, target.OwnerAccess(),
                                  bytes.Value().View(), options);
    CHECK(!noWork);
    CHECK(noWork.Error() == ErrorCode::CapacityExceeded);
    CHECK(target.Stats().liveObjects == 0);
}

// 1단계가 2단계 몫까지 미리 청구하므로 work 한도로 인한 실패는 모두 생성자 실행 전이다. 한도를
// 0부터 올려 가며 성공하는 첫 값까지 확인한다.
TEST(ObjectGraphEveryWorkLimitFailureHappensBeforeAnyConstructor) {
    SourceGraph source;
    REQUIRE(source.Initialize());
    auto bytes = SaveObjectGraph(source.allocator, source.registry, source.registry.OwnerAccess(),
                                 source.root.Handle());
    REQUIRE(bytes);
    const uint32 baseline = LiveNodes;
    bool loaded = false;
    for (uint64 work = 0; !loaded && work < 1000000; ++work) {
        ObjectRegistry target(source.allocator, source.types, {130, static_cast<uint32>(work)});
        ObjectGraphLoadOptions options;
        options.limits.maxWork = work;
        const uint32 constructed = ConstructedNodes;
        auto result = LoadObjectGraph(source.allocator, target, source.types, target.OwnerAccess(),
                                      bytes.Value().View(), options);
        if (!result) {
            CHECK(result.Error() == ErrorCode::CapacityExceeded);
            CHECK(ConstructedNodes == constructed);
            CHECK(target.Stats().liveObjects == 0);
            continue;
        }

        loaded = true;
        CHECK(ConstructedNodes == constructed + 2);
        result.Value().Reset();
        REQUIRE(target.Collect(target.OwnerAccess()));
    }

    CHECK(loaded);
    CHECK(LiveNodes == baseline);
}

// codec 등록 규칙: encode·decode는 둘 다 있거나 둘 다 없고, completeFieldLayout이면 Transient가
// 아닌 모든 필드에 있어야 한다. Transient 필드는 codec 없이 등록되고 그래프 저장·복원도 된다.
TEST(ObjectGraphCodecRegistrationRules) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    FieldSchema fields[] = {SchemaField(NumberId, ValueKind::UInt32),
                            SchemaField(TextFieldId, ValueKind::Utf8String),
                            SchemaField(LeftId, ValueKind::ObjectReference),
                            SchemaField(RightId, ValueKind::ObjectReference),
                            SchemaField(SmallId, ValueKind::UInt8),
                            SchemaField(KeyId, ValueKind::Guid),
                            SchemaField(SignedId, ValueKind::Int64),
                            SchemaField(FloatId, ValueKind::Float32),
                            SchemaField(DoubleId, ValueKind::Float64),
                            SchemaField(BoolId, ValueKind::Bool)};
    RuntimeFieldOps accessors[] = {
        FieldOps<&GraphNode::number>(NumberId),       FieldOps<&GraphNode::text>(TextFieldId),
        FieldOps<&GraphNode::left>(LeftId),           FieldOps<&GraphNode::right>(RightId),
        FieldOps<&GraphNode::small>(SmallId),         FieldOps<&GraphNode::key>(KeyId),
        FieldOps<&GraphNode::signedNumber>(SignedId), FieldOps<&GraphNode::weight>(FloatId),
        FieldOps<&GraphNode::precision>(DoubleId),    FieldOps<&GraphNode::enabled>(BoolId)};
    auto registerWith = [&]() noexcept {
        auto ops = MakeRuntimeTypeOps<GraphNode>();
        ops.fields = accessors;
        ops.completeFieldLayout = true;
        return types.Register({NodeType, 1, fields, {"GraphNode", 9}}, Move(ops));
    };

    // encode만 있으면 거부한다.
    accessors[4].decode = nullptr;
    CHECK(registerWith().Error() == ErrorCode::InvalidArgument);
    // 둘 다 없는 영속 필드도 completeFieldLayout이면 거부한다.
    accessors[4].encode = nullptr;
    CHECK(registerWith().Error() == ErrorCode::InvalidArgument);
    // Transient 필드는 codec이 없어도 등록되고 저장·복원된다(그 필드는 저장하지 않는다).
    fields[4].flags = static_cast<uint32>(FieldFlags::Transient);
    auto registered = registerWith();
    REQUIRE(registered);
    {
        ObjectRegistry source(allocator, types, {131, 1});
        ObjectRegistry target(allocator, types, {131, 2});
        {
            auto root = source.NewObject<GraphNode>(source.OwnerAccess(), NodeType);
            REQUIRE(root);
            auto bytes =
                SaveObjectGraph(allocator, source, source.OwnerAccess(), root.Value().Handle());
            REQUIRE(bytes);
            auto loaded = LoadObjectGraph(allocator, target, types, target.OwnerAccess(),
                                          bytes.Value().View());
            REQUIRE(loaded);
        }

        REQUIRE(source.Shutdown(source.OwnerAccess()));
        REQUIRE(target.Shutdown(target.OwnerAccess()));
    }

    REQUIRE(types.Unregister(registered.Value()));
    CHECK(types.Shutdown());
}

TEST(ObjectGraphEverySaveAllocationFailureReleasesTemporaryOwnership) {
    SourceGraph source;
    REQUIRE(source.Initialize());
    test::NFailAllocator failure(source.allocator);
    uint64 attempts = 0;
    {
        auto baseline = SaveObjectGraph(failure, source.registry, source.registry.OwnerAccess(),
                                        source.root.Handle());
        REQUIRE(baseline);
        attempts = failure.Attempts();
    }
    const auto baselineStats = source.allocator.Stats();
    const auto baselineLeases = source.types.Stats().leases;
    for (uint64 index = 1; index <= attempts; ++index) {
        failure.FailOnAttempt(index);
        auto saved = SaveObjectGraph(failure, source.registry, source.registry.OwnerAccess(),
                                     source.root.Handle());
        CHECK(!saved);
        CHECK(saved.Error() == ErrorCode::OutOfMemory);
        CHECK(source.allocator.Stats().liveAllocations == baselineStats.liveAllocations);
        CHECK(source.allocator.Stats().liveBytes == baselineStats.liveBytes);
        CHECK(source.types.Stats().leases == baselineLeases);
        CHECK(source.registry.Stats().borrows == 0);
        CHECK(LiveNodes == 2);
    }
}

TEST(ObjectGraphEveryLoadAllocationFailureRollsBackNodesFieldsAndLeases) {
    SourceGraph source;
    REQUIRE(source.Initialize());
    auto bytes = SaveObjectGraph(source.allocator, source.registry, source.registry.OwnerAccess(),
                                 source.root.Handle());
    REQUIRE(bytes);
    test::NFailAllocator failure(source.allocator);
    uint64 attempts = 0;
    REQUIRE(LoadWithFailure(failure, source.types, bytes.Value().View(), &attempts));
    const auto baselineStats = source.allocator.Stats();
    const auto baselineLeases = source.types.Stats().leases;
    for (uint64 index = 1; index <= attempts; ++index) {
        failure.FailOnAttempt(index);
        auto loaded = LoadWithFailure(failure, source.types, bytes.Value().View());
        CHECK(!loaded);
        CHECK(loaded.Error() == ErrorCode::OutOfMemory);
        CHECK(source.allocator.Stats().liveAllocations == baselineStats.liveAllocations);
        CHECK(source.allocator.Stats().liveBytes == baselineStats.liveBytes);
        CHECK(source.types.Stats().leases == baselineLeases);
        CHECK(LiveNodes == 2);
    }
}

TEST(ObjectGraphDeterministicMutationHarnessHasNoPartialPublicationOrLeaks) {
    SourceGraph source;
    REQUIRE(source.Initialize());
    auto original = SaveObjectGraph(source.allocator, source.registry,
                                    source.registry.OwnerAccess(), source.root.Handle());
    REQUIRE(original);
    uint32 random = 0x7f4a7c15u;
    for (uint32 iteration = 0; iteration < 256; ++iteration) {
        ArchiveWriter scratch(source.allocator);
        REQUIRE(scratch.WriteRaw(original.Value().View()));
        auto bytes = scratch.TakeBytes();
        random = random * 1664525u + 1013904223u;
        const usize index = (random >> 16) % bytes.Size();
        bytes[index] ^= static_cast<uint8>(1u << (iteration % 8));
        ObjectRegistry target(source.allocator, source.types, {106, iteration});
        auto loaded = LoadObjectGraph(source.allocator, target, source.types, target.OwnerAccess(),
                                      bytes.View());
        if (loaded) {
            loaded.Value().Reset();
            REQUIRE(target.Collect(target.OwnerAccess()));
        }
        CHECK(target.Stats().liveObjects == 0);
        CHECK(target.Stats().reservedObjects == 0);
        CHECK(LiveNodes == 2);
    }
}
} // namespace object_graph_tests_file
