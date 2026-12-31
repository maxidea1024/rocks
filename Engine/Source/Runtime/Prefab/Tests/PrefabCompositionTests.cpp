#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/NamePool.h>
#include <Meta/PropertyPathSchema.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <Prefab/PrefabAsset.generated.h>
#include <Prefab/PrefabLimits.h>
#include <Prefab/PrefabModule.h>
#include <Prefab/PrefabPlacement.generated.h>
#include <Prefab/PrefabRevision.h>
#include <Prefab/PrefabSpawn.h>
#include <Serialization/Record.h>
#include <TestSupport/Test.h>
#include <World/World.h>

// 프리팹 variant·중첩 형식 시험이다(Docs/Design/Prefab/12-Pf6NestingVariant.ko.md 15.3절 PF6a):
// 주소 entity 접기(P6-D3), 모양 규칙(ValidatePrefabComposition — Caller·Loaded 코드),
// contentRevision v2(칸마다 값이 바뀌고 golden이 고정), 리플렉션 MaxElements와 한도 상수.
using namespace rocks;
namespace prefab_composition_tests_file {

namespace {

constexpr ContextId CompositionContext{0x50524f434f4d0001ull, 1};
constexpr Guid NodeA{0x0a00000000000001ull, 1};
constexpr Guid NodeB{0x0a00000000000001ull, 2};
constexpr Guid NodeAdded{0x0a00000000000001ull, 4};
constexpr Guid NestedFirst{0x0c00000000000001ull, 1};
constexpr Guid NestedSecond{0x0c00000000000001ull, 2};
constexpr Guid InnerNested{0x0c00000000000001ull, 3};
constexpr Guid InnerA{0x0d00000000000001ull, 1};
constexpr Guid InnerB{0x0d00000000000001ull, 2};
constexpr Guid FieldOne{0x0f00000000000001ull, 1};
constexpr Guid FieldTwo{0x0f00000000000001ull, 2};
constexpr Guid TypeFirst{0x7700000000000001ull, 1};
constexpr Guid InnerPrefab{0x0e00000000000001ull, 1};
constexpr Guid BasePrefab{0x0e00000000000001ull, 2};
constexpr uint32 U32Wire = static_cast<uint32>(WireType::U32);
// 깨진 회전(단위 quaternion 아님)의 w다.
constexpr double BrokenRotationW = 2.0;

// Prefab·World 타입을 등록한 Registry 하나다(PrefabAsset은 객체라 Registry에서 만든다).
struct CompositionScene {
    CompositionScene() noexcept : types(allocator), modules(types, allocator), names(allocator) {
        registered = names.Initialize().IsOk() && RegisterWorldTypes(modules).IsOk() &&
                     RegisterPrefabTypes(modules).IsOk();
    }

    ~CompositionScene() {
        CHECK(modules.Unregister().IsOk());
        CHECK(names.Shutdown().IsOk());
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    NamePool names;
    bool registered = false;
};

bool AddNested(PrefabAsset& asset, Guid instance) noexcept {
    PrefabPlacement placement(asset.nested.GetAllocator());
    placement.instanceGuid = instance;
    placement.prefab.asset = AssetId{InnerPrefab};
    return asset.nested.TryPushBack(Move(placement)).IsOk();
}

bool AddRow(PrefabAsset& asset, uint32 referrer, Span<const LevelExpandedReferenceStep> path,
            Span<const Guid> target, Guid node) noexcept {
    PrefabCrossReference row(asset.crossReferences.GetAllocator());
    row.referrer = referrer;
    row.target.node = node;
    return row.path.TryAppend(path).IsOk() && row.target.instancePath.TryAppend(target).IsOk() &&
           asset.crossReferences.TryPushBack(Move(row)).IsOk();
}

bool AddAddress(PrefabOverrideSet& set, Guid node) noexcept {
    PrefabNodeAddress address(set.addresses.GetAllocator());
    address.node = node;
    return set.addresses.TryPushBack(Move(address)).IsOk();
}

// 원형 노드 하나(NodeA)에 값 항목 하나인 집합이다.
bool FillOverride(PrefabOverrideSet& set) noexcept {
    set.archetypeNodes = 1;
    PrefabValueOverride value(set.values.GetAllocator());
    value.address = 1;
    value.wireType = U32Wire;
    const uint8 payload[] = {7, 0, 0, 0};
    return AddAddress(set, NodeA) && value.path.TryPushBack(FieldOne).IsOk() &&
           value.payload.TryAppend(Span<const uint8>(payload)).IsOk() &&
           set.values.TryPushBack(Move(value)).IsOk();
}

// 추가 중첩 인스턴스 하나만 둔 집합이다(prefab 에셋 집합에서는 허용 — P6-D8).
bool FillAddedNested(PrefabOverrideSet& set) noexcept {
    PrefabAddedNode node(set.added.GetAllocator());
    node.kind = PrefabAddedNodeKind::NestedInstance;
    node.prefab.asset = AssetId{InnerPrefab};
    node.transform.translation = Vec3d(0.0, 0.0, 50.0);
    return AddAddress(set, NodeAdded) && set.added.TryPushBack(Move(node)).IsOk();
}

// 모양 규칙을 지키는 세 꼴이다.
enum class Shape : uint8 {
    // 본문 노드 둘(A·B) + 중첩 둘 + 참조 행 둘.
    Plain,
    // 기준 + override 집합, 본문 빔.
    Variant,
    // 본문 없이 중첩 하나.
    NestedOnly
};

bool Fill(PrefabAsset& asset, Shape shape) noexcept {
    if (shape == Shape::Variant) {
        asset.base.asset = AssetId{BasePrefab};
        return FillOverride(asset.overrides);
    }

    if (shape == Shape::NestedOnly) {
        return AddNested(asset, NestedFirst);
    }

    asset.objectCount = 2;
    asset.body.bulkId = 1;
    PrefabNodeInfo a;
    a.node = NodeA;
    PrefabNodeInfo b;
    b.node = NodeB;
    const LevelExpandedReferenceStep first[] = {{FieldOne, 0, false}};
    const LevelExpandedReferenceStep second[] = {{FieldOne, 2, true}, {FieldTwo, 0, false}};
    const Guid firstTarget[] = {NestedFirst};
    const Guid secondTarget[] = {NestedSecond, InnerNested};
    return asset.nodeInfo.TryPushBack(a).IsOk() && asset.nodeInfo.TryPushBack(b).IsOk() &&
           AddNested(asset, NestedFirst) && AddNested(asset, NestedSecond) &&
           AddRow(asset, 0, first, firstTarget, InnerA) &&
           AddRow(asset, 1, second, secondTarget, InnerB);
}

// 기대 결과의 종류다(출처마다 오류·진단이 정해진다).
enum class Expect : uint8 {
    Valid,
    Malformed,
    Duplicate,
    OverrideMalformed,
    NodeLimit,
    CrossReferenceLimit
};

struct Verdict {
    ErrorCode error = ErrorCode::None;
    AssetDiagnosticCode code = AssetDiagnosticCode::None;
};

Verdict Expected(Expect expect, PrefabOverrideSource source) noexcept {
    const bool loaded = source == PrefabOverrideSource::Loaded;
    const ErrorCode format = loaded ? ErrorCode::CorruptData : ErrorCode::InvalidArgument;
    switch (expect) {
    case Expect::Valid:
        return {};
    case Expect::Malformed:
        return {format, loaded ? AssetDiagnosticCode::CorruptPackage
                               : AssetDiagnosticCode::PrefabUnsaveableNode};
    case Expect::Duplicate:
        return {format, AssetDiagnosticCode::PrefabDuplicateNodeGuid};
    case Expect::OverrideMalformed:
        return {format, loaded ? AssetDiagnosticCode::CorruptPackage
                               : AssetDiagnosticCode::PrefabOverridePathInvalid};
    case Expect::NodeLimit:
        return {ErrorCode::CapacityExceeded, AssetDiagnosticCode::PrefabNodeLimit};
    case Expect::CrossReferenceLimit:
        return {ErrorCode::CapacityExceeded, AssetDiagnosticCode::PrefabCrossReferenceLimit};
    }

    return {};
}

// 모양 위반 하나다(이름은 실패 메시지용).
struct ShapeCase {
    const char* name;
    Shape shape;
    bool (*mutate)(PrefabAsset&) noexcept;
    Expect expect;
};

bool Unchanged(PrefabAsset&) noexcept {
    return true;
}

bool PlainWithBase(PrefabAsset& asset) noexcept {
    asset.base.asset = AssetId{BasePrefab};
    return true;
}

bool PlainBasePathOnly(PrefabAsset& asset) noexcept {
    return asset.base.objectPath.TryAssign("Stray").IsOk();
}

bool PlainWithOverrides(PrefabAsset& asset) noexcept {
    return AddAddress(asset.overrides, NodeA);
}

bool PlainNestedAddedInstance(PrefabAsset& asset) noexcept {
    return FillAddedNested(asset.nested[0].overrides);
}

bool NestedZeroGuid(PrefabAsset& asset) noexcept {
    asset.nested[0].instanceGuid = Guid{};
    return true;
}

bool NestedUnordered(PrefabAsset& asset) noexcept {
    asset.nested[0].instanceGuid = NestedSecond;
    asset.nested[1].instanceGuid = NestedFirst;
    return true;
}

bool NestedRepeated(PrefabAsset& asset) noexcept {
    asset.nested[1].instanceGuid = NestedFirst;
    return true;
}

bool NestedCollidesBody(PrefabAsset& asset) noexcept {
    asset.nested[0].instanceGuid = NodeA;
    return true;
}

bool NestedNullPrefab(PrefabAsset& asset) noexcept {
    asset.nested[0].prefab.asset = AssetId{};
    return true;
}

bool NestedBrokenTransform(PrefabAsset& asset) noexcept {
    asset.nested[0].transform.rotation.w = BrokenRotationW;
    return true;
}

bool NestedOverridesMalformed(PrefabAsset& asset) noexcept {
    asset.nested[0].overrides.archetypeNodes = 1;
    return true;
}

bool RowReferrerOutside(PrefabAsset& asset) noexcept {
    asset.crossReferences[1].referrer = 2;
    return true;
}

bool RowPathEmpty(PrefabAsset& asset) noexcept {
    asset.crossReferences[0].path.Clear();
    return true;
}

bool RowPathTooLong(PrefabAsset& asset) noexcept {
    Array<LevelExpandedReferenceStep>& path = asset.crossReferences[0].path;
    while (path.Size() <= MaxPropertyPathSteps) {
        if (!path.TryPushBack(LevelExpandedReferenceStep{FieldTwo, 0, false})) {
            return false;
        }
    }

    return true;
}

bool RowStepZeroField(PrefabAsset& asset) noexcept {
    asset.crossReferences[0].path[0].field = Guid{};
    return true;
}

bool RowUnindexedIndex(PrefabAsset& asset) noexcept {
    asset.crossReferences[0].path[0].index = 1;
    return true;
}

bool RowTargetPathEmpty(PrefabAsset& asset) noexcept {
    asset.crossReferences[0].target.instancePath.Clear();
    return true;
}

bool RowTargetPathTooLong(PrefabAsset& asset) noexcept {
    Array<Guid>& path = asset.crossReferences[1].target.instancePath;
    while (path.Size() <= MaxPrefabNestingDepth) {
        if (!path.TryPushBack(InnerNested)) {
            return false;
        }
    }

    return true;
}

bool RowTargetZeroStep(PrefabAsset& asset) noexcept {
    asset.crossReferences[1].target.instancePath[1] = Guid{};
    return true;
}

bool RowTargetOutsideNested(PrefabAsset& asset) noexcept {
    asset.crossReferences[0].target.instancePath[0] = NodeB;
    return true;
}

bool RowTargetZeroNode(PrefabAsset& asset) noexcept {
    asset.crossReferences[0].target.node = Guid{};
    return true;
}

bool RowsUnordered(PrefabAsset& asset) noexcept {
    asset.crossReferences[0].referrer = 1;
    asset.crossReferences[1].referrer = 0;
    return true;
}

bool RowsDuplicate(PrefabAsset& asset) noexcept {
    PrefabCrossReference& row = asset.crossReferences[1];
    row.referrer = 0;
    row.path.Clear();
    return row.path.TryPushBack(LevelExpandedReferenceStep{FieldOne, 0, false}).IsOk();
}

bool VariantWithObjects(PrefabAsset& asset) noexcept {
    asset.objectCount = 1;
    return true;
}

bool VariantWithBulk(PrefabAsset& asset) noexcept {
    asset.body.bulkId = 1;
    return true;
}

bool VariantWithNodeInfo(PrefabAsset& asset) noexcept {
    PrefabNodeInfo info;
    info.node = NodeA;
    return asset.nodeInfo.TryPushBack(info).IsOk();
}

bool VariantWithBodyTypes(PrefabAsset& asset) noexcept {
    return asset.bodyTypes.TryPushBack(WorldBodyType{}).IsOk();
}

bool VariantWithBodySubobjects(PrefabAsset& asset) noexcept {
    return asset.bodySubobjects.TryPushBack(WorldBodySubobject{}).IsOk();
}

bool VariantWithNested(PrefabAsset& asset) noexcept {
    return AddNested(asset, NestedFirst);
}

bool VariantWithRows(PrefabAsset& asset) noexcept {
    const LevelExpandedReferenceStep path[] = {{FieldOne, 0, false}};
    const Guid target[] = {NestedFirst};
    return AddRow(asset, 0, path, target, InnerA);
}

bool VariantOverridesMalformed(PrefabAsset& asset) noexcept {
    asset.overrides.archetypeNodes = 2;
    return true;
}

bool VariantAddedInstance(PrefabAsset& asset) noexcept {
    asset.overrides.archetypeNodes = 0;
    asset.overrides.addresses.Clear();
    asset.overrides.values.Clear();
    return FillAddedNested(asset.overrides);
}

bool NestedOnlyEmpty(PrefabAsset& asset) noexcept {
    asset.nested.Clear();
    return true;
}

bool NestedOnlyWithBulk(PrefabAsset& asset) noexcept {
    asset.body.bulkId = 1;
    return true;
}

bool NestedOnlyWithNodeInfo(PrefabAsset& asset) noexcept {
    PrefabNodeInfo info;
    info.node = NodeA;
    return asset.nodeInfo.TryPushBack(info).IsOk();
}

bool NestedOnlyWithBodyTypes(PrefabAsset& asset) noexcept {
    return asset.bodyTypes.TryPushBack(WorldBodyType{}).IsOk();
}

bool NestedOnlyWithBodySubobjects(PrefabAsset& asset) noexcept {
    return asset.bodySubobjects.TryPushBack(WorldBodySubobject{}).IsOk();
}

bool PlainTooManyNested(PrefabAsset& asset) noexcept {
    while (asset.nested.Size() <= MaxPrefabNestedInstances) {
        if (!AddNested(asset, InnerNested)) {
            return false;
        }
    }

    return true;
}

// 편집기 본문 노드 수가 MaxPrefabNodes를 넘는다(nodeInfo 반사 한도는 쿠킹 원형 합이라 더 크다 —
// Docs/Design/Prefab/30-Pf8cPartialGraphs.ko.md 16.38.1절 E6).
bool PlainTooManyBodyNodes(PrefabAsset& asset) noexcept {
    asset.objectCount = MaxPrefabNodes + 1;
    return true;
}

bool PlainTooManyNodeInfo(PrefabAsset& asset) noexcept {
    while (asset.nodeInfo.Size() <= MaxPrefabNodes) {
        PrefabNodeInfo info;
        info.node = Guid{0x4e4f4445ull, asset.nodeInfo.Size() + 1};
        if (!asset.nodeInfo.TryPushBack(info)) {
            return false;
        }
    }

    return true;
}

bool PlainTooManyRows(PrefabAsset& asset) noexcept {
    const LevelExpandedReferenceStep path[] = {{FieldOne, 0, false}};
    const Guid target[] = {NestedFirst};
    while (asset.crossReferences.Size() <= MaxPrefabCrossReferences) {
        if (!AddRow(asset, 0, path, target, InnerA)) {
            return false;
        }
    }

    return true;
}

constexpr ShapeCase ShapeCases[] = {
    {"Plain", Shape::Plain, &Unchanged, Expect::Valid},
    {"Variant", Shape::Variant, &Unchanged, Expect::Valid},
    {"NestedOnly", Shape::NestedOnly, &Unchanged, Expect::Valid},
    {"PlainNestedAddedInstance", Shape::Plain, &PlainNestedAddedInstance, Expect::Valid},
    {"VariantAddedInstance", Shape::Variant, &VariantAddedInstance, Expect::Valid},
    {"PlainWithBase", Shape::Plain, &PlainWithBase, Expect::Malformed},
    {"PlainBasePathOnly", Shape::Plain, &PlainBasePathOnly, Expect::Malformed},
    {"PlainWithOverrides", Shape::Plain, &PlainWithOverrides, Expect::Malformed},
    {"NestedZeroGuid", Shape::Plain, &NestedZeroGuid, Expect::Duplicate},
    {"NestedUnordered", Shape::Plain, &NestedUnordered, Expect::Duplicate},
    {"NestedRepeated", Shape::Plain, &NestedRepeated, Expect::Duplicate},
    {"NestedCollidesBody", Shape::Plain, &NestedCollidesBody, Expect::Duplicate},
    {"NestedNullPrefab", Shape::Plain, &NestedNullPrefab, Expect::Malformed},
    {"NestedBrokenTransform", Shape::Plain, &NestedBrokenTransform, Expect::Malformed},
    {"NestedOverridesMalformed", Shape::Plain, &NestedOverridesMalformed,
     Expect::OverrideMalformed},
    {"RowReferrerOutside", Shape::Plain, &RowReferrerOutside, Expect::Malformed},
    {"RowPathEmpty", Shape::Plain, &RowPathEmpty, Expect::Malformed},
    {"RowPathTooLong", Shape::Plain, &RowPathTooLong, Expect::Malformed},
    {"RowStepZeroField", Shape::Plain, &RowStepZeroField, Expect::Malformed},
    {"RowUnindexedIndex", Shape::Plain, &RowUnindexedIndex, Expect::Malformed},
    {"RowTargetPathEmpty", Shape::Plain, &RowTargetPathEmpty, Expect::Malformed},
    {"RowTargetPathTooLong", Shape::Plain, &RowTargetPathTooLong, Expect::Malformed},
    {"RowTargetZeroStep", Shape::Plain, &RowTargetZeroStep, Expect::Malformed},
    {"RowTargetOutsideNested", Shape::Plain, &RowTargetOutsideNested, Expect::Malformed},
    {"RowTargetZeroNode", Shape::Plain, &RowTargetZeroNode, Expect::Malformed},
    {"RowsUnordered", Shape::Plain, &RowsUnordered, Expect::Malformed},
    {"RowsDuplicate", Shape::Plain, &RowsDuplicate, Expect::Malformed},
    {"VariantWithObjects", Shape::Variant, &VariantWithObjects, Expect::Malformed},
    {"VariantWithBulk", Shape::Variant, &VariantWithBulk, Expect::Malformed},
    {"VariantWithNodeInfo", Shape::Variant, &VariantWithNodeInfo, Expect::Malformed},
    {"VariantWithBodyTypes", Shape::Variant, &VariantWithBodyTypes, Expect::Malformed},
    {"VariantWithBodySubobjects", Shape::Variant, &VariantWithBodySubobjects, Expect::Malformed},
    {"VariantWithNested", Shape::Variant, &VariantWithNested, Expect::Malformed},
    {"VariantWithRows", Shape::Variant, &VariantWithRows, Expect::Malformed},
    {"VariantOverridesMalformed", Shape::Variant, &VariantOverridesMalformed,
     Expect::OverrideMalformed},
    {"NestedOnlyEmpty", Shape::NestedOnly, &NestedOnlyEmpty, Expect::Malformed},
    {"NestedOnlyWithBulk", Shape::NestedOnly, &NestedOnlyWithBulk, Expect::Malformed},
    {"NestedOnlyWithNodeInfo", Shape::NestedOnly, &NestedOnlyWithNodeInfo, Expect::Malformed},
    {"NestedOnlyWithBodyTypes", Shape::NestedOnly, &NestedOnlyWithBodyTypes, Expect::Malformed},
    {"NestedOnlyWithBodySubobjects", Shape::NestedOnly, &NestedOnlyWithBodySubobjects,
     Expect::Malformed},
    {"PlainTooManyNested", Shape::Plain, &PlainTooManyNested, Expect::NodeLimit},
    {"PlainTooManyBodyNodes", Shape::Plain, &PlainTooManyBodyNodes, Expect::NodeLimit},
    {"PlainTooManyNodeInfo", Shape::Plain, &PlainTooManyNodeInfo, Expect::NodeLimit},
    {"PlainTooManyRows", Shape::Plain, &PlainTooManyRows, Expect::CrossReferenceLimit},
};

// 원소 사본 helper다(contentRevision 시험 — 객체 없이 view만 만든다).
bool MakeNestedPlacement(PrefabPlacement& placement) noexcept {
    placement.instanceGuid = Guid{0x21, 0x22};
    placement.prefab.asset = AssetId{Guid{0x31, 0x32}};
    for (usize index = 0; index < ContentHash::Bytes; ++index) {
        placement.baseRevision.bytes[index] = static_cast<uint8>(index);
    }

    placement.transform.translation = Vec3d(100.0, -0.0, 0.0);
    return true;
}

bool MakeRow(PrefabCrossReference& row) noexcept {
    row.referrer = 1;
    row.target.node = Guid{0x51, 0x52};
    return row.path.TryPushBack(LevelExpandedReferenceStep{Guid{0x41, 0x42}, 3, true}).IsOk() &&
           row.target.instancePath.TryPushBack(Guid{0x21, 0x22}).IsOk();
}

// golden variant 집합(시험 밖 계산과 같은 입력): 원형 노드 A + 추가 중첩 하나, 값 하나, 타입
// 버전 하나.
bool MakeVariantSet(PrefabOverrideSet& set) noexcept {
    if (!FillOverride(set)) {
        return false;
    }

    PrefabAddedNode node(set.added.GetAllocator());
    node.kind = PrefabAddedNodeKind::NestedInstance;
    node.prefab.asset = AssetId{Guid{0x71, 0x72}};
    node.transform.translation = Vec3d(0.0, 0.0, 50.0);
    return AddAddress(set, NodeAdded) && set.added.TryPushBack(Move(node)).IsOk() &&
           set.typeVersions.TryPushBack(PrefabTypeVersion{TypeFirst, 1}).IsOk();
}

ContentHash HashOf(NamePool& names, Span<const uint8> body, Span<const PrefabNodeInfo> nodes,
                   const PrefabCompositionView& view) noexcept {
    auto revision = ComputePrefabContentRevision(names, body, nodes, view);
    CHECK(revision);
    return revision ? revision.Value() : ContentHash{};
}

ContentHash Golden(const char* hex) noexcept {
    auto parsed = ContentHash::ParseHex(hex);
    CHECK(parsed);
    return parsed ? parsed.Value() : ContentHash{};
}

} // namespace

// 주소 entity 접기(P6-D3): 빈 경로는 NodeGuid 그대로, 경로 [N]은 중첩 인스턴스 N을 instanceGuid
// N으로 spawn한 Entity와 같고, 경로는 뒤에서부터 감싸며 순서가 값을 바꾼다.
TEST(PrefabAddress_FoldMatchesNestedInstanceEntity) {
    CHECK(DerivePrefabAddressEntity(Span<const Guid>(), InnerA) == InnerA);
    const Guid one[] = {NestedFirst};
    CHECK(DerivePrefabAddressEntity(one, InnerA) == DerivePrefabEntityId(NestedFirst, InnerA));
    const Guid two[] = {NestedFirst, NestedSecond};
    const Guid reversed[] = {NestedSecond, NestedFirst};
    const Guid folded = DerivePrefabAddressEntity(two, InnerA);
    CHECK(folded == DerivePrefabEntityId(NestedFirst, DerivePrefabEntityId(NestedSecond, InnerA)));
    CHECK(!(folded == DerivePrefabAddressEntity(reversed, InnerA)));
    CHECK(!(folded == DerivePrefabAddressEntity(one, InnerA)));
    CHECK(!(DerivePrefabAddressEntity(two, InnerB) == folded));
    // 인스턴스 I 안 Entity: 바깥 인스턴스가 감싼 값 — 중첩 경로 없는 노드와 겹치지 않는다.
    const Guid instance{0x1100000000000001ull, 1};
    CHECK(!(DerivePrefabEntityId(instance, folded) == DerivePrefabEntityId(instance, InnerA)));
}

// 모양 규칙(15.3절): 세 꼴은 통과하고, 위반은 Caller면 InvalidArgument(PrefabUnsaveableNode·
// PrefabDuplicateNodeGuid·override 집합 진단), Loaded면 CorruptData(CorruptPackage·
// PrefabDuplicateNodeGuid)이고, 한도는 출처와 무관하게 CapacityExceeded다.
TEST(PrefabComposition_ShapeRules) {
    CompositionScene scene;
    REQUIRE(scene.registered);
    ObjectRegistry registry(scene.allocator, scene.types, CompositionContext);
    const ObjectAccessContext access = registry.OwnerAccess();
    const PrefabOverrideSource sources[] = {PrefabOverrideSource::Caller,
                                            PrefabOverrideSource::Loaded};
    for (const ShapeCase& entry : ShapeCases) {
        auto made = registry.NewObject<PrefabAsset>(access, GeneratedType<PrefabAsset>::Id());
        REQUIRE(made);
        auto borrowed = registry.ResolveForWrite<PrefabAsset>(access, made.Value().Handle());
        REQUIRE(borrowed);
        auto value = borrowed.Value().Get();
        REQUIRE(value);
        PrefabAsset& asset = *value.Value();
        if (!Fill(asset, entry.shape) || !entry.mutate(asset)) {
            test::RecordFailure(entry.name, __FILE__, __LINE__);
            continue;
        }

        for (const PrefabOverrideSource source : sources) {
            AssetDiagnostic failure;
            auto valid = ValidatePrefabComposition(scene.allocator, asset, source, &failure);
            const Verdict expected = Expected(entry.expect, source);
            const ErrorCode error = valid ? ErrorCode::None : valid.Error();
            if (error != expected.error || failure.code != expected.code) {
                test::RecordFailure(entry.name, __FILE__, __LINE__);
            }
        }
    }

    CHECK(registry.Shutdown(access));
}

// contentRevision v2(15.3절): 빈 구성은 2인자 함수와 같고, 칸마다 바뀌면 값이 바뀌며(-0.0과
// 0.0은 같다), 고정 입력 셋의 값은 golden이다(시험 밖 BLAKE3 계산). Name은 원문으로 들어가고
// 읽을 수 없으면 실패한다.
TEST(PrefabAsset_ContentRevisionCoversComposition) {
    CompositionScene scene;
    REQUIRE(scene.registered);
    Allocator& allocator = scene.allocator;
    NamePool& names = scene.names;
    const uint8 body[] = {1, 2, 3};
    PrefabNodeInfo nodes[2];
    nodes[0].node = Guid{0x0102030405060708ull, 0x1112131415161718ull};
    nodes[1].node = Guid{0xAull, 0xBull};
    nodes[1].kind = PrefabNodeKind::ClassSubobject;
    nodes[1].subobject = Guid{0xCull, 0xDull};
    const Span<const uint8> bodyView(body);
    const Span<const PrefabNodeInfo> nodeView(nodes);

    // 빈 구성: 2인자 = 빈 view = 빈 집합을 가리키는 view = golden.
    const ContentHash plain =
        Golden("16fcb02fc364677e859457da759ce35cd932d0c21ded3a176d3daf17d84f3a2d");
    CHECK(ComputePrefabContentRevision(bodyView, nodeView) == plain);
    CHECK(HashOf(names, bodyView, nodeView, PrefabCompositionView{}) == plain);
    PrefabOverrideSet empty(allocator);
    PrefabCompositionView emptySet;
    emptySet.overrides = &empty;
    CHECK(HashOf(names, bodyView, nodeView, emptySet) == plain);

    // 중첩 하나·참조 행 하나.
    PrefabPlacement placement(allocator);
    PrefabCrossReference row(allocator);
    REQUIRE(MakeNestedPlacement(placement) && MakeRow(row));
    PrefabCompositionView nested;
    nested.nested = Span<const PrefabPlacement>(&placement, 1);
    nested.crossReferences = Span<const PrefabCrossReference>(&row, 1);
    const ContentHash nestedHash =
        Golden("ba40b4e69dfbbbb44be2684da3635a33c3d82e57cf541171b79e91cca8906cda");
    CHECK(HashOf(names, bodyView, nodeView, nested) == nestedHash);
    auto changes = [&](auto&& mutate, auto&& restore) noexcept {
        mutate();
        const bool changed = !(HashOf(names, bodyView, nodeView, nested) == nestedHash);
        restore();
        return changed;
    };
    CHECK(changes([&] { nested.base = AssetId{BasePrefab}; }, [&] { nested.base = AssetId{}; }));
    CHECK(changes([&] { placement.instanceGuid = InnerA; },
                  [&] { placement.instanceGuid = Guid{0x21, 0x22}; }));
    CHECK(changes([&] { placement.prefab.asset = AssetId{InnerPrefab}; },
                  [&] { placement.prefab.asset = AssetId{Guid{0x31, 0x32}}; }));
    CHECK(changes([&] { placement.baseRevision.bytes[31] = 0; },
                  [&] { placement.baseRevision.bytes[31] = 31; }));
    CHECK(changes([&] { placement.transform.translation.x = 101.0; },
                  [&] { placement.transform.translation.x = 100.0; }));
    CHECK(changes([&] { placement.transform.scale.z = 2.0; },
                  [&] { placement.transform.scale.z = 1.0; }));
    CHECK(changes(
        [&] {
            (void)placement.overrides.typeVersions.TryPushBack(PrefabTypeVersion{TypeFirst, 1});
        },
        [&] { placement.overrides.typeVersions.Clear(); }));
    CHECK(changes([&] { row.referrer = 0; }, [&] { row.referrer = 1; }));
    CHECK(changes([&] { row.path[0].field = FieldOne; },
                  [&] { row.path[0].field = Guid{0x41, 0x42}; }));
    CHECK(changes([&] { row.path[0].index = 4; }, [&] { row.path[0].index = 3; }));
    CHECK(changes([&] { row.path[0].indexed = false; }, [&] { row.path[0].indexed = true; }));
    CHECK(changes([&] { row.target.instancePath[0] = InnerNested; },
                  [&] { row.target.instancePath[0] = Guid{0x21, 0x22}; }));
    CHECK(changes([&] { row.target.node = InnerA; }, [&] { row.target.node = Guid{0x51, 0x52}; }));
    CHECK(changes([&] { (void)row.target.instancePath.TryPushBack(InnerNested); },
                  [&] { (void)row.target.instancePath.TryPopBack(); }));
    CHECK(changes([&] { nested.crossReferences = {}; },
                  [&] { nested.crossReferences = Span<const PrefabCrossReference>(&row, 1); }));
    // 파생 틀은 틀 있는 배치가 있을 때만 칸을 더한다(Docs/Design/Prefab/24-Pf7e3OneLevel.ko.md
    // 16.33.2절 O2): 틀을 넣으면 바뀌고 비우면 위 golden 그대로다.
    CHECK(changes([&] { (void)placement.entityFrame.TryPushBack(InnerNested); },
                  [&] { placement.entityFrame.Clear(); }));
    CHECK(HashOf(names, bodyView, nodeView, nested) == nestedHash);
    // -0.0과 0.0은 같은 값이다.
    placement.transform.translation.y = 0.0;
    CHECK(HashOf(names, bodyView, nodeView, nested) == nestedHash);

    // variant: base + override 집합(본문 빔).
    PrefabOverrideSet set(allocator);
    REQUIRE(MakeVariantSet(set));
    PrefabCompositionView variant;
    variant.base = AssetId{Guid{0x61, 0x62}};
    variant.overrides = &set;
    const ContentHash variantHash =
        Golden("bbc0dd816749f0c59b56e0cd8735ee07fede714d4ae68a6bceb2a6a9cf21f0fd");
    const Span<const uint8> noBody;
    const Span<const PrefabNodeInfo> noNodes;
    CHECK(HashOf(names, noBody, noNodes, variant) == variantHash);
    auto setChanges = [&](auto&& mutate, auto&& restore) noexcept {
        mutate();
        const bool changed = !(HashOf(names, noBody, noNodes, variant) == variantHash);
        restore();
        return changed;
    };
    CHECK(setChanges([&] { set.values[0].payload[0] = 8; }, [&] { set.values[0].payload[0] = 7; }));
    CHECK(
        setChanges([&] { set.addresses[0].node = NodeB; }, [&] { set.addresses[0].node = NodeA; }));
    CHECK(setChanges([&] { (void)set.addresses[0].instancePath.TryPushBack(NestedFirst); },
                     [&] { set.addresses[0].instancePath.Clear(); }));
    CHECK(setChanges([&] { (void)set.added[0].prefab.objectPath.TryAssign("Part"); },
                     [&] { set.added[0].prefab.objectPath.Clear(); }));
    CHECK(setChanges([&] { set.added[0].transform.translation.z = 51.0; },
                     [&] { set.added[0].transform.translation.z = 50.0; }));
    CHECK(setChanges([&] { set.typeVersions[0].version = 2; },
                     [&] { set.typeVersions[0].version = 1; }));
    CHECK(setChanges([&] { (void)set.removed.TryPushBack(1u); }, [&] { set.removed.Clear(); }));

    // Name은 원문이다: 같은 원문이면 같은 값, 다른 원문이면 다른 값, 다른 pool의 토큰은 실패.
    auto first = names.TryIntern("Child");
    auto second = names.TryIntern("Other");
    REQUIRE(first && second);
    set.added[0].name = first.Value();
    const ContentHash named = HashOf(names, noBody, noNodes, variant);
    CHECK(!(named == variantHash));
    set.added[0].name = second.Value();
    CHECK(!(HashOf(names, noBody, noNodes, variant) == named));
    NamePool foreign(allocator);
    REQUIRE(foreign.Initialize());
    auto stranger = foreign.TryIntern("Child");
    REQUIRE(stranger);
    set.added[0].name = stranger.Value();
    CHECK(!ComputePrefabContentRevision(names, noBody, noNodes, variant));
    ContentHasher hasher;
    CHECK(!HashPrefabOverrideSet(hasher, names, set));
    set.added[0].name = Name{};
    CHECK(foreign.Shutdown());
}

// 리플렉션 MaxElements(리터럴)는 한도 상수와 같다.
TEST(PrefabAsset_NestedMaxElementsMatchesLimit) {
    usize matched = 0;
    for (const FieldSchema& field : GeneratedType<PrefabAsset>::Schema().fields) {
        const StringView name(field.name.Data(), field.name.Size());
        if (name == "nested") {
            CHECK(field.maxElements == MaxPrefabNestedInstances);
            ++matched;
        } else if (name == "crossReferences") {
            CHECK(field.maxElements == MaxPrefabCrossReferences);
            ++matched;
        }
    }

    for (const FieldSchema& field : GeneratedType<PrefabCrossReference>::Schema().fields) {
        if (StringView(field.name.Data(), field.name.Size()) == "path") {
            CHECK(field.maxElements == MaxPropertyPathSteps);
            ++matched;
        }
    }

    CHECK(matched == 3);
}

// 배치 파생 틀의 MaxElements(리터럴)는 Entity 경로 한도와 같다.
TEST(PrefabPlacement_EntityFrameMaxElementsMatchesLimit) {
    usize matched = 0;
    for (const FieldSchema& field : GeneratedType<PrefabPlacement>::Schema().fields) {
        if (StringView(field.name.Data(), field.name.Size()) == "entityFrame") {
            CHECK(field.maxElements == MaxPrefabEntityPathDepth);
            ++matched;
        }
    }

    CHECK(matched == 1);
}

} // namespace prefab_composition_tests_file
