#include <AssetRuntime/AssetDiagnosticCode.h>
#include <AssetRuntime/PackageReader.h>
#include <Base/Compiler.h>
#include <Prefab/PrefabOverride.h>
#include <Prefab/PrefabResolve.h>
#include <Serialization/Archive.h>
#include <Serialization/Record.h>
#include "../../LevelAssetsEditor/Tests/CookedLevelTestSupport.h"
#include "PrefabLayeredTestScene.h"
#include "PrefabLevelCookTestRig.h"

// 레벨 배치 쿠킹 시험이다(Docs/Design/Prefab/29-Pf8Cook.ko.md 16.37.5절 PF8b): 배치 장면의 레벨과
// prefab을 제품과 같은 처리기 묶음으로 쿠킹해 배치 기록 키·의존·빠진 노드 항목·오류를 본다. 게임
// 로드는 PrefabSubsystemTests.cpp가 본다.
namespace rocks::prefab_level_cook_test::level_cook_tests_file {

using layered_test::LogCount;
using world_fixture::AssetValueScene;

namespace {

// 배치 하나만 둔 레벨을 저장한다.
bool SavePlacedLevel(PlacementScene& scene) noexcept {
    EditorSide side(scene);
    return side.Start(2) && side.Open() && side.Place(FirstInstance, At(FirstX, 0.0, 0.0)) &&
           side.Save().IsOk();
}

// 쿠킹 패키지 의존 표에 asset이 kind로 있는가.
bool LevelCookDependsOn(const PackageContents& contents, uint64 asset,
                        PackageDependencyKind kind) noexcept {
    for (const PackageDependencyEntry& entry : contents.dependencies) {
        if (entry.asset == FixedId(asset) && entry.kind == kind) {
            return true;
        }
    }

    return false;
}

// 쿠킹 패키지가 asset을 의존·import로 가리키는가.
bool LevelCookMentions(const PackageContents& contents, uint64 asset) noexcept {
    for (const PackageDependencyEntry& entry : contents.dependencies) {
        if (entry.asset == FixedId(asset)) {
            return true;
        }
    }

    for (const PackageImportEntry& entry : contents.imports) {
        if (entry.asset == FixedId(asset)) {
            return true;
        }
    }

    return false;
}

// id의 유도 키다(처리기 WriteDerivedKey — 색인 항목 그대로).
template <class Processor>
Result<ContentHash> DerivedKeyOf(PlacementScene& scene, const Processor& processor,
                                 uint64 id) noexcept {
    auto entry = scene.project.index.FindById(FixedId(id));
    if (!entry) {
        return Result<ContentHash>::Failure(entry.Error());
    }

    NuggetKeyWriter writer;
    auto wrote = processor.WriteDerivedKey(writer, *entry.Value(), scene.project.index);
    if (!wrote) {
        return Result<ContentHash>::Failure(wrote.Error());
    }

    return writer.Finish();
}

// 집합이 type 타입 판 행을 가지는가.
bool HasTypeVersion(const PrefabOverrideSet& set, TypeId type) noexcept {
    for (const PrefabTypeVersion& row : set.typeVersions) {
        if (row.type == type) {
            return true;
        }
    }

    return false;
}

// 집합 주소 표가 node를 가리키는가.
bool AddressesNode(const PrefabOverrideSet& set, Guid node) noexcept {
    for (const PrefabNodeAddress& address : set.addresses) {
        if (address.node == node) {
            return true;
        }
    }

    return false;
}

// 추가 노드 record가 Owner 타입의 name 필드를 가지는가(EditorOnly 필드 걷어 냄 확인).
template <class Owner>
bool AddedRecordHasField(Allocator& allocator, const PrefabAddedNode& node,
                         StringView name) noexcept {
    Guid id{};
    for (const FieldSchema& field : GeneratedType<Owner>::Schema().fields) {
        if (StringView(field.name.Data(), field.name.Size()) == name) {
            id = field.id;
        }
    }

    auto header = ReadRecordHeader(node.record.View());
    if (id == Guid{} || !header) {
        return false;
    }

    auto opened = RecordReader::Open(allocator, node.record.View(), header.Value().schema,
                                     header.Value().schemaVersion, header.Value().schemaVersion);
    return opened && opened.Value().Find(id).IsOk();
}

// 집합에서 type 타입 추가 노드의 첫 위치다(없으면 nullptr).
const PrefabAddedNode* FindAdded(const PrefabOverrideSet& set, Guid type) noexcept {
    for (const PrefabAddedNode& node : set.added) {
        if (node.type == type) {
            return &node;
        }
    }

    return nullptr;
}

} // namespace

// 배치 기록 키(B2·B3 4): 직접 쿠킹한 배치의 baseRevision이 그 prefab의 ComputePrefabCookedRevision
// 값이다. 같은 처리기로 prefab을 먼저 쿠킹하고 레벨을 쿠킹하면 원천 기억이 하나뿐이다(평탄화를 다시
// 하지 않는다).
TEST(LevelCook_PlacementBaseRevisionIsCookedKey) {
    PlacementScene scene("level-cook-base-revision");
    REQUIRE(scene.ready);
    REQUIRE(SavePlacedLevel(scene));
    InstancedStruct<> element;
    REQUIRE(SavedPlacement(scene, element));
    REQUIRE(element.Get<PrefabPlacement>() != nullptr);
    const ContentHash editorRevision = element.Get<PrefabPlacement>()->baseRevision;

    CookRig cook(scene.env.allocator, scene.env.types);
    REQUIRE(cook.ready);
    CookOutput out(scene.env.allocator);
    CookCall call(scene, out);
    REQUIRE(call.Prepare(LevelId));
    REQUIRE(cook.prefab.CookPlacement(call.context, element));
    CHECK(out.failure.code == AssetDiagnosticCode::None);

    EditorSide side(scene);
    REQUIRE(side.Start(4));
    const PrefabResolveSources sources = MakeEditorPrefabResolveSources(side.source);
    auto counted = ComputePrefabCookedRevision(sources, scene.env.allocator, scene.env.types,
                                               FixedId(PrefabId));
    REQUIRE(counted);
    const ContentHash cookedRevision = element.Get<PrefabPlacement>()->baseRevision;
    CHECK(cookedRevision == counted.Value());
    CHECK(!(cookedRevision == editorRevision));

    CookRig shared(scene.env.allocator, scene.env.types);
    REQUIRE(shared.ready);
    CookOutput prefabOut(scene.env.allocator);
    CookOutput levelOut(scene.env.allocator);
    REQUIRE(CookAsset(scene, shared.prefab, PrefabId, prefabOut));
    CHECK(shared.prefab.CookSourceCount() == 1);
    REQUIRE(CookAsset(scene, shared.level, LevelId, levelOut));
    CHECK(shared.prefab.CookSourceCount() == 1);
    CHECK(levelOut.failure.code == AssetDiagnosticCode::None);
    CHECK(levelOut.warnings.IsEmpty());

    PackageReadOptions read;
    auto contents = ReadPackage(scene.env.allocator, levelOut.sink.Bytes(), read);
    REQUIRE(contents);
    CHECK(LevelCookDependsOn(contents.Value(), PrefabId, PackageDependencyKind::Hard));
}

#if ROCKS_WITH_EDITOR_DATA

// 배치의 편집기 이름과 폴더는 쿠킹 레벨에 없다(E10). 편집 레벨에는 있다.
TEST(LevelCook_PlacementEditorNameIsStripped) {
    constexpr uint64 CookedNameRegistry = 224;
    PlacementScene scene("level-cook-placement-name");
    REQUIRE(scene.ready);
    const StringView label("QuietHarborGate");
    {
        EditorSide side(scene);
        REQUIRE(side.Start(2));
        REQUIRE(side.Open());
        PrefabPlacement placement(scene.env.allocator);
        REQUIRE(side.Placement(FirstInstance, PrefabId, At(FirstX, 0.0, 0.0), placement));
        REQUIRE(placement.label.TryAssign(label));
        REQUIRE(SpawnPrefabPlacement(*side.placements, side.level, placement));
        REQUIRE(side.Save());
    }

    const auto holds = [](Span<const uint8> bytes, Span<const uint8> pattern) noexcept {
        for (usize at = 0; at + pattern.Size() <= bytes.Size(); ++at) {
            usize same = 0;
            while (same < pattern.Size() && bytes[at + same] == pattern[same]) {
                ++same;
            }

            if (same == pattern.Size()) {
                return true;
            }
        }

        return false;
    };
    const Span<const uint8> text(reinterpret_cast<const uint8*>(label.Data()), label.ByteCount());
    // 배치가 들어 있다는 증거로 인스턴스 Guid를 함께 찾는다. 쿠킹 본문은 압축을 푼 뒤 본다.
    ArchiveWriter guid(scene.env.allocator);
    REQUIRE(guid.WriteGuid(FirstInstance));
    Array<uint8> body(scene.env.allocator);
    REQUIRE(scene.Body(body));
    CHECK(holds(body.View(), guid.View()));
    CHECK(holds(body.View(), text));

    CookRig cook(scene.env.allocator, scene.env.types);
    REQUIRE(cook.ready);
    CookOutput out(scene.env.allocator);
    REQUIRE(CookAsset(scene, cook.level, LevelId, out));
    CHECK(out.failure.code == AssetDiagnosticCode::None);
    auto registry = cooked_level_test::MakeLoadRegistry(scene.env, CookedNameRegistry);
    REQUIRE(registry);
    {
        cooked_level_test::LoadedCookedLevel loaded;
        REQUIRE(cooked_level_test::LoadCooked(scene.env, *registry, out.sink.Bytes(), loaded));
        const LevelAsset* level = Pointer<LevelAsset>(*registry, loaded.asset);
        REQUIRE(level != nullptr);
        bool inPackage = false;
        REQUIRE(cooked_level_test::CookedBulkBytes(
            scene.env, *registry, loaded, out.sink.Bytes(), out.sidecar.Bytes(), level->body,
            level->bodyCodec, level->bodyRawBytes, body, inPackage));
    }

    CHECK(holds(body.View(), guid.View()));
    CHECK(!holds(body.View(), text));
    CHECK(!holds(out.sink.Bytes(), text));
    REQUIRE(registry->Shutdown(registry->OwnerAccess()));
}

#endif

// payload Soft 값(B3 — 레벨 쿠킹이 쿠킹 집합의 Soft 값을 의존으로 더한다): 배치가 part 아래 더한
// AssetValueScene의 Soft 값(Base)이 쿠킹 레벨의 Hard 의존이고 경고가 없다.
TEST(LevelCook_PlacementPayloadSoftValuesAreDependencies) {
    PlacementScene scene("level-cook-soft-values");
    REQUIRE(scene.ready);
    {
        EditorSide side(scene);
        REQUIRE(side.Start(2));
        REQUIRE(side.Open());
        auto placed = side.Place(FirstInstance, At(FirstX, 0.0, 0.0));
        REQUIRE(placed);
        World& world = *side.world;
        const ObjectHandle actor = side.ActorOf(placed.Value());
        const ObjectHandle part = PartOf(world, actor);
        auto added = world.AddComponent<AssetValueScene>(actor);
        REQUIRE(added);
        auto valued =
            world.With<AssetValueScene>(added.Value(), [&](AssetValueScene& value) noexcept {
                return value.AttachTo(part).IsOk() &&
                       value.asset.TryAssign(FixedId(BaseId), StringView()).IsOk();
            });
        REQUIRE(valued && valued.Value());
        REQUIRE(side.Save());
    }

    LogCount warned("have no ");
    REQUIRE(warned.started);
    CookRig cook(scene.env.allocator, scene.env.types);
    REQUIRE(cook.ready);
    CookOutput out(scene.env.allocator);
    REQUIRE(CookAsset(scene, cook.level, LevelId, out));
    CHECK(out.warnings.IsEmpty());
    CHECK(warned.Count() == 0);

    PackageReadOptions read;
    auto contents = ReadPackage(scene.env.allocator, out.sink.Bytes(), read);
    REQUIRE(contents);
    CHECK(LevelCookDependsOn(contents.Value(), BaseId, PackageDependencyKind::Hard));
}

// 고아 항목(B3 9 — 쿠킹 적용 부품이 거부한다): 원형에 없는 노드를 가리키는 배치 값 항목은 레벨 쿠킹
// 오류다(진단 PrefabOverrideOrphaned, asset = 레벨, related = prefab). 일반 Component를 EditorOnly
// Component 아래 붙인 집합은 EditorOnlyAttachment다(B3 7).
TEST(LevelCook_PlacementOrphanOverrideFails) {
    {
        PlacementScene scene("level-cook-orphan");
        REQUIRE(scene.ready);
        {
            EditorSide side(scene);
            REQUIRE(side.Start(2));
            REQUIRE(side.Open());
            PrefabPlacement placement(scene.env.allocator);
            REQUIRE(side.Placement(FirstInstance, PrefabId, At(FirstX, 0.0, 0.0), placement));
            REQUIRE(MakeSoftOrphanSet(FixedId(BaseId), placement.overrides));
            REQUIRE(SpawnPrefabPlacement(*side.placements, side.level, placement));
            REQUIRE(side.Save());
        }

        CookRig cook(scene.env.allocator, scene.env.types);
        REQUIRE(cook.ready);
        CookOutput out(scene.env.allocator);
        CHECK(!CookAsset(scene, cook.level, LevelId, out));
        CHECK(out.failure.code == AssetDiagnosticCode::PrefabOverrideOrphaned);
        CHECK(out.failure.asset == FixedId(LevelId));
        CHECK(out.failure.related == FixedId(PrefabId));
    }

    PlacementScene scene("level-cook-editor-attachment");
    REQUIRE(scene.ready);
    REQUIRE(AuthorMarkedPrefab(scene));
    {
        EditorSide side(scene);
        REQUIRE(side.Start(2));
        REQUIRE(side.Open());
        auto placed = side.Place(FirstInstance, At(FirstX, 0.0, 0.0));
        REQUIRE(placed);
        World& world = *side.world;
        const ObjectHandle actor = side.ActorOf(placed.Value());
        const ObjectHandle marker = FindComponent<EditorValueScene>(world, actor);
        REQUIRE(!marker.IsNull());
        auto added = world.AddComponent<SaveComponent>(actor);
        REQUIRE(added);
        REQUIRE(world.With<SceneComponent>(
            added.Value(), [&](SceneComponent& value) noexcept { return value.AttachTo(marker); }));
        REQUIRE(side.Save());
    }

    CookRig cook(scene.env.allocator, scene.env.types);
    REQUIRE(cook.ready);
    CookOutput out(scene.env.allocator);
    CHECK(!CookAsset(scene, cook.level, LevelId, out));
    CHECK(out.failure.code == AssetDiagnosticCode::EditorOnlyAttachment);
    CHECK(out.failure.asset == FixedId(LevelId));
    CHECK(out.failure.related == FixedId(PrefabId));
}

// 빠진 노드 항목(B3 8): EditorOnly Component의 값 항목(Soft 값 Base 포함), 원형 노드 EditorOnly
// 필드의 값 항목(Soft 값 Base), EditorOnly 타입 추가 노드(EditorMarkerScene), EditorOnly Actor
// 뿌리에 더한 일반 Component(부모 사슬), EditorOnly Component를 weak로 가리키는 남는 추가 노드,
// EditorOnly 필드에 Soft 값(Base)을 둔 남는 추가 노드가 있는 배치를 쿠킹하면 쿠킹은 성공한다. 쿠킹
// 집합에 빠진 노드·경로의 항목이 없고 원형 주소 행은 그대로이며 남는 추가 노드 번호가 당겨지고 그
// record에 EditorOnly 필드가 없다. 빠진 Soft 값은 쿠킹 레벨 의존이 아니다.
TEST(LevelCook_EditorOnlyNodeOverridesDropped) {
    PlacementScene scene("level-cook-dropped");
    REQUIRE(scene.ready);
    REQUIRE(AuthorMarkedPrefab(scene, false, true));
    REQUIRE(SaveDroppedOverridesLevel(scene));
    InstancedStruct<> element;
    REQUIRE(SavedPlacement(scene, element));
    const PrefabPlacement* saved = element.Get<PrefabPlacement>();
    REQUIRE(saved != nullptr);
    CHECK(AddressesNode(saved->overrides, ValueMarkerNode));
    CHECK(saved->overrides.added.Size() == 5);
    CHECK(HasTypeVersion(saved->overrides, GeneratedType<EditorValueScene>::Id()));
    CHECK(HasTypeVersion(saved->overrides, GeneratedType<AssetValueScene>::Id()));
    const PrefabAddedNode* savedValue =
        FindAdded(saved->overrides, GeneratedType<AssetValueScene>::Id());
    REQUIRE(savedValue != nullptr);
    CHECK(AddedRecordHasField<AssetValueScene>(scene.env.allocator, *savedValue, "editorAsset"));
    const uint32 savedArchetypeNodes = saved->overrides.archetypeNodes;
    // 원형 Actor 둘의 노드다(probe의 Outer = 뿌리 Actor, 다른 Outer = EditorOnly Actor 뿌리).
    Guid rootActor{};
    Guid editorActor{};
    for (const PrefabAddedNode& node : saved->overrides.added) {
        REQUIRE(node.parent != 0 && node.parent <= savedArchetypeNodes);
        if (node.type == GeneratedType<ReferenceProbeComponent>::Id()) {
            rootActor = saved->overrides.addresses[node.parent - 1].node;
        }
    }

    for (const PrefabAddedNode& node : saved->overrides.added) {
        const Guid outer = saved->overrides.addresses[node.parent - 1].node;
        if (outer != rootActor) {
            editorActor = outer;
        }
    }

    REQUIRE(rootActor != Guid{} && editorActor != Guid{});

    CookRig cook(scene.env.allocator, scene.env.types);
    REQUIRE(cook.ready);
    {
        CookOutput out(scene.env.allocator);
        CookCall call(scene, out);
        REQUIRE(call.Prepare(LevelId));
        REQUIRE(cook.prefab.CookPlacement(call.context, element));
        const PrefabOverrideSet& set = element.Get<PrefabPlacement>()->overrides;
        // 원형 주소 행은 그대로다(빠진 노드 행 포함).
        CHECK(set.archetypeNodes == savedArchetypeNodes);
        CHECK(AddressesNode(set, ValueMarkerNode));
        CHECK(AddressesNode(set, editorActor));
        CHECK(set.values.IsEmpty());
        // 남는 추가 노드는 SaveComponent·probe·AssetValueScene 셋이고 번호가 당겨진다(빈 자리
        // 없음 — Outer는 남는 원형 Actor). AssetValueScene record엔 EditorOnly 필드가 없다.
        REQUIRE(set.added.Size() == 3);
        CHECK(FindAdded(set, GeneratedType<EditorMarkerScene>::Id()) == nullptr);
        const PrefabAddedNode* value = FindAdded(set, GeneratedType<AssetValueScene>::Id());
        REQUIRE(value != nullptr);
        CHECK(!AddedRecordHasField<AssetValueScene>(scene.env.allocator, *value, "editorAsset"));
        CHECK(set.addresses.Size() == set.archetypeNodes + set.added.Size());
        usize saveComponents = 0;
        for (const PrefabAddedNode& node : set.added) {
            REQUIRE(node.parent != 0 && node.parent <= set.archetypeNodes);
            CHECK(set.addresses[node.parent - 1].node == rootActor);
            saveComponents += node.type == GeneratedType<SaveComponent>::Id() ? 1 : 0;
        }

        CHECK(saveComponents == 1);
        CHECK(!HasTypeVersion(set, GeneratedType<EditorValueScene>::Id()));
        CHECK(!HasTypeVersion(set, GeneratedType<AssetValueScene>::Id()));
        CHECK(ValidatePrefabOverrideSet(scene.env.allocator, set, PrefabOverrideSource::Caller));
    }

    CookOutput out(scene.env.allocator);
    CookCall call(scene, out);
    REQUIRE(call.Prepare(LevelId));
    Array<TypeId> bodyTypes(scene.env.allocator);
    call.context.bodyTypes = &bodyTypes;
    REQUIRE(cook.level.Cook(call.context));
    CHECK(out.failure.code == AssetDiagnosticCode::None);
    // 배치가 더한 노드의 타입은 본문 타입 표에 없어 따로 알린다(BuildTargets 3.15절 BD66). 빠진
    // EditorOnly 노드의 타입은 알리지 않는다.
    bool hasProbe = false;
    for (const TypeId& type : bodyTypes) {
        CHECK(type != GeneratedType<EditorMarkerScene>::Id());
        hasProbe = hasProbe || type == GeneratedType<ReferenceProbeComponent>::Id();
    }

    CHECK(hasProbe);
    PackageReadOptions read;
    auto contents = ReadPackage(scene.env.allocator, out.sink.Bytes(), read);
    REQUIRE(contents);
    CHECK(!LevelCookMentions(contents.Value(), BaseId));
    CHECK(LevelCookDependsOn(contents.Value(), PrefabId, PackageDependencyKind::Hard));
}

// 추가 중첩 배치(B9 6): Holder 배치에 G = Lamp(EditorValueScene은 EditorOnly 노드)를 레벨 인스턴스
// 편집으로 더하고 G 층 EditorValueScene·part에 값을 둔 레벨을 쿠킹하면 baseRevision = K(Holder),
// layerRevisions = [K_G]이고 [G, EditorValueScene] 값 항목은 빠지고 [G, part] 값 항목과
// NestedInstance 노드는 남는다. G가 쿠킹 색인에 없으면 원소가 그대로이고 Warning이다. 모든 노드가
// EditorOnly인 G면 [G, …] 주소를 부모로 둔 추가 노드가 빠지고 NestedInstance 노드는 남는다.
TEST(LevelCook_PlacementNestedInstanceCooks) {
    PlacementScene scene("level-cook-nested");
    REQUIRE(scene.ready);
    REQUIRE(AuthorMarkedPrefab(scene));
    Guid holderNode{};
    REQUIRE(AuthorSingleActorPrefab<SaveActor>(scene, HolderId, HolderPath, holderNode));
    const Guid lampNode = EntityOf(*scene.author, scene.authored);
    REQUIRE(SaveNestedPlacementLevel(scene, PrefabId, lampNode, true, false));
    InstancedStruct<> element;
    REQUIRE(SavedPlacement(scene, element));
    {
        const PrefabPlacement& saved = *element.Get<PrefabPlacement>();
        REQUIRE(saved.overrides.added.Size() == 1);
        CHECK(saved.overrides.added[0].kind == PrefabAddedNodeKind::NestedInstance);
        CHECK(saved.layerRevisions.IsEmpty());
        CHECK(AddressesNode(saved.overrides, ValueMarkerNode));
        CHECK(saved.overrides.values.Size() == 2);
    }

    EditorSide side(scene);
    REQUIRE(side.Start(4));
    const PrefabResolveSources sources = MakeEditorPrefabResolveSources(side.source);
    auto holderKey = ComputePrefabCookedRevision(sources, scene.env.allocator, scene.env.types,
                                                 FixedId(HolderId));
    auto lampKey = ComputePrefabCookedRevision(sources, scene.env.allocator, scene.env.types,
                                               FixedId(PrefabId));
    REQUIRE(holderKey && lampKey);

    CookRig cook(scene.env.allocator, scene.env.types);
    REQUIRE(cook.ready);
    {
        InstancedStruct<> missing;
        auto cloned = element.TryClone(scene.env.allocator);
        REQUIRE(cloned);
        missing = Move(cloned.Value());
        PrefabPlacement& edited = *missing.Get<PrefabPlacement>();
        REQUIRE(edited.overrides.added[0].prefab.TryAssign(FixedId(MissingPrefabId), StringView()));
        const ContentHash editorRevision = edited.baseRevision;
        LogCount warned("which is not in the cook index");
        REQUIRE(warned.started);
        CookOutput out(scene.env.allocator);
        CookCall call(scene, out);
        REQUIRE(call.Prepare(LevelId));
        REQUIRE(cook.prefab.CookPlacement(call.context, missing));
        CHECK(warned.Count() == 1);
        CHECK(edited.baseRevision == editorRevision);
        CHECK(edited.layerRevisions.IsEmpty());
        CHECK(edited.overrides.values.Size() == 2);
    }

    {
        CookOutput out(scene.env.allocator);
        CookCall call(scene, out);
        REQUIRE(call.Prepare(LevelId));
        REQUIRE(cook.prefab.CookPlacement(call.context, element));
        CHECK(out.failure.code == AssetDiagnosticCode::None);
        const PrefabPlacement& cooked = *element.Get<PrefabPlacement>();
        CHECK(cooked.baseRevision == holderKey.Value());
        REQUIRE(cooked.layerRevisions.Size() == 1);
        CHECK(cooked.layerRevisions[0] == lampKey.Value());
        const PrefabOverrideSet& set = cooked.overrides;
        REQUIRE(set.added.Size() == 1);
        CHECK(set.added[0].kind == PrefabAddedNodeKind::NestedInstance);
        CHECK(set.added[0].prefab.asset == FixedId(PrefabId));
        // [G, EditorValueScene] 값은 빠지고 [G, part] 값 하나가 남는다.
        REQUIRE(set.values.Size() == 1);
        const PrefabNodeAddress& kept = set.addresses[set.values[0].address - 1];
        REQUIRE(kept.instancePath.Size() == 1);
        CHECK(kept.instancePath[0] == NestedLayerNode);
        CHECK(kept.node != ValueMarkerNode);
        CHECK(ValidatePrefabOverrideSet(scene.env.allocator, set, PrefabOverrideSource::Caller));
    }

    // 모든 노드가 EditorOnly인 G.
    PlacementScene marked("level-cook-nested-editor-only");
    REQUIRE(marked.ready);
    Guid markerNode{};
    REQUIRE(AuthorSingleActorPrefab<SaveActor>(marked, HolderId, HolderPath, holderNode));
    REQUIRE(AuthorSingleActorPrefab<EditorMarkerActor>(marked, EditorOnlyPrefabId,
                                                       EditorOnlyPrefabPath, markerNode));
    REQUIRE(SaveNestedPlacementLevel(marked, EditorOnlyPrefabId, markerNode, false, true));
    InstancedStruct<> onlyEditor;
    REQUIRE(SavedPlacement(marked, onlyEditor));
    REQUIRE(onlyEditor.Get<PrefabPlacement>()->overrides.added.Size() == 2);
    CookRig markedCook(marked.env.allocator, marked.env.types);
    REQUIRE(markedCook.ready);
    CookOutput out(marked.env.allocator);
    CookCall call(marked, out);
    REQUIRE(call.Prepare(LevelId));
    REQUIRE(markedCook.prefab.CookPlacement(call.context, onlyEditor));
    const PrefabPlacement& cooked = *onlyEditor.Get<PrefabPlacement>();
    REQUIRE(cooked.overrides.added.Size() == 1);
    CHECK(cooked.overrides.added[0].kind == PrefabAddedNodeKind::NestedInstance);
    CHECK(cooked.layerRevisions.Size() == 1);
}

// 4096 노드를 넘는 배치(16.37.3절 B3·B9 — Docs/Design/Prefab/30-Pf8cPartialGraphs.ko.md 16.38.3절
// PF8c3): Holder 배치에 3000 노드 prefab을 추가 중첩 둘로 더하고(펼침 6001 노드) 둘째 층 값을 바꿔
// 저장한 레벨을 배치 쿠커로 쿠킹하면 실패가 없고 층 키 둘과 값 항목이 남는다. 레벨 쿠킹 전체도 실패
// 없이 끝난다.
TEST(LevelCook_PlacementOver4096Cooks) {
    PlacementScene scene("level-cook-over-4096");
    REQUIRE(scene.ready);
    Guid holderNode{};
    REQUIRE(AuthorSingleActorPrefab<SaveActor>(scene, HolderId, HolderPath, holderNode));
    Guid layerFirst{};
    REQUIRE(AuthorManyActorPrefab<SaveActor>(scene, BigLayerId, BigLayerPath, BigLayerNodes,
                                             layerFirst));
    REQUIRE(SaveBigPlacementLevel(scene, layerFirst));
    InstancedStruct<> element;
    REQUIRE(SavedPlacement(scene, element));
    {
        const PrefabPlacement& saved = *element.Get<PrefabPlacement>();
        REQUIRE(saved.overrides.added.Size() == 2);
        CHECK(saved.overrides.values.Size() == 1);
    }

    CookRig cook(scene.env.allocator, scene.env.types);
    REQUIRE(cook.ready);
    {
        CookOutput out(scene.env.allocator);
        CookCall call(scene, out);
        REQUIRE(call.Prepare(LevelId));
        REQUIRE(cook.prefab.CookPlacement(call.context, element));
        CHECK(out.failure.code == AssetDiagnosticCode::None);
        const PrefabPlacement& cooked = *element.Get<PrefabPlacement>();
        CHECK(cooked.layerRevisions.Size() == 2);
        CHECK(cooked.overrides.added.Size() == 2);
        CHECK(cooked.overrides.values.Size() == 1);
    }

    CookRig shared(scene.env.allocator, scene.env.types);
    REQUIRE(shared.ready);
    CookOutput levelOut(scene.env.allocator);
    REQUIRE(CookAsset(scene, shared.level, LevelId, levelOut));
    CHECK(levelOut.failure.code == AssetDiagnosticCode::None);
    CHECK(levelOut.warnings.IsEmpty());
}

// 배치 쿠커 없음(B1): 배치 쿠커를 걸지 않은 레벨 쿠킹은 저장 기록 그대로 쓰고 타입마다 Warning 한
// 줄이다. 쿠커를 걸면 경고가 없다.
TEST(LevelCook_PlacementWithoutCookerWarns) {
    PlacementScene scene("level-cook-no-cooker");
    REQUIRE(scene.ready);
    REQUIRE(SavePlacedLevel(scene));
    {
        LogCount warned("have no placement cooker");
        REQUIRE(warned.started);
        CookRig cook(scene.env.allocator, scene.env.types, false);
        REQUIRE(cook.ready);
        CookOutput out(scene.env.allocator);
        REQUIRE(CookAsset(scene, cook.level, LevelId, out));
        CHECK(out.failure.code == AssetDiagnosticCode::None);
        CHECK(warned.Count() == 1);
        CHECK(cook.prefab.CookSourceCount() == 0);
    }

    LogCount warned("have no placement cooker");
    REQUIRE(warned.started);
    CookRig cook(scene.env.allocator, scene.env.types);
    REQUIRE(cook.ready);
    CookOutput out(scene.env.allocator);
    REQUIRE(CookAsset(scene, cook.level, LevelId, out));
    CHECK(warned.Count() == 0);
    CHECK(cook.prefab.CookSourceCount() == 1);
}

// 경고성 적용 진단(B3 7): 배치의 추가 probe가 prefab에서 지운 노드를 weak로 가리키면
// PrefabReferenceToRemovedNode Warning이고 쿠킹은 성공한다.
TEST(LevelCook_PlacementWarningIssuesCook) {
    PlacementScene scene("level-cook-warning-issues");
    REQUIRE(scene.ready);
    REQUIRE(SaveRemovedReferenceLevel(scene));
    LogCount removed("PrefabReferenceToRemovedNode");
    REQUIRE(removed.started);
    CookRig cook(scene.env.allocator, scene.env.types);
    REQUIRE(cook.ready);
    CookOutput out(scene.env.allocator);
    REQUIRE(CookAsset(scene, cook.level, LevelId, out));
    CHECK(out.failure.code == AssetDiagnosticCode::None);
    CHECK(removed.Count() >= 1);
}

// 원천 변경과 유도 키(16.37.3절 B2·B5): 아무것도 바꾸지 않으면 prefab·배치 레벨 유도 키가 그대로다.
// 배치 prefab 본문에 새 타입이 들면(타입 기본값 변경과 같은 유도 키 행 — PF8a와 같은 까닭으로 태그
// 집합을 바꿔 본다) prefab과 레벨 유도 키가 모두 바뀐다. 배치 집합이 새 타입 노드를 더하면
// (placementTypes) 레벨 유도 키만 바뀐다.
TEST(PrefabCook_BaseChangeRecooksDependents) {
    PlacementScene scene("level-cook-base-change");
    REQUIRE(scene.ready);
    REQUIRE(SavePlacedLevel(scene));
    CookRig cook(scene.env.allocator, scene.env.types);
    REQUIRE(cook.ready);
    auto level0 = DerivedKeyOf(scene, cook.level, LevelId);
    auto prefab0 = DerivedKeyOf(scene, cook.prefab, PrefabId);
    auto levelAgain = DerivedKeyOf(scene, cook.level, LevelId);
    auto prefabAgain = DerivedKeyOf(scene, cook.prefab, PrefabId);
    REQUIRE(level0 && prefab0 && levelAgain && prefabAgain);
    CHECK(level0.Value() == levelAgain.Value());
    CHECK(prefab0.Value() == prefabAgain.Value());

    REQUIRE(AuthorMarkedPrefab(scene));
    auto level1 = DerivedKeyOf(scene, cook.level, LevelId);
    auto prefab1 = DerivedKeyOf(scene, cook.prefab, PrefabId);
    REQUIRE(level1 && prefab1);
    CHECK(!(prefab1.Value() == prefab0.Value()));
    CHECK(!(level1.Value() == level0.Value()));

    {
        EditorSide side(scene);
        REQUIRE(side.Start(2));
        REQUIRE(side.Open());
        auto placed = side.Place(SecondInstance, At(FirstX, 0.0, 0.0));
        REQUIRE(placed);
        REQUIRE(side.world->AddComponent<AssetValueScene>(side.ActorOf(placed.Value())));
        REQUIRE(side.Save());
    }

    auto level2 = DerivedKeyOf(scene, cook.level, LevelId);
    auto prefab2 = DerivedKeyOf(scene, cook.prefab, PrefabId);
    REQUIRE(level2 && prefab2);
    CHECK(prefab2.Value() == prefab1.Value());
    CHECK(!(level2.Value() == level1.Value()));
}

} // namespace rocks::prefab_level_cook_test::level_cook_tests_file
