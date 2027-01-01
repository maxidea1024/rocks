#include "InstanceLodBench.h"

#include <Base/InitializerList.h>
#include <Platform/PlatformMath.h>
#include <Renderer/InstanceLodSelection.h>
#include <TestSupport/Test.h>

// LOD를 고른 인스턴스 묶음의 그리기 목록과 장면 값 시험이다(Docs/Design/Renderer 55.8절 시험 9).
using namespace rocks;

namespace instance_lod_batch_tests_file {

using render::DrawRows;
using render::InstanceBatch;
using render::MeshPass;
using render::RenderInstanceLod;
using render::RenderMaterialId;
using render::SceneChangeList;
using renderer_test::GroupId;
using renderer_test::GroupLocalAt;
using renderer_test::GroupUpdate;
using renderer_test::InstanceLodBench;
using renderer_test::LodCameraAt;
using renderer_test::LodGroupValues;
using renderer_test::LodList;
using renderer_test::LodMeshIds;
using renderer_test::LodNumbers;
using renderer_test::LodSectionCounts;

namespace {

constexpr uint32 Rows[] = {0, 1};
constexpr uint32 LiveSlots[] = {0, 2, 3, 69};
// (−50, 0, 0)의 카메라에서 자리마다의 순번이다.
constexpr uint32 SlotOrders[] = {0, 0, 1, 2};
constexpr RenderMaterialId OtherId{SlotHandle{1, 1}};
constexpr RenderMaterialId OtherIds[] = {OtherId, OtherId};

DrawRows Selected(const InstanceLodBench& bench) noexcept {
    return DrawRows(Rows, nullptr, &bench.selection);
}

// 모든 자리를 고른 LOD의 모든 섹션으로 한 번씩만 그렸는가다.
bool DrawsChosenLodsOnce(const InstanceLodBench& bench) noexcept {
    bool matches = true;
    for (usize index = 0; index < 4; ++index) {
        for (uint32 order = 0; order < 3; ++order) {
            for (uint32 section = 0; section < LodSectionCounts[order]; ++section) {
                matches = matches && bench.DrawsOf(LiveSlots[index], LodMeshIds[order], section) ==
                                         (order == SlotOrders[index] ? 1u : 0u);
            }
        }
    }

    return matches;
}

} // namespace

// 인스턴스마다 고른 LOD 하나로 그린다. 후보 번호는 LOD와 무관하다. 판정표가 없으면 첫 LOD다.
TEST(InstanceLodBatch_DrawsEachInstanceOnce) {
    InstanceLodBench bench;
    REQUIRE(bench.ready && bench.Fill() && bench.SelectFrom(-50.0));
    auto undrawn = bench.Build(Selected(bench), MeshPass::PositionDepth);
    REQUIRE(undrawn && undrawn.Value() == 0);
    CHECK(DrawsChosenLodsOnce(bench) && bench.CandidatesMatch(Selected(bench)));
    // 첫 LOD의 앞면 묶음은 낱개 메시와 합치고, 뒤집힌 자리는 따로다. 둘째 LOD는 섹션이 둘이다.
    REQUIRE(bench.batches.Size() == 5 && bench.indices.Size() == 6);
    CHECK(bench.batches[0].mesh == LodMeshIds[0] && bench.batches[0].count == 2);
    CHECK(bench.batches[1].mesh == LodMeshIds[0] && bench.batches[1].count == 1);
    CHECK(bench.batches[0].cull != bench.batches[1].cull);
    CHECK(render::CountCandidates(bench.scene, Selected(bench)) == 5);

    REQUIRE(bench.Build(Rows, MeshPass::PositionDepth));
    REQUIRE(bench.batches.Size() == 2 && bench.indices.Size() == 5);
    for (const uint32 slot : LiveSlots) {
        CHECK(bench.DrawsOf(slot, LodMeshIds[0], 0) == 1);
    }

    CHECK(bench.CandidatesMatch(Rows));
}

// 보이는 chunk만 그리는 것과 함께 쓴다.
TEST(InstanceLodBatch_DrawsTheVisibleChunks) {
    InstanceLodBench bench;
    REQUIRE(bench.ready && bench.Fill() && bench.SelectFrom(-50.0));
    render::VisibleInstances visible(bench.allocator);
    REQUIRE(visible.groups.TryPushBack(render::VisibleInstanceGroup{0, 0, 1, 1}));
    REQUIRE(visible.chunks.TryPushBack(render::VisibleInstanceChunk{1, 0}));
    const DrawRows rows(Rows, &visible, &bench.selection);
    REQUIRE(bench.Build(rows, MeshPass::PositionDepth));
    CHECK(bench.indices.Size() == 2 && bench.DrawsOf(69, LodMeshIds[2], 0) == 1);
    CHECK(bench.CandidatesMatch(rows));
}

// velocity는 움직인 자리만 그 LOD로 그린다.
TEST(InstanceLodBatch_VelocityTakesMovingSlots) {
    InstanceLodBench bench;
    REQUIRE(bench.ready && bench.Fill());
    GroupUpdate moved(bench.allocator, GroupId(0), LodGroupValues(70));
    moved.Place(3, GroupLocalAt(301.0, 0.0, 0.0));
    REQUIRE(bench.ApplyUpdate(moved.View()) && bench.SelectFrom(-50.0));
    REQUIRE(bench.Build(Selected(bench), MeshPass::Velocity, true));
    CHECK(bench.indices.Size() == 2 && bench.CandidatesMatch(Selected(bench)));
    CHECK(bench.DrawsOf(3, LodMeshIds[1], 0) == 1 && bench.DrawsOf(3, LodMeshIds[1], 1) == 1);
}

// 상한을 넘으면 들어가는 데까지 그리고 나머지 수를 돌려준다.
TEST(InstanceLodBatch_CutsAtTheIndexLimit) {
    InstanceLodBench bench;
    REQUIRE(bench.ready && bench.Fill() && bench.SelectFrom(-50.0));
    auto undrawn = bench.Build(Selected(bench), MeshPass::PositionDepth, false, 4);
    REQUIRE(undrawn && undrawn.Value() == 2);
    CHECK(bench.indices.Size() == 4 && bench.CandidatesMatch(Selected(bench)));
}

// hit proxy 묶음은 LOD 번호(순번이 아니다)를 갖는다. LOD를 고르지 않은 행은 0이다.
TEST(InstanceLodBatch_HitProxyKnowsTheLod) {
    InstanceLodBench bench;
    REQUIRE(bench.ready && bench.Fill() && bench.SelectFrom(-50.0));
    REQUIRE(bench.Build(Selected(bench), MeshPass::HitProxy) && DrawsChosenLodsOnce(bench));
    // 같은 메시의 낱개 행과 묶음의 첫 LOD는 값이 달라 합치지 않는다.
    REQUIRE(bench.batches.Size() == 6);
    uint32 plain = 0;
    for (const InstanceBatch& batch : bench.batches) {
        if (batch.hitProxyLod == 0) {
            ++plain;
            CHECK(batch.count == 1 && bench.indices[batch.offset] == bench.gpu.GpuRowOf(1));
            continue;
        }

        for (uint32 order = 0; order < 3; ++order) {
            CHECK((batch.mesh == LodMeshIds[order]) ==
                  (batch.hitProxyLod == LodNumbers[order] + 1));
        }

        // hit proxy 묶음의 다른 값은 기본값이다.
        CHECK(batch.receivesDecals && !batch.castContactShadow && !batch.alphaHoldout);
    }

    CHECK(plain == 1);
    REQUIRE(bench.Build(Selected(bench), MeshPass::BasePass) && DrawsChosenLodsOnce(bench));
    for (const InstanceBatch& batch : bench.batches) {
        CHECK(batch.hitProxyLod == 0);
    }
}

// 간접 메시(53.14.7절)에는 LOD가 없다. 모든 자리를 그 메시로 한 번씩 그린다.
TEST(InstanceLodBatch_IndirectMeshDrawsEveryInstance) {
    InstanceLodBench bench;
    REQUIRE(bench.ready && bench.Fill() && bench.SelectFrom(-50.0));
    const render::RenderInstanceIndirectMesh indirect{
        GroupId(0), LodMeshIds[2], LodList().lods[2].sectionMaterials, {}};
    SceneChangeList changes;
    changes.indirectMeshes = Span<const render::RenderInstanceIndirectMesh>(&indirect, 1);
    REQUIRE(bench.Apply(changes));
    bench.ClearDraws();
    REQUIRE(render::AppendInstanceBatches(
        bench.scene, bench.gpu, DrawRows(Rows), MeshPass::BasePass, 1024, bench.allocator,
        bench.indices, bench.batches, false, nullptr, 0, nullptr, 0, nullptr, 0, true));
    for (const uint32 slot : LiveSlots) {
        CHECK(bench.DrawsOf(slot, LodMeshIds[2], 0) == 1);
        CHECK(bench.DrawsOf(slot, LodMeshIds[0], 0) == 0);
        CHECK(bench.DrawsOf(slot, LodMeshIds[1], 0) == 0);
    }

    // 화면은 그대로 고른 LOD를 그린다.
    REQUIRE(bench.Build(Selected(bench), MeshPass::BasePass) && DrawsChosenLodsOnce(bench));
}

// 묶음 하나가 정렬 단위이고 그 안은 LOD 순이다.
TEST(InstanceLodBatch_TranslucentGroupSortsAsOne) {
    SystemAllocator allocator;
    renderer_test::TestMaterialOptions options;
    options.blendMode = BlendMode::Translucent;
    const renderer_test::TestMaterial glass(allocator, options);
    InstanceLodBench bench;
    REQUIRE(bench.ready && glass.ready && bench.materials.table.Add(OtherId, glass.Desc()));
    LodList list;
    for (uint32 order = 0; order < 3; ++order) {
        list.lods[order].sectionMaterials =
            Span<const RenderMaterialId>(OtherIds, LodSectionCounts[order]);
    }

    REQUIRE(bench.Fill(list.View()) && bench.SelectFrom(-50.0));
    bench.ClearDraws();
    REQUIRE(render::AppendTranslucentBatches(
        bench.scene, bench.gpu, Selected(bench), MeshPass::Translucent, Vec3d(-50.0, 0.0, 0.0),
        1024, bench.allocator, bench.indices, bench.batches, &bench.candidates));
    REQUIRE(bench.batches.Size() == 6 && DrawsChosenLodsOnce(bench));
    // 묶음의 중심이 낱개보다 멀다.
    const uint32 expected[] = {0, 0, 1, 1, 2, 0};
    for (usize index = 0; index < 6; ++index) {
        CHECK(bench.batches[index].mesh == LodMeshIds[expected[index]]);
    }

    CHECK(bench.indices[bench.batches[5].offset] == bench.gpu.GpuRowOf(1));
}

// 래스터가 읽는 값은 모든 LOD를 합친 것이고, 첫 LOD만 그리는 쪽에는 그 LOD의 값이 따로 있다.
TEST(InstanceLodScene_MergesTheMaterialValues) {
    SystemAllocator allocator;
    renderer_test::TestMaterialOptions options;
    options.usesWpo = true;
    options.maxWorldPositionOffset = 50.0f;
    options.hasPixelAnimation = true;
    options.animatesPixelShape = true;
    options.usesDisplacement = true;
    options.displacement.magnitude = 8.0f;
    options.displacement.center = 0.25f;
    const renderer_test::TestMaterial moving(allocator, options);
    InstanceLodBench bench;
    REQUIRE(bench.ready && moving.ready && bench.materials.table.Add(OtherId, moving.Desc()));
    REQUIRE(bench.Fill());
    CHECK(!bench.scene.WorldOffsetActive(0) && bench.scene.BoundsPad(0) == 0.0f);
    CHECK(!bench.scene.AnimatesPixelShape(0));

    // 셋째 LOD만 쓰는 머티리얼이다.
    LodList list;
    list.lods[2].sectionMaterials = Span<const RenderMaterialId>(OtherIds, 1);
    REQUIRE(bench.SendLods(GroupId(0), list.View()));
    CHECK(bench.scene.WorldOffsetActive(0) && bench.scene.WorldOffsetExtent(0) == 50.0f);
    CHECK(bench.scene.HasPixelAnimation(0) && bench.scene.BoundsPad(0) == 56.0f);
    CHECK(bench.scene.AnimatesPixelShape(0));
    CHECK(!bench.scene.FirstLodWorldOffsetActive(0));
    CHECK(bench.scene.FirstLodWorldOffsetExtent(0) == 0.0f);
    CHECK(bench.scene.DirtyRows().Size() == 1);

    // 그 머티리얼만 바뀌어도 행이 따라간다.
    const uint64 revision = bench.scene.MaterialRevision(0);
    render::RenderMaterialUpdate update;
    update.id = OtherId;
    update.maxWorldPositionOffset = 50.0f;
    update.displacement.magnitude = 8.0f;
    update.displacement.center = 1.0f;
    bench.materials.table.ClearChanged();
    REQUIRE(bench.materials.table.Update(update));
    bench.scene.ApplyMaterialChanges(bench.materials, true);
    bench.materials.table.ClearChanged();
    CHECK(bench.scene.MaterialRevision(0) > revision && bench.scene.BoundsPad(0) == 58.0f);

    // 목록을 지우면 첫 LOD의 값만 남는다.
    REQUIRE(bench.SendLods(GroupId(0), {}));
    CHECK(!bench.scene.WorldOffsetActive(0) && !bench.scene.HasPixelAnimation(0));
    CHECK(!bench.scene.AnimatesPixelShape(0));
    CHECK(bench.scene.BoundsPad(0) == 0.0f && bench.scene.DrawLodCount(0) == 1);
}

// 목록을 바꾸면 모양이 바뀐 것이다. 순번이 같아도 메시가 다를 수 있다.
TEST(InstanceLodScene_ListsChangeTheShape) {
    InstanceLodBench bench;
    const LodList list;
    const RenderInstanceLod sparse[] = {list.lods[0], list.lods[2]};
    REQUIRE(bench.ready && bench.Fill(sparse) && bench.SelectFrom(-50.0));
    CHECK(bench.OrderOf(0, 3) == 0 && bench.OrderOf(0, 69) == 1);
    CHECK(bench.scene.LodDrawItems(0, 1)[0].mesh == LodMeshIds[2]);
    REQUIRE(bench.Apply(SceneChangeList{}));
    REQUIRE(bench.scene.ShapeFrame(0) < bench.frame);
    REQUIRE(bench.SendLods(GroupId(0), list.View()) && bench.SelectFrom(-50.0));
    CHECK(bench.scene.ShapeFrame(0) == bench.frame && bench.scene.DrawLodCount(0) == 3);
    CHECK(bench.OrderOf(0, 3) == 1 && bench.OrderOf(0, 69) == 2);
    CHECK(bench.scene.LodDrawItems(0, 1)[0].mesh == LodMeshIds[1]);
    REQUIRE(bench.Apply(SceneChangeList{}) && bench.SendLods(GroupId(0), {}));
    CHECK(bench.scene.ShapeFrame(0) == bench.frame);
}

// 자리마다의 값(random, custom data)은 깊이가 머티리얼을 읽을 때만 모양을 바꾼다. 셋째 LOD만
// masked여도 바뀐 것이다: 정적 그림자 캐시가 옛 구멍을 남기지 않는다.
TEST(InstanceLodScene_MaskedLodFollowsInstanceValues) {
    SystemAllocator allocator;
    renderer_test::TestMaterialOptions options;
    options.blendMode = BlendMode::Masked;
    options.usesOpacityMask = true;
    const renderer_test::TestMaterial masked(allocator, options);
    InstanceLodBench bench;
    REQUIRE(bench.ready && masked.ready && bench.materials.table.Add(OtherId, masked.Desc()));
    REQUIRE(bench.Fill());
    const auto sendRandom = [&](float random) noexcept {
        GroupUpdate update(allocator, GroupId(0), LodGroupValues(70));
        GroupUpdate::Push(update.randomSlots, 3u);
        GroupUpdate::Push(update.randoms, random);
        SceneChangeList changes;
        changes.instanceGroupUpdates =
            Span<const render::RenderInstanceGroupUpdate>(&update.View(), 1);
        return bench.Apply(changes);
    };
    REQUIRE(bench.Apply(SceneChangeList{}) && sendRandom(0.25f));
    CHECK(bench.scene.ShapeFrame(0) < bench.frame);

    LodList list;
    list.lods[2].sectionMaterials = Span<const RenderMaterialId>(OtherIds, 1);
    REQUIRE(bench.SendLods(GroupId(0), list.View()) && bench.Apply(SceneChangeList{}));
    REQUIRE(bench.scene.ShapeFrame(0) < bench.frame && sendRandom(0.75f));
    CHECK(bench.scene.ShapeFrame(0) == bench.frame);
}

// 행을 유지한 채 메시를 바꾸면 첫 LOD가 새 메시인 목록만 쓴다. 다른 목록은 남겨 두었다가 메시가
// 돌아오면 다시 쓴다.
TEST(InstanceLodScene_MeshUpdatesMatchTheList) {
    InstanceLodBench bench;
    REQUIRE(bench.ready && bench.Fill());
    const LodList list;
    const auto sendMesh = [&bench, &list](uint32 order,
                                          Span<const render::RenderInstanceLods> lists) noexcept {
        render::RenderInstanceMeshUpdate update;
        update.id = GroupId(0);
        update.mesh = LodMeshIds[order];
        update.sectionMaterials = list.lods[order].sectionMaterials;
        SceneChangeList changes;
        changes.meshUpdates = Span<const render::RenderInstanceMeshUpdate>(&update, 1);
        changes.instanceLods = lists;
        return bench.Apply(changes);
    };
    REQUIRE(sendMesh(2, {}));
    CHECK(bench.scene.DrawLodCount(0) == 1 && !bench.scene.SelectsInstanceLods(0));
    CHECK(bench.scene.LodDrawItems(0, 0)[0].mesh == LodMeshIds[2]);
    CHECK(bench.scene.InstanceLods().Lods(0).Size() == 3);

    REQUIRE(sendMesh(0, {}));
    CHECK(bench.scene.DrawLodCount(0) == 3 && bench.scene.SelectsInstanceLods(0));
    CHECK(bench.scene.LodDrawItems(0, 2)[0].mesh == LodMeshIds[2]);
    CHECK(bench.scene.ShapeFrame(0) == bench.frame);

    // 새 메시와 그 목록이 함께 왔다.
    const render::RenderInstanceLods coarser{GroupId(0),
                                             Span<const RenderInstanceLod>(&list.lods[1], 2)};
    REQUIRE(sendMesh(1, Span<const render::RenderInstanceLods>(&coarser, 1)));
    CHECK(bench.scene.DrawLodCount(0) == 2 && bench.scene.SelectsInstanceLods(0));
    CHECK(bench.scene.LodDrawItems(0, 1)[0].mesh == LodMeshIds[2]);
    CHECK(bench.scene.ContractViolations() == 0);
}

// 기다리는 섹션, 하늘 섹션, 메시와 머티리얼의 사용자는 모든 LOD를 세고 함께 놓는다.
TEST(InstanceLodScene_ReleasesWhatItCounts) {
    SystemAllocator allocator;
    renderer_test::TestMaterialOptions options;
    options.isSky = true;
    const renderer_test::TestMaterial sky(allocator, options);
    InstanceLodBench bench;
    REQUIRE(bench.ready && sky.ready && bench.materials.table.Add(OtherId, sky.Desc()));
    LodList list;
    list.lods[1].sectionMaterials = Span<const RenderMaterialId>(OtherIds, 2);
    REQUIRE(bench.Fill(list.View()));
    CHECK(bench.scene.HasSkySections() && bench.materials.table.UserCount(OtherId) == 2);
    CHECK(bench.meshes.UserCount(LodMeshIds[1]) == 1);

    // 판정 문맥을 잃으면 두 행의 모든 섹션이 기다린다.
    const auto setContext = [&bench](const render::RendererMaterialContext* context) noexcept {
        bench.materials.table.SetContext(context);
        bench.scene.ApplyMaterialChanges(bench.materials, false);
        bench.materials.table.ClearChanged();
    };
    setContext(nullptr);
    CHECK(bench.scene.WaitingSections() == 5 && !bench.scene.HasSkySections());
    const RenderInstanceLod sparse[] = {list.lods[0], list.lods[2]};
    REQUIRE(bench.SendLods(GroupId(0), sparse));
    CHECK(bench.scene.WaitingSections() == 3);
    CHECK(bench.materials.table.UserCount(OtherId) == 0);
    CHECK(bench.meshes.UserCount(LodMeshIds[1]) == 0);
    setContext(&bench.materials.context.context);
    CHECK(bench.scene.WaitingSections() == 0);
    REQUIRE(bench.SendLods(GroupId(0), list.View()));
    CHECK(bench.scene.HasSkySections());

    setContext(nullptr);
    const render::RenderInstanceId removed = GroupId(0);
    SceneChangeList changes;
    changes.removes = Span<const render::RenderInstanceId>(&removed, 1);
    REQUIRE(bench.Apply(changes));
    CHECK(bench.scene.WaitingSections() == 1);
    CHECK(bench.materials.table.UserCount(OtherId) == 0);
    CHECK(bench.meshes.UserCount(LodMeshIds[1]) == 0);
    CHECK(bench.meshes.UserCount(LodMeshIds[2]) == 0);
    setContext(&bench.materials.context.context);
    CHECK(!bench.scene.HasSkySections() && bench.scene.WaitingSections() == 0);
}

// 계약에 맞지 않는 목록은 버리고 앞의 목록을 남긴다.
TEST(InstanceLodScene_RefusesBrokenLists) {
    InstanceLodBench bench;
    REQUIRE(bench.ready && bench.Fill());
    LodList tooFar;
    tooFar.lods[2].lod = static_cast<uint32>(render::RenderMaxInstanceLods);
    LodList negative;
    negative.lods[1].screenSize = -0.1f;
    LodList notFinite;
    notFinite.lods[1].screenSize = platform::PlatformMath::Infinity<float>();
    const LodList good;
    REQUIRE(bench.scene.ContractViolations() == 0);
    REQUIRE(bench.SendLods(GroupId(0), tooFar.View()));
    REQUIRE(bench.SendLods(GroupId(0), negative.View()));
    REQUIRE(bench.SendLods(GroupId(0), notFinite.View()));
    // 가상 텍스처에 그리지 않는 낱개 메시는 목록을 받지 않는다.
    REQUIRE(bench.SendLods(GroupId(1), good.View()));
    CHECK(bench.scene.ContractViolations() == 4);
    CHECK(bench.scene.DrawLodCount(0) == 3 && bench.scene.InstanceLods().Lods(0).Size() == 3);
    CHECK(bench.scene.InstanceLods().Lods(1).IsEmpty());
}

} // namespace instance_lod_batch_tests_file
