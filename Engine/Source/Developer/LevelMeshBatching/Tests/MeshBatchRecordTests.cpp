#include "MeshBatchTestScene.h"

#include <LevelMeshBatching/MeshBatchRecord.h>
#include <LevelMeshBatchingTestFixtures/DerivedMeshComponent.generated.h>
#include <LevelMeshBatchingTestFixtures/LevelMeshBatchingTestFixtures.module.generated.h>
#include <Meta/TypeSchema.h>
#include <Object/PathTarget.h>
#include <Object/PropertyPath.h>
#include <ObjectSerialization/ObjectRecord.h>
#include <Serialization/Record.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <WorldIntegration/Components/SplineMeshComponent.generated.h>
#include <WorldIntegration/Components/SplineMeshComponent.h>

#include <stdio.h>

// 묶기 기준 record의 시험이다(Docs/Design/Prefab/35-Pf9cMeshBatch.ko.md 16.43.3절): 저장하는 필드를
// 리플렉션으로 돌며 하나씩 바꿔 기준이 갈리고 값이 그대로 옮겨지는지 본다. 필드가 늘면 이 시험이
// 따라간다. 바꾸는 법을 모르는 필드는 실패로 알린다.
namespace rocks::mesh_batch_test::mesh_batch_record_file {

namespace {

using mesh_batch::ComponentRecord;
using mesh_batch::ComponentRecorder;
using mesh_batch::OwnerValues;
using mesh_batch::SkippedFieldNames;
using mesh_batch_fixture::DerivedMeshComponent;

constexpr uint64 AuthorSalt = 90;
// StaticMeshComponent가 저장하는 값의 개수가 이보다 적으면 도는 방법이 잘못된 것이다.
constexpr usize LeastLeaves = 100;
constexpr usize MaxPathBytes = 256;

// 묶을 때 뜻을 바꿔 옮기는 필드다(16.43.3절 3 — 옮긴 값은 LevelMeshBatchTests가 본다).
constexpr StringView CorrectedNames[] = {"multiBodyOverlap", "minDrawDistance",
                                         "desiredMaxDrawDistance"};

StringView ToolNameOf(const FieldSchema& field) noexcept {
    const Span<const char> name = field.toolName.IsEmpty() ? field.name : field.toolName;
    return StringView(name.Data(), name.Size());
}

bool IsNamed(Span<const StringView> names, StringView name) noexcept {
    for (const StringView entry : names) {
        if (entry == name) {
            return true;
        }
    }

    return false;
}

// 도는 동안의 상태다. 실패한 경로는 이름을 찍어 어느 필드인지 알린다.
struct Sweep {
    Sweep(LevelAuthor& author, ComponentRecorder& recorder) noexcept
        : author(author), recorder(recorder), allocator(author.side.scene.env.allocator) {
    }

    World& GetWorld() noexcept {
        return author.GetWorld();
    }

    void Fail(StringView path, const char* reason) noexcept {
        char text[MaxPathBytes * 2];
        (void)snprintf(text, sizeof(text), "%.*s: %s", static_cast<int>(path.ByteCount()),
                       path.Data(), reason);
        test::RecordFailure(text, __FILE__, __LINE__);
    }

    LevelAuthor& author;
    ComponentRecorder& recorder;
    Allocator& allocator;
    usize leaves = 0;
};

// 지금 값과 다른 값으로 고친다. 모르는 종류면 거짓이다.
bool ChangeValue(Sweep& sweep, FieldValue& value) noexcept {
    switch (value.kind) {
    case ValueKind::Bool:
        value.boolean = !value.boolean;
        return true;
    case ValueKind::UInt8:
    case ValueKind::UInt16:
    case ValueKind::UInt32:
    case ValueKind::UInt64:
        value.unsignedInteger = value.unsignedInteger == 0 ? 1 : value.unsignedInteger - 1;
        return true;
    case ValueKind::Int8:
    case ValueKind::Int16:
    case ValueKind::Int32:
    case ValueKind::Int64:
        ++value.signedInteger;
        return true;
    case ValueKind::Float32:
        value.float32 += 1.0f;
        return true;
    case ValueKind::Float64:
        value.float64 += 1.0;
        return true;
    case ValueKind::Utf8String:
        return value.string.TryAppend("Changed").IsOk();
    case ValueKind::SoftObjectReference:
        value.guid = FixedId(TableMesh).value;
        return true;
    case ValueKind::Enum: {
        auto lease = sweep.author.side.scene.env.types.AcquireValueType(value.type, TypeKind::Enum);
        if (!lease) {
            return false;
        }

        for (const EnumeratorSchema& entry : lease.Value().Enum().values) {
            if (entry.value != value.signedInteger) {
                value.signedInteger = entry.value;
                return true;
            }
        }

        return false;
    }
    default:
        return false;
    }
}

// 배열 필드에 원소 하나를 더한다. 원소의 종류마다 넣는 법이 달라 공개 함수로 한다.
bool GrowArray(Sweep& sweep, StringView path, StaticMeshComponent& mesh) noexcept {
    if (path == "componentTags") {
        auto tag = sweep.author.side.scene.env.names.TryIntern("Changed");
        return tag && mesh.AddTag(tag.Value()).IsOk();
    }

    if (path == "customPrimitiveData") {
        const float tint[] = {0.5f};
        return mesh.SetDefaultCustomPrimitiveData(0, tint).IsOk();
    }

    if (path == "virtualTextures") {
        SoftObjectRef<Object> texture(sweep.allocator);
        return texture.TryAssign(FixedId(TableMesh), StringView()) &&
               mesh.SetVirtualTextures(Span<const SoftObjectRef<Object>>(&texture, 1)).IsOk();
    }

    SoftObjectRef<MaterialBase> material(sweep.allocator);
    if (!material.TryAssign(FixedId(TableMesh), StringView())) {
        return false;
    }

    if (path == "overrideMaterials") {
        return mesh.SetMaterial(0, material).IsOk();
    }

    if (path == "materialSlotsOverlayMaterial") {
        return mesh.SetSlotOverlayMaterial(0, material).IsOk();
    }

    return path == "bodySettings.customResponses" &&
           mesh.SetCollisionResponseToChannel(CollisionChannel::Pawn, CollisionResponse::Overlap)
               .IsOk();
}

// component record의 id 필드 payload다(없으면 빈다).
bool ReadPayload(Allocator& allocator, Span<const uint8> bytes, const TypeSchema& schema, Guid id,
                 Array<uint8>& out) noexcept {
    out.Clear();
    auto reader = RecordReader::Open(allocator, bytes, schema.id, schema.version, schema.version);
    if (!reader) {
        return false;
    }

    auto field = reader.Value().Find(id);
    return field && out.TryAppend(field.Value().payload).IsOk();
}

bool SameBytes(Span<const uint8> left, Span<const uint8> right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        if (left[index] != right[index]) {
            return false;
        }
    }

    return true;
}

// path 값을 바꾼 새 컴포넌트가 다른 기준이 되고, top 필드의 값이 원본 그대로 결과에 있는지 본다.
void CheckLeaf(Sweep& sweep, StringView path, const FieldSchema& top, ValueKind kind) noexcept {
    ++sweep.leaves;
    World& world = sweep.GetWorld();
    const ObjectHandle component = sweep.author.Mesh(ChairMesh, Transform{});
    ComponentRecord before(sweep.allocator);
    if (!sweep.recorder.Encode(component, OwnerValues{}, before) || before.skipped) {
        sweep.Fail(path, "the unchanged component was not encoded");
        return;
    }

    auto lease =
        sweep.author.side.scene.env.types.Acquire(GeneratedType<StaticMeshComponent>::Id());
    PropertyPathBuffer steps;
    if (!lease || !ParsePropertyPath(lease.Value(), path, steps)) {
        sweep.Fail(path, "the path was not parsed");
        return;
    }

    bool changed = false;
    (void)world.With<StaticMeshComponent>(component, [&](StaticMeshComponent& mesh) noexcept {
        if (kind == ValueKind::Array) {
            changed = GrowArray(sweep, path, mesh);
            return;
        }

        const PathTarget target = PathTarget::Raw(mesh, lease.Value());
        FieldValue value(sweep.allocator);
        changed = PathRead(world.Objects(), world.Access(), target, steps.View(), value) &&
                  ChangeValue(sweep, value) &&
                  PathWrite(world.Objects(), world.Access(), target, steps.View(), value);
    });
    if (!changed) {
        sweep.Fail(path, "this test does not know how to change the field");
        return;
    }

    ComponentRecord after(sweep.allocator);
    if (!sweep.recorder.Encode(component, OwnerValues{}, after) || after.skipped) {
        sweep.Fail(path, "the changed component was not encoded");
        return;
    }

    if (SameBytes(before.bytes.View(), after.bytes.View())) {
        sweep.Fail(path, "the change does not split the batch");
        return;
    }

    // 여기 만든 컴포넌트는 다른 객체를 가리키지 않는다.
    ObjectRecordReferences references;
    references.number = [](ObjectHandle, bool, void*) noexcept {
        return Result<uint32>::Failure(ErrorCode::InvalidArgument);
    };
    auto source = EncodeObjectRecord(sweep.allocator, world.Objects(), world.Access(), component,
                                     references, ObjectRecordOptions{});
    Array<uint8> original(sweep.allocator);
    Array<uint8> carried(sweep.allocator);
    if (!source ||
        !ReadPayload(sweep.allocator, source.Value().View(),
                     GeneratedType<StaticMeshComponent>::Schema(), top.id, original) ||
        !ReadPayload(sweep.allocator, after.bytes.View(),
                     GeneratedType<InstancedStaticMeshComponent>::Schema(), top.id, carried) ||
        !SameBytes(original.View(), carried.View())) {
        sweep.Fail(path, "the changed value is not in the batch record");
    }
}

// struct는 잎까지 내려가고 나머지는 그 자리에서 본다.
void VisitField(Sweep& sweep, StringView prefix, const FieldSchema& field,
                const FieldSchema& top) noexcept {
    char storage[MaxPathBytes];
    FixedStringBuilder path{Span<char>(storage)};
    if (!path.TryAppend(prefix) || (!prefix.IsEmpty() && !path.TryAppend(".")) ||
        !path.TryAppend(ToolNameOf(field))) {
        sweep.Fail(prefix, "the path is too long");
        return;
    }

    if (field.value.kind != ValueKind::Struct) {
        CheckLeaf(sweep, path.View(), top, field.value.kind);
        return;
    }

    auto lease =
        sweep.author.side.scene.env.types.AcquireValueType(field.value.type, TypeKind::Struct);
    if (!lease) {
        sweep.Fail(path.View(), "the struct type is not registered");
        return;
    }

    for (const FieldSchema& inner : lease.Value().Schema().fields) {
        VisitField(sweep, path.View(), inner, top);
    }
}

} // namespace

TEST(MeshBatchRecord_EveryFieldSplitsAndIsCarried) {
    MeshBatchScene scene("mesh-batch-fields");
    REQUIRE(scene.ready);
    LevelAuthor author(scene.scene, LevelId, LevelPath, AuthorSalt);
    REQUIRE(author.ready);
    ComponentRecorder recorder(scene.scene.env.allocator);
    REQUIRE(recorder.Open(author.GetWorld()));
    Sweep sweep(author, recorder);
    for (const FieldSchema& field : GeneratedType<StaticMeshComponent>::Schema().fields) {
        const StringView name = ToolNameOf(field);
        const bool isSaved = (field.flags & static_cast<uint32>(FieldFlags::Transient)) == 0;
        if (IsEventField(field) || !isSaved || IsNamed(SkippedFieldNames(), name) ||
            IsNamed(Span<const StringView>(CorrectedNames), name)) {
            continue;
        }

        VisitField(sweep, StringView(), field, field);
    }

    CHECK(sweep.leaves >= LeastLeaves);
}

TEST(MeshBatchRecord_IgnoredFieldsDoNotSplit) {
    MeshBatchScene scene("mesh-batch-ignored");
    REQUIRE(scene.ready);
    LevelAuthor author(scene.scene, LevelId, LevelPath, AuthorSalt);
    REQUIRE(author.ready);
    ComponentRecorder recorder(scene.scene.env.allocator);
    REQUIRE(recorder.Open(author.GetWorld()));
    const ObjectHandle host = author.Host(Transform{});
    const ObjectHandle plain = author.AttachMesh<StaticMeshComponent>(host, ChairMesh, Transform{});
    const ObjectHandle moved =
        author.AttachMesh<StaticMeshComponent>(host, ChairMesh, At(5.0, 6.0, 7.0));
    CHECK(author.Edit<StaticMeshComponent>(
        moved, [](StaticMeshComponent& value) noexcept -> Result<void> {
            if (auto labeled = value.SetLabel("Moved"); !labeled) {
                return labeled;
            }

            return value.SetAbsolute(true, false, true);
        }));

    ComponentRecord first(scene.scene.env.allocator);
    ComponentRecord second(scene.scene.env.allocator);
    REQUIRE(recorder.Encode(plain, OwnerValues{}, first));
    REQUIRE(recorder.Encode(moved, OwnerValues{}, second));
    CHECK(!first.skipped && !first.bytes.IsEmpty());
    CHECK(SameBytes(first.bytes.View(), second.bytes.View()));

    // 같은 값의 인스턴스 컴포넌트는 두 형이 다르게 여기는 값만 맞추면 같은 기준이다.
    const ObjectHandle instanced =
        author.AttachMesh<InstancedStaticMeshComponent>(host, ChairMesh, Transform{});
    CHECK(author.Edit<InstancedStaticMeshComponent>(
        instanced,
        [](InstancedStaticMeshComponent& value) noexcept { value.SetMultiBodyOverlap(true); }));
    CHECK(author.Edit<StaticMeshComponent>(plain, [&](StaticMeshComponent& value) noexcept {
        CHECK(author.Edit<StaticMeshComponent>(instanced, [&](StaticMeshComponent& other) noexcept {
            value.SetMobility(other.Mobility());
        }));
    }));
    ComponentRecord third(scene.scene.env.allocator);
    REQUIRE(recorder.Encode(plain, OwnerValues{}, first));
    REQUIRE(recorder.Encode(instanced, OwnerValues{}, third));
    CHECK(!third.standsAlone);
    CHECK(SameBytes(first.bytes.View(), third.bytes.View()));

    const ObjectHandle root = RootOf(author.GetWorld(), host);
    CHECK(BatchErrorOf(recorder.Encode(root, OwnerValues{}, third)) == ErrorCode::TypeMismatch);
}

// 기본값으로 되돌릴 필드는 기준을 나누지 않고 클래스 기본값으로 남는다. 보정보다 앞선다.
TEST(MeshBatchRecord_ResetFieldsTakeTheClassDefault) {
    MeshBatchScene scene("mesh-batch-reset");
    REQUIRE(scene.ready);
    Allocator& allocator = scene.scene.env.allocator;
    LevelAuthor author(scene.scene, LevelId, LevelPath, AuthorSalt);
    REQUIRE(author.ready);
    // 프로필을 정하면 메시의 충돌을 쓰는 설정도 꺼진다.
    constexpr StringView Reset[] = {"collisionProfileName", "bodySettings", "disableCollision",
                                    "useDefaultCollision"};
    ComponentRecorder recorder(allocator);
    REQUIRE(recorder.Open(author.GetWorld(), {.resetFields = Reset}));
    const ObjectHandle plain = author.Mesh(ChairMesh, Transform{});
    const ObjectHandle other = author.Mesh(ChairMesh, Transform{});
    CHECK(author.Edit<StaticMeshComponent>(other, [](StaticMeshComponent& value) noexcept {
        return value.SetCollisionProfileName("NoCollision");
    }));
    ComponentRecord first(allocator);
    ComponentRecord second(allocator);
    REQUIRE(recorder.Encode(plain, OwnerValues{}, first));
    OwnerValues withoutCollision;
    withoutCollision.disablesCollision = true;
    REQUIRE(recorder.Encode(other, withoutCollision, second));
    CHECK((!first.skipped && !second.skipped && !first.bytes.IsEmpty()));
    CHECK(SameBytes(first.bytes.View(), second.bytes.View()));

    // 고르지 않은 필드는 그대로 나눈다.
    CHECK(author.Edit<StaticMeshComponent>(
        other, [](StaticMeshComponent& value) noexcept { value.SetCastShadow(false); }));
    REQUIRE(recorder.Encode(other, withoutCollision, second));
    CHECK(!SameBytes(first.bytes.View(), second.bytes.View()));

    // 기본 선택지는 충돌도 나눈다.
    ComponentRecorder strict(allocator);
    REQUIRE(strict.Open(author.GetWorld()));
    CHECK(author.Edit<StaticMeshComponent>(
        other, [](StaticMeshComponent& value) noexcept { value.SetCastShadow(true); }));
    REQUIRE(strict.Encode(plain, OwnerValues{}, first));
    REQUIRE(strict.Encode(other, OwnerValues{}, second));
    CHECK(!SameBytes(first.bytes.View(), second.bytes.View()));

    constexpr StringView Unknown[] = {"noSuchField"};
    CHECK(BatchErrorOf(strict.Open(author.GetWorld(), {.resetFields = Unknown})) ==
          ErrorCode::NotFound);
}

// 이벤트를 묶은 컴포넌트는 묶지 않지만, 참조를 비우기로 하면 묶지 않은 것과 같은 기준이다.
TEST(MeshBatchRecord_DroppedReferencesDoNotRefuse) {
    MeshBatchScene scene("mesh-batch-dropped");
    REQUIRE(scene.ready);
    REQUIRE(generated::LevelMeshBatchingTestFixtures::RegisterModuleTypes(scene.scene.env.modules));
    Allocator& allocator = scene.scene.env.allocator;
    LevelAuthor author(scene.scene, LevelId, LevelPath, AuthorSalt);
    REQUIRE(author.ready);
    World& world = author.GetWorld();
    const ObjectHandle host = author.Host(Transform{});
    const ObjectHandle listener =
        author.AttachMesh<DerivedMeshComponent>(host, ChairMesh, Transform{});
    const ObjectHandle plain = author.AttachMesh<StaticMeshComponent>(host, ChairMesh, Transform{});
    const ObjectHandle publisher =
        author.AttachMesh<StaticMeshComponent>(host, ChairMesh, Transform{});
    auto handler = scene.scene.env.types.FindFunctionByName(
        GeneratedType<DerivedMeshComponent>::Id(), "OnNeighborWake");
    REQUIRE(handler);
    CHECK(author.Edit<StaticMeshComponent>(publisher, [&](StaticMeshComponent& value) noexcept {
        CHECK(value.componentWake.TryBind(world.Objects(), world.Access(), listener,
                                          handler.Value().Schema().id));
    }));

    ComponentRecord expected(allocator);
    ComponentRecord record(allocator);
    ComponentRecorder strict(allocator);
    REQUIRE(strict.Open(world));
    REQUIRE(strict.Encode(publisher, OwnerValues{}, record));
    CHECK((record.skipped && record.reason == MeshBatchSkipReason::ObjectReference));

    ComponentRecorder dropping(allocator);
    REQUIRE(dropping.Open(world, {.dropsReferences = true}));
    REQUIRE(dropping.Encode(plain, OwnerValues{}, expected));
    REQUIRE(dropping.Encode(publisher, OwnerValues{}, record));
    CHECK((!record.skipped && !record.bytes.IsEmpty()));
    CHECK(SameBytes(record.bytes.View(), expected.bytes.View()));
}

// 파생 클래스는 고를 때만 받고, 기준은 기반 클래스와 같다.
TEST(MeshBatchRecord_DerivedClassesShareTheBaseRecord) {
    MeshBatchScene scene("mesh-batch-derived");
    REQUIRE(scene.ready);
    REQUIRE(generated::LevelMeshBatchingTestFixtures::RegisterModuleTypes(scene.scene.env.modules));
    Allocator& allocator = scene.scene.env.allocator;
    LevelAuthor author(scene.scene, LevelId, LevelPath, AuthorSalt);
    REQUIRE(author.ready);
    const ObjectHandle host = author.Host(Transform{});
    const ObjectHandle plain = author.AttachMesh<StaticMeshComponent>(host, ChairMesh, Transform{});
    const ObjectHandle derived =
        author.AttachMesh<DerivedMeshComponent>(host, ChairMesh, Transform{});
    ComponentRecord expected(allocator);
    ComponentRecord record(allocator);
    ComponentRecorder strict(allocator);
    REQUIRE(strict.Open(author.GetWorld()));
    REQUIRE(strict.Encode(plain, OwnerValues{}, expected));
    CHECK(BatchErrorOf(strict.Encode(derived, OwnerValues{}, record)) == ErrorCode::TypeMismatch);

    ComponentRecorder accepting(allocator);
    REQUIRE(accepting.Open(author.GetWorld(), {.acceptsDerived = true}));
    REQUIRE(accepting.Encode(derived, OwnerValues{}, record));
    CHECK((!record.bytes.IsEmpty() && SameBytes(record.bytes.View(), expected.bytes.View())));
}

// 스플라인 메시는 자기 클래스의 record로 옮긴다. 휨과 그리기 거리가 그대로 남는다.
TEST(MeshBatchRecord_SplineMeshesKeepTheirOwnClass) {
    MeshBatchScene scene("mesh-batch-spline");
    REQUIRE(scene.ready);
    Allocator& allocator = scene.scene.env.allocator;
    LevelAuthor author(scene.scene, LevelId, LevelPath, AuthorSalt);
    REQUIRE(author.ready);
    const ObjectHandle host = author.Host(Transform{});
    const ObjectHandle straight =
        author.AttachMesh<SplineMeshComponent>(host, ChairMesh, Transform{});
    const ObjectHandle bent = author.AttachMesh<SplineMeshComponent>(host, ChairMesh, Transform{});
    const ObjectHandle plain = author.AttachMesh<StaticMeshComponent>(host, ChairMesh, Transform{});
    CHECK(author.Edit<SplineMeshComponent>(bent, [](SplineMeshComponent& value) noexcept {
        return value.SetEndPosition(Vec3d(300.0, 50.0, 0.0));
    }));
    ComponentRecorder recorder(allocator);
    REQUIRE(recorder.Open(author.GetWorld(), {.target = GeneratedType<SplineMeshComponent>::Id()}));
    ComponentRecord first(allocator);
    ComponentRecord second(allocator);
    REQUIRE(recorder.Encode(straight, OwnerValues{}, first));
    REQUIRE(recorder.Encode(bent, OwnerValues{}, second));
    CHECK(!SameBytes(first.bytes.View(), second.bytes.View()));
    CHECK(BatchErrorOf(recorder.Encode(plain, OwnerValues{}, first)) == ErrorCode::TypeMismatch);

    // 부모 Component의 참조는 견주지 않으므로 비운다.
    ObjectRecordReferences references;
    references.number = [](ObjectHandle, bool, void*) noexcept {
        return Result<uint32>::Success(0);
    };
    World& world = author.GetWorld();
    auto source = EncodeObjectRecord(allocator, world.Objects(), world.Access(), bent, references,
                                     ObjectRecordOptions{});
    REQUIRE(source);
    const TypeSchema& schema = GeneratedType<SplineMeshComponent>::Schema();
    usize compared = 0;
    for (const FieldSchema& field : schema.fields) {
        if (ToolNameOf(field) != "splineParams" && ToolNameOf(field) != "minDrawDistance") {
            continue;
        }

        Array<uint8> original(allocator);
        Array<uint8> carried(allocator);
        REQUIRE(ReadPayload(allocator, source.Value().View(), schema, field.id, original));
        REQUIRE(ReadPayload(allocator, second.bytes.View(), schema, field.id, carried));
        CHECK(SameBytes(original.View(), carried.View()));
        ++compared;
    }

    CHECK(compared == 2);
}

} // namespace rocks::mesh_batch_test::mesh_batch_record_file
