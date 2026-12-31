#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Prefab/PrefabArchetype.h>
#include <Prefab/PrefabBody.h>
#include <Prefab/PrefabLimits.h>
#include <Prefab/PrefabModule.h>
#include <Prefab/PrefabRevision.h>
#include <Prefab/PrefabSpawn.h>
#include <Prefab/Private/PrefabArchetypeFinish.h>
#include <Prefab/Private/PrefabBodyNodes.h>
#include <Prefab/Private/PrefabOverrideApply.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/World.h>
#include <WorldTestFixtures/PrefabFixture.generated.h>
#include <WorldTestFixtures/SaveFixture.generated.h>
#include <WorldTestFixtures/SkipFixture.generated.h>
#include <WorldTestFixtures/SubobjectFixture.generated.h>
#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>

// 원형 주소 모델·명시 노드 인코딩·층 묶음 plan
// 시험이다(Docs/Design/Prefab/12-Pf6NestingVariant.ko.md 15.16절 PF6c1): 평범한 원형의 주소(경로
// 0·NodeEntity = NodeGuid), FinishPrefabArchetype의 경로 표· 주소 색인·부품 계약,
// EncodePrefabNodes의 호출자 순서·노드 정보 대조·거부, BuildOverridePlan 층 묶음판의 층 주소
// 풀이·삭제 조각·실효 루트·주소 모호성·층 계약.
using namespace rocks;
using world_fixture::NeedyActor;
using world_fixture::PrefabLinkActor;
using world_fixture::PrefabSoftActor;
using world_fixture::SaveActor;
using world_fixture::SaveComponent;
using world_fixture::SubobjectActor;

namespace prefab_archetype_address_tests_file {

namespace {

constexpr uint64 AddressContextKind = 0x50524144ull;
constexpr AssetId AddressAsset{Guid{0x5052414444520000ull, 1}};
constexpr Guid ComponentNode{0x434f4d5041444452ull, 1};
// 중첩 인스턴스 NodeGuid다(경로 원소).
constexpr Guid OuterInstance{0x4f55544552000000ull, 1};
constexpr Guid InnerInstance{0x494e4e4552000000ull, 2};
// 추가 중첩 인스턴스 NodeGuid(층 attach)와 층이 없는 경로 머리다.
constexpr Guid AddedInstance{0x4144444544000000ull, 3};
constexpr Guid StrayInstance{0x5354524159000000ull, 4};
constexpr Guid AddedActorNode{0x4144444541000000ull, 5};
// 경로 transforms의 이동 값이다(cm).
constexpr double OuterOffset = 100.0;
constexpr double InnerOffset = 25.0;
// 노드 정보 순서를 바꾼 시험이 쓰는 임의 NodeGuid다(겹쳐도 된다 — 유일 검사 없음).
constexpr Guid ArbitraryNode{0x4152424954000000ull, 9};
// Soft 값 대상 에셋이다(EditorOnly 값이 Cooked 본문에서 빠지는지 본다).
constexpr AssetId SoftTarget{Guid{0x534f465454000000ull, 1}};

// World·Prefab·fixture 타입을 등록한 TypeRegistry와 World 하나다.
struct AddressScene {
    AddressScene() noexcept : types(allocator), modules(types, allocator) {
        registered = RegisterWorldTypes(modules).IsOk() && RegisterPrefabTypes(modules).IsOk() &&
                     generated::WorldTestFixtures::RegisterModuleTypes(modules).IsOk();
        REQUIRE(registered);
        WorldDesc desc;
        desc.name = "PrefabAddress";
        desc.context = {AddressContextKind, 1};
        desc.timeStep = {1.0 / 60.0, 0.25, 8};
        auto made = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        REQUIRE(made);
        world = Move(made.Value());
        REQUIRE(world->Initialize());
        auto created = world->CreateLevel("Prefab");
        REQUIRE(created);
        level = created.Value();
    }

    ~AddressScene() {
        if (world.Get() != nullptr) {
            CHECK(world->Shutdown());
            world = UniquePtr<World>();
        }

        CHECK(modules.Unregister().IsOk());
    }

    template <class T>
    ObjectHandle Spawn() noexcept {
        SpawnParams params;
        params.level = level;
        auto actor = world->SpawnActor<T>(params);
        CHECK(actor);
        return actor ? actor.Value() : ObjectHandle{};
    }

    Guid EntityOf(ObjectHandle actor) noexcept {
        Guid entity{};
        CHECK(world->With<Actor>(actor,
                                 [&](Actor& value) noexcept { entity = value.GetEntityGuid(); }));
        return entity;
    }

    // 노드마다 Actor면 entityGuid, 아니면 빈 Guid다(EncodePrefabNodes의 기대 주소 Entity — 빈
    // 경로라 entityGuid 그대로).
    Array<Guid> EntitiesOf(Span<const ObjectHandle> nodes) noexcept {
        Array<Guid> out(allocator);
        for (const ObjectHandle node : nodes) {
            Guid entity{};
            auto actor = world->Objects().Resolve<Actor>(world->Access(), node);
            if (actor) {
                auto pointer = actor.Value().Get();
                entity = pointer ? pointer.Value()->GetEntityGuid() : Guid{};
            }

            CHECK(out.TryPushBack(entity));
        }

        return out;
    }

    // roots 본문을 인코딩해 Editor 해석 입력을 만든다.
    bool MakeInput(Span<const ObjectHandle> roots, const PrefabNodeGuids& guids,
                   PrefabArchetypeInput& out) noexcept {
        PrefabBodyEncodeResult encoded(allocator);
        if (!EncodePrefabBody(allocator, world->Objects(), types, world->Access(), roots, guids,
                              encoded)) {
            return false;
        }

        out.asset = AddressAsset;
        out.contentRevision =
            ComputePrefabContentRevision(encoded.bytes.View(), encoded.nodeInfo.View());
        out.objectCount = encoded.description.objectCount;
        out.body = Move(encoded.bytes);
        out.nodeInfo = Move(encoded.nodeInfo);
        out.bodyTypes = Move(encoded.description.types);
        out.bodySubobjects = Move(encoded.description.subobjects);
        auto key = ComputePrefabResolvedRevision(
            allocator, types, ClassDefaultsConfiguration::Editor,
            PrefabResolveKeyInput{out.contentRevision, out.objectCount, out.bodyTypes.View(),
                                  out.bodySubobjects.View()});
        if (!key) {
            return false;
        }

        out.resolvedRevision = key.Value();
        return true;
    }

    // roots로 평범한 원형을 해석한다.
    SharedPtr<const PrefabArchetype> Resolve(Span<const ObjectHandle> roots,
                                             const PrefabNodeGuids& guids = {}) noexcept {
        PrefabArchetypeInput input(allocator);
        if (!MakeInput(roots, guids, input)) {
            CHECK(false);
            return {};
        }

        auto made = ResolvePrefabArchetype(allocator, types, ClassDefaultsConfiguration::Editor,
                                           Move(input));
        CHECK(made);
        return made ? Move(made.Value()) : SharedPtr<const PrefabArchetype>();
    }

    // input에서 원형 부품(판정·NodeTable 포함)을 만든다(경로 칸은 비운다).
    bool MakeParts(const PrefabArchetypeInput& input, PrefabArchetypeParts& parts,
                   Array<GraphNodeTableEntry>& table) noexcept {
        parts.asset = input.asset;
        parts.resolvedRevision = input.resolvedRevision;
        parts.configuration = ClassDefaultsConfiguration::Editor;
        PrefabArchetypeGraph graph(allocator);
        graph.nodeCount = input.objectCount;
        if (!graph.body.TryAppend(input.body.View()) ||
            !parts.nodeInfo.TryAppend(input.nodeInfo.View()) ||
            !graph.types.TryAppend(input.bodyTypes.View()) ||
            !graph.subobjects.TryAppend(input.bodySubobjects.View())) {
            return false;
        }

        WorldBodyTableOptions options;
        options.configuration = ClassDefaultsConfiguration::Editor;
        options.label = "Prefab body";
        if (!CheckWorldBodyTables(
                allocator, types,
                WorldBodyTables{input.bodyTypes.View(), input.bodySubobjects.View()}, options,
                graph.judged)) {
            return false;
        }

        if (!parts.graphs.TryPushBack(Move(graph))) {
            return false;
        }

        table.Clear();
        return ReadGraphNodeTable(allocator, input.body.View(), MakePrefabGraphLimits(), table)
            .IsOk();
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    UniquePtr<World> world;
    ObjectHandle level;
    bool registered = false;
};

// SaveActor에 더한 Component 하나의 NodeGuid를 주는 콜백이다.
struct OneGuid {
    ObjectHandle node{};
    Guid guid{};

    static Result<Guid> Lookup(ObjectHandle handle, void* user) noexcept {
        const auto* self = static_cast<const OneGuid*>(user);
        return handle == self->node ? Result<Guid>::Success(self->guid)
                                    : Result<Guid>::Failure(ErrorCode::NotFound);
    }

    PrefabNodeGuids Guids() noexcept {
        return PrefabNodeGuids{&OneGuid::Lookup, this};
    }
};

// 경로 원소와 같은 수의 transforms(이동 값 offsets)를 가진 경로 표 원소다(빈 경로가 아니면 끝
// 중첩 prefab은 시험 고정 id다).
bool PushPath(Array<PrefabArchetypePath>& paths, std::initializer_list<Guid> path,
              std::initializer_list<double> offsets) noexcept {
    PrefabArchetypePath row(paths.GetAllocator());
    row.prefab = path.size() != 0 ? AssetId{Guid{0x50415448ull, 1}} : AssetId{};
    for (const Guid& step : path) {
        if (!row.path.TryPushBack(step)) {
            return false;
        }
    }

    for (const double offset : offsets) {
        Transform transform;
        transform.translation = Vec3d(offset, 0, 0);
        if (!row.transforms.TryPushBack(transform)) {
            return false;
        }
    }

    return paths.TryPushBack(Move(row)).IsOk();
}

// 주소 (path, node)다.
PrefabNodeAddress MakeAddress(Allocator& allocator, std::initializer_list<Guid> path,
                              const Guid& node) noexcept {
    PrefabNodeAddress address(allocator);
    for (const Guid& step : path) {
        CHECK(address.instancePath.TryPushBack(step));
    }

    address.node = node;
    return address;
}

// 집합에 원형 노드 주소 하나를 더한다(archetypeNodes도 센다 — 추가 노드보다 먼저 부른다).
void AddArchetypeAddress(PrefabOverrideSet& set, std::initializer_list<Guid> path,
                         const Guid& node) noexcept {
    CHECK(set.addresses.TryPushBack(MakeAddress(set.addresses.GetAllocator(), path, node)));
    ++set.archetypeNodes;
}

// 집합에 추가 노드 하나를 더한다(주소는 빈 경로의 node).
void AddAddedNode(PrefabOverrideSet& set, PrefabAddedNodeKind kind, const Guid& node,
                  const Guid& type = Guid{}, uint32 parent = 0,
                  const Guid& subobject = Guid{}) noexcept {
    CHECK(set.addresses.TryPushBack(MakeAddress(set.addresses.GetAllocator(), {}, node)));
    PrefabAddedNode added(set.added.GetAllocator());
    added.kind = kind;
    added.type = type;
    added.parent = parent;
    added.subobject = subobject;
    CHECK(set.added.TryPushBack(Move(added)));
}

} // namespace

// 평범한 원형의 주소 모델(15.4절): 경로 표는 빈 경로 하나, 노드 경로 번호는 모두 0, NodeEntity =
// NodeGuid, FindNode(주소)는 빈 경로만 찾고(경로가 붙거나 MaxPrefabNestingDepth보다 길면 NotFound),
// 높이 0·root 앵커 경로 0·진단 없음·기본값 변경 없음이다.
TEST(PrefabArchetype_PlainAddressModel) {
    AddressScene scene;
    const ObjectHandle owner = scene.Spawn<SubobjectActor>();
    const ObjectHandle plain = scene.Spawn<SaveActor>();
    auto component = scene.world->AddComponent<SaveComponent>(plain);
    REQUIRE(component);
    OneGuid guids{component.Value(), ComponentNode};
    const ObjectHandle roots[] = {owner, plain};
    const SharedPtr<const PrefabArchetype> archetype = scene.Resolve(roots, guids.Guids());
    REQUIRE(archetype.Get() != nullptr);

    REQUIRE(archetype->Paths().Size() == 1);
    CHECK(archetype->Paths()[0].path.IsEmpty());
    CHECK(archetype->Paths()[0].transforms.IsEmpty());
    REQUIRE(archetype->NodeCount() == archetype->NodeInfo().Size());
    REQUIRE(archetype->NodePaths().Size() == archetype->NodeCount());
    CHECK(archetype->MaxNestingHeight() == 0);
    CHECK(archetype->ResolveIssues().IsEmpty());
    CHECK(!archetype->ChangedDefaults());
    for (uint32 node = 0; node < archetype->NodeCount(); ++node) {
        const Guid guid = archetype->NodeInfo()[node].node;
        CHECK(archetype->NodePaths()[node] == 0);
        CHECK(archetype->NodeEntity(node) == guid);
        auto found = archetype->FindNode(MakeAddress(scene.allocator, {}, guid));
        REQUIRE(found);
        CHECK(found.Value() == node);
        auto nested = archetype->FindNode(MakeAddress(scene.allocator, {OuterInstance}, guid));
        REQUIRE(!nested);
        CHECK(nested.Error() == ErrorCode::NotFound);
    }

    for (uint32 root = 0; root < archetype->Roots().Size(); ++root) {
        CHECK(archetype->RootAnchorPath(root) == 0);
    }

    PrefabNodeAddress deep(scene.allocator);
    for (uint32 step = 0; step <= MaxPrefabNestingDepth; ++step) {
        REQUIRE(deep.instancePath.TryPushBack(OuterInstance));
    }

    deep.node = archetype->NodeInfo()[0].node;
    auto tooDeep = archetype->FindNode(deep);
    REQUIRE(!tooDeep);
    CHECK(tooDeep.Error() == ErrorCode::NotFound);
    auto missing = archetype->FindNode(MakeAddress(scene.allocator, {}, ArbitraryNode));
    REQUIRE(!missing);
    CHECK(missing.Error() == ErrorCode::NotFound);
}

// FinishPrefabArchetype의 경로 표(15.16절): 노드 주소 Entity는 DerivePrefabAddressEntity(경로,
// NodeGuid)이고 FindNode(주소)는 경로까지 같은 노드만 찾는다(앞부분 경로·빈 경로 NotFound). 다른
// 경로라면 같은 NodeGuid 두 노드도 된다. 높이·root 앵커 경로·transforms·진단·층 기본값 변경
// (ChangedDefaults 참, Judged는 빔)을 담는다.
TEST(PrefabArchetype_FinishNestedAddresses) {
    AddressScene scene;
    const ObjectHandle first = scene.Spawn<SaveActor>();
    const ObjectHandle second = scene.Spawn<SaveActor>();
    auto component = scene.world->AddComponent<SaveComponent>(second);
    REQUIRE(component);
    OneGuid guids{component.Value(), ComponentNode};
    const ObjectHandle roots[] = {first, second};
    PrefabArchetypeInput input(scene.allocator);
    REQUIRE(scene.MakeInput(roots, guids.Guids(), input));
    REQUIRE(input.nodeInfo.Size() == 3);

    PrefabArchetypeParts parts(scene.allocator);
    Array<GraphNodeTableEntry> table(scene.allocator);
    REQUIRE(scene.MakeParts(input, parts, table));
    REQUIRE(PushPath(parts.paths, {}, {}));
    REQUIRE(PushPath(parts.paths, {OuterInstance}, {OuterOffset}));
    REQUIRE(PushPath(parts.paths, {OuterInstance, InnerInstance}, {OuterOffset, InnerOffset}));
    // 노드 0은 [Outer], 노드 1은 [Outer, Inner], 노드 2는 빈 경로다. 노드 2의 NodeGuid를 노드 0과
    // 같게 둔다(경로가 달라 주소는 갈린다).
    const uint32 nodePaths[] = {1, 2, 0};
    REQUIRE(parts.nodePaths.TryAppend(Span<const uint32>(nodePaths, 3)));
    parts.nodeInfo[2].node = parts.nodeInfo[0].node;
    PrefabArchetypeIssue issue;
    issue.layer = PrefabArchetypeLayer{AddressAsset, 1};
    issue.issue.code = AssetDiagnosticCode::PrefabOverrideOrphaned;
    issue.issue.node = ArbitraryNode;
    REQUIRE(parts.issues.TryPushBack(issue));
    parts.layerChangedDefaults = true;
    Array<PrefabNodeInfo> info(scene.allocator);
    REQUIRE(info.TryAppend(parts.nodeInfo.View()));

    auto made =
        FinishPrefabArchetype(scene.allocator, scene.types, Move(parts), table.View(), nullptr);
    REQUIRE(made);
    const PrefabArchetype& archetype = *made.Value();
    CHECK(archetype.Asset() == AddressAsset);
    CHECK(archetype.MaxNestingHeight() == 2);
    REQUIRE(archetype.Paths().Size() == 3);
    REQUIRE(archetype.Paths()[2].transforms.Size() == 2);
    CHECK(archetype.Paths()[2].transforms[0].translation.x == OuterOffset);
    CHECK(archetype.Paths()[2].transforms[1].translation.x == InnerOffset);
    for (uint32 node = 0; node < 3; ++node) {
        const PrefabArchetypePath& path = archetype.Paths()[nodePaths[node]];
        CHECK(archetype.NodePaths()[node] == nodePaths[node]);
        CHECK(archetype.NodeEntity(node) ==
              DerivePrefabAddressEntity(path.path.View(), info[node].node));
        auto found = archetype.FindNode(path.path.View(), info[node].node);
        REQUIRE(found);
        CHECK(found.Value() == node);
    }

    // 앞부분 경로·빈 경로·다른 경로는 그 노드가 아니다.
    auto prefix = archetype.FindNode(MakeAddress(scene.allocator, {OuterInstance}, info[1].node));
    REQUIRE(!prefix);
    CHECK(prefix.Error() == ErrorCode::NotFound);
    auto empty = archetype.FindNode(info[1].node);
    REQUIRE(!empty);
    CHECK(empty.Error() == ErrorCode::NotFound);
    auto swapped = archetype.FindNode(
        MakeAddress(scene.allocator, {InnerInstance, OuterInstance}, info[1].node));
    REQUIRE(!swapped);
    // 같은 NodeGuid의 노드 0([Outer])과 노드 2(빈 경로)는 주소로 갈린다.
    auto atRoot = archetype.FindNode(info[0].node);
    REQUIRE(atRoot);
    CHECK(atRoot.Value() == 2);

    REQUIRE(archetype.Roots().Size() == 2);
    for (uint32 root = 0; root < archetype.Roots().Size(); ++root) {
        CHECK(archetype.RootAnchorPath(root) == nodePaths[archetype.Roots()[root]]);
    }

    REQUIRE(archetype.ResolveIssues().Size() == 1);
    CHECK(archetype.ResolveIssues()[0].layer.asset == AddressAsset);
    CHECK(archetype.ResolveIssues()[0].layer.path == 1);
    CHECK(archetype.ResolveIssues()[0].issue.node == ArbitraryNode);
    CHECK(archetype.ChangedDefaults());
    CHECK(archetype.Graphs()[0].judged.changedDefaults.IsEmpty());
}

// FinishPrefabArchetype의 부품 계약(15.16절): NodeTable·노드 경로 길이, 경로 번호 범위, 0번이 빈
// 경로가 아님, 1번 이후가 빈 경로, 경로 원소가 빈 Guid, 같은 경로 행 둘, 경로와 transforms 길이
// 다름, 경로가 MaxPrefabNestingDepth보다 김은 InvalidArgument (진단 코드 없음)이고, 같은 주소의
// 노드 둘은 InvalidArgument·PrefabDuplicateNodeGuid다. 진단 asset은 부품의 asset이다.
TEST(PrefabArchetype_FinishRejectsMalformedParts) {
    AddressScene scene;
    const ObjectHandle first = scene.Spawn<SaveActor>();
    const ObjectHandle second = scene.Spawn<SaveActor>();
    const ObjectHandle roots[] = {first, second};
    PrefabArchetypeInput input(scene.allocator);
    REQUIRE(scene.MakeInput(roots, {}, input));
    REQUIRE(input.nodeInfo.Size() == 2);

    enum class Break : uint8 {
        TableLength,
        NodePathsLength,
        PathNumber,
        FirstPathNotEmpty,
        TransformsLength,
        PathTooLong,
        LaterPathEmpty,
        EmptyInstance,
        SamePathRows,
        SameAddress,
        PathPrefabMissing,
        EmptyPathPrefab
    };
    const Break cases[] = {
        Break::TableLength,       Break::NodePathsLength,   Break::PathNumber,
        Break::FirstPathNotEmpty, Break::TransformsLength,  Break::PathTooLong,
        Break::LaterPathEmpty,    Break::EmptyInstance,     Break::SamePathRows,
        Break::SameAddress,       Break::PathPrefabMissing, Break::EmptyPathPrefab};
    for (const Break broken : cases) {
        PrefabArchetypeParts parts(scene.allocator);
        Array<GraphNodeTableEntry> table(scene.allocator);
        REQUIRE(scene.MakeParts(input, parts, table));
        REQUIRE(PushPath(parts.paths, {}, {}));
        REQUIRE(PushPath(parts.paths, {OuterInstance}, {OuterOffset}));
        const uint32 nodePaths[] = {0, 1};
        REQUIRE(parts.nodePaths.TryAppend(Span<const uint32>(nodePaths, 2)));
        AssetDiagnosticCode expected = AssetDiagnosticCode::None;
        switch (broken) {
        case Break::TableLength:
            REQUIRE(table.TryPopBack());
            break;
        case Break::NodePathsLength:
            REQUIRE(parts.nodePaths.TryPopBack());
            break;
        case Break::PathNumber:
            parts.nodePaths[1] = 2;
            break;
        case Break::FirstPathNotEmpty:
            REQUIRE(parts.paths[0].path.TryPushBack(OuterInstance));
            REQUIRE(parts.paths[0].transforms.TryPushBack(Transform{}));
            break;
        case Break::TransformsLength:
            parts.paths[1].transforms.Clear();
            break;
        case Break::PathTooLong:
            for (uint32 step = 0; step < MaxPrefabNestingDepth; ++step) {
                REQUIRE(parts.paths[1].path.TryPushBack(InnerInstance));
                REQUIRE(parts.paths[1].transforms.TryPushBack(Transform{}));
            }

            break;
        case Break::LaterPathEmpty:
            parts.paths[1].path.Clear();
            parts.paths[1].transforms.Clear();
            break;
        case Break::EmptyInstance:
            parts.paths[1].path[0] = Guid{};
            break;
        case Break::SamePathRows:
            REQUIRE(PushPath(parts.paths, {OuterInstance}, {InnerOffset}));
            break;
        case Break::SameAddress:
            parts.nodePaths[1] = 0;
            parts.nodeInfo[1].node = parts.nodeInfo[0].node;
            expected = AssetDiagnosticCode::PrefabDuplicateNodeGuid;
            break;
        case Break::PathPrefabMissing:
            parts.paths[1].prefab = AssetId{};
            break;
        case Break::EmptyPathPrefab:
            parts.paths[0].prefab = parts.paths[1].prefab;
            break;
        }

        AssetDiagnostic failure;
        auto made = FinishPrefabArchetype(scene.allocator, scene.types, Move(parts), table.View(),
                                          &failure);
        REQUIRE(!made);
        CHECK(made.Error() == ErrorCode::InvalidArgument);
        CHECK(failure.error == ErrorCode::InvalidArgument);
        CHECK(failure.code == expected);
        CHECK(failure.asset == AddressAsset);
    }

    // 경로 칸이 비면 평범한 원형(빈 경로 하나, 모두 0)이다.
    PrefabArchetypeParts plain(scene.allocator);
    Array<GraphNodeTableEntry> table(scene.allocator);
    REQUIRE(scene.MakeParts(input, plain, table));
    auto made =
        FinishPrefabArchetype(scene.allocator, scene.types, Move(plain), table.View(), nullptr);
    REQUIRE(made);
    CHECK(made.Value()->Paths().Size() == 1);
    CHECK(made.Value()->NodePaths().Size() == 2);
    CHECK(made.Value()->MaxNestingHeight() == 0);
}

// EncodePrefabNodes(15.16절): 호출자가 준 노드 순서·노드 정보 그대로 인코딩한다 —
// EncodePrefabBody의 노드 순서·노드 정보를 주면 같은 byte이고, 다른 순서·겹친 NodeGuid도
// 받는다(유일 검사 없음). Cooked 구성은 EditorOnly 값을 뺀 본문이다. NodeTable의
// 종류·SubobjectGuid가 노드 정보와 다르면 PrefabNodeTableMismatch, 길이 다름·Actor entityGuid가
// 기대 주소 Entity와 다름 InvalidArgument, Outer가 뒤에 옴 graph 오류, 집합 밖 강한
// 참조·SoftEntityId PrefabExternalReference, Required null InvalidArgument, 노드 수 한도
// PrefabNodeLimit이고 실패하면 결과를 비운다.
TEST(PrefabBody_EncodeNodesExplicitOrder) {
    AddressScene scene;
    ObjectRegistry& objects = scene.world->Objects();
    const ObjectAccessContext access = scene.world->Access();
    const ObjectHandle first = scene.Spawn<SaveActor>();
    const ObjectHandle second = scene.Spawn<SaveActor>();
    auto component = scene.world->AddComponent<SaveComponent>(second);
    REQUIRE(component);
    OneGuid guids{component.Value(), ComponentNode};
    const ObjectHandle roots[] = {first, second};
    PrefabBodyEncodeResult reference(scene.allocator);
    REQUIRE(EncodePrefabBody(scene.allocator, objects, scene.types, access, roots, guids.Guids(),
                             reference));

    // EncodePrefabBody의 노드 순서: entityGuid 순 root, 그 뒤 DepthFirst Inner.
    const bool firstEarlier = GuidLess(scene.EntityOf(first), scene.EntityOf(second));
    const ObjectHandle ordered[] = {firstEarlier ? first : second, firstEarlier ? second : first};
    Array<ObjectHandle> nodes(scene.allocator);
    for (const ObjectHandle root : ordered) {
        REQUIRE(nodes.TryPushBack(root));
        REQUIRE(objects.CollectInners(access, root, InnerOrder::DepthFirst, nodes));
    }

    REQUIRE(nodes.Size() == reference.nodeInfo.Size());
    const Array<Guid> entities = scene.EntitiesOf(nodes.View());
    PrefabBodyEncodeResult same(scene.allocator);
    REQUIRE(EncodePrefabNodes(scene.allocator, objects, scene.types, access,
                              ClassDefaultsConfiguration::Editor, nodes.View(),
                              reference.nodeInfo.View(), entities.View(), same, nullptr));
    REQUIRE(same.bytes.Size() == reference.bytes.Size());
    bool sameBytes = true;
    for (usize index = 0; index < same.bytes.Size(); ++index) {
        sameBytes = sameBytes && same.bytes[index] == reference.bytes[index];
    }

    CHECK(sameBytes);
    CHECK(same.description.objectCount == reference.description.objectCount);

    // 다른 순서(뒤 root 먼저)와 겹친 NodeGuid: 노드 정보를 그대로 담는다.
    Array<ObjectHandle> reversed(scene.allocator);
    for (usize root = 2; root > 0; --root) {
        REQUIRE(reversed.TryPushBack(ordered[root - 1]));
        REQUIRE(objects.CollectInners(access, ordered[root - 1], InnerOrder::DepthFirst, reversed));
    }

    Array<PrefabNodeInfo> info(scene.allocator);
    for (usize index = 0; index < reversed.Size(); ++index) {
        PrefabNodeInfo node;
        node.node = ArbitraryNode;
        REQUIRE(info.TryPushBack(node));
    }

    const Array<Guid> reversedEntities = scene.EntitiesOf(reversed.View());
    PrefabBodyEncodeResult other(scene.allocator);
    REQUIRE(EncodePrefabNodes(scene.allocator, objects, scene.types, access,
                              ClassDefaultsConfiguration::Editor, reversed.View(), info.View(),
                              reversedEntities.View(), other, nullptr));
    REQUIRE(other.nodeInfo.Size() == info.Size());
    for (const PrefabNodeInfo& node : other.nodeInfo) {
        CHECK(node.node == ArbitraryNode);
    }

    Array<GraphNodeTableEntry> table(scene.allocator);
    REQUIRE(
        ReadGraphNodeTable(scene.allocator, other.bytes.View(), MakePrefabGraphLimits(), table));
    REQUIRE(table.Size() == reversed.Size());
    CHECK(table[0].outer == 0);

    auto expectFailure = [&](Span<const ObjectHandle> set, Span<const PrefabNodeInfo> nodeInfo,
                             Span<const Guid> expected, ErrorCode error, AssetDiagnosticCode code) {
        PrefabBodyEncodeResult out(scene.allocator);
        AssetDiagnostic failure;
        auto made = EncodePrefabNodes(scene.allocator, objects, scene.types, access,
                                      ClassDefaultsConfiguration::Editor, set, nodeInfo, expected,
                                      out, &failure);
        REQUIRE(!made);
        CHECK(made.Error() == error);
        CHECK(failure.error == error);
        CHECK(failure.code == code);
        CHECK(out.bytes.IsEmpty());
        CHECK(out.nodeInfo.IsEmpty());
    };

    // 길이 다름(노드 정보·기대 Entity).
    expectFailure(nodes.View(), reference.nodeInfo.View().Left(1), entities.View(),
                  ErrorCode::InvalidArgument, AssetDiagnosticCode::None);
    expectFailure(nodes.View(), reference.nodeInfo.View(), entities.View().Left(1),
                  ErrorCode::InvalidArgument, AssetDiagnosticCode::None);

    // Actor entityGuid가 기대 주소 Entity와 다름(Actor가 아닌 자리는 보지 않는다).
    {
        Array<Guid> wrong(scene.allocator);
        REQUIRE(wrong.TryAppend(entities.View()));
        wrong[0] = ArbitraryNode;
        expectFailure(nodes.View(), reference.nodeInfo.View(), wrong.View(),
                      ErrorCode::InvalidArgument, AssetDiagnosticCode::None);
        Array<Guid> loose(scene.allocator);
        REQUIRE(loose.TryAppend(entities.View()));
        for (usize index = 0; index < nodes.Size(); ++index) {
            loose[index] = nodes[index] == component.Value() ? ArbitraryNode : loose[index];
        }

        PrefabBodyEncodeResult kept(scene.allocator);
        CHECK(EncodePrefabNodes(scene.allocator, objects, scene.types, access,
                                ClassDefaultsConfiguration::Editor, nodes.View(),
                                reference.nodeInfo.View(), loose.View(), kept, nullptr));
    }

    // Outer가 Inner보다 뒤에 오면 graph가 거부한다.
    {
        Array<ObjectHandle> inverted(scene.allocator);
        REQUIRE(inverted.TryPushBack(component.Value()));
        REQUIRE(inverted.TryPushBack(second));
        Array<PrefabNodeInfo> invertedInfo(scene.allocator);
        REQUIRE(invertedInfo.TryResize(2));
        const Array<Guid> invertedEntities = scene.EntitiesOf(inverted.View());
        PrefabBodyEncodeResult out(scene.allocator);
        auto made = EncodePrefabNodes(scene.allocator, objects, scene.types, access,
                                      ClassDefaultsConfiguration::Editor, inverted.View(),
                                      invertedInfo.View(), invertedEntities.View(), out, nullptr);
        REQUIRE(!made);
        CHECK(out.bytes.IsEmpty());
    }

    // 종류 다름: Object 노드를 선언 subobject라 한다.
    {
        Array<PrefabNodeInfo> wrong(scene.allocator);
        REQUIRE(wrong.TryAppend(reference.nodeInfo.View()));
        wrong[0].kind = PrefabNodeKind::ClassSubobject;
        expectFailure(nodes.View(), wrong.View(), entities.View(), ErrorCode::InvalidArgument,
                      AssetDiagnosticCode::PrefabNodeTableMismatch);
    }

    // 선언 subobject: 종류를 Object라 하거나 SubobjectGuid가 다르면 다르다.
    {
        const ObjectHandle owner = scene.Spawn<SubobjectActor>();
        const ObjectHandle ownerRoots[] = {owner};
        PrefabBodyEncodeResult ownerBody(scene.allocator);
        REQUIRE(EncodePrefabBody(scene.allocator, objects, scene.types, access, ownerRoots, {},
                                 ownerBody));
        Array<ObjectHandle> ownerNodes(scene.allocator);
        REQUIRE(ownerNodes.TryPushBack(owner));
        REQUIRE(objects.CollectInners(access, owner, InnerOrder::DepthFirst, ownerNodes));
        const Array<Guid> ownerEntities = scene.EntitiesOf(ownerNodes.View());
        usize declared = ownerBody.nodeInfo.Size();
        for (usize index = 0; index < ownerBody.nodeInfo.Size(); ++index) {
            if (ownerBody.nodeInfo[index].kind == PrefabNodeKind::ClassSubobject) {
                declared = index;
                break;
            }
        }

        REQUIRE(declared < ownerBody.nodeInfo.Size());
        Array<PrefabNodeInfo> asObject(scene.allocator);
        REQUIRE(asObject.TryAppend(ownerBody.nodeInfo.View()));
        asObject[declared].kind = PrefabNodeKind::Object;
        asObject[declared].subobject = Guid{};
        expectFailure(ownerNodes.View(), asObject.View(), ownerEntities.View(),
                      ErrorCode::InvalidArgument, AssetDiagnosticCode::PrefabNodeTableMismatch);
        Array<PrefabNodeInfo> otherSubobject(scene.allocator);
        REQUIRE(otherSubobject.TryAppend(ownerBody.nodeInfo.View()));
        otherSubobject[declared].subobject = ArbitraryNode;
        expectFailure(ownerNodes.View(), otherSubobject.View(), ownerEntities.View(),
                      ErrorCode::InvalidArgument, AssetDiagnosticCode::PrefabNodeTableMismatch);
        PrefabBodyEncodeResult ownerAgain(scene.allocator);
        CHECK(EncodePrefabNodes(scene.allocator, objects, scene.types, access,
                                ClassDefaultsConfiguration::Editor, ownerNodes.View(),
                                ownerBody.nodeInfo.View(), ownerEntities.View(), ownerAgain,
                                nullptr));
    }

    // Cooked 구성: EditorOnly 값이 빠져 Editor 본문보다 짧다(Record는 그 구성의 기본값 대비).
    {
        const ObjectHandle soft = scene.Spawn<PrefabSoftActor>();
        const auto assignSoft = [&](PrefabSoftActor& value) noexcept {
            return
#if ROCKS_WITH_EDITOR_DATA
                value.editorOnly.TryAssign(SoftTarget, "").IsOk() &&
#endif
                value.required.TryAssign(SoftTarget, "").IsOk();
        };
        REQUIRE(scene.world->With<PrefabSoftActor>(soft, assignSoft));
        Array<ObjectHandle> softNodes(scene.allocator);
        REQUIRE(softNodes.TryPushBack(soft));
        REQUIRE(objects.CollectInners(access, soft, InnerOrder::DepthFirst, softNodes));
        const Array<Guid> softEntities = scene.EntitiesOf(softNodes.View());
        Array<PrefabNodeInfo> softInfo(scene.allocator);
        REQUIRE(softInfo.TryResize(softNodes.Size()));
        PrefabBodyEncodeResult editor(scene.allocator);
        PrefabBodyEncodeResult cooked(scene.allocator);
        REQUIRE(EncodePrefabNodes(scene.allocator, objects, scene.types, access,
                                  ClassDefaultsConfiguration::Editor, softNodes.View(),
                                  softInfo.View(), softEntities.View(), editor, nullptr));
        REQUIRE(EncodePrefabNodes(scene.allocator, objects, scene.types, access,
                                  ClassDefaultsConfiguration::Cooked, softNodes.View(),
                                  softInfo.View(), softEntities.View(), cooked, nullptr));
#if ROCKS_WITH_EDITOR_DATA
        CHECK(cooked.bytes.Size() < editor.bytes.Size());
#else
        CHECK(cooked.bytes.Size() == editor.bytes.Size());
#endif
    }

    // 집합 밖 강한 참조와 SoftEntityId.
    const ObjectHandle outside = scene.Spawn<SaveActor>();
    auto outsideComponent = scene.world->AddComponent<SaveComponent>(outside);
    REQUIRE(outsideComponent);
    REQUIRE(scene.world->With<SaveComponent>(component.Value(), [&](SaveComponent& value) noexcept {
        return objects.SetReference(access, component.Value(), value.sibling,
                                    outsideComponent.Value());
    }));
    expectFailure(nodes.View(), reference.nodeInfo.View(), entities.View(),
                  ErrorCode::InvalidArgument, AssetDiagnosticCode::PrefabExternalReference);
    REQUIRE(scene.world->With<SaveComponent>(component.Value(), [&](SaveComponent& value) noexcept {
        return objects.SetReference(access, component.Value(), value.sibling, ObjectHandle{});
    }));
    const Guid outsideEntity = scene.EntityOf(outside);
    REQUIRE(scene.world->With<SaveActor>(
        first, [&](SaveActor& value) noexcept { value.target.entity = outsideEntity; }));
    expectFailure(nodes.View(), reference.nodeInfo.View(), entities.View(),
                  ErrorCode::InvalidArgument, AssetDiagnosticCode::PrefabExternalReference);
    REQUIRE(scene.world->With<SaveActor>(
        first, [&](SaveActor& value) noexcept { value.target.entity = Guid{}; }));

    // Required null(NeedyComponent::needed가 비었다).
    {
        const ObjectHandle needy = scene.Spawn<NeedyActor>();
        Array<ObjectHandle> needyNodes(scene.allocator);
        REQUIRE(needyNodes.TryPushBack(needy));
        REQUIRE(objects.CollectInners(access, needy, InnerOrder::DepthFirst, needyNodes));
        Array<PrefabNodeInfo> needyInfo(scene.allocator);
        REQUIRE(needyInfo.TryResize(needyNodes.Size()));
        const Array<Guid> needyEntities = scene.EntitiesOf(needyNodes.View());
        expectFailure(needyNodes.View(), needyInfo.View(), needyEntities.View(),
                      ErrorCode::InvalidArgument, AssetDiagnosticCode::None);
    }

    // 노드 수 한도(인코딩 전에 끝난다).
    {
        Array<ObjectHandle> many(scene.allocator);
        Array<PrefabNodeInfo> manyInfo(scene.allocator);
        Array<Guid> manyEntities(scene.allocator);
        for (uint32 index = 0; index <= MaxPrefabNodes; ++index) {
            REQUIRE(many.TryPushBack(first));
        }

        REQUIRE(manyInfo.TryResize(many.Size()));
        REQUIRE(manyEntities.TryResize(many.Size()));
        expectFailure(many.View(), manyInfo.View(), manyEntities.View(),
                      ErrorCode::CapacityExceeded, AssetDiagnosticCode::PrefabNodeLimit);
    }
}

// 층 묶음 plan(15.16절): 원형 노드 주소는 경로 첫 원소가 추가 중첩 층 attach면 그 층에서(첫 원소를
// 뗀 주소), 아니면 주 층에서 푼다(층이 없는 경로 머리·주 층에 없는 노드는 MissingNode). 실효 노드
// 번호는 층 시작 번호를 더한 값이고 삭제 표지는 묶음 전체 byte다. NestedInstance 추가 노드는 그
// 층에 묶이고 객체가 아니다. 실효 루트는 층 순서대로 층 원형 루트(삭제 뺌) 다음 추가 루트이고
// 루트 Entity는 주 층이면 NodeEntity, 추가 중첩 층이면 DerivePrefabEntityId(G, NodeEntity)다.
TEST(PrefabOverridePlan_LayeredAddresses) {
    using namespace prefab_override_apply;
    AddressScene scene;
    const ObjectHandle first = scene.Spawn<SaveActor>();
    const ObjectHandle second = scene.Spawn<SaveActor>();
    const ObjectHandle inner = scene.Spawn<SaveActor>();
    const ObjectHandle mainRoots[] = {first, second};
    const ObjectHandle innerRoots[] = {inner};
    const SharedPtr<const PrefabArchetype> main = scene.Resolve(mainRoots);
    const SharedPtr<const PrefabArchetype> nested = scene.Resolve(innerRoots);
    REQUIRE(main.Get() != nullptr && nested.Get() != nullptr);
    const Guid firstGuid = scene.EntityOf(first);
    const Guid innerGuid = scene.EntityOf(inner);
    const OverridePlanLayer layers[] = {{main.Get(), Guid{}}, {nested.Get(), AddedInstance}};

    auto makeSet = [&](PrefabOverrideSet& set, bool remove) {
        AddArchetypeAddress(set, {}, firstGuid);
        AddArchetypeAddress(set, {AddedInstance}, innerGuid);
        AddArchetypeAddress(set, {StrayInstance}, innerGuid);
        AddArchetypeAddress(set, {}, innerGuid);
        AddAddedNode(set, PrefabAddedNodeKind::NestedInstance, AddedInstance);
        AddAddedNode(set, PrefabAddedNodeKind::Object, AddedActorNode,
                     GeneratedType<SaveActor>::Id());
        if (remove) {
            CHECK(set.removed.TryPushBack(2u));
        }
    };

    {
        PrefabOverrideSet set(scene.allocator);
        makeSet(set, true);
        OverridePlan plan(scene.allocator);
        AssetDiagnosticCode rejection = AssetDiagnosticCode::None;
        REQUIRE(BuildOverridePlan(Span<const OverridePlanLayer>(layers, 2), scene.types, set, false,
                                  plan, rejection));
        CHECK(rejection == AssetDiagnosticCode::None);
        REQUIRE(plan.layerStarts.Size() == 2);
        CHECK(plan.layerStarts[0] == 0);
        CHECK(plan.layerStarts[1] == main->NodeCount());
        CHECK(plan.archetypeCount == main->NodeCount() + nested->NodeCount());
        CHECK(plan.LayerCount(0) == main->NodeCount());
        CHECK(plan.LayerCount(1) == nested->NodeCount());
        REQUIRE(plan.nodes.Size() == 4);
        CHECK(plan.nodes[0] == main->FindNode(firstGuid).Value());
        CHECK(plan.nodes[1] == main->NodeCount() + nested->FindNode(innerGuid).Value());
        CHECK(plan.nodes[2] == MissingNode);
        CHECK(plan.nodes[3] == MissingNode);
        REQUIRE(plan.skip.Size() == plan.archetypeCount);
        for (uint32 node = 0; node < plan.archetypeCount; ++node) {
            CHECK(plan.skip[node] == (node == plan.nodes[1] ? 1 : 0));
        }

        REQUIRE(plan.added.Size() == 2);
        CHECK(plan.added[0].layer == 1);
        CHECK(!plan.added[0].known);
        CHECK(plan.added[1].layer == MissingNode);
        CHECK(plan.added[1].known && plan.added[1].actor);
        // 주 층 루트 둘(삭제한 중첩 루트 뺌) 다음 추가 루트다.
        REQUIRE(plan.roots.Size() == 3);
        CHECK(plan.roots[0] == main->Roots()[0]);
        CHECK(plan.roots[1] == main->Roots()[1]);
        CHECK(plan.rootGuids[0] == main->NodeEntity(main->Roots()[0]));
        CHECK(plan.roots[2] == plan.archetypeCount + 1);
        CHECK(plan.rootGuids[2] == AddedActorNode);
    }

    {
        PrefabOverrideSet set(scene.allocator);
        makeSet(set, false);
        OverridePlan plan(scene.allocator);
        AssetDiagnosticCode rejection = AssetDiagnosticCode::None;
        REQUIRE(BuildOverridePlan(Span<const OverridePlanLayer>(layers, 2), scene.types, set, false,
                                  plan, rejection));
        CHECK(plan.skip.IsEmpty());
        REQUIRE(plan.roots.Size() == 4);
        CHECK(plan.roots[2] == main->NodeCount() + nested->Roots()[0]);
        CHECK(plan.rootGuids[2] == DerivePrefabEntityId(AddedInstance, innerGuid));
        CHECK(plan.roots[3] == plan.archetypeCount + 1);
    }

    // 주 층 노드를 지우면 주 층 루트 하나·중첩 루트·추가 루트가 남는다.
    {
        PrefabOverrideSet set(scene.allocator);
        makeSet(set, false);
        CHECK(set.removed.TryPushBack(1u));
        OverridePlan plan(scene.allocator);
        AssetDiagnosticCode rejection = AssetDiagnosticCode::None;
        REQUIRE(BuildOverridePlan(Span<const OverridePlanLayer>(layers, 2), scene.types, set, false,
                                  plan, rejection));
        REQUIRE(plan.skip.Size() == plan.archetypeCount);
        CHECK(plan.skip[plan.nodes[0]] == 1);
        REQUIRE(plan.roots.Size() == 3);
        CHECK(plan.roots[0] != plan.nodes[0]);
        CHECK(plan.roots[1] == main->NodeCount() + nested->Roots()[0]);
        CHECK(plan.rootGuids[1] == DerivePrefabEntityId(AddedInstance, innerGuid));
    }

    // 추가 중첩 층의 선언 subobject 삭제는 주 층과 같이 거부한다(층 안 노드 정보로 판정).
    {
        const ObjectHandle owner = scene.Spawn<SubobjectActor>();
        const ObjectHandle ownerRoots[] = {owner};
        const SharedPtr<const PrefabArchetype> holder = scene.Resolve(ownerRoots);
        REQUIRE(holder.Get() != nullptr);
        Guid declared{};
        for (const PrefabNodeInfo& node : holder->NodeInfo()) {
            declared = node.kind == PrefabNodeKind::ClassSubobject ? node.node : declared;
        }

        REQUIRE(!(declared == Guid{}));
        const OverridePlanLayer withHolder[] = {{main.Get(), Guid{}},
                                                {holder.Get(), AddedInstance}};
        PrefabOverrideSet set(scene.allocator);
        AddArchetypeAddress(set, {AddedInstance}, declared);
        AddAddedNode(set, PrefabAddedNodeKind::NestedInstance, AddedInstance);
        CHECK(set.removed.TryPushBack(1u));
        OverridePlan plan(scene.allocator);
        AssetDiagnosticCode rejection = AssetDiagnosticCode::None;
        auto built = BuildOverridePlan(withHolder, scene.types, set, false, plan, rejection);
        REQUIRE(!built);
        CHECK(built.Error() == ErrorCode::InvalidArgument);
        CHECK(rejection == AssetDiagnosticCode::PrefabRemoveNotAllowed);
    }

    // 한 원형 판은 층 하나로 감싼 것과 같다(추가 중첩 인스턴스는 층이 없어 Unsupported).
    {
        PrefabOverrideSet set(scene.allocator);
        AddArchetypeAddress(set, {}, firstGuid);
        OverridePlan plan(scene.allocator);
        AssetDiagnosticCode rejection = AssetDiagnosticCode::None;
        REQUIRE(BuildOverridePlan(*main, scene.types, set, false, plan, rejection));
        REQUIRE(plan.layerStarts.Size() == 1);
        CHECK(plan.archetypeCount == main->NodeCount());
        CHECK(plan.nodes[0] == main->FindNode(firstGuid).Value());
        AddAddedNode(set, PrefabAddedNodeKind::NestedInstance, AddedInstance);
        auto unsupported = BuildOverridePlan(*main, scene.types, set, false, plan, rejection);
        REQUIRE(!unsupported);
        CHECK(unsupported.Error() == ErrorCode::Unsupported);
        CHECK(rejection == AssetDiagnosticCode::PrefabOverridePathInvalid);
    }
}

// 층 묶음 plan의 거부(15.16·15.17절): 층 계약 위반(층 없음·주 층 attach·층 원형 null·attach 빔·
// attach가 NestedInstance 추가 노드가 아님·같은 attach 둘)은 InvalidArgument(rejection 없음)다.
// 추가 노드 NodeGuid가 주 층 빈 경로 NodeGuid나 주 층 경로 머리와 같으면 InvalidArgument·
// PrefabDuplicateNodeGuid다(주소가 어느 층인지 갈리지 않는다).
TEST(PrefabOverridePlan_LayerContractAndAmbiguity) {
    using namespace prefab_override_apply;
    AddressScene scene;
    const ObjectHandle first = scene.Spawn<SaveActor>();
    const ObjectHandle second = scene.Spawn<SaveActor>();
    const ObjectHandle inner = scene.Spawn<SaveActor>();
    const ObjectHandle mainRoots[] = {first, second};
    const ObjectHandle innerRoots[] = {inner};
    const SharedPtr<const PrefabArchetype> main = scene.Resolve(mainRoots);
    const SharedPtr<const PrefabArchetype> nested = scene.Resolve(innerRoots);
    REQUIRE(main.Get() != nullptr && nested.Get() != nullptr);
    const Guid firstGuid = scene.EntityOf(first);
    const Guid secondGuid = scene.EntityOf(second);

    auto expect = [&](Span<const OverridePlanLayer> layers, const PrefabOverrideSet& set,
                      AssetDiagnosticCode code) {
        OverridePlan plan(scene.allocator);
        AssetDiagnosticCode rejection = AssetDiagnosticCode::None;
        auto built = BuildOverridePlan(layers, scene.types, set, false, plan, rejection);
        REQUIRE(!built);
        CHECK(built.Error() == ErrorCode::InvalidArgument);
        CHECK(rejection == code);
    };

    PrefabOverrideSet set(scene.allocator);
    AddArchetypeAddress(set, {}, firstGuid);
    AddAddedNode(set, PrefabAddedNodeKind::NestedInstance, AddedInstance);
    {
        const OverridePlanLayer attachedMain[] = {{main.Get(), AddedInstance}};
        const OverridePlanLayer nullMain[] = {{nullptr, Guid{}}};
        const OverridePlanLayer nullLayer[] = {{main.Get(), Guid{}}, {nullptr, AddedInstance}};
        const OverridePlanLayer emptyAttach[] = {{main.Get(), Guid{}}, {nested.Get(), Guid{}}};
        const OverridePlanLayer strayAttach[] = {{main.Get(), Guid{}},
                                                 {nested.Get(), StrayInstance}};
        const OverridePlanLayer twice[] = {
            {main.Get(), Guid{}}, {nested.Get(), AddedInstance}, {nested.Get(), AddedInstance}};
        expect(Span<const OverridePlanLayer>(), set, AssetDiagnosticCode::None);
        expect(attachedMain, set, AssetDiagnosticCode::None);
        expect(nullMain, set, AssetDiagnosticCode::None);
        expect(nullLayer, set, AssetDiagnosticCode::None);
        expect(emptyAttach, set, AssetDiagnosticCode::None);
        expect(strayAttach, set, AssetDiagnosticCode::None);
        expect(twice, set, AssetDiagnosticCode::None);

        // 층을 둘 이상 넘겼는데 층 없는 NestedInstance가 있으면 계약 위반이다(spawn의 Unsupported가
        // 아니다).
        PrefabOverrideSet unlayered(scene.allocator);
        AddArchetypeAddress(unlayered, {}, firstGuid);
        AddAddedNode(unlayered, PrefabAddedNodeKind::NestedInstance, AddedInstance);
        AddAddedNode(unlayered, PrefabAddedNodeKind::NestedInstance, StrayInstance);
        const OverridePlanLayer partial[] = {{main.Get(), Guid{}}, {nested.Get(), AddedInstance}};
        expect(partial, unlayered, AssetDiagnosticCode::None);
    }

    // 추가 노드 NodeGuid = 주 층 빈 경로 NodeGuid(추가 Actor·추가 중첩 인스턴스 모두).
    {
        const OverridePlanLayer layers[] = {{main.Get(), Guid{}}, {nested.Get(), secondGuid}};
        PrefabOverrideSet clash(scene.allocator);
        AddArchetypeAddress(clash, {}, firstGuid);
        AddAddedNode(clash, PrefabAddedNodeKind::NestedInstance, secondGuid);
        expect(layers, clash, AssetDiagnosticCode::PrefabDuplicateNodeGuid);
        PrefabOverrideSet actorClash(scene.allocator);
        AddArchetypeAddress(actorClash, {}, firstGuid);
        AddAddedNode(actorClash, PrefabAddedNodeKind::Object, secondGuid,
                     GeneratedType<SaveActor>::Id());
        // 추가 최상위 Actor가 원형 루트 NodeGuid면 겹침이 아니라 흡수 후보다(16.28.7절 — Apply로
        // 원형에 들어간 노드). 타입·Outer 대조는 적용이 한다.
        const OverridePlanLayer only[] = {{main.Get(), Guid{}}};
        {
            OverridePlan plan(scene.allocator);
            AssetDiagnosticCode rejection = AssetDiagnosticCode::None;
            REQUIRE(BuildOverridePlan(only, scene.types, actorClash, false, plan, rejection));
            REQUIRE(plan.added.Size() == 1);
            CHECK(plan.added[0].absorb == main->FindNode(secondGuid).Value());
            CHECK(plan.roots.Size() == main->Roots().Size());
        }
        PrefabOverrideSet subobjectClash(scene.allocator);
        AddArchetypeAddress(subobjectClash, {}, firstGuid);
        AddAddedNode(subobjectClash, PrefabAddedNodeKind::Object, AddedActorNode,
                     GeneratedType<SubobjectActor>::Id());
        AddAddedNode(subobjectClash, PrefabAddedNodeKind::DeclaredSubobject, secondGuid, Guid{}, 2,
                     ArbitraryNode);
        expect(only, subobjectClash, AssetDiagnosticCode::PrefabDuplicateNodeGuid);
    }

    // 추가 노드 NodeGuid = 주 층 경로 머리(주 층이 중첩을 펼친 원형).
    {
        PrefabArchetypeInput input(scene.allocator);
        REQUIRE(scene.MakeInput(mainRoots, {}, input));
        PrefabArchetypeParts parts(scene.allocator);
        Array<GraphNodeTableEntry> table(scene.allocator);
        REQUIRE(scene.MakeParts(input, parts, table));
        REQUIRE(PushPath(parts.paths, {}, {}));
        REQUIRE(PushPath(parts.paths, {OuterInstance}, {OuterOffset}));
        const uint32 nodePaths[] = {0, 1};
        REQUIRE(parts.nodePaths.TryAppend(Span<const uint32>(nodePaths, 2)));
        const Guid nestedNode = parts.nodeInfo[1].node;
        auto expanded =
            FinishPrefabArchetype(scene.allocator, scene.types, Move(parts), table.View(), nullptr);
        REQUIRE(expanded);
        const OverridePlanLayer layers[] = {{expanded.Value().Get(), Guid{}},
                                            {nested.Get(), OuterInstance}};
        PrefabOverrideSet head(scene.allocator);
        AddArchetypeAddress(head, {}, firstGuid);
        AddAddedNode(head, PrefabAddedNodeKind::NestedInstance, OuterInstance);
        expect(layers, head, AssetDiagnosticCode::PrefabDuplicateNodeGuid);

        // 겹치지 않으면 주 층 경로 주소는 주 층에서 풀린다.
        const OverridePlanLayer apart[] = {{expanded.Value().Get(), Guid{}},
                                           {nested.Get(), AddedInstance}};
        PrefabOverrideSet fine(scene.allocator);
        AddArchetypeAddress(fine, {OuterInstance}, nestedNode);
        AddAddedNode(fine, PrefabAddedNodeKind::NestedInstance, AddedInstance);
        OverridePlan plan(scene.allocator);
        AssetDiagnosticCode rejection = AssetDiagnosticCode::None;
        REQUIRE(BuildOverridePlan(apart, scene.types, fine, false, plan, rejection));
        CHECK(plan.nodes[0] ==
              expanded.Value()
                  ->FindNode(MakeAddress(scene.allocator, {OuterInstance}, nestedNode))
                  .Value());
    }
}

namespace {

// 두 Actor를 그래프 둘([0, 1)·[1, 2))로 나눈 부품이다(firstInput·secondInput은 Actor 하나씩의
// 입력 — table의 record가 그 본문을 가리킨다). 판정은 MakeParts처럼 그래프마다 한다.
bool MakeSplitParts(AddressScene& scene, const PrefabArchetypeInput& firstInput,
                    const PrefabArchetypeInput& secondInput, PrefabArchetypeParts& parts,
                    Array<GraphNodeTableEntry>& table) noexcept {
    Array<GraphNodeTableEntry> second(scene.allocator);
    PrefabArchetypeParts other(scene.allocator);
    if (!scene.MakeParts(secondInput, other, second) ||
        !scene.MakeParts(firstInput, parts, table) ||
        !parts.nodeInfo.TryAppend(other.nodeInfo.View()) || !table.TryAppend(second.View())) {
        return false;
    }

    other.graphs[0].firstNode = parts.graphs[0].nodeCount;
    return parts.graphs.TryPushBack(Move(other.graphs[0])).IsOk();
}

} // namespace

// 노드(정보·NodeTable·경로)가 같아도 그래프 구간이 다르면 다른 모양이다(Docs/Design/Prefab/
// 30-Pf8cPartialGraphs.ko.md 16.38.1절 E8 — 제자리 갱신을 하지 않는다). 같은 구간이면 같은
// 모양이고, ReadPrefabArchetypeNodes는 그래프마다 읽은 표를 원형 번호로 잇는다.
TEST(PrefabArchetypeShape_GraphPartition) {
    AddressScene scene;
    const ObjectHandle first = scene.Spawn<SaveActor>();
    const ObjectHandle second = scene.Spawn<SaveActor>();
    const ObjectHandle both[] = {first, second};
    const ObjectHandle firstOnly[] = {first};
    const ObjectHandle secondOnly[] = {second};
    PrefabArchetypeInput whole(scene.allocator);
    PrefabArchetypeInput firstInput(scene.allocator);
    PrefabArchetypeInput secondInput(scene.allocator);
    REQUIRE(scene.MakeInput(both, {}, whole));
    REQUIRE(scene.MakeInput(firstOnly, {}, firstInput));
    REQUIRE(scene.MakeInput(secondOnly, {}, secondInput));

    PrefabArchetypeParts one(scene.allocator);
    Array<GraphNodeTableEntry> oneTable(scene.allocator);
    REQUIRE(scene.MakeParts(whole, one, oneTable));
    auto single =
        FinishPrefabArchetype(scene.allocator, scene.types, Move(one), oneTable.View(), nullptr);
    REQUIRE(single);
    REQUIRE(single.Value()->Graphs().Size() == 1);

    SharedPtr<const PrefabArchetype> split[2];
    for (SharedPtr<const PrefabArchetype>& made : split) {
        PrefabArchetypeParts parts(scene.allocator);
        Array<GraphNodeTableEntry> table(scene.allocator);
        REQUIRE(MakeSplitParts(scene, firstInput, secondInput, parts, table));
        auto finished =
            FinishPrefabArchetype(scene.allocator, scene.types, Move(parts), table.View(), nullptr);
        REQUIRE(finished);
        made = Move(finished.Value());
    }

    const PrefabArchetype& two = *split[0];
    REQUIRE(two.Graphs().Size() == 2);
    CHECK(two.Graphs()[0].firstNode == 0);
    CHECK(two.Graphs()[1].firstNode == 1);
    CHECK(two.NodeCount() == single.Value()->NodeCount());
    Array<GraphNodeTableEntry> read(scene.allocator);
    REQUIRE(ReadPrefabArchetypeNodes(scene.allocator, two, read));
    REQUIRE(read.Size() == 2);
    CHECK(read[0].outer == 0 && read[1].outer == 0);
    CHECK(read[1].record.Data() >= two.Graphs()[1].body.Data());

    auto differs = SamePrefabArchetypeShape(scene.allocator, *single.Value(), two);
    REQUIRE(differs);
    CHECK(!differs.Value());
    auto same = SamePrefabArchetypeShape(scene.allocator, two, *split[1]);
    REQUIRE(same);
    CHECK(same.Value());
}

// FinishPrefabArchetype의 그래프 목록 계약(16.38.1절 E1): 구간이 이어지지 않음, 노드 0개 그래프,
// 노드가 있는데 그래프 없음, 그래프 노드 합 다름, 빈 본문, importTypes를 미리 채움, import가 노드
// 수 밖·자기 그래프는 InvalidArgument다. 다른 그래프 노드 import와 PrefabGraphImportNone은 받고
// importTypes(노드 타입, None은 빈 TypeId)를 채운다.
TEST(PrefabArchetype_FinishRejectsBadGraphs) {
    AddressScene scene;
    const ObjectHandle firstOnly[] = {scene.Spawn<SaveActor>()};
    const ObjectHandle secondOnly[] = {scene.Spawn<SaveActor>()};
    PrefabArchetypeInput firstInput(scene.allocator);
    PrefabArchetypeInput secondInput(scene.allocator);
    REQUIRE(scene.MakeInput(firstOnly, {}, firstInput));
    REQUIRE(scene.MakeInput(secondOnly, {}, secondInput));

    enum class Break : uint8 {
        Gap,
        EmptyGraph,
        NoGraphs,
        CountSum,
        EmptyBody,
        TypesGiven,
        Range,
        Own
    };
    const Break cases[] = {Break::Gap,       Break::EmptyGraph, Break::NoGraphs, Break::CountSum,
                           Break::EmptyBody, Break::TypesGiven, Break::Range,    Break::Own};
    for (const Break broken : cases) {
        PrefabArchetypeParts parts(scene.allocator);
        Array<GraphNodeTableEntry> table(scene.allocator);
        REQUIRE(MakeSplitParts(scene, firstInput, secondInput, parts, table));
        PrefabArchetypeGraph& later = parts.graphs[1];
        switch (broken) {
        case Break::Gap:
            later.firstNode = 2;
            break;
        case Break::EmptyGraph:
            later.nodeCount = 0;
            break;
        case Break::NoGraphs:
            parts.graphs.Clear();
            break;
        case Break::CountSum:
            later.nodeCount = 2;
            break;
        case Break::EmptyBody:
            later.body.Clear();
            break;
        case Break::TypesGiven:
            REQUIRE(later.imports.TryPushBack(0));
            REQUIRE(later.importTypes.TryPushBack(GeneratedType<SaveActor>::Id()));
            break;
        case Break::Range:
            REQUIRE(later.imports.TryPushBack(2));
            break;
        case Break::Own:
            REQUIRE(later.imports.TryPushBack(1));
            break;
        }

        AssetDiagnostic failure;
        auto made = FinishPrefabArchetype(scene.allocator, scene.types, Move(parts), table.View(),
                                          &failure);
        REQUIRE(!made);
        CHECK(made.Error() == ErrorCode::InvalidArgument);
    }

    PrefabArchetypeParts parts(scene.allocator);
    Array<GraphNodeTableEntry> table(scene.allocator);
    REQUIRE(MakeSplitParts(scene, firstInput, secondInput, parts, table));
    REQUIRE(parts.graphs[1].imports.TryPushBack(0));
    REQUIRE(parts.graphs[1].imports.TryPushBack(PrefabGraphImportNone));
    auto made =
        FinishPrefabArchetype(scene.allocator, scene.types, Move(parts), table.View(), nullptr);
    REQUIRE(made);
    const PrefabArchetypeGraph& later = made.Value()->Graphs()[1];
    REQUIRE(later.importTypes.Size() == 2);
    CHECK(later.importTypes[0] == GeneratedType<SaveActor>::Id());
    CHECK(later.importTypes[1] == TypeId{});

    // 본문 노드 수와 구간 nodeCount가 다르면 표를 만들 때 CorruptData다(out은 그대로).
    PrefabArchetypeGraph mismatched(scene.allocator);
    REQUIRE(mismatched.body.TryAppend(firstInput.body.View()));
    mismatched.nodeCount = 2;
    Array<GraphNodeTableEntry> appended(scene.allocator);
    auto counted = AppendPrefabGraphNodeTable(scene.allocator, mismatched, appended);
    REQUIRE(!counted);
    CHECK(counted.Error() == ErrorCode::CorruptData);
    CHECK(appended.IsEmpty());
    mismatched.nodeCount = 1;
    CHECK(AppendPrefabGraphNodeTable(scene.allocator, mismatched, appended));
    CHECK(appended.Size() == 1);
}

// 여러 그래프 인코딩의 weak import(Docs/Design/Prefab/30-Pf8cPartialGraphs.ko.md 16.38.1절 E4):
// 저장 전에 회수된 weak 대상은 PrefabGraphImportNone import이고, 살아 있는 원형 밖 weak 대상은
// 그래프 하나일 때 hook이 거부하는 것과 같게 InvalidArgument·PrefabExternalReference다(결과는
// 빈다). 같은 원형 다른 그래프 노드를 가리키는 weak는 그 노드 번호 import다.
TEST(PrefabBody_GraphWeakImports) {
    AddressScene scene;
    ObjectRegistry& objects = scene.world->Objects();
    const ObjectAccessContext access = scene.world->Access();
    const ObjectHandle link = scene.Spawn<PrefabLinkActor>();
    const ObjectHandle saved = scene.Spawn<SaveActor>();
    const ObjectHandle outside = scene.Spawn<SaveActor>();
    const ObjectHandle nodes[] = {link, saved};
    const Array<Guid> entities = scene.EntitiesOf(nodes);
    Array<PrefabNodeInfo> info(scene.allocator);
    for (const Guid& entity : entities) {
        PrefabNodeInfo node;
        node.node = entity;
        REQUIRE(info.TryPushBack(node));
    }

    const uint32 starts[] = {0, 1};
    auto pointAt = [&](ObjectHandle target) noexcept {
        REQUIRE(scene.world->With<PrefabLinkActor>(link, [&](PrefabLinkActor& value) noexcept {
            value.weak = WeakObjectRef<Object>(target);
        }));
    };
    auto encode = [&](Array<PrefabArchetypeGraph>& graphs, AssetDiagnostic& failure) noexcept {
        return EncodePrefabGraphs(scene.allocator, objects, scene.types, access,
                                  ClassDefaultsConfiguration::Editor, nodes, info.View(),
                                  entities.View(), starts, graphs, &failure);
    };

    // 다른 그래프 노드: 원형 노드 번호 import.
    pointAt(saved);
    Array<PrefabArchetypeGraph> peer(scene.allocator);
    AssetDiagnostic failure;
    REQUIRE(encode(peer, failure));
    REQUIRE(peer.Size() == 2);
    REQUIRE(peer[0].imports.Size() == 1);
    CHECK(peer[0].imports[0] == 1);
    CHECK(peer[1].imports.IsEmpty());

    // 살아 있는 원형 밖 대상: 거부.
    pointAt(outside);
    Array<PrefabArchetypeGraph> live(scene.allocator);
    auto rejected = encode(live, failure);
    REQUIRE(!rejected);
    CHECK(rejected.Error() == ErrorCode::InvalidArgument);
    CHECK(failure.code == AssetDiagnosticCode::PrefabExternalReference);
    CHECK(live.IsEmpty());

    // 저장 전에 회수된 대상: 없음 표지.
    REQUIRE(scene.world->DestroyActor(outside));
    REQUIRE(scene.world->Settle());
    Array<PrefabArchetypeGraph> dead(scene.allocator);
    REQUIRE(encode(dead, failure));
    REQUIRE(dead.Size() == 2);
    REQUIRE(dead[0].imports.Size() == 1);
    CHECK(dead[0].imports[0] == PrefabGraphImportNone);
}

} // namespace prefab_archetype_address_tests_file
