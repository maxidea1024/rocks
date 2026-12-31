// 지형의 복제 시험이다(Docs/Design/Terrain 19장 — 에디터 데이터 빌드): 새 GUID와 region, 편집
// 데이터, region의 이름, 함께 고른 것과 고르지 않은 패치와 brush, undo와 redo.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Base/InitializerList.h>
#include <EditorBackend/Transactions/TransactionScope.h>
#include <EditorBackend/WorldEditing/ActorDuplicate.h>
#include <EditorBackend/WorldEditing/ComponentDuplicate.h>
#include <Terrain/Actors/TerrainRegion.generated.h>
#include <Terrain/Brushes/TerrainBrush.generated.h>
#include <Terrain/Patches/TerrainPatchComponent.generated.h>
#include <Terrain/TerrainEngineAssetIds.h>
#include <Terrain/World/TerrainInfo.h>
#include <TerrainEditor/TerrainEditorMerge.h>
#include <TerrainEditor/TerrainEditorPatchBindings.h>
#include <TerrainTools/World/TerrainResize.h>
#include <TerrainTools/World/TerrainResizeOps.h>
#include <TestSupport/Test.h>
#include <World/SceneComponent.generated.h>

#include "../../../Developer/TerrainTools/Tests/TerrainPatchTestSupport.h"
#include "../../../Runtime/Terrain/Tests/TerrainBrushTestSupport.h"
#include "TerrainEditorBrushRunTestSupport.h"
#include "TerrainEditorTestSupport.h"

namespace rocks::test::terrain_editor::duplicate_tests_file {

using editor::ActorDuplicateRefusal;
using editor::CheckActorDuplicate;
using editor::TransactionScope;

namespace {

constexpr Vec3d DuplicateOffset(0.0, 200000.0, 0.0);
constexpr usize DuplicateMaxSources = 4;
constexpr int32 DuplicateRaise = 40;
constexpr Guid DuplicateNeighborGuid{0x6e656967ull, 1};

// 주인과 region 하나가 있는 지형이다. 처리기는 필요한 시험만 단다.
struct DuplicateScene {
    explicit DuplicateScene(bool withMerge) noexcept
        : editor(OpsLayerCount, true, true),
          types(editor.scene.fixture.types, editor.scene.fixture.world),
          merge(editor.GetWorld(), editor.History(), paint, TerrainTestCollision(),
                TerrainTestSplineModulation(), TerrainTestSplineMeshes()),
          placer(editor.scene) {
        if (!editor.ready || !LinkRegion()) {
            return;
        }

        auto unrecorded = editor.History().BeginUnrecorded();
        if (!unrecorded) {
            return;
        }

        placer.Process(TerrainMergeKind::Heightmap | TerrainMergeKind::Weightmap);
        attached = withMerge && merge.Attach().IsOk();
        ready = attached == withMerge;
    }

    ~DuplicateScene() {
        if (attached) {
            merge.Detach();
        }

        // 편집 객체가 World를 빌린다. 형을 풀기 전에 World가 사라지므로 먼저 없앤다.
        editor.editing.Reset();
    }

    World& GetWorld() noexcept {
        return editor.GetWorld();
    }

    ObjectHandle Owner() const noexcept {
        return editor.scene.owner;
    }

    ObjectHandle Region() const noexcept {
        return editor.scene.region;
    }

    // region이 주인을 가리키게 한다. 격자는 component 하나다.
    bool LinkRegion() noexcept {
        World& world = GetWorld();
        auto ref = world.MakeEntityRef(TerrainAllocator(), Owner());
        return ref &&
               world
                   .With<TerrainRegion>(Region(),
                                        [&](TerrainRegion& region) noexcept {
                                            return region.terrain.Assign(ref.Value());
                                        })
                   .IsOk() &&
               world
                   .With<Terrain>(
                       Owner(), [](Terrain& terrain) noexcept { terrain.gridSizeInComponents = 1; })
                   .IsOk();
    }

    bool SetLabel(ObjectHandle actor, StringView label) noexcept {
        return GetWorld()
            .With<Actor>(actor, [&](Actor& value) noexcept { return value.SetLabel(label); })
            .IsOk();
    }

    bool LabelIs(ObjectHandle actor, StringView label) noexcept {
        auto same = GetWorld().With<Actor>(
            actor, [&](Actor& value) noexcept { return value.Label() == label; });
        return same && same.Value();
    }

    // sources를 Transaction 하나에서 복제한다. 실패하면 거짓이다.
    bool Duplicate(Span<const ObjectHandle> sources,
                   const Vec3d& offset = DuplicateOffset) noexcept {
        TransactionScope scope(editor.History(), "Duplicate Terrain");
        return editor::DuplicateActorsRecorded(editor.History(), GetWorld(), sources,
                                               {.offset = offset},
                                               Span<ObjectHandle>(copies, sources.Size()))
            .IsOk();
    }

    Guid GuidOf(ObjectHandle proxy) noexcept {
        auto guid = GetWorld().With<TerrainProxy>(
            proxy, [](TerrainProxy& value) noexcept { return value.terrainGuid; });
        CHECK(guid);
        return guid ? guid.Value() : Guid{};
    }

    // terrain의 edit layer GUID를 차례로 담는다.
    void LayersOf(ObjectHandle terrain, Array<Guid>& out) noexcept {
        out.Clear();
        CHECK(GetWorld().With<Terrain>(terrain, [&](Terrain& value) noexcept {
            for (const ObjectHandle layer : value.editLayers.View()) {
                CHECK(
                    GetWorld().With<TerrainEditLayer>(layer, [&](TerrainEditLayer& item) noexcept {
                        CHECK(out.TryPushBack(item.guid));
                    }));
            }
        }));
    }

    const TerrainInfo* InfoOf(const Guid& guid) noexcept {
        return editor.scene.Subsystem().FindInfo(guid);
    }

    // 두 칸의 병합된 높이다.
    void Heights(const Guid& guid, Array<uint16>& out) noexcept {
        REQUIRE(out.TryResize(PatchBothCount));
        TerrainDiscardChangeSink sink;
        auto edit = TerrainWorldEdit::Open(GetWorld(), guid, sink);
        REQUIRE(edit);
        REQUIRE(edit.Value().Data().ReadMergedHeights(PatchBoth, out.View()));
    }

    // brush나 패치가 가리키는 지형이다.
    template <class T>
    ObjectHandle TerrainOf(ObjectHandle object) noexcept {
        EntityRef ref(TerrainAllocator());
        CHECK(GetWorld().With<T>(object, [&](T& value) noexcept {
            auto made = value.TerrainRef().ToRef(TerrainAllocator());
            CHECK(made);
            if (made) {
                ref = Move(made.Value());
            }
        }));
        return GetWorld().Resolve(ref);
    }

    // proxy가 재저장 목록에 있는지다. 등록이 자리나 값을 고치면 든다.
    bool IsModified(const Guid& guid, ObjectHandle proxy) noexcept {
        const TerrainInfo* const info = InfoOf(guid);
        CHECK(info != nullptr);
        bool isListed = false;
        for (usize index = 0; info != nullptr && index < info->ModifiedProxyCount(); ++index) {
            isListed = isListed || info->ModifiedProxies()[index] == proxy;
        }

        return isListed;
    }

    template <class T>
    Guid LayerOf(ObjectHandle object) noexcept {
        auto layer =
            GetWorld().With<T>(object, [](T& value) noexcept { return value.EditLayer(); });
        CHECK(layer);
        return layer ? layer.Value() : Guid{};
    }

    // Actor의 패치다.
    ObjectHandle PatchOf(ObjectHandle actor) noexcept {
        Array<ObjectHandle> parts(TerrainAllocator());
        CHECK(GetWorld().With<Actor>(
            actor, [&](Actor& value) noexcept { CHECK(parts.TryAppend(value.Components())); }));
        for (const ObjectHandle part : parts) {
            if (GetWorld().With<TerrainPatchComponent>(part,
                                                       [](TerrainPatchComponent&) noexcept {})) {
                return part;
            }
        }

        return {};
    }

    EditorScene editor;
    TerrainBrushTypes types;
    OpsPaintTable paint;
    TerrainEditorMerge merge;
    PatchPlacer placer;
    // 마지막 복제의 사본이다.
    ObjectHandle copies[DuplicateMaxSources] = {};
    bool attached = false;
    bool ready = false;
};

bool DuplicateNearHeights(const Array<uint16>& left, const Array<uint16>& right) noexcept {
    bool near_ = left.Size() == right.Size() && !left.IsEmpty();
    for (usize index = 0; near_ && index < left.Size(); ++index) {
        near_ = PatchNear(left[index], right[index]);
    }

    return near_;
}

} // namespace

// 사본은 자기 GUID, region, layer를 갖는다. 편집 데이터는 같고 새 layer를 가리킨다. 원래 지형은
// 그대로다.
TEST(TerrainDuplicate_MakesSeparateTerrain) {
    DuplicateScene scene(false);
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    REQUIRE(scene.SetLabel(scene.Owner(), "Alps"));
    REQUIRE(scene.SetLabel(scene.Region(), "Alps_Region_X1_Y0"));
    REQUIRE(world.With<Terrain>(scene.Owner(), [&](Terrain& terrain) noexcept {
        TerrainPolyteGroup group(world.Objects().ObjectAllocator());
        return terrain.polyteGroups.TryPushBack(Move(group));
    }));
    REQUIRE(world.With<TerrainComponent>(
        scene.editor.scene.component, [](TerrainComponent& value) noexcept {
            TerrainComponentEditData& data = *value.EditData();
            data.neighborEdges.directions[0].terrainGuid = DuplicateNeighborGuid;
            CHECK(data.neighborEdges.directions[0].heights.TryPushBack(uint16{1}));
            TerrainBrushStageData base;
            base.layer = OpsLayerGuid(OpsBase);
            base.staleStates = TerrainMergeKind::Heightmap;
            TerrainBrushStageData upper;
            upper.layer = OpsLayerGuid(OpsUpper);
            upper.staleStates = TerrainMergeKind::Weightmap;
            CHECK(data.merged.brushStages.TryPushBack(Move(base)));
            CHECK(data.merged.brushStages.TryPushBack(Move(upper)));
        }));

    auto refusal = CheckActorDuplicate(world, scene.Region());
    CHECK(refusal && refusal.Value() == ActorDuplicateRefusal::ClassRefuses);
    const ObjectHandle alone[] = {scene.Region()};
    CHECK(!scene.Duplicate(alone));

    const ObjectHandle sources[] = {scene.Owner()};
    REQUIRE(scene.Duplicate(sources));
    const ObjectHandle copy = scene.copies[0];
    const Guid guid = scene.GuidOf(copy);
    CHECK(guid != Guid{} && guid != OpsTerrainGuid());
    CHECK(scene.GuidOf(scene.Owner()) == OpsTerrainGuid());
    CHECK(scene.LabelIs(copy, "Alps2"));

    const TerrainInfo* const info = scene.InfoOf(guid);
    REQUIRE(info != nullptr);
    CHECK(info->Owner() == copy);
    REQUIRE(info->RegionCount() == 1);
    const ObjectHandle region = info->RegionAt(0);
    CHECK(region != scene.Region());
    CHECK(scene.LabelIs(region, "Alps2_Region_X1_Y0"));
    CHECK(world.With<TerrainRegion>(region, [&](TerrainRegion& value) noexcept {
        auto ref = value.terrain.ToRef(TerrainAllocator());
        REQUIRE(ref);
        CHECK(world.Resolve(ref.Value()) == copy);
        CHECK((value.sectionBase == IntVec2{OpsQuads, 0}));
    }));
    const TerrainInfo* const original = scene.InfoOf(OpsTerrainGuid());
    REQUIRE(original != nullptr);
    CHECK(original->Owner() == scene.Owner());
    CHECK(original->RegionCount() == 1 && original->RegionAt(0) == scene.Region());
    // region은 이미 주인과 맞아 등록이 고칠 것이 없다. 비운 경계의 높이는 다시 병합한다.
    CHECK(!scene.IsModified(guid, region));
    CHECK(scene.editor.scene.Subsystem().HasMergeRequests(guid, TerrainMergeKind::Heightmap));
    CHECK(scene.editor.EditorWarnings() == 0 && scene.editor.EditorErrors() == 0);

    Array<Guid> layers(TerrainAllocator());
    scene.LayersOf(copy, layers);
    REQUIRE(layers.Size() == OpsLayerCount);
    Array<Guid> kept(TerrainAllocator());
    scene.LayersOf(scene.Owner(), kept);
    for (usize index = 0; index < OpsLayerCount; ++index) {
        CHECK(kept[index] == OpsLayerGuid(index));
        CHECK(layers[index] != OpsLayerGuid(index) && layers[index] != Guid{});
    }

    const uint16 expected[OpsLayerCount] = {OpsBaseHeight, TerrainHeightCodec::DefaultHeight,
                                            OpsUpperHeight};
    for (const IntVec2 cell : {IntVec2{0, 0}, IntVec2{1, 0}}) {
        CHECK(world.With<TerrainComponent>(
            info->FindComponent(cell), [&](TerrainComponent& value) noexcept {
                TerrainComponentEditData* const data = value.EditData();
                REQUIRE(data != nullptr);
                CHECK(data->Validate());
                CHECK(data->layers.Size() == OpsLayerCount);
                for (usize index = 0; index < OpsLayerCount; ++index) {
                    CHECK(data->FindLayer(OpsLayerGuid(index)) == nullptr);
                    TerrainEditLayerData* const layer = data->FindLayer(layers[index]);
                    REQUIRE(layer != nullptr);
                    CHECK(layer->heights[0] == expected[index]);
                    // 사본을 고쳐도 원래 지형은 그대로다.
                    layer->heights[0] = 1;
                }

                for (const TerrainNeighborEdge& edge : data->neighborEdges.directions) {
                    CHECK(edge.IsEmpty());
                }

                const Array<TerrainBrushStageData>& stages = data->merged.brushStages;
                CHECK(stages.Size() == (cell.x == 0 ? 2u : 0u));
                for (const TerrainBrushStageData& stage : stages) {
                    CHECK(stage.layer ==
                          layers[stage.staleStates == TerrainMergeKind::Heightmap ? OpsBase
                                                                                  : OpsUpper]);
                }
            }));
    }

    CHECK(world.With<TerrainComponent>(scene.editor.scene.component,
                                       [&](TerrainComponent& value) noexcept {
                                           const TerrainEditLayerData* const layer =
                                               value.EditData()->FindLayer(OpsLayerGuid(OpsBase));
                                           REQUIRE(layer != nullptr);
                                           CHECK(layer->heights[0] == OpsBaseHeight);
                                       }));
    CHECK(world.With<Terrain>(
        copy, [](Terrain& terrain) noexcept { CHECK(terrain.polyteGroups.IsEmpty()); }));
    CHECK(world.With<Terrain>(
        scene.Owner(), [](Terrain& terrain) noexcept { CHECK(terrain.polyteGroups.Size() == 1); }));

    // undo 하나가 region까지 없애고, redo는 같은 GUID로 되살린다.
    editor::TransactionHistory& history = scene.editor.History();
    for (uint32 round = 0; round < 2; ++round) {
        REQUIRE(history.Undo());
        CHECK(scene.InfoOf(guid) == nullptr);
        CHECK(original->RegionCount() == 1);
        REQUIRE(history.Redo());
        const TerrainInfo* const again = scene.InfoOf(guid);
        REQUIRE(again != nullptr);
        CHECK(again->Owner() == copy && again->RegionCount() == 1);
        Array<Guid> restored(TerrainAllocator());
        scene.LayersOf(copy, restored);
        REQUIRE(restored.Size() == OpsLayerCount);
        CHECK(restored[OpsUpper] == layers[OpsUpper]);
    }
}

// 사본의 edit layer는 높이, 높이 alpha, weight, 구멍이 모두 원래와 같고 GUID만 다르다. 지운 layer를
// 가리키는 낡은 brush 결과가 남아 있어도 복제한다.
TEST(TerrainDuplicate_KeepsEveryPlane) {
    DuplicateScene scene(false);
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    const ObjectHandle cells[] = {scene.editor.scene.component, scene.editor.scene.regionComponent};
    for (const ObjectHandle cell : cells) {
        OpsSetHeightAlpha(world, cell, OpsUpper, OpsUpperHeightAlpha);
        REQUIRE(world.With<TerrainComponent>(cell, [](TerrainComponent& value) noexcept {
            TerrainEditLayerData* const upper = value.EditData()->FindLayer(OpsLayerGuid(OpsUpper));
            REQUIRE(upper != nullptr);
            // 자리마다 다른 값이라 평면이 섞이거나 밀리면 드러난다.
            for (usize index = 0; index < upper->heights.Size(); ++index) {
                upper->heights[index] = static_cast<uint16>(OpsUpperHeight + index % 251);
            }

            for (TerrainEditLayerWeights& plane : upper->weights) {
                for (usize index = 0; index < plane.weights.Size(); ++index) {
                    plane.weights[index] = static_cast<uint8>(index % 253);
                }
            }

            TerrainBrushStageData lost;
            lost.layer = OpsMissingGuid();
            lost.staleStates = TerrainMergeKind::Heightmap;
            CHECK(value.EditData()->merged.brushStages.TryPushBack(Move(lost)));
        }));
    }

    const ObjectHandle sources[] = {scene.Owner()};
    REQUIRE(scene.Duplicate(sources));
    Array<Guid> layers(TerrainAllocator());
    scene.LayersOf(scene.copies[0], layers);
    const TerrainInfo* const info = scene.InfoOf(scene.GuidOf(scene.copies[0]));
    REQUIRE(info != nullptr && layers.Size() == OpsLayerCount);
    for (usize cell = 0; cell < 2; ++cell) {
        const ObjectHandle made = info->FindComponent(IntVec2{static_cast<int32>(cell), 0});
        CHECK(world.With<TerrainComponent>(cells[cell], [&](TerrainComponent& source) noexcept {
            CHECK(world.With<TerrainComponent>(made, [&](TerrainComponent& copy) noexcept {
                CHECK(copy.EditData()->Validate());
                for (usize index = 0; index < OpsLayerCount; ++index) {
                    const TerrainEditLayerData* const original =
                        source.EditData()->FindLayer(OpsLayerGuid(index));
                    const TerrainEditLayerData* const entry =
                        copy.EditData()->FindLayer(layers[index]);
                    REQUIRE(original != nullptr && entry != nullptr);
                    TerrainEditLayerData expected = OpsCloneEntry(*original);
                    expected.layerGuid = layers[index];
                    CHECK(SameEntry(*entry, expected));
                }

                const TerrainEditLayerData* const upper =
                    copy.EditData()->FindLayer(layers[OpsUpper]);
                CHECK(upper->FindWeights(EngineTerrainHoleLayerId) != nullptr);
                CHECK(upper->heightAlpha.Size() == OpsVertices);

                // 낡은 줄은 사본의 어느 layer도 가리키지 않는다. 다음 병합이 지운다.
                REQUIRE(copy.EditData()->merged.brushStages.Size() == 1);
                for (const Guid& layer : layers) {
                    CHECK(copy.EditData()->merged.brushStages[0].layer != layer);
                }
            }));
        }));
    }

    CHECK(scene.editor.EditorErrors() == 0);
}

// 돌리고 키운 지형을 소수의 자리에서 옮겨 복제해도 region의 자리가 주인과 정확히 맞아 등록이 고칠
// 것이 없다. 남은 병합은 사본에도 남고, 그 결과가 저장되도록 region을 재저장 목록에 넣는다.
TEST(TerrainDuplicate_KeepsRegionPlaces) {
    DuplicateScene scene(false);
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    const Transform place(Rotator<double>(0.0, 30.0, 0.0).ToQuaternion(),
                          Vec3d(12345.678, -987.123, 45.6), Vec3d(130.0, 130.0, 70.0));
    const auto rootOf = [&](ObjectHandle actor) noexcept {
        auto root =
            world.With<Actor>(actor, [](Actor& value) noexcept { return value.RootComponent(); });
        return root ? root.Value() : ObjectHandle{};
    };
    REQUIRE(world.With<SceneComponent>(rootOf(scene.Owner()), [&](SceneComponent& root) noexcept {
        return root.SetRelativeTransform(place);
    }));
    REQUIRE(AlignTerrainRegionTransform(world, scene.Owner(), scene.Region()));
    const ObjectHandle sources[] = {scene.Owner()};
    for (uint32 step = 1; step <= 16; ++step) {
        const Vec3d offset = Vec3d(100.1, 333.3, 7.7) * static_cast<double>(step);
        REQUIRE(scene.Duplicate(sources, offset));
        const Guid guid = scene.GuidOf(scene.copies[0]);
        REQUIRE(scene.InfoOf(guid) != nullptr && scene.InfoOf(guid)->RegionCount() == 1);
        CHECK(!scene.IsModified(guid, scene.InfoOf(guid)->RegionAt(0)));
        CHECK(
            world.With<SceneComponent>(rootOf(scene.copies[0]), [&](SceneComponent& root) noexcept {
                CHECK(root.RelativeTransform().translation == place.translation + offset);
            }));
        REQUIRE(scene.editor.History().Undo());
    }

    TerrainWorldSubsystem& subsystem = scene.editor.scene.Subsystem();
    CHECK(subsystem.RequestFullMerge(OpsTerrainGuid(), TerrainMergeKind::Weightmap));
    REQUIRE(scene.Duplicate(sources));
    const Guid pending = scene.GuidOf(scene.copies[0]);
    REQUIRE(scene.InfoOf(pending) != nullptr && scene.InfoOf(pending)->RegionCount() == 1);
    CHECK(subsystem.HasMergeRequests(pending, TerrainMergeKind::Weightmap));
    CHECK(scene.IsModified(pending, scene.InfoOf(pending)->RegionAt(0)));
}

// 사용자가 지은 region의 이름은 Actor 복제의 규칙대로다. 주인을 가리키지 않는 region은 함께
// 복제하지 않는다. 사본을 다시 복제할 수 있다.
TEST(TerrainDuplicate_RegionNamesAndOwners) {
    DuplicateScene scene(false);
    REQUIRE(scene.ready);
    REQUIRE(scene.SetLabel(scene.Owner(), "Alps"));
    REQUIRE(scene.SetLabel(scene.Region(), "North"));
    // region도 함께 골랐다. 한 번만 복제한다.
    const ObjectHandle both[] = {scene.Region(), scene.Owner()};
    REQUIRE(scene.Duplicate(both));
    CHECK(scene.LabelIs(scene.copies[0], "North2"));
    CHECK(scene.LabelIs(scene.copies[1], "Alps2"));
    const ObjectHandle first = scene.copies[1];
    const Guid firstGuid = scene.GuidOf(first);
    REQUIRE(scene.InfoOf(firstGuid) != nullptr);
    CHECK(scene.InfoOf(firstGuid)->RegionCount() == 1);
    CHECK(scene.GuidOf(scene.copies[0]) == firstGuid);

    const ObjectHandle again[] = {first};
    REQUIRE(scene.Duplicate(again));
    const Guid secondGuid = scene.GuidOf(scene.copies[0]);
    CHECK(secondGuid != firstGuid && secondGuid != OpsTerrainGuid());
    REQUIRE(scene.InfoOf(secondGuid) != nullptr);
    CHECK(scene.InfoOf(secondGuid)->RegionCount() == 1);

    REQUIRE(
        scene.GetWorld().With<TerrainRegion>(scene.Region(), [](TerrainRegion& region) noexcept {
            return region.terrain.Assign(EntityRef(TerrainAllocator()));
        }));
    const ObjectHandle owner[] = {scene.Owner()};
    REQUIRE(scene.Duplicate(owner));
    const TerrainInfo* const lone = scene.InfoOf(scene.GuidOf(scene.copies[0]));
    REQUIRE(lone != nullptr);
    CHECK(lone->RegionCount() == 0);
    CHECK(scene.editor.EditorErrors() == 0);
}

// 편집 기반의 할당이 어느 자리에서 실패해도 사본, 색인, 기록이 남지 않고 원래 지형은 그대로다.
TEST(TerrainDuplicate_AllocationFailuresLeaveNothing) {
    DuplicateScene scene(false);
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    editor::TransactionHistory& history = scene.editor.History();
    const auto actorCount = [&]() noexcept {
        usize count = 0;
        world.ForEachActor(
            [&](ObjectHandle actor) noexcept { count += world.IsPendingDestroy(actor) ? 0 : 1; });
        return count;
    };
    const usize actors = actorCount();
    const usize infos = scene.editor.scene.Subsystem().InfoCount();
    const usize undos = history.UndoCount();
    const ObjectHandle sources[] = {scene.Owner()};
    // 상한은 무한 반복을 막을 뿐이다.
    constexpr uint64 MaxAttempts = 5000;
    uint64 attempt = 1;
    bool done = false;
    for (; attempt < MaxAttempts && !done; ++attempt) {
        scene.copies[0] = {};
        bool made = false;
        bool failed = false;
        {
            TransactionScope scope(history, "Duplicate Terrain");
            scene.editor.failing.FailOnAttempt(attempt);
            const Result<void> result = editor::DuplicateActorsRecorded(
                history, world, sources, {.offset = DuplicateOffset},
                Span<ObjectHandle>(scene.copies, 1));
            failed = scene.editor.failing.Attempts() >= attempt;
            scene.editor.failing.DisableFailure();
            made = result.IsOk();
            CHECK(made || result.Error() == ErrorCode::OutOfMemory);
        }

        REQUIRE(world.Settle());
        // 실패를 넘기고 성공한 자리는 되돌린다. 실패가 없이 성공하면 모든 자리를 지났다.
        done = made && !failed;
        if (made && failed) {
            REQUIRE(history.Undo());
            REQUIRE(world.Settle());
        }

        if (!done) {
            CHECK(made || scene.copies[0].IsNull());
            CHECK(made || history.UndoCount() == undos);
            CHECK(actorCount() == actors);
            CHECK(scene.editor.scene.Subsystem().InfoCount() == infos);
        }
    }

    CHECK(done);
    CHECK(attempt > 10);
    CHECK(scene.editor.scene.Subsystem().InfoCount() == infos + 1);
    Array<Guid> layers(TerrainAllocator());
    scene.LayersOf(scene.Owner(), layers);
    REQUIRE(layers.Size() == OpsLayerCount);
    for (usize index = 0; index < OpsLayerCount; ++index) {
        CHECK(layers[index] == OpsLayerGuid(index));
    }

    const TerrainInfo* const source = scene.InfoOf(OpsTerrainGuid());
    REQUIRE(source != nullptr);
    CHECK(source->RegionCount() == 1);
}

// 지형 둘을 함께 복제하면 사본마다 GUID가 다르고, region은 자기 주인의 사본에 붙는다. undo 하나가
// 둘을 모두 없앤다.
TEST(TerrainDuplicate_TwoTerrainsTogether) {
    DuplicateScene scene(false);
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    const ObjectHandle single[] = {scene.Owner()};
    REQUIRE(scene.Duplicate(single));
    const ObjectHandle other = scene.copies[0];

    // 복제가 copies를 덮으므로 소스를 따로 둔다.
    const ObjectHandle pair[] = {other, scene.Owner()};
    REQUIRE(scene.Duplicate(pair, DuplicateOffset * 2.0));
    const ObjectHandle made[] = {scene.copies[0], scene.copies[1]};
    const Guid guids[] = {OpsTerrainGuid(), scene.GuidOf(other), scene.GuidOf(made[0]),
                          scene.GuidOf(made[1])};
    for (usize left = 0; left < 4; ++left) {
        for (usize right = left + 1; right < 4; ++right) {
            CHECK(guids[left] != guids[right]);
        }
    }

    for (usize index = 0; index < 2; ++index) {
        const TerrainInfo* const info = scene.InfoOf(guids[index + 2]);
        REQUIRE(info != nullptr);
        CHECK(info->Owner() == made[index]);
        REQUIRE(info->RegionCount() == 1);
        CHECK(world.With<TerrainRegion>(info->RegionAt(0), [&](TerrainRegion& value) noexcept {
            auto ref = value.terrain.ToRef(TerrainAllocator());
            REQUIRE(ref);
            CHECK(world.Resolve(ref.Value()) == made[index]);
        }));
    }

    // layer도 지형마다 새로 짓는다.
    Array<Guid> first(TerrainAllocator());
    Array<Guid> second(TerrainAllocator());
    scene.LayersOf(made[0], first);
    scene.LayersOf(made[1], second);
    REQUIRE(first.Size() == OpsLayerCount && second.Size() == OpsLayerCount);
    for (usize index = 0; index < OpsLayerCount; ++index) {
        CHECK(first[index] != second[index]);
    }

    REQUIRE(scene.editor.History().Undo());
    CHECK(scene.InfoOf(guids[2]) == nullptr && scene.InfoOf(guids[3]) == nullptr);
    CHECK(scene.InfoOf(guids[0]) != nullptr && scene.InfoOf(guids[1]) != nullptr);
    CHECK(scene.editor.EditorErrors() == 0);
}

// 함께 고른 패치는 사본에 붙고 앞뒤가 그대로라 땅의 모양이 같다. 고르지 않은 패치는 원래 지형에
// 남고, 사본에서는 그 결과가 지워진다.
TEST(TerrainDuplicate_Patches) {
    DuplicateScene scene(true);
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    editor::TransactionHistory& history = scene.editor.History();
    Array<uint16> bare(TerrainAllocator());
    scene.Heights(OpsTerrainGuid(), bare);
    ObjectHandle patches[2];
    {
        auto unrecorded = history.BeginUnrecorded();
        REQUIRE(unrecorded);
        REQUIRE(scene.placer.Prepare());
        // 앞의 것이 위다. 다시 정하면 뒤의 것(AcquireHighest)이 위로 온다.
        patches[0] = scene.placer.Add({.height = PatchLow, .priority = 1005.0});
        patches[1] = scene.placer.Add({.height = PatchHigh, .radius = 12.0, .priority = 1003.0});
        REQUIRE(!patches[0].IsNull() && !patches[1].IsNull());
        for (usize index = 0; index < 2; ++index) {
            REQUIRE(world.With<TerrainPatchComponent>(
                patches[index], [index](TerrainPatchComponent& patch) noexcept {
                    CHECK(patch.SetPriorityInitialization(
                        index == 0 ? TerrainPatchPriorityInitialization::KeepOriginal
                                   : TerrainPatchPriorityInitialization::AcquireHighest));
                    return patch.MarkPlaced();
                }));
        }

        scene.placer.Process(TerrainMergeKind::Heightmap | TerrainMergeKind::Weightmap);
    }

    Array<uint16> shaped(TerrainAllocator());
    scene.Heights(OpsTerrainGuid(), shaped);
    REQUIRE(!OpsSameHeights(shaped, bare));

    const ObjectHandle all[] = {scene.Owner(), world.GetOwningActor(patches[0]),
                                world.GetOwningActor(patches[1])};
    REQUIRE(scene.Duplicate(all));
    const ObjectHandle copy = scene.copies[0];
    Array<Guid> layers(TerrainAllocator());
    scene.LayersOf(copy, layers);
    const double priorities[] = {1005.0, 1003.0};
    for (usize index = 0; index < 2; ++index) {
        const ObjectHandle made = scene.PatchOf(scene.copies[index + 1]);
        REQUIRE(!made.IsNull());
        CHECK(scene.TerrainOf<TerrainPatchComponent>(made) == copy);
        CHECK(scene.TerrainOf<TerrainPatchComponent>(patches[index]) == scene.Owner());
        CHECK(scene.LayerOf<TerrainPatchComponent>(patches[index]) == scene.placer.layer);
        bool isOwn = false;
        for (const Guid& layer : layers) {
            isOwn = isOwn || layer == scene.LayerOf<TerrainPatchComponent>(made);
        }

        CHECK(isOwn);
        CHECK(world.With<TerrainPatchComponent>(made, [&](TerrainPatchComponent& patch) noexcept {
            CHECK(patch.Priority() == priorities[index]);
        }));
    }

    CHECK(scene.merge.PatchBindings().ProblemCount() == 0);
    Array<uint16> heights(TerrainAllocator());
    scene.Heights(scene.GuidOf(copy), heights);
    CHECK(DuplicateNearHeights(heights, shaped));
    scene.Heights(OpsTerrainGuid(), heights);
    CHECK(OpsSameHeights(heights, shaped));

    // undo와 redo 뒤에도 둘의 모양이 그대로다.
    const Guid copyGuid = scene.GuidOf(copy);
    REQUIRE(history.Undo());
    scene.merge.Tick();
    CHECK(scene.InfoOf(copyGuid) == nullptr);
    scene.Heights(OpsTerrainGuid(), heights);
    CHECK(OpsSameHeights(heights, shaped));
    REQUIRE(history.Redo());
    scene.merge.Tick();
    scene.Heights(copyGuid, heights);
    CHECK(DuplicateNearHeights(heights, shaped));

    // 지형만 고르면 패치는 따라오지 않는다.
    const ObjectHandle only[] = {scene.Owner()};
    REQUIRE(scene.Duplicate(only, DuplicateOffset * 2.0));
    scene.Heights(scene.GuidOf(scene.copies[0]), heights);
    CHECK(DuplicateNearHeights(heights, bare));
    scene.Heights(OpsTerrainGuid(), heights);
    CHECK(OpsSameHeights(heights, shaped));
    for (const ObjectHandle patch : patches) {
        CHECK(scene.TerrainOf<TerrainPatchComponent>(patch) == scene.Owner());
    }

    // 패치만 복제하면 원래 지형에 붙고 우선순위를 다시 정한다.
    const ObjectHandle patch[] = {world.GetOwningActor(patches[1])};
    REQUIRE(scene.Duplicate(patch, Vec3d::Zero()));
    const ObjectHandle lone = scene.PatchOf(scene.copies[0]);
    CHECK(scene.TerrainOf<TerrainPatchComponent>(lone) == scene.Owner());
    CHECK(scene.LayerOf<TerrainPatchComponent>(lone) == scene.placer.layer);
    CHECK(world.With<TerrainPatchComponent>(
        lone, [](TerrainPatchComponent& value) noexcept { CHECK(value.Priority() > 1005.0); }));
    CHECK(scene.editor.EditorErrors() == 0);
}

// 원 패치 컴포넌트만 같은 Actor 안에 복제하면 같은 지형의 같은 layer에 붙는 다른 패치다. 우선순위는
// 다시 정하고, 원래 패치를 꺼도 사본 혼자 같은 땅을 만든다. undo와 redo가 사본을 없애고 되살린다.
TEST(TerrainDuplicate_PatchComponentAlone) {
    DuplicateScene scene(true);
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    editor::TransactionHistory& history = scene.editor.History();
    ObjectHandle patch;
    {
        auto unrecorded = history.BeginUnrecorded();
        REQUIRE(unrecorded);
        REQUIRE(scene.placer.Prepare());
        patch = scene.placer.Add({.height = PatchHigh, .radius = 12.0, .priority = 1005.0});
        REQUIRE(!patch.IsNull());
        REQUIRE(world.With<TerrainPatchComponent>(
            patch, [](TerrainPatchComponent& value) noexcept { return value.MarkPlaced(); }));
        scene.placer.Process(TerrainMergeKind::Heightmap | TerrainMergeKind::Weightmap);
    }

    Array<uint16> shaped(TerrainAllocator());
    scene.Heights(OpsTerrainGuid(), shaped);
    ObjectHandle copies[1];
    {
        const ObjectHandle sources[] = {patch};
        TransactionScope scope(history, "Duplicate Component");
        REQUIRE(editor::DuplicateComponentsRecorded(history, world, sources, copies));
    }

    const ObjectHandle copy = copies[0];
    REQUIRE(!copy.IsNull());
    CHECK(copy != patch && world.GetOwningActor(copy) == world.GetOwningActor(patch));
    CHECK(scene.TerrainOf<TerrainPatchComponent>(copy) == scene.Owner());
    CHECK(scene.LayerOf<TerrainPatchComponent>(copy) == scene.placer.layer);
    const auto keyOf = [&](ObjectHandle object) noexcept {
        auto key = world.With<TerrainPatchComponent>(
            object, [](TerrainPatchComponent& value) noexcept { return value.PatchKey(); });
        CHECK(key);
        return key ? key.Value() : Guid{};
    };
    CHECK(keyOf(copy) != Guid{} && keyOf(copy) != keyOf(patch));
    CHECK(world.With<TerrainPatchComponent>(
        copy, [](TerrainPatchComponent& value) noexcept { CHECK(value.Priority() > 1005.0); }));
    CHECK(scene.merge.PatchBindings().ProblemCount() == 0);

    // 원래 패치를 끈 땅은 사본 혼자 만든 것이다.
    const auto enable = [&](bool isEnabled) noexcept {
        auto unrecorded = history.BeginUnrecorded();
        REQUIRE(unrecorded);
        CHECK(world.With<TerrainPatchComponent>(patch, [&](TerrainPatchComponent& value) noexcept {
            return value.SetPatchEnabled(isEnabled);
        }));
        CHECK(scene.merge.ProcessPending());
    };
    Array<uint16> heights(TerrainAllocator());
    enable(false);
    scene.Heights(OpsTerrainGuid(), heights);
    CHECK(DuplicateNearHeights(heights, shaped));
    enable(true);
    Array<uint16> both(TerrainAllocator());
    scene.Heights(OpsTerrainGuid(), both);

    REQUIRE(history.Undo());
    scene.merge.Tick();
    CHECK(!world.With<TerrainPatchComponent>(copy, [](TerrainPatchComponent&) noexcept {}));
    scene.Heights(OpsTerrainGuid(), heights);
    CHECK(OpsSameHeights(heights, shaped));
    REQUIRE(history.Redo());
    scene.merge.Tick();
    scene.Heights(OpsTerrainGuid(), heights);
    CHECK(OpsSameHeights(heights, both));
    CHECK(scene.editor.EditorErrors() == 0);
}

// 원래 지형의 크기를 바꿔도 사본의 패치와 brush는 사본에 남는다. layer의 GUID가 같으면 끌려간다.
TEST(TerrainDuplicate_ResizeLeavesCopy) {
    DuplicateScene scene(true);
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    ObjectHandle patch;
    ObjectHandle brush;
    {
        auto unrecorded = scene.editor.History().BeginUnrecorded();
        REQUIRE(unrecorded && scene.placer.Prepare());
        patch = scene.placer.Add({.height = PatchHigh});
        auto spawned = world.SpawnActor<TestTerrainBrush>();
        auto ref = world.MakeEntityRef(TerrainAllocator(), scene.Owner());
        REQUIRE(!patch.IsNull() && spawned && ref);
        brush = spawned.Value();
        REQUIRE(world.With<TestTerrainBrush>(brush, [&](TestTerrainBrush& value) noexcept {
            CHECK(value.SetTerrain(ref.Value()));
            CHECK(value.SetEditLayer(OpsLayerGuid(OpsUpper)));
            // 결과가 낡은 brush가 있으면 크기를 바꿀 수 없다. 여기서는 어디에 붙는지만 본다.
            CHECK(value.SetAffectsHeight(false));
            return value.MarkPlaced();
        }));
    }

    const ObjectHandle sources[] = {scene.Owner(), world.GetOwningActor(patch), brush};
    REQUIRE(scene.Duplicate(sources));
    const ObjectHandle copy = scene.copies[0];
    const ObjectHandle copyPatch = scene.PatchOf(scene.copies[1]);
    const ObjectHandle copyBrush = scene.copies[2];
    const Guid patchLayer = scene.LayerOf<TerrainPatchComponent>(copyPatch);
    const Guid brushLayer = scene.LayerOf<TerrainBrush>(copyBrush);
    Array<uint16> before(TerrainAllocator());
    scene.Heights(scene.GuidOf(copy), before);
    {
        auto unrecorded = scene.editor.History().BeginUnrecorded();
        REQUIRE(unrecorded);
        TerrainDiscardChangeSink discard;
        const TerrainResize resize{.subsectionSizeQuads = 31, .numSubsections = 1};
        REQUIRE(ResizeTerrain(world, OpsTerrainGuid(), resize, discard));
    }

    REQUIRE(world.Settle());
    scene.merge.Tick();
    CHECK(scene.InfoOf(OpsTerrainGuid()) == nullptr);
    CHECK(scene.TerrainOf<TerrainPatchComponent>(copyPatch) == copy);
    CHECK(scene.TerrainOf<TerrainBrush>(copyBrush) == copy);
    CHECK(scene.LayerOf<TerrainPatchComponent>(copyPatch) == patchLayer);
    CHECK(scene.LayerOf<TerrainBrush>(copyBrush) == brushLayer);
    CHECK(!(scene.TerrainOf<TerrainPatchComponent>(patch) == copy));
    Array<uint16> after(TerrainAllocator());
    scene.Heights(scene.GuidOf(copy), after);
    CHECK(OpsSameHeights(before, after));
}

// 함께 고른 brush는 사본의 같은 layer에 붙는다. 혼자 복제한 brush는 원래 지형에 남는다.
TEST(TerrainDuplicate_Brushes) {
    DuplicateScene scene(false);
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    auto brush = world.SpawnActor<TestTerrainBrush>();
    auto ref = world.MakeEntityRef(TerrainAllocator(), scene.Owner());
    REQUIRE(brush && ref);
    REQUIRE(world.With<TestTerrainBrush>(brush.Value(), [&](TestTerrainBrush& value) noexcept {
        CHECK(value.SetTerrain(ref.Value()));
        CHECK(value.SetEditLayer(OpsLayerGuid(OpsUpper)));
        return value.MarkPlaced();
    }));

    const ObjectHandle both[] = {brush.Value(), scene.Owner()};
    REQUIRE(scene.Duplicate(both));
    Array<Guid> layers(TerrainAllocator());
    scene.LayersOf(scene.copies[1], layers);
    REQUIRE(layers.Size() == OpsLayerCount);
    CHECK(scene.TerrainOf<TerrainBrush>(scene.copies[0]) == scene.copies[1]);
    CHECK(scene.LayerOf<TerrainBrush>(scene.copies[0]) == layers[OpsUpper]);
    CHECK(scene.TerrainOf<TerrainBrush>(brush.Value()) == scene.Owner());
    CHECK(scene.LayerOf<TerrainBrush>(brush.Value()) == OpsLayerGuid(OpsUpper));

    const ObjectHandle alone[] = {brush.Value()};
    REQUIRE(scene.Duplicate(alone));
    CHECK(scene.TerrainOf<TerrainBrush>(scene.copies[0]) == scene.Owner());
    CHECK(scene.LayerOf<TerrainBrush>(scene.copies[0]) == OpsLayerGuid(OpsUpper));
}

// 처리기가 도는 장면이다. 함께 고른 brush의 결과가 사본에 들고, 고르지 않으면 지워진다. 원래 지형의
// 결과는 다시 그리지 않는다.
TEST(TerrainDuplicate_BrushResults) {
    BrushRunScene scene;
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    editor::TransactionHistory& history = scene.editor.History();
    const ObjectHandle owner = scene.editor.scene.owner;
    const ObjectHandle brush = scene.AddRaise(OpsBase, DuplicateRaise);
    scene.Settle();
    REQUIRE(scene.IsFlat(BrushRunFlat + DuplicateRaise) && scene.IsCurrent(1));
    const uint32 rendered = scene.Rendered(brush);

    // 사본의 높이가 모두 expected이고 결과 행이 rows개인지다.
    const auto copyIs = [&](ObjectHandle copy, int32 expected, usize rows) noexcept {
        auto guid = world.With<Terrain>(
            copy, [](Terrain& terrain) noexcept { return terrain.terrainGuid; });
        const TerrainInfo* const info =
            guid ? scene.editor.scene.Subsystem().FindInfo(guid.Value()) : nullptr;
        if (info == nullptr) {
            return false;
        }

        auto same = world.With<TerrainComponent>(
            info->FindComponent(IntVec2()), [&](TerrainComponent& value) noexcept {
                const TerrainMergedData& merged = value.EditData()->merged;
                bool isSame =
                    merged.heights.Size() == OpsVertices && merged.brushStages.Size() == rows;
                for (const uint16 height : merged.heights) {
                    isSame = isSame && static_cast<int32>(height) == expected;
                }

                return isSame;
            });
        return same && same.Value();
    };
    const auto duplicate = [&](Span<const ObjectHandle> sources,
                               Span<ObjectHandle> copies) noexcept {
        TransactionScope scope(history, "Duplicate Terrain");
        return editor::DuplicateActorsRecorded(history, world, sources, {.offset = DuplicateOffset},
                                               copies)
            .IsOk();
    };

    const ObjectHandle both[] = {brush, owner};
    ObjectHandle copies[2];
    REQUIRE(duplicate(both, copies));
    // 시험 brush가 그리는 함수는 저장되는 값이 아니다.
    scene.Raise(copies[0], DuplicateRaise);
    scene.Settle();
    CHECK(copyIs(copies[1], BrushRunFlat + DuplicateRaise, 1));

    const ObjectHandle only[] = {owner};
    ObjectHandle bare[1];
    REQUIRE(duplicate(only, bare));
    scene.Settle();
    CHECK(copyIs(bare[0], BrushRunFlat, 0));

    CHECK(scene.IsFlat(BrushRunFlat + DuplicateRaise) && scene.IsCurrent(1));
    CHECK(scene.Rendered(brush) == rendered);
    CHECK(scene.Brushes().Failures().IsEmpty() && scene.editor.EditorErrors() == 0);
}

} // namespace rocks::test::terrain_editor::duplicate_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
