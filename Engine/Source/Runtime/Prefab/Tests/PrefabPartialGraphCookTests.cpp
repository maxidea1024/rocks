#include "PrefabExpandTestScene.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Base/Compiler.h>
#include <Prefab/PrefabAsset.generated.h>
#include <Prefab/PrefabCookFlatten.h>
#include <WorldTestFixtures/EditorOnlyFixture.generated.h>

// 4096 노드를 넘는 원형의 쿠킹 형식
// 시험이다(Docs/Design/Prefab/30-Pf8cPartialGraphs.ko.md 16.38.3절 PF8c3): 쿠킹 평탄화가 편집기
// 그래프 구간대로 Cooked 부분 그래프를 만들고(EditorOnly 노드만큼 줄고 빈 그래프는 없앤다), 쿠킹
// 칸(본문 이음·그래프 목록·표 합집합)을 게임 해석이 같은 원형으로 되돌리며, 잘못된 그래프 목록은
// 손상이다.
using namespace rocks;
using world_fixture::EditorMarkerActor;
using world_fixture::PrefabLinkActor;
using world_fixture::SaveActor;

namespace prefab_partial_graph_cook_tests_file {

using namespace rocks::prefab_expand_test_support;

namespace {

#if ROCKS_WITH_EDITOR_DATA

// 장면 크기다: 바깥 본문(link + SaveActor)과 첫 중첩의 합이 4096을 넘어 본문·첫 중첩·둘째 중첩이
// 각각 그래프가 된다.
constexpr uint32 CookInnerNodes = 3000;
constexpr uint32 CookBodyNodes = 1100;
constexpr usize CookGraphs = 3;
// 안쪽 SaveActor 점수의 시작 값이다(바깥 본문 SaveActor는 1부터).
constexpr int32 CookInnerScore = 20000;
// EditorOnly Actor만 담은 둘째 중첩 prefab이다.
constexpr AssetId MarkerAsset{Guid{0x504558504d4b0000ull, 8}};
// 쿠킹 키 표지다.
constexpr uint8 CookKeyTag = 0x43;
// 쿠킹 게임 World 문맥이다(장면 World 문맥 context * 2·context * 2 + 1과 겹치지 않는다).
constexpr uint64 CookGameContext = 0x47414d45ull;
constexpr Guid CookSpawnInstance{0x434f4f4b53000000ull, 1};

// 쿠킹 장면이다: Outer = 본문 link(PrefabLinkActor) + SaveActor CookBodyNodes − 1개 + 중첩 N1(Inner
// — SaveActor CookInnerNodes개) + N2(marker면 EditorMarkerActor CookInnerNodes개, 아니면 Inner).
// 본문 link.strong → [N1] beta(첫 SaveActor), link.weak → [N2] 첫 노드 행이다.
struct CookScene {
    explicit CookScene(uint64 context) noexcept : scene(context) {
    }

    bool Build(bool marker) noexcept {
        if (!scene.Ready()) {
            return false;
        }

        Array<ObjectHandle> innerRoots(scene.allocator);
        for (uint32 index = 0; index < CookInnerNodes; ++index) {
            const ObjectHandle saved = scene.Scored(CookInnerScore + static_cast<int32>(index));
            if (!innerRoots.TryPushBack(saved)) {
                return false;
            }
        }

        beta = scene.NodeOf(innerRoots[0]);
        Array<ObjectHandle> markerRoots(scene.allocator);
        if (marker) {
            for (uint32 index = 0; index < CookInnerNodes; ++index) {
                const ObjectHandle actor = scene.Author<EditorMarkerActor>();
                if (actor.IsNull() || !markerRoots.TryPushBack(actor)) {
                    return false;
                }
            }

            secondTarget = scene.NodeOf(markerRoots[0]);
        } else {
            secondTarget = beta;
        }

        const ObjectHandle linkActor = scene.Author<PrefabLinkActor>();
        Array<ObjectHandle> bodyRoots(scene.allocator);
        if (!bodyRoots.TryPushBack(linkActor)) {
            return false;
        }

        for (uint32 index = 1; index < CookBodyNodes; ++index) {
            if (!bodyRoots.TryPushBack(scene.Scored(static_cast<int32>(index)))) {
                return false;
            }
        }

        link = scene.NodeOf(linkActor);
        auto outerInput = scene.PlainInput(bodyRoots.View(), OuterAsset);
        if (outerInput.Get() == nullptr) {
            return false;
        }

        uint32 referrer = 0;
        while (referrer < outerInput->nodeInfo.Size() &&
               !(outerInput->nodeInfo[referrer].node == link)) {
            ++referrer;
        }

        const AssetId second = marker ? MarkerAsset : InnerAsset;
        if (referrer == outerInput->nodeInfo.Size() ||
            !outerInput->nested.TryPushBack(scene.Nested(NestedFirst, InnerAsset)) ||
            !outerInput->nested.TryPushBack(scene.Nested(NestedSecond, second)) ||
            !outerInput->crossReferences.TryPushBack(
                Row(referrer, NestedFirst, beta, FieldOf<PrefabLinkActor>("strong"))) ||
            !outerInput->crossReferences.TryPushBack(
                Row(referrer, NestedSecond, secondTarget, FieldOf<PrefabLinkActor>("weak")))) {
            return false;
        }

        InputBuilder builder(scene, OuterAsset);
        builder.Add(Move(outerInput));
        builder.Add(scene.PlainInput(innerRoots.View(), InnerAsset));
        if (marker) {
            builder.Add(scene.PlainInput(markerRoots.View(), MarkerAsset));
        }

        PrefabResolveOutput out(scene.allocator);
        AssetDiagnostic failure;
        if (!Resolve(scene, builder, out, failure)) {
            return false;
        }

        editor = out.root;
        return editor.Get() != nullptr && editor->Graphs().Size() == CookGraphs;
    }

    PrefabCrossReference Row(uint32 referrer, Guid instance, Guid node, Guid field) noexcept {
        PrefabCrossReference row(scene.allocator);
        row.referrer = referrer;
        row.target.node = node;
        LevelExpandedReferenceStep step;
        step.field = field;
        CHECK(row.target.instancePath.TryPushBack(instance));
        CHECK(row.path.TryPushBack(step));
        return row;
    }

    // 원형 노드 번호다(없으면 시험 실패 — 노드 수).
    uint32 Node(const PrefabArchetype& archetype, Guid instance, Guid node) noexcept {
        auto found = instance == Guid{} ? archetype.FindNode(node)
                                        : archetype.FindNode(Span<const Guid>(&instance, 1), node);
        CHECK(found);
        return found ? found.Value() : archetype.NodeCount();
    }

    // 편집기 원형을 쿠킹 평탄화하고 그 쿠킹 칸을 만든다.
    bool Cook(PrefabCookedArchetype& cooked, PrefabCookedFields& fields) noexcept {
        AssetDiagnostic failure;
        auto made = CookPrefabArchetype(scene.allocator, scene.types, &scene.names, *editor,
                                        KeyOf(CookKeyTag), cooked, &failure);
        CHECK(made);
        return made && MakePrefabCookedFields(*cooked.archetype, fields).IsOk();
    }

    ExpandScene scene;
    Guid link;
    Guid beta;
    Guid secondTarget;
    SharedPtr<const PrefabArchetype> editor;
};

// 쿠킹 칸 fields를 게임 해석 입력으로 옮긴다(패키지 읽기 CopyPrefabArchetypeInput과 같은 칸).
void FillCookedInput(Allocator& allocator, const PrefabCookedFields& fields,
                     PrefabArchetypeInput& input) noexcept {
    input.asset = OuterAsset;
    input.resolvedRevision = fields.cookedRevision;
    input.cookedRevision = fields.cookedRevision;
    input.objectCount = fields.objectCount;
    REQUIRE(input.body.TryAppend(fields.body.View()));
    REQUIRE(input.nodeInfo.TryAppend(fields.nodeInfo.View()));
    REQUIRE(input.bodyTypes.TryAppend(fields.bodyTypes.View()));
    REQUIRE(input.bodySubobjects.TryAppend(fields.bodySubobjects.View()));
    REQUIRE(input.cookedNodePaths.TryAppend(fields.cookedNodePaths.View()));
    for (const PrefabCookedPath& row : fields.cookedPaths) {
        PrefabCookedPath copy(allocator);
        REQUIRE(GeneratedType<PrefabCookedPath>::CopyValue(copy, row, allocator));
        REQUIRE(input.cookedPaths.TryPushBack(Move(copy)));
    }

    for (const PrefabCookedAlias& row : fields.cookedAliases) {
        PrefabCookedAlias copy(allocator);
        REQUIRE(GeneratedType<PrefabCookedAlias>::CopyValue(copy, row, allocator));
        REQUIRE(input.cookedAliases.TryPushBack(Move(copy)));
    }

    for (const PrefabCookedPathAlias& row : fields.cookedPathAliases) {
        PrefabCookedPathAlias copy(allocator);
        REQUIRE(GeneratedType<PrefabCookedPathAlias>::CopyValue(copy, row, allocator));
        REQUIRE(input.cookedPathAliases.TryPushBack(Move(copy)));
    }

    for (const PrefabCookedGraph& row : fields.cookedGraphs) {
        PrefabCookedGraph copy(allocator);
        REQUIRE(GeneratedType<PrefabCookedGraph>::CopyValue(copy, row, allocator));
        REQUIRE(input.cookedGraphs.TryPushBack(Move(copy)));
    }
}

// 쿠킹 원형을 spawn할 게임 World(Cooked 구성 PrefabWorld)다.
struct CookedGame {
    explicit CookedGame(ExpandScene& scene) noexcept : cache(scene.allocator) {
        world = scene.MakeWorld("PartialGraphGame", CookGameContext);
        initialized = world.Get() != nullptr && world->Initialize().IsOk();
        if (!initialized) {
            return;
        }

        PrefabWorldDesc desc;
        desc.world = world.Get();
        desc.cache = &cache;
        desc.configuration = ClassDefaultsConfiguration::Cooked;
        auto made = PrefabWorld::Create(scene.allocator, desc);
        if (made) {
            prefabs = Move(made.Value());
        }
    }

    ~CookedGame() {
        prefabs.Reset();
        if (initialized) {
            CHECK(world->Shutdown());
        }

        world.Reset();
    }

    bool Ready() const noexcept {
        return prefabs.Get() != nullptr;
    }

    Result<PrefabSpawnResult> Spawn(const SharedPtr<const PrefabArchetype>& archetype,
                                    Span<ObjectHandle> nodes) noexcept {
        SpawnPrefabParams params;
        params.level = world->PersistentLevel();
        params.instanceGuid = CookSpawnInstance;
        return SpawnPrefabArchetype(*prefabs, archetype, params, nodes, nullptr, nullptr);
    }

    int32 ScoreOf(ObjectHandle actor) noexcept {
        auto score =
            world->With<SaveActor>(actor, [](SaveActor& value) noexcept { return value.score; });
        CHECK(score);
        return score ? score.Value() : 0;
    }

    template <class Read>
    ObjectHandle Link(ObjectHandle actor, Read read) noexcept {
        auto value = world->With<PrefabLinkActor>(actor, read);
        CHECK(value);
        return value ? value.Value() : ObjectHandle{};
    }

    PrefabArchetypeCache cache;
    UniquePtr<World> world;
    UniquePtr<PrefabWorld> prefabs;
    bool initialized = false;
};

bool SameGraphBytes(Span<const uint8> left, Span<const uint8> right) noexcept {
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

bool SameTypeRow(const WorldBodyType& left, const WorldBodyType& right) noexcept {
    return left.type == right.type && left.schemaVersion == right.schemaVersion &&
           left.classDefaults == right.classDefaults;
}

bool SameSubobjectRow(const WorldBodySubobject& left, const WorldBodySubobject& right) noexcept {
    return left.owner == right.owner && left.subobject == right.subobject &&
           left.defaults == right.defaults;
}

// rows에 row와 같은 행이 있는지다.
template <class Row, class Same>
bool ListsRow(const Array<Row>& rows, const Row& row, Same same) noexcept {
    for (const Row& candidate : rows) {
        if (same(candidate, row)) {
            return true;
        }
    }

    return false;
}

// 쿠킹 그래프 행이 원형 그래프와 같은 표·import를 담는지다.
bool SameCookedGraphRow(const PrefabCookedGraph& row, const PrefabArchetypeGraph& graph) noexcept {
    if (row.byteCount != graph.body.Size() || row.nodeCount != graph.nodeCount ||
        row.imports.Size() != graph.imports.Size() || row.types.Size() != graph.types.Size() ||
        row.subobjects.Size() != graph.subobjects.Size()) {
        return false;
    }

    for (usize index = 0; index < row.imports.Size(); ++index) {
        if (row.imports[index] != graph.imports[index]) {
            return false;
        }
    }

    for (usize index = 0; index < row.types.Size(); ++index) {
        if (!SameTypeRow(row.types[index], graph.types[index])) {
            return false;
        }
    }

    for (usize index = 0; index < row.subobjects.Size(); ++index) {
        if (!SameSubobjectRow(row.subobjects[index], graph.subobjects[index])) {
            return false;
        }
    }

    return true;
}

// 게임 해석 결과다(실패면 오류와 진단 코드).
struct CookedResolve {
    SharedPtr<const PrefabArchetype> archetype;
    ErrorCode error = ErrorCode::None;
    AssetDiagnosticCode code = AssetDiagnosticCode::None;
};

CookedResolve ResolveCooked(ExpandScene& scene, PrefabArchetypeInput&& input) noexcept {
    AssetDiagnostic failure;
    auto resolved = ResolvePrefabArchetype(
        scene.allocator, scene.types, ClassDefaultsConfiguration::Cooked, Move(input), &failure);
    CookedResolve out;
    if (resolved) {
        out.archetype = Move(resolved.Value());
    } else {
        out.error = resolved.Error();
        out.code = failure.code;
    }

    return out;
}

#endif

} // namespace

#if ROCKS_WITH_EDITOR_DATA

// 본문·첫 중첩·둘째 중첩이 각각 그래프인 원형을 쿠킹하면 쿠킹 원형 그래프 구간·import가 편집기
// 원형과 같고(EditorOnly 노드 없음), 쿠킹 칸은 그래프 byte를 이은 본문·그래프 목록·표 합집합이다.
// 게임 해석이 같은 그래프(byte·구간·import)를 만들고, 게임 spawn 값과 그래프 사이 강한·weak 참조가
// 같은 인스턴스의 새 객체를 가리킨다(16.38.1절 E6·E7).
TEST(PrefabCook_SplitsOver4096IntoPartialGraphs) {
    CookScene cook(910);
    REQUIRE(cook.Build(false));
    ExpandScene& scene = cook.scene;
    PrefabCookedArchetype cooked(scene.allocator);
    PrefabCookedFields fields(scene.allocator);
    REQUIRE(cook.Cook(cooked, fields));
    CHECK(cooked.omitted == 0);
    const PrefabArchetype& editor = *cook.editor;
    const PrefabArchetype& flat = *cooked.archetype;
    REQUIRE(flat.NodeCount() == editor.NodeCount());
    REQUIRE(flat.Graphs().Size() == CookGraphs);
    usize bytes = 0;
    for (usize index = 0; index < CookGraphs; ++index) {
        const PrefabArchetypeGraph& left = editor.Graphs()[index];
        const PrefabArchetypeGraph& right = flat.Graphs()[index];
        CHECK(right.firstNode == left.firstNode);
        CHECK(right.nodeCount == left.nodeCount);
        REQUIRE(right.imports.Size() == left.imports.Size());
        for (usize slot = 0; slot < left.imports.Size(); ++slot) {
            CHECK(right.imports[slot] == left.imports[slot]);
        }

        REQUIRE(index < fields.cookedGraphs.Size());
        const PrefabCookedGraph& row = fields.cookedGraphs[index];
        CHECK(SameCookedGraphRow(row, right));
        CHECK(SameGraphBytes(fields.body.View().Slice(bytes, row.byteCount), right.body.View()));
        bytes += row.byteCount;
        // asset 표는 합집합이다(그래프 행이 모두 있다).
        for (const WorldBodyType& type : right.types) {
            CHECK(ListsRow(fields.bodyTypes, type, SameTypeRow));
        }

        for (const WorldBodySubobject& subobject : right.subobjects) {
            CHECK(ListsRow(fields.bodySubobjects, subobject, SameSubobjectRow));
        }
    }

    REQUIRE(fields.cookedGraphs.Size() == CookGraphs);
    // 합집합 행은 모두 어느 그래프에서 왔다(남는 행이 없다).
    for (const WorldBodyType& type : fields.bodyTypes) {
        bool used = false;
        for (const PrefabArchetypeGraph& graph : flat.Graphs()) {
            used = used || ListsRow(graph.types, type, SameTypeRow);
        }

        CHECK(used);
    }

    for (const WorldBodySubobject& subobject : fields.bodySubobjects) {
        bool used = false;
        for (const PrefabArchetypeGraph& graph : flat.Graphs()) {
            used = used || ListsRow(graph.subobjects, subobject, SameSubobjectRow);
        }

        CHECK(used);
    }

    CHECK(bytes == fields.body.Size());
    CHECK(fields.objectCount == flat.NodeCount());
    CHECK(flat.Graphs()[0].imports.Size() == 2);

    PrefabArchetypeInput input(scene.allocator);
    FillCookedInput(scene.allocator, fields, input);
    CookedResolve resolved = ResolveCooked(scene, Move(input));
    REQUIRE(resolved.archetype.Get() != nullptr);
    const PrefabArchetype& game = *resolved.archetype;
    CHECK(game.Configuration() == ClassDefaultsConfiguration::Cooked);
    REQUIRE(game.Graphs().Size() == CookGraphs);
    for (usize index = 0; index < CookGraphs; ++index) {
        const PrefabArchetypeGraph& left = flat.Graphs()[index];
        const PrefabArchetypeGraph& right = game.Graphs()[index];
        CHECK(right.firstNode == left.firstNode);
        CHECK(right.nodeCount == left.nodeCount);
        CHECK(SameGraphBytes(right.body.View(), left.body.View()));
        REQUIRE(right.imports.Size() == left.imports.Size());
        REQUIRE(right.importTypes.Size() == left.importTypes.Size());
        for (usize slot = 0; slot < left.imports.Size(); ++slot) {
            CHECK(right.imports[slot] == left.imports[slot]);
            CHECK(right.importTypes[slot] == left.importTypes[slot]);
        }
    }

    CookedGame play(scene);
    REQUIRE(play.Ready());
    Array<ObjectHandle> nodes(scene.allocator);
    REQUIRE(nodes.TryResize(game.NodeCount()));
    REQUIRE(play.Spawn(resolved.archetype, nodes.View()));
    for (uint32 node = 0; node < game.NodeCount(); ++node) {
        REQUIRE(!nodes[node].IsNull());
    }

    const uint32 bodyLink = cook.Node(game, Guid{}, cook.link);
    const uint32 firstBeta = cook.Node(game, NestedFirst, cook.beta);
    const uint32 secondBeta = cook.Node(game, NestedSecond, cook.beta);
    CHECK(play.ScoreOf(nodes[firstBeta]) == CookInnerScore);
    CHECK(play.ScoreOf(nodes[secondBeta]) == CookInnerScore);
    CHECK(play.Link(nodes[bodyLink], [](PrefabLinkActor& value) noexcept {
        return value.strong.Handle();
    }) == nodes[firstBeta]);
    CHECK(play.Link(nodes[bodyLink], [](PrefabLinkActor& value) noexcept {
        return value.weak.Handle();
    }) == nodes[secondBeta]);
}

// 둘째 중첩이 EditorOnly Actor만이면 그 그래프가 통째로 빠져 쿠킹 그래프가 하나 준다(16.38.1절 E7).
// 본문 link.weak의 import는 PrefabGraphImportNone이고 강한 참조 import는 첫 중첩 대상 그대로다.
TEST(PrefabCook_EditorOnlyEmptiesGraph) {
    CookScene cook(911);
    REQUIRE(cook.Build(true));
    ExpandScene& scene = cook.scene;
    PrefabCookedArchetype cooked(scene.allocator);
    PrefabCookedFields fields(scene.allocator);
    REQUIRE(cook.Cook(cooked, fields));
    CHECK(cooked.omitted == CookInnerNodes);
    const PrefabArchetype& flat = *cooked.archetype;
    REQUIRE(flat.NodeCount() == CookBodyNodes + CookInnerNodes);
    REQUIRE(flat.Graphs().Size() == CookGraphs - 1);
    CHECK(flat.Graphs()[0].nodeCount == CookBodyNodes);
    CHECK(flat.Graphs()[1].nodeCount == CookInnerNodes);
    const uint32 firstBeta = cook.Node(flat, NestedFirst, cook.beta);
    const Array<uint32>& imports = flat.Graphs()[0].imports;
    REQUIRE(imports.Size() == 2);
    CHECK((imports[0] == firstBeta && imports[1] == PrefabGraphImportNone) ||
          (imports[1] == firstBeta && imports[0] == PrefabGraphImportNone));
    REQUIRE(fields.cookedGraphs.Size() == CookGraphs - 1);
    CHECK(fields.objectCount == CookBodyNodes + CookInnerNodes);
}

// 쿠킹 원형을 게임 해석해 spawn하면 그래프 사이 강한 참조는 같은 인스턴스의 새 객체이고, EditorOnly
// 노드를 가리키던 weak는 null이다(16.38.1절 E7 — 그래프 하나일 때 null로 쓰는 것과 같은 결과).
TEST(PrefabSpawn_PartialGraphCrossReferences) {
    CookScene cook(912);
    REQUIRE(cook.Build(true));
    ExpandScene& scene = cook.scene;
    PrefabCookedArchetype cooked(scene.allocator);
    PrefabCookedFields fields(scene.allocator);
    REQUIRE(cook.Cook(cooked, fields));
    PrefabArchetypeInput input(scene.allocator);
    FillCookedInput(scene.allocator, fields, input);
    CookedResolve resolved = ResolveCooked(scene, Move(input));
    REQUIRE(resolved.archetype.Get() != nullptr);
    const PrefabArchetype& game = *resolved.archetype;
    REQUIRE(game.Graphs().Size() == CookGraphs - 1);

    CookedGame play(scene);
    REQUIRE(play.Ready());
    Array<ObjectHandle> nodes(scene.allocator);
    REQUIRE(nodes.TryResize(game.NodeCount()));
    REQUIRE(play.Spawn(resolved.archetype, nodes.View()));
    const uint32 bodyLink = cook.Node(game, Guid{}, cook.link);
    const uint32 firstBeta = cook.Node(game, NestedFirst, cook.beta);
    CHECK(play.ScoreOf(nodes[firstBeta]) == CookInnerScore);
    CHECK(play.Link(nodes[bodyLink], [](PrefabLinkActor& value) noexcept {
        return value.strong.Handle();
    }) == nodes[firstBeta]);
    CHECK(play.Link(nodes[bodyLink],
                    [](PrefabLinkActor& value) noexcept { return value.weak.Handle(); })
              .IsNull());
}

// 잘못된 쿠킹 그래프 목록은 게임 해석이 손상(CorruptData)으로 거부한다(16.38.1절 E6): 목록
// 없음(노드 있음)·노드 합 어긋남은 PrefabNodeTableMismatch, 그 밖(그래프 65·nodeCount 0·4097·byte
// 합 어긋남· import 범위 밖·자기 그래프·import 수가 외부 수와 다름·표 합집합 어긋남·그래프 표 지문
// 충돌·편집기 입력의 목록)은 CorruptPackage다. 고치지 않은 입력은 지난다.
TEST(PrefabCookedArchetype_RejectsBadGraphs) {
    CookScene cook(913);
    REQUIRE(cook.Build(false));
    ExpandScene& scene = cook.scene;
    PrefabCookedArchetype cooked(scene.allocator);
    PrefabCookedFields fields(scene.allocator);
    REQUIRE(cook.Cook(cooked, fields));
    REQUIRE(fields.cookedGraphs.Size() == CookGraphs);
    REQUIRE(fields.cookedGraphs[0].imports.Size() == 2);

    auto judge = [&](auto&& edit) noexcept {
        PrefabArchetypeInput input(scene.allocator);
        FillCookedInput(scene.allocator, fields, input);
        edit(input);
        return ResolveCooked(scene, Move(input));
    };
    auto expect = [&](auto&& edit, AssetDiagnosticCode code) noexcept {
        const CookedResolve result = judge(edit);
        CHECK(result.archetype.Get() == nullptr);
        CHECK(result.error == ErrorCode::CorruptData);
        CHECK(result.code == code);
    };

    CHECK(judge([](PrefabArchetypeInput&) noexcept {}).archetype.Get() != nullptr);
    expect([](PrefabArchetypeInput& input) noexcept { input.cookedGraphs.Clear(); },
           AssetDiagnosticCode::PrefabNodeTableMismatch);
    expect(
        [&](PrefabArchetypeInput& input) noexcept {
            while (input.cookedGraphs.Size() <= MaxPrefabGraphs) {
                PrefabCookedGraph copy(scene.allocator);
                REQUIRE(GeneratedType<PrefabCookedGraph>::CopyValue(copy, input.cookedGraphs[0],
                                                                    scene.allocator));
                REQUIRE(input.cookedGraphs.TryPushBack(Move(copy)));
            }
        },
        AssetDiagnosticCode::CorruptPackage);
    expect([](PrefabArchetypeInput& input) noexcept { input.cookedGraphs[0].nodeCount = 0; },
           AssetDiagnosticCode::CorruptPackage);
    expect(
        [](PrefabArchetypeInput& input) noexcept {
            input.cookedGraphs[1].nodeCount = MaxPrefabNodes + 1;
        },
        AssetDiagnosticCode::CorruptPackage);
    expect([](PrefabArchetypeInput& input) noexcept { input.cookedGraphs[0].byteCount -= 1; },
           AssetDiagnosticCode::CorruptPackage);
    expect([](PrefabArchetypeInput& input) noexcept { input.cookedGraphs[0].nodeCount -= 1; },
           AssetDiagnosticCode::PrefabNodeTableMismatch);
    expect(
        [](PrefabArchetypeInput& input) noexcept {
            input.cookedGraphs[0].imports[0] = input.objectCount + 5;
        },
        AssetDiagnosticCode::CorruptPackage);
    expect([](PrefabArchetypeInput& input) noexcept { input.cookedGraphs[0].imports[0] = 0; },
           AssetDiagnosticCode::CorruptPackage);
    expect(
        [](PrefabArchetypeInput& input) noexcept {
            REQUIRE(input.cookedGraphs[0].imports.TryResize(1));
        },
        AssetDiagnosticCode::CorruptPackage);
    expect(
        [](PrefabArchetypeInput& input) noexcept {
            REQUIRE(input.bodyTypes.TryResize(input.bodyTypes.Size() - 1));
        },
        AssetDiagnosticCode::CorruptPackage);
    // 둘째 중첩 그래프의 SaveActor 행 지문만 바꾸면 그래프 표끼리 어긋난다.
    expect(
        [](PrefabArchetypeInput& input) noexcept {
            for (WorldBodyType& row : input.cookedGraphs[2].types) {
                if (row.type == GeneratedType<SaveActor>::Id()) {
                    row.schemaVersion += 1;
                }
            }
        },
        AssetDiagnosticCode::CorruptPackage);
    expect([](PrefabArchetypeInput& input) noexcept { input.cookedRevision = ContentHash{}; },
           AssetDiagnosticCode::CorruptPackage);
}

#endif

} // namespace prefab_partial_graph_cook_tests_file
