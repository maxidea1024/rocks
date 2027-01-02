#include <AssetRuntime/AssetDiagnosticCode.h>
#include <ContentHashing/DeriveGuid.h>
#include <Core/Diagnostics/LogSystem.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Prefab/PrefabLimits.h>
#include <Prefab/PrefabResolve.h>
#include <PrefabEditor/PrefabExplicitOverrides.h>
#include <PrefabEditor/PrefabOverrideRevert.h>
#include <TestSupport/Test.h>
#include <World/SceneComponent.h>
#include <World/World.h>
#include <World/LevelExpandedReference.generated.h>
#include <World/WorldCreationPermit.h>
#include "PrefabOverrideTestScene.h"
#include <string.h>

// 중첩 노드의 수집·되돌리기 시험이다(Docs/Design/Prefab/12-Pf6NestingVariant.ko.md 15.27절 PF6d1·
// PF6d3): 펼친 원형의 SoftEntityId 값은 주소 Entity frame이라 수집 되돌림 표·지운 Actor
// 집합·되돌리기 색인이 NodeEntity로 맞고, 수집 주소는 중첩 경로를 지닌다(같은 잎을 두 번 중첩해도
// 갈린다). 항등이 아닌 중첩 transform 아래 왕복, 사본마다 따로인 명시 override, 뗀 중첩 root의 월드
// 행렬·경로 frame, 레벨 인스턴스 도메인과 주소 Entity의 합성도 본다.
namespace rocks::prefab_override_test::nesting_collect_file {

namespace {

// 시험 prefab 에셋이다(Inner를 Outer가 두 번 중첩한다).
constexpr AssetId NestingInnerAsset{Guid{0x4e434f49, 1}};
constexpr AssetId NestingOuterAsset{Guid{0x4e434f4f, 2}};
// 중첩 인스턴스 Guid다.
constexpr Guid NestingFirst{0x4e434631, 1};
constexpr Guid NestingSecond{0x4e434632, 2};

// roots 본문의 평범한 해석 입력이다(asset·키를 담는다).
UniquePtr<PrefabArchetypeInput> InputOf(CollectScene& scene, Span<const ObjectHandle> roots,
                                        AssetId asset, PrefabNodeGuids guids = {}) noexcept {
    auto made = UniquePtr<PrefabArchetypeInput>::TryMake(scene.allocator, scene.allocator);
    PrefabBodyEncodeResult encoded(scene.allocator);
    if (!made || !EncodePrefabBody(scene.allocator, scene.source->Objects(), scene.types,
                                   scene.source->Access(), roots, guids, encoded)) {
        CHECK(false);
        return {};
    }

    PrefabArchetypeInput& input = *made.Value();
    input.asset = asset;
    input.contentRevision =
        ComputePrefabContentRevision(encoded.bytes.View(), encoded.nodeInfo.View());
    input.objectCount = encoded.description.objectCount;
    input.body = Move(encoded.bytes);
    input.nodeInfo = Move(encoded.nodeInfo);
    input.bodyTypes = Move(encoded.description.types);
    input.bodySubobjects = Move(encoded.description.subobjects);
    auto key = ComputePrefabResolvedRevision(
        scene.allocator, scene.types, ClassDefaultsConfiguration::Editor,
        PrefabResolveKeyInput{input.contentRevision, input.objectCount, input.bodyTypes.View(),
                              input.bodySubobjects.View()});
    if (!key) {
        CHECK(false);
        return {};
    }

    input.resolvedRevision = key.Value();
    return Move(made.Value());
}

void AddEntry(PrefabResolveInput& input, UniquePtr<PrefabArchetypeInput> entry) noexcept {
    REQUIRE(entry.Get() != nullptr);
    PrefabResolveEntry made;
    made.asset = entry->asset;
    made.key = entry->resolvedRevision;
    made.input = Move(entry);
    REQUIRE(input.entries.TryPushBack(Move(made)));
}

// Inner(innerRoots)를 NestingFirst·NestingSecond로 두 번 중첩하고 본문 bodyRoots를 가진 Outer의
// 펼친 원형이다(NestingFirst의 중첩 transform은 firstTransform, NestingSecond는 항등).
SharedPtr<const PrefabArchetype>
ResolveTwice(CollectScene& scene, Span<const ObjectHandle> innerRoots,
             Span<const ObjectHandle> bodyRoots,
             const Transform& firstTransform = Transform::Identity(),
             bool (*editOuter)(PrefabArchetypeInput& outer, void* user) = nullptr,
             void* user = nullptr, PrefabNodeGuids innerGuids = {}) noexcept {
    auto outer = InputOf(scene, bodyRoots, NestingOuterAsset);
    auto inner = InputOf(scene, innerRoots, NestingInnerAsset, innerGuids);
    if (outer.Get() == nullptr || inner.Get() == nullptr ||
        (editOuter != nullptr && !editOuter(*outer, user))) {
        CHECK(false);
        return {};
    }

    const Guid instances[] = {NestingFirst, NestingSecond};
    for (const Guid& instance : instances) {
        PrefabPlacement placement(scene.allocator);
        placement.instanceGuid = instance;
        if (instance == NestingFirst) {
            placement.transform = firstTransform;
        }

        if (!placement.prefab.TryAssign(NestingInnerAsset, "") ||
            !outer->nested.TryPushBack(Move(placement))) {
            CHECK(false);
            return {};
        }
    }

    PrefabResolveInput input(scene.allocator);
    input.root = NestingOuterAsset;
    input.names = &scene.names;
    AddEntry(input, Move(outer));
    AddEntry(input, Move(inner));
    PrefabResolveOutput out(scene.allocator);
    AssetDiagnostic failure;
    auto resolved =
        ResolvePrefabResolveInput(scene.allocator, scene.types, ClassDefaultsConfiguration::Editor,
                                  Move(input), out, &failure);
    CHECK(resolved);
    return resolved ? out.root : SharedPtr<const PrefabArchetype>();
}

// 본문 link 노드에서 [N1]·[N2] 노드로 가는 참조 행 둘을 바깥 입력에 더한다(ResolveTwice editOuter).
struct NestingRows {
    Allocator* allocator = nullptr;
    Guid link;
    Guid strongTarget;
    Guid weakTarget;
};

PrefabCrossReference NestingRow(Allocator& allocator, uint32 referrer, const Guid& instance,
                                const Guid& node, const Guid& field) noexcept {
    PrefabCrossReference row(allocator);
    row.referrer = referrer;
    row.target.node = node;
    LevelExpandedReferenceStep step;
    step.field = field;
    CHECK(row.target.instancePath.TryPushBack(instance));
    CHECK(row.path.TryPushBack(step));
    return row;
}

bool AddNestingRows(PrefabArchetypeInput& outer, void* user) noexcept {
    const NestingRows& rows = *static_cast<const NestingRows*>(user);
    // 행 referrer는 저장 본문의 노드 번호다(저장 노드 순서는 roots 순서와 다를 수 있다).
    uint32 referrer = 0;
    while (referrer < outer.nodeInfo.Size() && !(outer.nodeInfo[referrer].node == rows.link)) {
        ++referrer;
    }

    return referrer < outer.nodeInfo.Size() &&
           outer.crossReferences
               .TryPushBack(NestingRow(*rows.allocator, referrer, NestingFirst, rows.strongTarget,
                                       FieldOf<world_fixture::PrefabLinkActor>("strong")))
               .IsOk() &&
           outer.crossReferences
               .TryPushBack(NestingRow(*rows.allocator, referrer, NestingSecond, rows.weakTarget,
                                       FieldOf<world_fixture::PrefabLinkActor>("weak")))
               .IsOk();
}

// link의 강한 참조 대상을 target으로 둔다(null 가능).
void SetStrong(World& world, ObjectHandle link, ObjectHandle target) noexcept {
    auto set = world.With<world_fixture::PrefabLinkActor>(
        link, [&](world_fixture::PrefabLinkActor& value) noexcept {
            return world.Objects().SetReference(world.Access(), link, value.strong, target);
        });
    REQUIRE(set);
}

ObjectHandle StrongOf(World& world, ObjectHandle link) noexcept {
    auto read = world.With<world_fixture::PrefabLinkActor>(
        link, [](world_fixture::PrefabLinkActor& value) noexcept { return value.strong.Handle(); });
    CHECK(read);
    return read ? read.Value() : ObjectHandle{};
}

ObjectHandle WeakOf(World& world, ObjectHandle link) noexcept {
    auto read = world.With<world_fixture::PrefabLinkActor>(
        link, [](world_fixture::PrefabLinkActor& value) noexcept { return value.weak.Handle(); });
    CHECK(read);
    return read ? read.Value() : ObjectHandle{};
}

// 경로 [step] 아래 node의 원형 노드 번호다(없으면 CHECK 실패 + 0).
uint32 NodeAt(const PrefabArchetype& archetype, const Guid& step, const Guid& node) noexcept {
    const Guid path[] = {step};
    auto found = archetype.FindNode(Span<const Guid>(path, 1), node);
    CHECK(found);
    return found ? found.Value() : 0;
}

Guid TargetOf(World& world, ObjectHandle actor) noexcept {
    auto entity = world.With<world_fixture::SaveActor>(
        actor, [](world_fixture::SaveActor& value) noexcept { return value.target.entity; });
    CHECK(entity);
    return entity ? entity.Value() : Guid{};
}

void SetTarget(World& world, ObjectHandle actor, const Guid& entity) noexcept {
    REQUIRE(world.With<world_fixture::SaveActor>(
        actor, [&](world_fixture::SaveActor& value) noexcept { value.target.entity = entity; }));
}

// set에 address 번호의 값 항목이 있는지다.
bool HasValueAt(const PrefabOverrideSet& set, uint32 address) noexcept {
    for (const PrefabValueOverride& value : set.values) {
        if (value.address == address) {
            return true;
        }
    }

    return false;
}

// 추적 인스턴스 Guid다.
constexpr Guid NestingTracked{0x4e435431, 1};
constexpr Guid NestingRespawned{0x4e435432, 2};
// 잎 root 원형 높이·인스턴스에서 옮긴 위치(cm)다.
constexpr double LeafRootHeight = 30.0;
constexpr double LeafMovedX = 15.0;
constexpr double LeafMovedHeight = 80.0;
// 첫 중첩의 transform(yaw 30도·(100, 0, 0)·균일 scale 2)이다.
constexpr double NestedYawRadians = 0.5235987755982988;
constexpr double NestedOffsetX = 100.0;
constexpr double NestedScale = 2.0;
// 다시 spawn하는 인스턴스의 원점 높이(cm)·비균일 scale y다(회전한 중첩 아래면 합성이 shear다).
constexpr double RespawnHeight = 400.0;
constexpr double RespawnScaleY = 3.0;
// 행렬 비교 허용 오차다.
constexpr double MatrixTolerance = 1.0e-9;

Transform At(double x, double y, double z) noexcept {
    Transform at;
    at.translation = Vec3d(x, y, z);
    return at;
}

Transform NestedStep() noexcept {
    Transform step;
    auto yaw = Quatd::TryFromAxisAngle(Vec3d(0.0, 0.0, 1.0), NestedYawRadians);
    CHECK(yaw);
    step.rotation = yaw ? yaw.Value() : Quatd::Identity();
    step.translation = Vec3d(NestedOffsetX, 0.0, 0.0);
    step.scale = Vec3d(NestedScale, NestedScale, NestedScale);
    return step;
}

Transform RespawnAt() noexcept {
    Transform at = At(0.0, 0.0, RespawnHeight);
    at.scale = Vec3d(1.0, RespawnScaleY, 1.0);
    return at;
}

// 추적 spawn이다(instance·transform·set, nodes는 원형 노드 순서, level이 null이면 영속 Level).
Result<PrefabSpawnResult> SpawnTracked(CollectScene& scene,
                                       const SharedPtr<const PrefabArchetype>& archetype,
                                       Array<ObjectHandle>& nodes, const Guid& instance,
                                       const Transform& at, const PrefabOverrideSet* set = nullptr,
                                       ObjectHandle level = {}) noexcept {
    if (auto sized = nodes.TryResize(archetype->NodeInfo().Size()); !sized) {
        return Result<PrefabSpawnResult>::Failure(sized.Error());
    }

    SpawnPrefabParams params;
    params.level = level.IsNull() ? scene.target->PersistentLevel() : level;
    params.instanceGuid = instance;
    params.tracked = true;
    params.transform = at;
    params.overrides = set;
    params.issues = &scene.spawnIssues;
    return SpawnPrefabArchetype(*scene.prefabs, archetype, params, nodes.View());
}

Transform RelativeOf(World& world, ObjectHandle scene) noexcept {
    auto relative = world.With<SceneComponent>(
        scene, [](SceneComponent& value) noexcept { return value.RelativeTransform(); });
    CHECK(relative);
    return relative ? relative.Value() : Transform::Identity();
}

Mat4d WorldMatrixOf(World& world, ObjectHandle scene) noexcept {
    auto matrix = world.With<SceneComponent>(
        scene, [](SceneComponent& value) noexcept { return value.WorldMatrix(); });
    CHECK(matrix);
    return matrix ? matrix.Value() : Mat4d();
}

bool NearMatrix(const Mat4d& a, const Mat4d& b) noexcept {
    for (usize index = 0; index < 16; ++index) {
        const double delta = a.m[index] - b.m[index];
        if (delta > MatrixTolerance || delta < -MatrixTolerance) {
            return false;
        }
    }

    return true;
}

// nodes에서 handle의 원형 주소 번호다(없으면 0).
uint32 AddressIn(Span<const ObjectHandle> nodes, ObjectHandle handle) noexcept {
    for (usize index = 0; index < nodes.Size(); ++index) {
        if (nodes[index] == handle) {
            return static_cast<uint32>(index + 1);
        }
    }

    return 0;
}

bool MoveRelative(World& world, ObjectHandle scene, const Vec3d& location) noexcept {
    return world
        .With<SceneComponent>(
            scene,
            [&](SceneComponent& value) noexcept { return value.SetRelativeLocation(location); })
        .IsOk();
}

// 메시지에 needle이 든 로그 수를 센다.
class NeedleCounter final : public RuntimeLogSink {
public:
    explicit NeedleCounter(const char* text) noexcept : needle(text) {
    }

    Result<void> Write(const LogEvent& event) noexcept override {
        const usize bytes = strlen(needle);
        const StringView text = event.message;
        for (usize start = 0; start + bytes <= text.ByteCount(); ++start) {
            if (memcmp(text.Data() + start, needle, bytes) == 0) {
                ++count;
                break;
            }
        }

        return Result<void>::Success();
    }

    const char* needle = nullptr;
    uint32 count = 0;
};

// 시험 하나 동안 로그를 NeedleCounter로 모은다.
struct LogCount {
    explicit LogCount(const char* needle) noexcept
        : counter(needle), logs(logAllocator, Config()), installed(logs) {
        started = logs.Start().IsOk() && logs.AddSink(counter).IsOk();
    }

    static LogSystemConfig Config() noexcept {
        LogSystemConfig config;
        config.mode = LogMode::Manual;
        config.globalMinimum = LogLevel::Debug;
        return config;
    }

    uint32 Count() noexcept {
        (void)logs.Pump();
        return counter.count;
    }

    NeedleCounter counter;
    SystemAllocator logAllocator;
    LogSystem logs;
    LogInstallScope installed;
    bool started = false;
};

} // namespace

// Inner = pointer(target → pointee). 펼친 원형의 pointer 값은 같은 사본 pointee의 주소 Entity다.
// spawn한 인스턴스를 그대로 수집하면 항목 없음(주소 표는 경로를 지닌다). [N1] pointer를 [N2]
// pointee로 바꾸면 경로 [N1] 주소의 값 항목이고, 그 집합으로 spawn한 새 인스턴스도 같은 곳을
// 가리킨다. 되돌리면 Derive(I, [N1] pointee 주소 Entity)로 돌아온다. [N2] pointee를 지우고(spawn이
// 하듯) [N2] pointer를 비우면 그 값은 항목이 아니다(지운 Actor 집합이 주소 Entity frame).
TEST(PrefabNesting_CollectRevertOnNestedNode) {
    CollectScene scene(305);
    REQUIRE(scene.ready);
    const ObjectHandle pointer = scene.Author<world_fixture::SaveActor>();
    const ObjectHandle pointee = scene.Author<world_fixture::SaveActor>();
    const Guid pointerNode = scene.NodeOf(pointer);
    const Guid pointeeNode = scene.NodeOf(pointee);
    SetTarget(*scene.source, pointer, pointeeNode);
    const ObjectHandle body = scene.Author<world_fixture::SaveActor>();
    const ObjectHandle innerRoots[] = {pointer, pointee};
    const ObjectHandle bodyRoots[] = {body};
    const SharedPtr<const PrefabArchetype> archetype = ResolveTwice(scene, innerRoots, bodyRoots);
    REQUIRE(archetype.Get() != nullptr);
    REQUIRE(archetype->NodeCount() == 5);
    const uint32 firstPointer = NodeAt(*archetype, NestingFirst, pointerNode);
    const uint32 firstPointee = NodeAt(*archetype, NestingFirst, pointeeNode);
    const uint32 secondPointer = NodeAt(*archetype, NestingSecond, pointerNode);
    const uint32 secondPointee = NodeAt(*archetype, NestingSecond, pointeeNode);

    Array<ObjectHandle> nodes(scene.allocator);
    auto spawned = scene.Spawn(archetype, nodes);
    REQUIRE(spawned);
    const Guid instance = spawned.Value().instanceGuid;
    CHECK(TargetOf(*scene.target, nodes[firstPointer]) ==
          DerivePrefabEntityId(instance, archetype->NodeEntity(firstPointee)));

    // 그대로 수집: 항목 없음, 주소 표는 원형 노드마다 경로를 지닌다.
    PrefabOverrideSet same(scene.allocator);
    REQUIRE(scene.Collect(*archetype, spawned.Value(), nodes.View(), same));
    ExpectEmpty(same, *archetype);
    REQUIRE(same.addresses.Size() == 5);
    for (uint32 node = 0; node < 5; ++node) {
        const PrefabArchetypePath& path = archetype->Paths()[archetype->NodePaths()[node]];
        CHECK(SameGuids(same.addresses[node].instancePath, path.path.View()));
        CHECK(same.addresses[node].node == archetype->NodeInfo()[node].node);
    }

    // [N1] pointer → [N2] pointee: 경로 [N1] 주소의 값 항목.
    SetTarget(*scene.target, nodes[firstPointer],
              DerivePrefabEntityId(instance, archetype->NodeEntity(secondPointee)));
    PrefabOverrideSet changed(scene.allocator);
    REQUIRE(scene.Collect(*archetype, spawned.Value(), nodes.View(), changed));
    REQUIRE(changed.values.Size() == 1);
    CHECK(changed.values[0].address == firstPointer + 1);
    const Guid firstStep[] = {NestingFirst};
    CHECK(SameGuids(changed.addresses[firstPointer].instancePath, Span<const Guid>(firstStep, 1)));

    // 그 집합으로 spawn한 새 인스턴스도 [N2] pointee를 가리킨다(주소 경로로 노드를 찾는다).
    Array<ObjectHandle> copies(scene.allocator);
    auto copied = scene.Spawn(archetype, copies, &changed);
    REQUIRE(copied);
    CHECK(TargetOf(*scene.target, copies[firstPointer]) ==
          DerivePrefabEntityId(copied.Value().instanceGuid, archetype->NodeEntity(secondPointee)));
    CHECK(TargetOf(*scene.target, copies[secondPointer]) ==
          DerivePrefabEntityId(copied.Value().instanceGuid, archetype->NodeEntity(secondPointee)));

    // 되돌리기: [N1] pointee의 파생 ID로 돌아오고 다시 수집하면 항목 없음.
    PrefabCollectInput input;
    input.instanceGuid = instance;
    input.nodes = nodes.View();
    const PathStep targetSteps[] = {{FieldOf<world_fixture::SaveActor>("target")}};
    AssetDiagnostic failure;
    REQUIRE(RevertPrefabOverride(*scene.prefabs, *archetype, input, nodes[firstPointer],
                                 PropertyPath{targetSteps, {}}, nullptr, &failure));
    CHECK(TargetOf(*scene.target, nodes[firstPointer]) ==
          DerivePrefabEntityId(instance, archetype->NodeEntity(firstPointee)));
    PrefabOverrideSet reverted(scene.allocator);
    REQUIRE(scene.Collect(*archetype, spawned.Value(), nodes.View(), reverted));
    ExpectEmpty(reverted, *archetype);

    // [N2] pointee 지움 + [N2] pointer 비움(spawn이 지운 Actor 대상 값을 비우는 것과 같다): 지운
    // 항목만 있고 [N2] pointer 값 항목은 없다.
    REQUIRE(scene.target->DestroyActor(nodes[secondPointee]));
    REQUIRE(scene.target->Tick(FrameSeconds));
    SetTarget(*scene.target, nodes[secondPointer], Guid{});
    nodes[secondPointee] = ObjectHandle{};
    PrefabOverrideSet removed(scene.allocator);
    REQUIRE(scene.Collect(*archetype, spawned.Value(), nodes.View(), removed));
    CHECK(!HasValueAt(removed, secondPointer + 1));
    CHECK(removed.values.IsEmpty());
    REQUIRE(removed.removed.Size() == 1);
    CHECK(removed.removed[0] == secondPointee + 1);
}

// 추가 노드 NodeGuid 겹침 검사는 적용(15.17절)과 같다: 중첩 층 노드(pointer)와 같은 NodeGuid의
// 추가 Actor는 주소가 갈려 수집되고 그 집합으로 spawn도 된다. 경로 머리(N1)나 빈 경로 원형
// 노드(body)와 같으면 PrefabDuplicateNodeGuid다.
TEST(PrefabNesting_AddedNodeGuidAgainstNestedNodes) {
    CollectScene scene(306);
    REQUIRE(scene.ready);
    const ObjectHandle pointer = scene.Author<world_fixture::SaveActor>();
    const ObjectHandle pointee = scene.Author<world_fixture::SaveActor>();
    const Guid pointerNode = scene.NodeOf(pointer);
    const ObjectHandle body = scene.Author<world_fixture::SaveActor>();
    const Guid bodyNode = scene.NodeOf(body);
    const ObjectHandle innerRoots[] = {pointer, pointee};
    const ObjectHandle bodyRoots[] = {body};
    const SharedPtr<const PrefabArchetype> archetype = ResolveTwice(scene, innerRoots, bodyRoots);
    REQUIRE(archetype.Get() != nullptr);
    Array<ObjectHandle> nodes(scene.allocator);
    auto spawned = scene.Spawn(archetype, nodes);
    REQUIRE(spawned);
    const ObjectHandle extra = scene.Outside<world_fixture::SaveActor>();
    const ObjectHandle addedRoots[] = {extra};

    // 중첩 층 NodeGuid와 같음: 수집되고 그 집합으로 spawn된다.
    {
        AddedGuids guids;
        guids.Add(extra, pointerNode);
        PrefabCollectInput input;
        input.instanceGuid = spawned.Value().instanceGuid;
        input.nodes = nodes.View();
        input.addedRoots = addedRoots;
        input.guids = guids.Guids();
        PrefabOverrideSet set(scene.allocator);
        REQUIRE(CollectPrefabOverrides(*scene.prefabs, *archetype, input, set, &scene.issues));
        REQUIRE(!set.added.IsEmpty());
        CHECK(set.added[0].kind == PrefabAddedNodeKind::Object);
        CHECK(set.addresses[set.archetypeNodes].node == pointerNode);
        CHECK(set.addresses[set.archetypeNodes].instancePath.IsEmpty());
        Array<ObjectHandle> copies(scene.allocator);
        CHECK(scene.Spawn(archetype, copies, &set));
    }

    // 경로 머리·빈 경로 원형 노드와 같음: PrefabDuplicateNodeGuid.
    const Guid clashes[] = {NestingFirst, bodyNode};
    for (const Guid& clash : clashes) {
        AddedGuids guids;
        guids.Add(extra, clash);
        PrefabCollectInput input;
        input.instanceGuid = spawned.Value().instanceGuid;
        input.nodes = nodes.View();
        input.addedRoots = addedRoots;
        input.guids = guids.Guids();
        PrefabOverrideSet set(scene.allocator);
        AssetDiagnostic failure;
        auto collected =
            CollectPrefabOverrides(*scene.prefabs, *archetype, input, set, &scene.issues, &failure);
        REQUIRE(!collected);
        CHECK(collected.Error() == ErrorCode::InvalidArgument);
        CHECK(failure.code == AssetDiagnosticCode::PrefabDuplicateNodeGuid);
    }
}

// 항등이 아닌 중첩 transform 아래 왕복(15.27절 PF6d3): Inner = root가 있는 잎(root 높이
// LeafRootHeight), [N1]은 yaw 30·(100, 0, 0)·scale 2, [N2]는 항등. 추적 spawn한 [N1] 잎 root를
// 옮기면 경로 [N1] 주소의 relativeTransform 값 항목 하나다(안쪽 공간 값). 그 집합으로 다른(비균일
// scale) 원점에 추적 spawn하면 [N1] 잎 root relative가 옮긴 값이고 월드 행렬 = 상대 × [N1] frame ×
// 인스턴스, [N2]는 원형 값 × 인스턴스다. 다시 수집하면 같은 항목이다.
TEST(PrefabNesting_InstanceOverrideOnNestedNodeRoundTrips) {
    CollectScene scene(307);
    REQUIRE(scene.ready);
    const ObjectHandle leaf = scene.Author<world_fixture::SubobjectActor>();
    const ObjectHandle leafRoot = scene.RootOf(*scene.source, leaf);
    REQUIRE(!leafRoot.IsNull());
    REQUIRE(MoveRelative(*scene.source, leafRoot, Vec3d(0.0, 0.0, LeafRootHeight)));
    const Guid leafNode = scene.NodeOf(leaf);
    const ObjectHandle body = scene.Author<world_fixture::SaveActor>();
    const ObjectHandle innerRoots[] = {leaf};
    const ObjectHandle bodyRoots[] = {body};
    const Transform step = NestedStep();
    const SharedPtr<const PrefabArchetype> archetype =
        ResolveTwice(scene, innerRoots, bodyRoots, step);
    REQUIRE(archetype.Get() != nullptr);
    const uint32 firstLeaf = NodeAt(*archetype, NestingFirst, leafNode);
    const uint32 secondLeaf = NodeAt(*archetype, NestingSecond, leafNode);
    const Transform chain[] = {step};
    auto frame = MakeComponentAnchorFrame(chain);
    REQUIRE(frame);

    Array<ObjectHandle> nodes(scene.allocator);
    auto spawned = SpawnTracked(scene, archetype, nodes, NestingTracked, At(SpawnX, SpawnY, 0.0));
    REQUIRE(spawned);
    CHECK(scene.spawnIssues.IsEmpty());
    const ObjectHandle firstRoot = scene.RootOf(*scene.target, nodes[firstLeaf]);
    REQUIRE(!firstRoot.IsNull());
    PrefabOverrideSet same(scene.allocator);
    REQUIRE(scene.Collect(*archetype, spawned.Value(), nodes.View(), same));
    ExpectEmpty(same, *archetype);
    CHECK(scene.issues.IsEmpty());

    const Vec3d moved(LeafMovedX, 0.0, LeafMovedHeight);
    REQUIRE(MoveRelative(*scene.target, firstRoot, moved));
    PrefabOverrideSet set(scene.allocator);
    REQUIRE(scene.Collect(*archetype, spawned.Value(), nodes.View(), set));
    CHECK(scene.issues.IsEmpty());
    REQUIRE(set.values.Size() == 1);
    const uint32 rootAddress = AddressIn(nodes.View(), firstRoot);
    REQUIRE(rootAddress != 0);
    CHECK(set.values[0].address == rootAddress);
    const Guid relativePath[] = {FieldOf<SceneComponent>("relativeTransform"),
                                 FieldOf<Transform>("translation")};
    CHECK(SameGuids(set.values[0].path, relativePath));
    const Guid firstStep[] = {NestingFirst};
    CHECK(SameGuids(set.addresses[rootAddress - 1].instancePath, Span<const Guid>(firstStep, 1)));

    const Transform respawnAt = RespawnAt();
    Array<ObjectHandle> again(scene.allocator);
    auto respawned = SpawnTracked(scene, archetype, again, NestingRespawned, respawnAt, &set);
    REQUIRE(respawned);
    CHECK(scene.spawnIssues.IsEmpty());
    const ObjectHandle againFirst = scene.RootOf(*scene.target, again[firstLeaf]);
    const ObjectHandle againSecond = scene.RootOf(*scene.target, again[secondLeaf]);
    REQUIRE(!againFirst.IsNull() && !againSecond.IsNull());
    CHECK(RelativeOf(*scene.target, againFirst).translation == moved);
    CHECK(RelativeOf(*scene.target, againSecond).translation == Vec3d(0.0, 0.0, LeafRootHeight));
    CHECK(NearMatrix(WorldMatrixOf(*scene.target, againFirst),
                     At(LeafMovedX, 0.0, LeafMovedHeight).ToMatrix() * frame.Value().matrix *
                         respawnAt.ToMatrix()));
    CHECK(NearMatrix(WorldMatrixOf(*scene.target, againSecond),
                     At(0.0, 0.0, LeafRootHeight).ToMatrix() * respawnAt.ToMatrix()));

    PrefabOverrideSet repeat(scene.allocator);
    REQUIRE(scene.Collect(*archetype, respawned.Value(), again.View(), repeat));
    CHECK(scene.issues.IsEmpty());
    REQUIRE(repeat.values.Size() == 1);
    CHECK(repeat.values[0].address == rootAddress);
}

// 명시 override는 주소로 사본마다 따로다(15.27절 PF6d3): 같은 잎(PrefabOverrideActor)을 두 번
// 중첩하고 [N1] 주소에 value 명시 단위를 두면, 원형과 같은 값이어도 [N1] 노드만 값 항목이고 [N2]는
// 항목이 없다. 빈 경로 판·[N2] 판으로는 찾지 못하고 수집 주소(PrefabNodeAddress)로는 찾는다.
// [N2]를 되돌려도 [N1] 명시 단위는 남고, [N1]을 되돌리면 지워진다.
TEST(PrefabNesting_ExplicitOverrideOnOneCopy) {
    CollectScene scene(308);
    REQUIRE(scene.ready);
    const ObjectHandle holder = scene.Author<world_fixture::PrefabOverrideActor>();
    const Guid holderNode = scene.NodeOf(holder);
    const ObjectHandle body = scene.Author<world_fixture::SaveActor>();
    const ObjectHandle innerRoots[] = {holder};
    const ObjectHandle bodyRoots[] = {body};
    const SharedPtr<const PrefabArchetype> archetype = ResolveTwice(scene, innerRoots, bodyRoots);
    REQUIRE(archetype.Get() != nullptr);
    const uint32 first = NodeAt(*archetype, NestingFirst, holderNode);
    const uint32 second = NodeAt(*archetype, NestingSecond, holderNode);
    Array<ObjectHandle> nodes(scene.allocator);
    auto spawned = scene.Spawn(archetype, nodes);
    REQUIRE(spawned);

    auto lease = scene.types.Acquire(GeneratedType<world_fixture::PrefabOverrideActor>::Id());
    REQUIRE(lease);
    const PathStep valueSteps[] = {{FieldOf<world_fixture::PrefabOverrideActor>("value")}};
    const Guid firstStep[] = {NestingFirst};
    const Guid secondStep[] = {NestingSecond};
    const PrefabNodeRef firstRef(Span<const Guid>(firstStep, 1), holderNode);
    const PrefabNodeRef secondRef(Span<const Guid>(secondStep, 1), holderNode);
    PrefabExplicitOverrides explicitOverrides(scene.allocator);
    REQUIRE(explicitOverrides.Add(firstRef, lease.Value(), valueSteps));
    CHECK(explicitOverrides.Units(firstRef) != nullptr);
    CHECK(explicitOverrides.Units(PrefabNodeRef(holderNode)) == nullptr);
    CHECK(explicitOverrides.Units(secondRef) == nullptr);

    PrefabOverrideSet set(scene.allocator);
    REQUIRE(
        scene.Collect(*archetype, spawned.Value(), nodes.View(), set, nullptr, &explicitOverrides));
    CHECK(scene.issues.IsEmpty());
    REQUIRE(set.values.Size() == 1);
    CHECK(set.values[0].address == first + 1);
    CHECK(!HasValueAt(set, second + 1));
    CHECK(explicitOverrides.Units(set.addresses[first]) != nullptr);
    CHECK(explicitOverrides.Units(set.addresses[second]) == nullptr);

    // spawn 적용 진단도 경로 번호를 담는다: 없는 필드 항목은 [N1] 노드 진단이다.
    constexpr Guid MissingField{0x4d495353, 1};
    CHECK(archetype->NodePaths()[first] != 0);
    set.values[0].path[0] = MissingField;
    scene.spawnIssues.Clear();
    Array<ObjectHandle> orphaned(scene.allocator);
    REQUIRE(scene.Spawn(archetype, orphaned, &set));
    usize located = 0;
    for (const PrefabOverrideIssue& issue : scene.spawnIssues) {
        CHECK(issue.node == holderNode);
        CHECK(issue.path == archetype->NodePaths()[first]);
        ++located;
    }

    CHECK(located == 1);

    // 원형에 없는 [N1] 주소(고아)는 경로 번호가 없다(PrefabIssueNoPath — 0 = 빈 경로와 갈린다).
    constexpr Guid OrphanNode{0x4f525048, 1};
    set.values[0].path[0] = FieldOf<world_fixture::PrefabOverrideActor>("value");
    set.addresses[first].node = OrphanNode;
    scene.spawnIssues.Clear();
    Array<ObjectHandle> missing(scene.allocator);
    REQUIRE(scene.Spawn(archetype, missing, &set));
    usize orphans = 0;
    for (const PrefabOverrideIssue& issue : scene.spawnIssues) {
        if (issue.code == AssetDiagnosticCode::PrefabOverrideOrphaned) {
            CHECK(issue.node == OrphanNode);
            CHECK(issue.path == PrefabIssueNoPath);
            ++orphans;
        }
    }

    CHECK(orphans == 1);

    PrefabCollectInput input;
    input.instanceGuid = spawned.Value().instanceGuid;
    input.nodes = nodes.View();
    AssetDiagnostic failure;
    REQUIRE(RevertPrefabOverride(*scene.prefabs, *archetype, input, nodes[second],
                                 PropertyPath{valueSteps, {}}, &explicitOverrides, &failure));
    CHECK(explicitOverrides.Units(firstRef) != nullptr);
    REQUIRE(RevertPrefabOverride(*scene.prefabs, *archetype, input, nodes[first],
                                 PropertyPath{valueSteps, {}}, &explicitOverrides, &failure));
    CHECK(explicitOverrides.Units(firstRef) == nullptr);
    CHECK(explicitOverrides.IsEmpty());
}

// 명시 override 주소 검사(15.27절 PF6d3): 경로 길이 MaxPrefabNestingDepth 초과·원소 0·node 0은
// 더하기가 InvalidArgument이고 찾기·지우기는 없는 항목과 같다. 빈 경로 판은 NodeGuid 판과 같은
// 항목이고, 최대 깊이 경로는 된다(빈 경로 항목과 따로다).
TEST(PrefabExplicitOverrides_AddressValidation) {
    CollectScene scene(309);
    REQUIRE(scene.ready);
    auto lease = scene.types.Acquire(GeneratedType<world_fixture::PrefabOverrideActor>::Id());
    REQUIRE(lease);
    const PathStep valueSteps[] = {{FieldOf<world_fixture::PrefabOverrideActor>("value")}};
    constexpr Guid Node{0x41445256, 1};
    Guid deep[MaxPrefabNestingDepth + 1];
    for (usize index = 0; index < MaxPrefabNestingDepth + 1; ++index) {
        deep[index] = Guid{0x41445250, index + 1};
    }

    const PrefabNodeRef tooDeep(Span<const Guid>(deep, MaxPrefabNestingDepth + 1), Node);
    const Guid holed[] = {NestingFirst, Guid{}};
    const PrefabNodeRef zeroStep(Span<const Guid>(holed), Node);
    PrefabExplicitOverrides explicitOverrides(scene.allocator);
    CHECK(explicitOverrides.Add(tooDeep, lease.Value(), valueSteps).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(explicitOverrides.Add(zeroStep, lease.Value(), valueSteps).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(explicitOverrides.Add(PrefabNodeRef(Guid{}), lease.Value(), valueSteps).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(explicitOverrides.IsEmpty());
    CHECK(explicitOverrides.Units(tooDeep) == nullptr);
    CHECK(explicitOverrides.Keys(zeroStep).IsEmpty());
    CHECK(explicitOverrides.Remove(tooDeep, lease.Value(), valueSteps));
    explicitOverrides.Forget(zeroStep);

    REQUIRE(explicitOverrides.Add(PrefabNodeRef(Node), lease.Value(), valueSteps));
    CHECK(explicitOverrides.Units(PrefabNodeRef(Span<const Guid>(), Node)) != nullptr);
    const PrefabNodeRef deepest(Span<const Guid>(deep, MaxPrefabNestingDepth), Node);
    CHECK(explicitOverrides.Units(deepest) == nullptr);
    REQUIRE(explicitOverrides.Add(deepest, lease.Value(), valueSteps));
    CHECK(explicitOverrides.Units(deepest) != nullptr);
    explicitOverrides.Forget(PrefabNodeRef(Node));
    CHECK(explicitOverrides.Units(PrefabNodeRef(Node)) == nullptr);
    CHECK(explicitOverrides.Units(deepest) != nullptr);
}

// 노드의 표지를 복사하고, 편집 앞뒤의 차이를 구해 뺐다가 다시 더한다. 차이에 없는 표지는 그대로다.
TEST(PrefabExplicitOverrides_ChangesNodeByDifference) {
    CollectScene scene(310);
    REQUIRE(scene.ready);
    auto lease = scene.types.Acquire(GeneratedType<world_fixture::PrefabOverrideActor>::Id());
    REQUIRE(lease);
    const PathStep valueSteps[] = {{FieldOf<world_fixture::PrefabOverrideActor>("value")}};
    const PathStep limitSteps[] = {{FieldOf<world_fixture::PrefabOverrideActor>("limit")}};
    const Guid scores = FieldOf<world_fixture::PrefabOverrideActor>("scores");
    const Array<uint8> firstWire = U32Key(scene.allocator, 3);
    const Array<uint8> secondWire = U32Key(scene.allocator, 5);
    const PathKey first{ValueKind::UInt32, firstWire.View()};
    const PathKey second{ValueKind::UInt32, secondWire.View()};
    const PrefabNodeRef node(Guid{0x41445256, 1});
    PrefabExplicitOverrides marks(scene.allocator);
    REQUIRE(marks.Add(node, lease.Value(), valueSteps));
    REQUIRE(marks.AddKey(node, lease.Value(), scores, first));

    PrefabExplicitNode before(scene.allocator);
    REQUIRE(marks.CopyNode(node, before));
    REQUIRE(marks.Remove(node, lease.Value(), valueSteps));
    REQUIRE(marks.Add(node, lease.Value(), limitSteps));
    REQUIRE(marks.AddKey(node, lease.Value(), scores, second));
    PrefabExplicitNode after(scene.allocator);
    REQUIRE(marks.CopyNode(node, after));
    PrefabExplicitChange change(scene.allocator);
    REQUIRE(DiffPrefabExplicitNodes(before, after, change));
    CHECK(change.added.units.Count() == 1 && change.added.keys.Size() == 1);
    CHECK(change.removed.units.Count() == 1 && change.removed.keys.IsEmpty());

    REQUIRE(marks.ChangeNode(node, change.removed, change.added));
    const OverrideSet* units = marks.Units(node);
    REQUIRE(units != nullptr);
    CHECK(units->Count() == 1 && units->Contains(Span<const PathStep>(valueSteps)));
    REQUIRE(marks.Keys(node).Size() == 1);
    CHECK(marks.Keys(node)[0].key[0] == firstWire[0]);
    REQUIRE(marks.ChangeNode(node, change.added, change.removed));
    CHECK(marks.Keys(node).Size() == 2);
    CHECK(marks.Units(node)->Contains(Span<const PathStep>(limitSteps)));

    // 같은 것을 다시 빼거나 더해도 그대로다.
    REQUIRE(marks.ChangeNode(node, change.added, change.removed));
    CHECK(marks.Units(node)->Count() == 1 && marks.Keys(node).Size() == 2);
    const PrefabExplicitNode nothing(scene.allocator);
    REQUIRE(marks.ChangeNode(node, nothing, after));
    CHECK(marks.IsEmpty());
    CHECK(marks.ChangeNode(PrefabNodeRef(Guid{}), after, nothing).Error() ==
          ErrorCode::InvalidArgument);
    PrefabExplicitNode none(scene.allocator);
    REQUIRE(marks.CopyNode(node, none));
    CHECK(none.IsEmpty());
}

// 명시 표지 별칭 옮기기(Docs/Design/Prefab/23-Pf7eUnpack.ko.md 16.32.6절): 옛 주소 표지가 별칭
// 대상의 정규 주소로 옮겨지고, 대상에 이미 표지가 있으면 단위·key가 합쳐진다(같은 key는 하나).
// 별칭이 없는 표지와 별칭 없는 원형은 그대로다.
TEST(PrefabExplicitOverrides_ApplyAliasesMovesMarks) {
    CollectScene scene(774);
    REQUIRE(scene.ready);
    const ObjectHandle actor = scene.Author<world_fixture::PrefabOverrideActor>();
    const ObjectHandle second = scene.Author<world_fixture::PrefabOverrideActor>();
    const Guid actorNode = scene.NodeOf(actor);
    const Guid secondNode = scene.NodeOf(second);
    const ObjectHandle roots[] = {actor, second};
    constexpr Guid OldActor{0x4f4c4441, 1};
    constexpr Guid OldSecond{0x4f4c4453, 2};
    const Guid oldPath[] = {NestingFirst};
    auto input = InputOf(scene, roots, NestingInnerAsset);
    REQUIRE(input.Get() != nullptr);
    auto plainInput = InputOf(scene, roots, NestingInnerAsset);
    REQUIRE(plainInput.Get() != nullptr);
    const Guid olds[] = {OldActor, OldSecond};
    for (const Guid& old : olds) {
        PrefabNodeAlias alias(scene.allocator);
        REQUIRE(alias.from.instancePath.TryAppend(Span<const Guid>(oldPath)));
        alias.from.node = old;
        alias.to = old == OldActor ? actorNode : secondNode;
        REQUIRE(input->aliases.TryPushBack(Move(alias)));
    }

    auto archetype = ResolvePrefabArchetype(scene.allocator, scene.types,
                                            ClassDefaultsConfiguration::Editor, Move(*input));
    REQUIRE(archetype);
    auto plain = ResolvePrefabArchetype(scene.allocator, scene.types,
                                        ClassDefaultsConfiguration::Editor, Move(*plainInput));
    REQUIRE(plain);
    auto lease = scene.types.Acquire(GeneratedType<world_fixture::PrefabOverrideActor>::Id());
    REQUIRE(lease);
    const PathStep valueSteps[] = {{FieldOf<world_fixture::PrefabOverrideActor>("value")}};
    const PathStep limitSteps[] = {{FieldOf<world_fixture::PrefabOverrideActor>("limit")}};
    const Guid scores = FieldOf<world_fixture::PrefabOverrideActor>("scores");
    const Array<uint8> sharedWire = U32Key(scene.allocator, 3);
    const Array<uint8> oldWire = U32Key(scene.allocator, 5);
    const Array<uint8> newWire = U32Key(scene.allocator, 7);
    const PathKey sharedKey{ValueKind::UInt32, sharedWire.View()};
    const PathKey oldKey{ValueKind::UInt32, oldWire.View()};
    const PathKey newKey{ValueKind::UInt32, newWire.View()};
    const PrefabNodeRef oldActorRef(Span<const Guid>(oldPath), OldActor);
    const PrefabNodeRef oldSecondRef(Span<const Guid>(oldPath), OldSecond);
    const PrefabNodeRef unaliased(Span<const Guid>(oldPath), Guid{0x4f4c444e, 3});

    PrefabExplicitOverrides explicitOverrides(scene.allocator);
    // 대상이 빈 별칭: 통째로 옮긴다.
    REQUIRE(explicitOverrides.Add(oldActorRef, lease.Value(), valueSteps));
    REQUIRE(explicitOverrides.AddKey(oldActorRef, lease.Value(), scores, oldKey));
    // 대상에 표지가 있는 별칭: 합친다.
    REQUIRE(explicitOverrides.Add(oldSecondRef, lease.Value(), valueSteps));
    REQUIRE(explicitOverrides.AddKey(oldSecondRef, lease.Value(), scores, sharedKey));
    REQUIRE(explicitOverrides.AddKey(oldSecondRef, lease.Value(), scores, oldKey));
    REQUIRE(explicitOverrides.Add(PrefabNodeRef(secondNode), lease.Value(), limitSteps));
    REQUIRE(explicitOverrides.AddKey(PrefabNodeRef(secondNode), lease.Value(), scores, sharedKey));
    REQUIRE(explicitOverrides.AddKey(PrefabNodeRef(secondNode), lease.Value(), scores, newKey));
    REQUIRE(explicitOverrides.Add(unaliased, lease.Value(), valueSteps));

    // 별칭 없는 원형은 아무것도 옮기지 않는다.
    REQUIRE(explicitOverrides.ApplyAliases(*plain.Value()));
    CHECK(explicitOverrides.Units(oldActorRef) != nullptr);

    REQUIRE(explicitOverrides.ApplyAliases(*archetype.Value()));
    CHECK(explicitOverrides.Units(oldActorRef) == nullptr);
    CHECK(explicitOverrides.Keys(oldActorRef).IsEmpty());
    CHECK(explicitOverrides.Units(oldSecondRef) == nullptr);
    const OverrideSet* moved = explicitOverrides.Units(PrefabNodeRef(actorNode));
    REQUIRE(moved != nullptr);
    CHECK(moved->Count() == 1);
    CHECK(moved->Contains(Span<const PathStep>(valueSteps)));
    CHECK(explicitOverrides.Keys(PrefabNodeRef(actorNode)).Size() == 1);

    const OverrideSet* merged = explicitOverrides.Units(PrefabNodeRef(secondNode));
    REQUIRE(merged != nullptr);
    CHECK(merged->Count() == 2);
    CHECK(merged->Contains(Span<const PathStep>(valueSteps)));
    CHECK(merged->Contains(Span<const PathStep>(limitSteps)));
    const Span<const PrefabExplicitKey> keys = explicitOverrides.Keys(PrefabNodeRef(secondNode));
    REQUIRE(keys.Size() == 3);
    for (usize index = 1; index < keys.Size(); ++index) {
        CHECK(memcmp(keys[index - 1].key.Data(), keys[index].key.Data(), keys[index].key.Size()) <
              0);
    }

    // 별칭 없는 옛 주소 표지는 그대로다.
    CHECK(explicitOverrides.Units(unaliased) != nullptr);
}

// 원형에서 붙어 있던 중첩 root를 뗀 경우(15.27절 PF6d3): Inner = 부모 잎 P와 그 root에 root를 붙인
// 잎 C, [N1]은 회전·scale transform. 추적 spawn한 [N1] C root를 앵커 없이 떼면 진단(path = [N1]
// 경로 번호 — [N2]의 같은 NodeGuid와 갈린다)이고 기록하지 않는다. 인스턴스 앵커와 [N1] 경로
// frame을 두고 떼면 attachParent·relative가 기록되고, 그 집합으로 추적 spawn한 C root의 월드 행렬
// = 상대 × [N1] frame × 인스턴스다.
TEST(PrefabNesting_DetachedNestedRootKeepsWorldMatrix) {
    CollectScene scene(310);
    REQUIRE(scene.ready);
    const ObjectHandle parent = scene.Author<world_fixture::SubobjectActor>();
    const ObjectHandle child = scene.Author<world_fixture::SubobjectActor>();
    const ObjectHandle parentRoot = scene.RootOf(*scene.source, parent);
    const ObjectHandle childRoot = scene.RootOf(*scene.source, child);
    REQUIRE(!parentRoot.IsNull() && !childRoot.IsNull());
    REQUIRE(MoveRelative(*scene.source, childRoot, Vec3d(0.0, 0.0, LeafRootHeight)));
    REQUIRE(scene.source->With<SceneComponent>(
        childRoot, [&](SceneComponent& value) noexcept { return value.AttachTo(parentRoot); }));
    const Guid childNode = scene.NodeOf(child);
    const ObjectHandle body = scene.Author<world_fixture::SaveActor>();
    const ObjectHandle innerRoots[] = {parent, child};
    const ObjectHandle bodyRoots[] = {body};
    const Transform step = NestedStep();
    const SharedPtr<const PrefabArchetype> archetype =
        ResolveTwice(scene, innerRoots, bodyRoots, step);
    REQUIRE(archetype.Get() != nullptr);
    const uint32 firstChild = NodeAt(*archetype, NestingFirst, childNode);
    const Transform chain[] = {step};
    auto frame = MakeComponentAnchorFrame(chain);
    REQUIRE(frame);

    const Transform instance = At(SpawnX, SpawnY, 0.0);
    Array<ObjectHandle> nodes(scene.allocator);
    auto spawned = SpawnTracked(scene, archetype, nodes, NestingTracked, instance);
    REQUIRE(spawned);
    const ObjectHandle detached = scene.RootOf(*scene.target, nodes[firstChild]);
    REQUIRE(!detached.IsNull());
    const uint32 detachedAddress = AddressIn(nodes.View(), detached);
    REQUIRE(detachedAddress != 0);
    CHECK(archetype->NodePaths()[detachedAddress - 1] != 0);

    // 앵커 없이 뗌: 진단만(경로 번호가 [N1] 행).
    REQUIRE(scene.target->With<SceneComponent>(detached, [](SceneComponent& value) noexcept {
        return value.Detach(AttachmentRule::KeepRelative);
    }));
    CHECK(scene.target->GetComponentAnchor(detached).Error() == ErrorCode::NotFound);
    scene.issues.Clear();
    PrefabOverrideSet unanchored(scene.allocator);
    REQUIRE(scene.Collect(*archetype, spawned.Value(), nodes.View(), unanchored));
    CHECK(!HasValueAt(unanchored, detachedAddress));
    usize matched = 0;
    for (const PrefabOverrideIssue& issue : scene.issues) {
        if (issue.code == AssetDiagnosticCode::PrefabOverridePathInvalid &&
            issue.node == archetype->NodeInfo()[detachedAddress - 1].node) {
            CHECK(issue.path == archetype->NodePaths()[detachedAddress - 1]);
            ++matched;
        }
    }

    CHECK(matched == 1);

    // 편집기가 둘 frame은 spawn과 같은 함수(MakePrefabPathAnchorFrame)의 값이다 — 손으로 만든
    // [N1] 사슬과 같고, 빈 경로 행은 항등, 없는 행은 InvalidArgument다.
    auto pathFrame =
        MakePrefabPathAnchorFrame(*archetype, archetype->NodePaths()[detachedAddress - 1]);
    REQUIRE(pathFrame);
    CHECK(!pathFrame.Value().identity);
    CHECK(NearMatrix(pathFrame.Value().matrix, frame.Value().matrix));
    auto emptyFrame = MakePrefabPathAnchorFrame(*archetype, 0);
    REQUIRE(emptyFrame);
    CHECK(emptyFrame.Value().identity);
    CHECK(MakePrefabPathAnchorFrame(*archetype, static_cast<uint32>(archetype->Paths().Size()))
              .Error() == ErrorCode::InvalidArgument);

    // 경로 frame이 아닌 frame(항등)을 두고 떼면 기록은 하되 조용히 넘기지 않는다(Warning 한 줄).
    LogCount mismatch("differs from their nested path frame");
    REQUIRE(mismatch.started);
    const Vec3d moved(LeafMovedX, 0.0, LeafMovedHeight);
    REQUIRE(MoveRelative(*scene.target, detached, moved));
    REQUIRE(scene.target->SetComponentAnchor(detached, instance, ComponentAnchorFrame{}));
    PrefabOverrideSet wrong(scene.allocator);
    REQUIRE(scene.Collect(*archetype, spawned.Value(), nodes.View(), wrong));
    CHECK(mismatch.Count() == 1);

    // 인스턴스 앵커와 [N1] 경로 frame을 두고 뗌: 부착·relative를 기록하고 경고가 없다.
    REQUIRE(scene.target->SetComponentAnchor(detached, instance, pathFrame.Value()));
    scene.issues.Clear();
    PrefabOverrideSet set(scene.allocator);
    REQUIRE(scene.Collect(*archetype, spawned.Value(), nodes.View(), set));
    CHECK(scene.issues.IsEmpty());
    CHECK(mismatch.Count() == 1);
    bool attachRecorded = false;
    for (const PrefabValueOverride& value : set.values) {
        attachRecorded =
            attachRecorded || (value.address == detachedAddress &&
                               value.path[0] == FieldOf<SceneComponent>("attachParent"));
    }

    CHECK(attachRecorded);

    const Transform respawnAt = RespawnAt();
    Array<ObjectHandle> again(scene.allocator);
    auto respawned = SpawnTracked(scene, archetype, again, NestingRespawned, respawnAt, &set);
    REQUIRE(respawned);
    CHECK(scene.spawnIssues.IsEmpty());
    const ObjectHandle againChild = scene.RootOf(*scene.target, again[firstChild]);
    REQUIRE(!againChild.IsNull());
    CHECK(NearMatrix(WorldMatrixOf(*scene.target, againChild),
                     At(LeafMovedX, 0.0, LeafMovedHeight).ToMatrix() * frame.Value().matrix *
                         respawnAt.ToMatrix()));
}

namespace {

// 레벨 인스턴스 Guid다(같은 빈 Level 저장본을 두 번 편입한다).
constexpr Guid NestingLevelFirst{0x4e434c31, 1};
constexpr Guid NestingLevelSecond{0x4e434c32, 2};
// 펼친 원형 하나를 놓는 곳 수(첫 레벨 인스턴스에 둘, 둘째에 하나)다.
constexpr usize LevelInstanceSpawns = 3;

// world의 빈 Level을 저장해 levelInstance로 다시 편입한 Level이다(실패하면 null).
ObjectHandle AdoptLevelInstance(CollectScene& scene, ObjectHandle source,
                                const Guid& levelInstance) noexcept {
    World& world = *scene.target;
    auto bytes = SaveObjectGraph(scene.allocator, world.Objects(), world.Access(), source);
    if (!bytes) {
        return {};
    }

    // World registry에 WorldOnly 객체를 다시 읽으려면 바깥 생성 허가가 있어야 한다.
    auto permit = world.BeginExternalCreation();
    if (!permit) {
        return {};
    }

    ObjectGraphLoadOptions loadOptions;
    loadOptions.worldOnlyCreationKey = permit.Value().CreationKey();
    auto loaded = LoadObjectGraph(scene.allocator, world.Objects(), scene.types, world.Access(),
                                  bytes.Value().View(), loadOptions);
    if (!loaded) {
        permit.Value().Release();
        return {};
    }

    const ObjectHandle level = loaded.Value().Handle();
    LevelAdoptOptions options;
    options.levelInstanceGuid = levelInstance;
    auto adopted = world.AdoptLevel(Move(loaded.Value()), Move(options));
    permit.Value().Release();
    return adopted ? level : ObjectHandle{};
}

} // namespace

// 레벨 인스턴스 도메인과 중첩 주소 Entity의 합성(15.27절 PF6d3 리뷰 반영 — 쿠킹 패키지 없이):
// 같은 빈 Level을 레벨 인스턴스 둘(L1·L2)로 편입하고 Inner를 두 번 중첩한 펼친 원형을 L1에 인스턴스
// I1·I2로, L2에 I1로 추적 spawn한다. 펼친 Actor마다 World 안 Entity ID =
// DeriveGuid(LevelInstanceEntityDomain, L, DerivePrefabEntityId(I, 주소 Entity))로 찾아지고 모두
// 다르다(같은 Level 안 두 사본·두 Level의 같은 인스턴스 Guid). 추적 열쇠도 Level마다 갈린다.
TEST(PrefabNesting_LevelInstanceDomainsKeepCopiesApart) {
    CollectScene scene(311);
    REQUIRE(scene.ready);
    const ObjectHandle leaf = scene.Author<world_fixture::SaveActor>();
    const Guid leafNode = scene.NodeOf(leaf);
    const ObjectHandle body = scene.Author<world_fixture::SaveActor>();
    const ObjectHandle innerRoots[] = {leaf};
    const ObjectHandle bodyRoots[] = {body};
    const SharedPtr<const PrefabArchetype> archetype =
        ResolveTwice(scene, innerRoots, bodyRoots, NestedStep());
    REQUIRE(archetype.Get() != nullptr);
    const uint32 leaves[] = {NodeAt(*archetype, NestingFirst, leafNode),
                             NodeAt(*archetype, NestingSecond, leafNode)};

    auto host = scene.target->CreateLevel("NestingHost");
    REQUIRE(host);
    const ObjectHandle first = AdoptLevelInstance(scene, host.Value(), NestingLevelFirst);
    const ObjectHandle second = AdoptLevelInstance(scene, host.Value(), NestingLevelSecond);
    REQUIRE(!first.IsNull() && !second.IsNull());

    struct Placement {
        ObjectHandle level;
        Guid levelInstance;
        Guid instance;
    };

    const Placement placements[LevelInstanceSpawns] = {
        {first, NestingLevelFirst, NestingTracked},
        {first, NestingLevelFirst, NestingRespawned},
        {second, NestingLevelSecond, NestingTracked},
    };
    Guid seen[LevelInstanceSpawns * 2];
    usize seenCount = 0;
    PrefabInstanceId ids[LevelInstanceSpawns];
    for (usize at = 0; at < LevelInstanceSpawns; ++at) {
        const Placement& placement = placements[at];
        Array<ObjectHandle> nodes(scene.allocator);
        auto spawned = SpawnTracked(scene, archetype, nodes, placement.instance,
                                    At(SpawnX, SpawnY, 0.0), nullptr, placement.level);
        REQUIRE(spawned);
        ids[at] = scene.prefabs->FindInstanceByGuid(
            PrefabInstanceKey(placement.levelInstance, placement.instance));
        CHECK(ids[at].IsValid());
        for (const uint32 node : leaves) {
            const Guid local =
                DerivePrefabEntityId(placement.instance, archetype->NodeEntity(node));
            const Guid worldId =
                DeriveGuid(World::LevelInstanceEntityDomain, placement.levelInstance, local);
            CHECK(scene.target->FindActorByEntityId(worldId) == nodes[node]);
            CHECK(scene.target->FindActorByEntityId(local).IsNull());
            for (usize index = 0; index < seenCount; ++index) {
                CHECK(!(seen[index] == worldId));
            }

            seen[seenCount++] = worldId;
        }
    }

    CHECK(seenCount == LevelInstanceSpawns * 2);
    CHECK(!(ids[0] == ids[1]));
    CHECK(!(ids[0] == ids[2]));
    CHECK(!(ids[1] == ids[2]));
}

// 4096을 넘는 인스턴스(본문 1100 + 3000 노드 Inner 둘 — 부분 그래프 셋, Docs/Design/Prefab/
// 30-Pf8cPartialGraphs.ko.md 16.38.3절 PF8c2): 그대로 수집하면 빈 집합이고, 뒤 그래프 노드 값을
// 바꿔 수집하면 그 주소의 값 항목 하나, 되돌리면 원형 값이고 다시 빈 집합이다(수집·되돌리기는
// 원형 노드 번호로 일해 그래프 경계를 모른다).
TEST(PrefabEditing_MultiGraphCollectRoundTrip) {
    constexpr uint32 InnerCount = 3000;
    constexpr uint32 BodyCount = 1100;
    constexpr usize Graphs = 3;
    constexpr int32 ChangedScore = 77;
    CollectScene scene(901);
    REQUIRE(scene.ready);
    Array<ObjectHandle> innerRoots(scene.allocator);
    for (uint32 index = 0; index < InnerCount; ++index) {
        REQUIRE(innerRoots.TryPushBack(scene.Author<world_fixture::SaveActor>()));
    }

    Array<ObjectHandle> bodyRoots(scene.allocator);
    for (uint32 index = 0; index < BodyCount; ++index) {
        REQUIRE(bodyRoots.TryPushBack(scene.Author<world_fixture::SaveActor>()));
    }

    const SharedPtr<const PrefabArchetype> archetype =
        ResolveTwice(scene, innerRoots.View(), bodyRoots.View());
    REQUIRE(archetype.Get() != nullptr);
    REQUIRE(archetype->NodeCount() == BodyCount + 2 * InnerCount);
    REQUIRE(archetype->Graphs().Size() == Graphs);
    const uint32 late = NodeAt(*archetype, NestingSecond, scene.NodeOf(innerRoots[InnerCount - 1]));
    CHECK(late >= archetype->Graphs()[Graphs - 1].firstNode);

    Array<ObjectHandle> nodes(scene.allocator);
    auto spawned = scene.Spawn(archetype, nodes);
    REQUIRE(spawned);
    PrefabOverrideSet same(scene.allocator);
    REQUIRE(scene.Collect(*archetype, spawned.Value(), nodes.View(), same));
    ExpectEmpty(same, *archetype);
    CHECK(same.addresses.Size() == archetype->NodeCount());

    REQUIRE(scene.target->With<world_fixture::SaveActor>(
        nodes[late], [](world_fixture::SaveActor& value) noexcept { value.score = ChangedScore; }));
    PrefabOverrideSet changed(scene.allocator);
    REQUIRE(scene.Collect(*archetype, spawned.Value(), nodes.View(), changed));
    REQUIRE(changed.values.Size() == 1);
    CHECK(changed.values[0].address == late + 1);
    const Guid secondStep[] = {NestingSecond};
    CHECK(SameGuids(changed.addresses[late].instancePath, Span<const Guid>(secondStep, 1)));

    PrefabCollectInput input;
    input.instanceGuid = spawned.Value().instanceGuid;
    input.nodes = nodes.View();
    const PathStep scoreSteps[] = {{FieldOf<world_fixture::SaveActor>("score")}};
    AssetDiagnostic failure;
    REQUIRE(RevertPrefabOverride(*scene.prefabs, *archetype, input, nodes[late],
                                 PropertyPath{scoreSteps, {}}, nullptr, &failure));
    auto score = scene.target->With<world_fixture::SaveActor>(
        nodes[late], [](world_fixture::SaveActor& value) noexcept { return value.score; });
    CHECK(score && score.Value() == 0);
    PrefabOverrideSet reverted(scene.allocator);
    REQUIRE(scene.Collect(*archetype, spawned.Value(), nodes.View(), reverted));
    ExpectEmpty(reverted, *archetype);
}

// 4096을 넘는 인스턴스의 참조 값 수집·되돌리기(Docs/Design/Prefab/30-Pf8cPartialGraphs.ko.md
// 16.38.1절 E8): Inner의 link가 같은 prefab alpha를 강한·beta를 weak 참조하고, 바깥 본문 link가
// [N1] alpha를 강한·[N2] beta를 weak 행으로 가리킨다(본문·N1·N2가 각각 그래프 — 뒤 그래프 지역
// 참조와 그래프 사이 import). 그대로 수집하면 빈 집합이다. [N2] link.strong을 [N1] alpha로 바꾸면
// 값 항목 하나이고, 되돌리면 [N2] alpha handle이며 다시 빈 집합이다. 본문 link.weak를 비우고
// 되돌리면 [N2] beta handle이다.
TEST(PrefabEditing_MultiGraphReferenceRoundTrip) {
    constexpr uint32 InnerCount = 3000;
    constexpr uint32 BodyCount = 1100;
    constexpr usize Graphs = 3;
    CollectScene scene(902);
    REQUIRE(scene.ready);
    World& source = *scene.source;
    const ObjectHandle link = scene.Author<world_fixture::PrefabLinkActor>();
    const ObjectHandle alpha = scene.Author<world_fixture::SaveActor>();
    const ObjectHandle beta = scene.Author<world_fixture::SaveActor>();
    SetStrong(source, link, alpha);
    REQUIRE(source.With<world_fixture::PrefabLinkActor>(
        link, [&](world_fixture::PrefabLinkActor& value) noexcept {
            value.weak = WeakObjectRef<Object>(beta);
        }));
    Array<ObjectHandle> innerRoots(scene.allocator);
    REQUIRE(innerRoots.TryPushBack(link));
    REQUIRE(innerRoots.TryPushBack(alpha));
    REQUIRE(innerRoots.TryPushBack(beta));
    while (innerRoots.Size() < InnerCount) {
        REQUIRE(innerRoots.TryPushBack(scene.Author<world_fixture::SaveActor>()));
    }

    const ObjectHandle bodyLink = scene.Author<world_fixture::PrefabLinkActor>();
    Array<ObjectHandle> bodyRoots(scene.allocator);
    REQUIRE(bodyRoots.TryPushBack(bodyLink));
    while (bodyRoots.Size() < BodyCount) {
        REQUIRE(bodyRoots.TryPushBack(scene.Author<world_fixture::SaveActor>()));
    }

    NestingRows rows{&scene.allocator, scene.NodeOf(bodyLink), scene.NodeOf(alpha),
                     scene.NodeOf(beta)};
    const SharedPtr<const PrefabArchetype> archetype = ResolveTwice(
        scene, innerRoots.View(), bodyRoots.View(), Transform::Identity(), &AddNestingRows, &rows);
    REQUIRE(archetype.Get() != nullptr);
    REQUIRE(archetype->NodeCount() == BodyCount + 2 * InnerCount);
    REQUIRE(archetype->Graphs().Size() == Graphs);
    CHECK(archetype->ResolveIssues().IsEmpty());
    auto bodyFound = archetype->FindNode(rows.link);
    REQUIRE(bodyFound);
    const uint32 bodyNode = bodyFound.Value();
    const uint32 firstAlpha = NodeAt(*archetype, NestingFirst, rows.strongTarget);
    const uint32 secondLink = NodeAt(*archetype, NestingSecond, scene.NodeOf(link));
    const uint32 secondAlpha = NodeAt(*archetype, NestingSecond, rows.strongTarget);
    const uint32 secondBeta = NodeAt(*archetype, NestingSecond, rows.weakTarget);
    CHECK(secondLink >= archetype->Graphs()[Graphs - 1].firstNode);
    CHECK(bodyNode < archetype->Graphs()[0].nodeCount);

    Array<ObjectHandle> nodes(scene.allocator);
    auto spawned = scene.Spawn(archetype, nodes);
    REQUIRE(spawned);
    World& target = *scene.target;
    CHECK(StrongOf(target, nodes[secondLink]) == nodes[secondAlpha]);
    CHECK(WeakOf(target, nodes[secondLink]) == nodes[secondBeta]);
    CHECK(StrongOf(target, nodes[bodyNode]) == nodes[firstAlpha]);
    CHECK(WeakOf(target, nodes[bodyNode]) == nodes[secondBeta]);
    PrefabOverrideSet same(scene.allocator);
    REQUIRE(scene.Collect(*archetype, spawned.Value(), nodes.View(), same));
    ExpectEmpty(same, *archetype);

    PrefabCollectInput input;
    input.instanceGuid = spawned.Value().instanceGuid;
    input.nodes = nodes.View();
    AssetDiagnostic failure;
    const PathStep strongSteps[] = {{FieldOf<world_fixture::PrefabLinkActor>("strong")}};
    const PathStep weakSteps[] = {{FieldOf<world_fixture::PrefabLinkActor>("weak")}};

    // 뒤 그래프 지역 참조를 다른 그래프 노드로 바꾸고 되돌린다.
    SetStrong(target, nodes[secondLink], nodes[firstAlpha]);
    PrefabOverrideSet changed(scene.allocator);
    REQUIRE(scene.Collect(*archetype, spawned.Value(), nodes.View(), changed));
    REQUIRE(changed.values.Size() == 1);
    CHECK(changed.values[0].address == secondLink + 1);
    REQUIRE(RevertPrefabOverride(*scene.prefabs, *archetype, input, nodes[secondLink],
                                 PropertyPath{strongSteps, {}}, nullptr, &failure));
    CHECK(StrongOf(target, nodes[secondLink]) == nodes[secondAlpha]);
    PrefabOverrideSet reverted(scene.allocator);
    REQUIRE(scene.Collect(*archetype, spawned.Value(), nodes.View(), reverted));
    ExpectEmpty(reverted, *archetype);

    // 본문 → 뒤 그래프 weak import를 비우고 되돌린다.
    REQUIRE(target.With<world_fixture::PrefabLinkActor>(
        nodes[bodyNode], [](world_fixture::PrefabLinkActor& value) noexcept {
            value.weak = WeakObjectRef<Object>();
        }));
    PrefabOverrideSet cleared(scene.allocator);
    REQUIRE(scene.Collect(*archetype, spawned.Value(), nodes.View(), cleared));
    REQUIRE(cleared.values.Size() == 1);
    CHECK(cleared.values[0].address == bodyNode + 1);
    REQUIRE(RevertPrefabOverride(*scene.prefabs, *archetype, input, nodes[bodyNode],
                                 PropertyPath{weakSteps, {}}, nullptr, &failure));
    CHECK(WeakOf(target, nodes[bodyNode]) == nodes[secondBeta]);
    PrefabOverrideSet restored(scene.allocator);
    REQUIRE(scene.Collect(*archetype, spawned.Value(), nodes.View(), restored));
    ExpectEmpty(restored, *archetype);
}

// 4096을 넘는 인스턴스의 이벤트 바인딩(16.38.1절 E8 — RewriteRecordReferences가 바인딩 대상 번호도
// 원형 번호로 옮긴다): Inner의 publisher Component fired가 listener Component Add에 묶여 있고, 둘째
// 중첩(뒤 그래프 — firstNode ≠ 0)에서도 spawn한 바인딩이 같은 중첩 listener를 부른다. 그대로
// 수집하면 빈 집합이고 진단이 없다. 바인딩을 풀면 이벤트 차이 진단(PrefabOverridePathInvalid)이
// publisher 노드로 난다(바인딩 override는 기록하지 않는다 — P4-D11).
TEST(PrefabEditing_MultiGraphEventRoundTrip) {
    constexpr uint32 InnerCount = 3000;
    constexpr uint32 BodyCount = 1100;
    constexpr usize Graphs = 3;
    constexpr int32 Fired = 7;
    constexpr Guid PublisherNode{0x4e434550, 1};
    constexpr Guid ListenerNode{0x4e43454c, 2};
    CollectScene scene(903);
    REQUIRE(scene.ready);
    World& source = *scene.source;
    const ObjectHandle publisherActor = scene.Author<world_fixture::SaveActor>();
    const ObjectHandle listenerActor = scene.Author<world_fixture::SaveActor>();
    auto publisher = source.AddComponent<world_fixture::PrefabEventComponent>(publisherActor);
    auto listener = source.AddComponent<world_fixture::PrefabEventComponent>(listenerActor);
    REQUIRE(publisher && listener);
    auto add = scene.types.FindFunctionByName(
        GeneratedType<world_fixture::PrefabEventComponent>::Id(), "Add");
    REQUIRE(add);
    const Guid function = add.Value().Schema().id;
    auto bind = [&](World& world, ObjectHandle from, ObjectHandle to) noexcept {
        auto bound = world.With<world_fixture::PrefabEventComponent>(
            from, [&](world_fixture::PrefabEventComponent& value) noexcept {
                return value.fired.TryBind(world.Objects(), world.Access(), to, function).IsOk();
            });
        return bound && bound.Value();
    };
    REQUIRE(bind(source, publisher.Value(), listener.Value()));
    const GuidTable guids{{publisher.Value(), listener.Value()}, {PublisherNode, ListenerNode}};
    Array<ObjectHandle> innerRoots(scene.allocator);
    REQUIRE(innerRoots.TryPushBack(publisherActor));
    REQUIRE(innerRoots.TryPushBack(listenerActor));
    while (innerRoots.Size() + 2 < InnerCount) {
        REQUIRE(innerRoots.TryPushBack(scene.Author<world_fixture::SaveActor>()));
    }

    Array<ObjectHandle> bodyRoots(scene.allocator);
    while (bodyRoots.Size() < BodyCount) {
        REQUIRE(bodyRoots.TryPushBack(scene.Author<world_fixture::SaveActor>()));
    }

    const SharedPtr<const PrefabArchetype> archetype =
        ResolveTwice(scene, innerRoots.View(), bodyRoots.View(), Transform::Identity(), nullptr,
                     nullptr, guids.Guids());
    REQUIRE(archetype.Get() != nullptr);
    REQUIRE(archetype->NodeCount() == BodyCount + 2 * InnerCount);
    REQUIRE(archetype->Graphs().Size() == Graphs);
    const uint32 secondPublisher = NodeAt(*archetype, NestingSecond, PublisherNode);
    const uint32 secondListener = NodeAt(*archetype, NestingSecond, ListenerNode);
    const uint32 firstListener = NodeAt(*archetype, NestingFirst, ListenerNode);
    CHECK(secondPublisher >= archetype->Graphs()[Graphs - 1].firstNode);

    Array<ObjectHandle> nodes(scene.allocator);
    auto spawned = scene.Spawn(archetype, nodes);
    REQUIRE(spawned);
    World& target = *scene.target;
    const ObjectHandle fired = nodes[secondPublisher];
    REQUIRE(target.With<world_fixture::PrefabEventComponent>(
        fired, [&](world_fixture::PrefabEventComponent& value) noexcept {
            value.fired.Broadcast({target.Objects(), target.Access(), fired}, Fired);
        }));
    auto totalOf = [&](ObjectHandle component) noexcept {
        auto total = target.With<world_fixture::PrefabEventComponent>(
            component,
            [](world_fixture::PrefabEventComponent& value) noexcept { return value.total; });
        CHECK(total);
        return total ? total.Value() : -1;
    };
    CHECK(totalOf(nodes[secondListener]) == Fired);
    CHECK(totalOf(nodes[firstListener]) == 0);
    // 발행이 바꾼 listener 값은 원형 값으로 돌려 둔다(값 차이는 이 시험의 대상이 아니다).
    REQUIRE(target.With<world_fixture::PrefabEventComponent>(
        nodes[secondListener],
        [](world_fixture::PrefabEventComponent& value) noexcept { value.total = 0; }));

    scene.issues.Clear();
    PrefabOverrideSet same(scene.allocator);
    REQUIRE(scene.Collect(*archetype, spawned.Value(), nodes.View(), same));
    ExpectEmpty(same, *archetype);
    CHECK(scene.issues.IsEmpty());

    REQUIRE(target.With<world_fixture::PrefabEventComponent>(
        fired, [&](world_fixture::PrefabEventComponent& value) noexcept {
            CHECK(value.fired.Unbind(nodes[secondListener], function));
        }));
    scene.issues.Clear();
    PrefabOverrideSet unbound(scene.allocator);
    REQUIRE(scene.Collect(*archetype, spawned.Value(), nodes.View(), unbound));
    CHECK(unbound.values.IsEmpty());
    REQUIRE(scene.issues.Size() == 1);
    CHECK(scene.issues[0].code == AssetDiagnosticCode::PrefabOverridePathInvalid);
    CHECK(scene.issues[0].node == PublisherNode);
}

} // namespace rocks::prefab_override_test::nesting_collect_file
