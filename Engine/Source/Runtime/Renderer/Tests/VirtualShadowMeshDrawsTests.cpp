#include "InstanceLodBench.h"
#include "PolyteSceneBench.h"
#include "VirtualShadowCandidates.h"
#include "VirtualShadowCasterBench.h"

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <RenderData/RenderInstanceLods.h>
#include <RenderData/SceneChangeList.h>
#include <Renderer/GpuScene.h>
#include <Renderer/InstanceBatches.h>
#include <Renderer/InstanceLodSelection.h>
#include <Renderer/Renderer.h>
#include <Renderer/VirtualShadowMeshDraws.h>
#include <Renderer/VirtualShadowMeshReference.h>
#include <Shared/PolyteCullLayout.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 가상 그림자에 그릴 보통 메시의 그리기와 후보를 모으는 시험이다(Docs/Design/VirtualShadows 5.5절).
// 기준은 그림자 atlas가 쓰는 AppendInstanceBatches다: 같은 그리기에 같은 인스턴스가 들어야 한다.
// 어느 페이지에 그리는지는 GPU가 정하므로 Sandbox의 자기 시험이 본다.
using namespace rocks;
using namespace rocks::render;

namespace virtual_shadow_mesh_draws_tests_file {

using polyte_scene_test::PolyteSceneBench;
using renderer_test::DrawMaterialId;
using renderer_test::GroupUpdate;
using renderer_test::InstanceId;
using renderer_test::PlainInstanceFlags;
using renderer_test::TranslationOf;
using test::NFailAllocator;
using virtual_shadow_test::CandidatesOf;
using virtual_shadow_test::CasterBench;

constexpr MeshPass ShadowPasses[] = {MeshPass::ShadowDepth, MeshPass::ShadowMaterial};

// 섹션이 둘인 정적 메시, 뼈대가 있는 메시, 셋째 LOD로만 쓰는 메시의 번호다(0은 Polyte, 1은 섹션이
// 하나인 메시).
constexpr uint32 SplitMesh = 2;
constexpr uint32 SkinnedMesh = 3;
constexpr uint32 CoarseMesh = 4;

bool SameDraw(const InstanceBatch& left, const InstanceBatch& right) noexcept {
    return left.pass == right.pass && left.mesh == right.mesh && left.cull == right.cull &&
           left.material == right.material && left.section == right.section &&
           left.skinRow == right.skinRow && left.splineMesh == right.splineMesh;
}

struct MeshDrawsBench : CasterBench {
    explicit MeshDrawsBench(double lampRadius = 800.0)
        : CasterBench(GpuSceneGrowthRows, lampRadius), split(50.0), skinned(50.0, 2),
          draws(scene.allocator), candidates(scene.allocator), screens(scene.allocator),
          nearLods(scene.allocator), farLods(scene.allocator) {
        sections[0] = RenderMeshSection{0, 12};
        sections[1] = RenderMeshSection{12, 24};
        split.desc.sections = Span<const RenderMeshSection>(sections, 2);
        ready = scene.ready && lights.ready &&
                scene.meshes.Add(renderer_test::BoxMeshId(SplitMesh), split.desc).IsOk() &&
                scene.meshes.Add(renderer_test::BoxMeshId(SkinnedMesh), skinned.desc).IsOk() &&
                scene.meshes.Add(renderer_test::BoxMeshId(CoarseMesh), scene.mesh.desc).IsOk();
    }

    bool AddMesh(uint32 index, uint32 meshIndex, Span<const RenderMaterialId> materials,
                 uint32 flags = PlainInstanceFlags, double x = 0.0, bool mirrored = false) {
        const Mat4d scale = Mat4d::Scale(Vec3d(mirrored ? -1.0 : 1.0, 1.0, 1.0));
        RenderInstanceAdd add =
            renderer_test::InstanceAddOf(index, scale * TranslationOf(x, 30.0 * index, 0.0), flags,
                                         renderer_test::BoxMeshId(meshIndex));
        add.desc.sectionMaterials = materials;
        if (meshIndex == SkinnedMesh) {
            add.desc.kind = RenderInstanceKind::SkinnedMesh;
        }

        SceneChangeList changes;
        changes.adds = Span<const RenderInstanceAdd>(&add, 1);
        return scene.Apply(changes);
    }

    // 자리 다섯에 인스턴스가 셋(0, 2, 4)이고 자리 2가 뒤집힌 묶음이다.
    bool AddMirroredGroup(uint32 index, uint32 meshIndex, Span<const RenderMaterialId> materials) {
        GroupUpdate update(scene.allocator, InstanceId(index), renderer_test::GroupValues(5));
        update.Spawn(0, renderer_test::GroupLocalAt(0.0, 0.0, 0.0));
        update.Spawn(2, renderer_test::GroupLocal(Mat4d::Scale(Vec3d(-1.0, 1.0, 1.0))));
        update.Spawn(4, renderer_test::GroupLocalAt(60.0, 0.0, 0.0));
        RenderInstanceAdd add =
            renderer_test::GroupAddOf(index, TranslationOf(0.0, 30.0 * index, 0.0));
        add.desc.mesh = renderer_test::BoxMeshId(meshIndex);
        add.desc.sectionMaterials = materials;
        return scene.Apply(renderer_test::GroupChanges(update.View(), &add));
    }

    // LOD가 셋(메시 1, SplitMesh, CoarseMesh)인 묶음이다. X 0, 300, 690에 바로 선 것과 뒤집힌 것이
    // 하나씩 있고, 뒤의 둘은 둘째 chunk에 있다. nearLods에서는 0이 첫째, 300이 둘째, 690이 셋째
    // LOD이고 farLods에서는 0이 셋째, 690이 첫째다.
    bool AddLodGroup(uint32 index, RenderMaterialId second, RenderMaterialId third) {
        GroupUpdate update(scene.allocator, InstanceId(index), renderer_test::LodGroupValues(70));
        const uint32 slots[] = {0, 1, 5, 6, 68, 69};
        const double places[] = {0.0, 300.0, 690.0};
        for (uint32 number = 0; number < 6; ++number) {
            const Mat4d scale = Mat4d::Scale(Vec3d(number % 2 == 0 ? 1.0 : -1.0, 1.0, 1.0));
            update.Spawn(slots[number], renderer_test::GroupLocal(
                                            scale * TranslationOf(places[number / 2], 0.0, 0.0)));
        }

        const RenderMaterialId first = DrawMaterialId;
        const RenderMaterialId middle[] = {DrawMaterialId, second};
        const RenderInstanceLod lods[] = {
            {0, renderer_test::BoxMeshId(1), Span<const RenderMaterialId>(&first, 1), 1.0f},
            {2, renderer_test::BoxMeshId(SplitMesh), middle, 0.3f},
            {5, renderer_test::BoxMeshId(CoarseMesh), Span<const RenderMaterialId>(&third, 1),
             0.15f}};
        const RenderInstanceLods list{InstanceId(index), lods};
        RenderInstanceAdd add =
            renderer_test::GroupAddOf(index, TranslationOf(0.0, 30.0 * index, 0.0));
        add.desc.mesh = renderer_test::BoxMeshId(1);
        add.desc.sectionMaterials = Span<const RenderMaterialId>(&first, 1);
        SceneChangeList changes = renderer_test::GroupChanges(update.View(), &add);
        changes.instanceLods = Span<const RenderInstanceLods>(&list, 1);
        return scene.Apply(changes);
    }

    // 카메라 둘의 LOD를 고른다. 갱신이 끝난 뒤에 부른다.
    bool SelectLods() {
        const InstanceLodCamera near = renderer_test::LodCameraAt(-50.0);
        const InstanceLodCamera far = renderer_test::LodCameraAt(740.0);
        return nearLods
                   .Select(scene.scene, Span<const InstanceLodCamera>(&near, 1), 1, scene.frame,
                           scheduler, scene.allocator)
                   .IsOk() &&
               farLods
                   .Select(scene.scene, Span<const InstanceLodCamera>(&far, 1), 2, scene.frame,
                           scheduler, scene.allocator)
                   .IsOk();
    }

    bool AddSplineMesh(uint32 index, RenderMaterialId material) {
        RenderInstanceAdd add = renderer_test::SplineAddOf(
            index, TranslationOf(0.0, 30.0 * index, 0.0), renderer_test::BentSpline(100.0f));
        add.desc.mesh = renderer_test::BoxMeshId(1);
        add.desc.sectionMaterials = Span<const RenderMaterialId>(&material, 1);
        SceneChangeList changes;
        changes.adds = Span<const RenderInstanceAdd>(&add, 1);
        return scene.Apply(changes);
    }

    // 두 광원의 물체를 모아 그리기를 만든다. 전구가 앞이고, 각자 자기 LOD를 쓴다.
    bool Build(Span<const uint32> rows, const InstanceLodSelection* lampLods = nullptr,
               const InstanceLodSelection* sunLods = nullptr) {
        draws.Begin(Vec3d());
        const uint32 order[] = {lights.lamp, lights.sun};
        const InstanceLodSelection* const lods[] = {lampLods, sunLods};
        for (uint32 number = 0; number < 2; ++number) {
            if (!Collect(order[number], rows) ||
                !draws.AddLight(lights.maps, order[number], 0, screens.View(), *casters,
                                lods[number])) {
                return false;
            }
        }

        if (!draws.Finish(scene.scene)) {
            return false;
        }

        candidates = CandidatesOf(draws, scene.allocator);
        return true;
    }

    // 자리가 모두 찬 묶음이다. x를 따라 step(cm)마다 하나다.
    bool AddFullGroup(uint32 index, uint32 slotCount, double step = 6.0) {
        GroupUpdate update(scene.allocator, InstanceId(index),
                           renderer_test::GroupValues(slotCount));
        for (uint32 slot = 0; slot < slotCount; ++slot) {
            update.Spawn(slot, renderer_test::GroupLocalAt(step * slot, 0.0, 0.0));
        }

        RenderInstanceAdd add = renderer_test::GroupAddOf(index, TranslationOf(0.0, 0.0, 0.0));
        add.desc.mesh = renderer_test::BoxMeshId(1);
        const RenderMaterialId material = DrawMaterialId;
        add.desc.sectionMaterials = Span<const RenderMaterialId>(&material, 1);
        return scene.Apply(renderer_test::GroupChanges(update.View(), &add));
    }

    // light(Lights의 번호)의 인스턴스 gpuRow가 draw에 몇 번 드는가다.
    uint32 CountOf(uint32 light, uint32 draw, uint32 gpuRow) const {
        uint32 found = 0;
        for (const VirtualShadowMeshCandidate& candidate : candidates) {
            if (candidate.light != light ||
                (candidate.row & polyte_layout::PolyteRowMask) != gpuRow) {
                continue;
            }

            for (const uint32 listed :
                 draws.DrawLists().Slice(candidate.firstDraw, candidate.drawCount)) {
                found += listed == draw ? 1u : 0u;
            }
        }

        return found;
    }

    // 광원 light(Lights의 번호)의 모든 그리기가 rows와 lods로 만든 기준과 같은가다.
    bool MatchesReference(uint32 light, Span<const uint32> rows,
                          const InstanceLodSelection* lods = nullptr) {
        usize expected = 0;
        for (const MeshPass pass : ShadowPasses) {
            Array<uint32> indices(scene.allocator);
            Array<InstanceBatch> batches(scene.allocator);
            const auto undrawn =
                AppendInstanceBatches(scene.scene, scene.gpu, DrawRows(rows, nullptr, lods), pass,
                                      4096, scene.allocator, indices, batches);
            if (!undrawn || undrawn.Value() != 0) {
                return false;
            }

            for (const InstanceBatch& batch : batches) {
                uint32 draw = 0;
                while (draw < draws.Draws().Size() && !SameDraw(draws.Draws()[draw], batch)) {
                    ++draw;
                }

                for (uint32 index = 0; index < batch.count; ++index) {
                    if (CountOf(light, draw, indices[batch.offset + index]) != 1) {
                        return false;
                    }
                }

                expected += batch.count;
            }
        }

        // 기준에 없는 것이 더 들지 않았다.
        usize listed = 0;
        for (const VirtualShadowMeshCandidate& candidate : candidates) {
            listed += candidate.light == light ? candidate.drawCount : 0u;
        }

        return expected != 0 && listed == expected;
    }

    renderer_test::BoxMesh split;
    renderer_test::SkinnedBoxMesh skinned;
    RenderMeshSection sections[2];
    VirtualShadowMeshDraws draws;
    // Build가 draws를 편 것이다.
    Array<VirtualShadowMeshCandidate> candidates;
    Array<RenderViewResult> screens;
    InstanceLodSelection nearLods;
    InstanceLodSelection farLods;
    bool ready = false;
};

// 낱개, 섹션이 여럿, 양면, 마스크, 뒤집힌 것, 묶음, 스플라인, 스킨 메시가 섞인 장면이다. 두 광원
// 모두 atlas의 묶음과 같은 그리기에 같은 인스턴스가 든다.
TEST(VirtualShadowMeshDraws_MatchInstanceBatches) {
    MeshDrawsBench bench;
    REQUIRE(bench.ready);
    const RenderMaterialId plain[] = {DrawMaterialId};
    const RenderMaterialId masked[] = {PolyteSceneBench::MaskedId};
    const RenderMaterialId twoSided[] = {PolyteSceneBench::TwoSidedId};
    const RenderMaterialId mixed[] = {DrawMaterialId, PolyteSceneBench::MaskedId};
    const RenderMaterialId bothSides[] = {PolyteSceneBench::TwoSidedId,
                                          PolyteSceneBench::WorldOffsetId};
    REQUIRE(bench.AddMesh(0, 1, plain) && bench.AddMesh(1, 1, plain));
    REQUIRE(bench.AddMesh(2, 1, masked) && bench.AddMesh(3, 1, twoSided));
    REQUIRE(bench.AddMesh(4, SplitMesh, mixed) && bench.AddMesh(5, SplitMesh, bothSides));
    REQUIRE(bench.AddMesh(6, 1, plain, PlainInstanceFlags, 0.0, true));
    REQUIRE(bench.AddMesh(7, 1, plain, PlainInstanceFlags | RenderInstanceCastShadowTwoSided));
    REQUIRE(bench.AddMirroredGroup(8, 1, plain) && bench.AddMirroredGroup(9, SplitMesh, bothSides));
    REQUIRE(bench.AddSplineMesh(10, DrawMaterialId));
    REQUIRE(bench.AddMesh(11, SkinnedMesh, plain) && bench.AddMesh(12, SkinnedMesh, masked));
    REQUIRE(bench.scene.Apply() && bench.scene.Apply());
    const uint32 rows[] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12};
    REQUIRE(bench.Build(rows));
    REQUIRE(bench.draws.Lights().Size() == 2);
    CHECK(bench.MatchesReference(0, rows) && bench.MatchesReference(1, rows));
    CHECK(bench.draws.Lights()[0].firstMap == bench.lights.maps.FirstMap(bench.lights.lamp));
    CHECK(bench.draws.Lights()[1].firstMap == bench.lights.maps.FirstMap(bench.lights.sun));

    // 같은 그리기가 두 번 나오지 않고, 위치만 쓰는 것이 앞이다. 자리는 GPU가 정한다.
    const Span<const InstanceBatch> draws = bench.draws.Draws();
    bool materials = false;
    for (usize index = 0; index < draws.Size(); ++index) {
        for (usize other = 0; other < index; ++other) {
            CHECK(!SameDraw(draws[index], draws[other]));
        }

        CHECK(draws[index].offset == 0 && draws[index].count == 0);
        CHECK(!materials || draws[index].pass == MeshPass::ShadowMaterial);
        materials = draws[index].pass == MeshPass::ShadowMaterial;
    }

    CHECK(materials && draws[0].pass == MeshPass::ShadowDepth);

    // 행마다 드는 그리기의 목록이 남아 있다.
    const Span<const ShadowRowDraws> kept = bench.draws.Rows();
    REQUIRE(kept.Size() == 13);
    for (uint32 row = 0; row < kept.Size(); ++row) {
        CHECK(kept[row].row == row);
        CHECK(kept[row].uprightDraws.count + kept[row].mirroredDraws.count != 0);
    }
}

// 광원마다 자기 카메라가 고른 LOD로 그린다. 두 광원의 LOD가 달라도 한 번씩만 묶인다. 고르지 않는
// 광원은 첫 LOD다.
TEST(VirtualShadowMeshDraws_LightsUseTheirOwnLods) {
    MeshDrawsBench bench;
    REQUIRE(bench.ready);
    const RenderMaterialId plain[] = {DrawMaterialId};
    const RenderMaterialId mixed[] = {DrawMaterialId, PolyteSceneBench::MaskedId};
    // 낱개 물체는 묶음의 첫 GPU 행이 0이 아니게 하고, 묶음의 LOD와 같은 그리기를 쓴다.
    REQUIRE(bench.AddMesh(0, 1, plain) && bench.AddMesh(1, SplitMesh, mixed));
    REQUIRE(bench.AddLodGroup(2, PolyteSceneBench::MaskedId, PolyteSceneBench::TwoSidedId));
    REQUIRE(bench.AddLodGroup(3, PolyteSceneBench::TranslucentId, PolyteSceneBench::TranslucentId));
    REQUIRE(bench.AddMirroredGroup(4, 1, plain));
    REQUIRE(bench.scene.Apply() && bench.scene.Apply() && bench.SelectLods());
    REQUIRE(bench.nearLods.Groups().Size() == 2 && bench.nearLods.Groups()[0].lodMask == 7u);
    REQUIRE(bench.farLods.Groups().Size() == 2 && bench.farLods.Groups()[0].lodMask == 7u);
    const uint32 rows[] = {0, 1, 2, 3, 4};
    const InstanceLodSelection* const none = nullptr;
    const InstanceLodSelection* const choices[][2] = {{&bench.nearLods, &bench.farLods},
                                                      {&bench.nearLods, &bench.nearLods},
                                                      {none, &bench.farLods},
                                                      {none, none}};
    for (const auto& lods : choices) {
        REQUIRE(bench.Build(rows, lods[0], lods[1]));
        REQUIRE(bench.draws.Lights().Size() == 2);
        CHECK(bench.MatchesReference(0, rows, lods[0]));
        CHECK(bench.MatchesReference(1, rows, lods[1]));
        const Span<const InstanceBatch> draws = bench.draws.Draws();
        for (usize index = 0; index < draws.Size(); ++index) {
            for (usize other = 0; other < index; ++other) {
                CHECK(!SameDraw(draws[index], draws[other]));
            }
        }

        // (행, LOD)의 오름차순이고 같은 것이 없다. 반투명만 있는 LOD도 행은 남고 목록이 빈다.
        const Span<const ShadowRowDraws> kept = bench.draws.Rows();
        const bool selected = lods[0] != nullptr || lods[1] != nullptr;
        REQUIRE(kept.Size() == (selected ? 9u : 5u));
        for (usize index = 0; index < kept.Size(); ++index) {
            const ShadowRowDraws& row = kept[index];
            CHECK(index == 0 || kept[index - 1].row < row.row ||
                  (kept[index - 1].row == row.row && kept[index - 1].lod < row.lod));
            CHECK((row.uprightDraws.count + row.mirroredDraws.count == 0) ==
                  (row.row == 3 && row.lod == 2));
        }
    }
}

// 광원에 닿지 않는 인스턴스는 그 광원의 후보가 아니다. 그림자를 그릴 섹션이 없으면 후보가 없다.
TEST(VirtualShadowMeshDraws_LeavesOutWhatDrawsNothing) {
    MeshDrawsBench bench;
    REQUIRE(bench.ready);
    const RenderMaterialId plain[] = {DrawMaterialId};
    const RenderMaterialId translucent[] = {PolyteSceneBench::TranslucentId};
    REQUIRE(bench.AddMesh(0, 1, plain) && bench.AddMesh(1, 1, translucent));
    // 전구의 반지름(800) 밖이고 방향광의 가장 넓은 단계 안이다.
    REQUIRE(bench.AddMesh(2, 1, plain, PlainInstanceFlags, 900.0));
    REQUIRE(bench.scene.Add(3, DrawMaterialId));
    REQUIRE(bench.scene.Apply() && bench.scene.Apply());
    const uint32 rows[] = {0, 1, 2, 3};
    REQUIRE(bench.Build(rows));
    uint32 seen[2][4] = {};
    for (const VirtualShadowMeshCandidate& candidate : bench.candidates) {
        REQUIRE(candidate.light < 2 && candidate.maps != 0 && candidate.drawCount == 1);
        for (const uint32 row : rows) {
            const uint32 gpuRow = candidate.row & polyte_layout::PolyteRowMask;
            seen[candidate.light][row] += gpuRow == bench.scene.gpu.GpuRowOf(row) ? 1u : 0u;
        }
    }

    CHECK(seen[0][0] == 1 && seen[1][0] == 1);
    CHECK(seen[0][1] == 0 && seen[1][1] == 0);
    CHECK(seen[0][2] == 0 && seen[1][2] == 1);
    // Polyte가 그리는 물체는 여기에 들지 않는다.
    CHECK(seen[0][3] == 0 && seen[1][3] == 0);

    // 보통 메시가 없으면 모두 빈다.
    const uint32 polyteOnly[] = {3};
    REQUIRE(bench.Build(polyteOnly));
    CHECK(!bench.draws.HasWork() && bench.draws.Draws().IsEmpty());
    CHECK(bench.draws.Lights().IsEmpty() && bench.draws.Rows().IsEmpty());
}

// 그리기 거리를 재는 카메라는 화면의 카메라에서 잰 값이고 광원마다 자기 구간이다.
TEST(VirtualShadowMeshDraws_CamerasAreRelative) {
    MeshDrawsBench bench;
    REQUIRE(bench.ready);
    const RenderMaterialId plain[] = {DrawMaterialId};
    REQUIRE(bench.AddMesh(0, 1, plain) && bench.scene.Apply() && bench.scene.Apply());
    const uint32 rows[] = {0};
    const Vec3d camera(1.0e7, -2.0e7, 300.0);
    REQUIRE(bench.screens.TryEmplaceBack(bench.scene.allocator) &&
            bench.screens.TryEmplaceBack(bench.scene.allocator));
    bench.screens[0].view.cameraLocation = camera;
    bench.screens[1].view.cameraLocation = camera + Vec3d(100.0, -50.0, 25.0);
    VirtualShadowMeshDraws& draws = bench.draws;
    draws.Begin(camera);
    REQUIRE(bench.Collect(bench.lights.lamp, rows));
    REQUIRE(draws.AddLight(bench.lights.maps, bench.lights.lamp, 0, bench.screens.View(),
                           *bench.casters));
    REQUIRE(bench.Collect(bench.lights.sun, rows));
    REQUIRE(draws.AddLight(bench.lights.maps, bench.lights.sun, 1, bench.screens.View().Slice(1, 1),
                           *bench.casters));
    REQUIRE(draws.Finish(bench.scene.scene));
    REQUIRE(draws.Lights().Size() == 2 && draws.Cameras().Size() == 3);
    CHECK(draws.Lights()[0].firstCamera == 0 && draws.Lights()[0].cameraCount == 2);
    CHECK(draws.Lights()[1].firstCamera == 2 && draws.Lights()[1].cameraCount == 1);
    CHECK(draws.Cameras()[0].x == 0.0f && draws.Cameras()[0].z == 0.0f);
    const uint32 offset[] = {1, 2};
    for (const uint32 index : offset) {
        const shader::ShaderFloat3& value = draws.Cameras()[index];
        CHECK(value.x == 100.0f && value.y == -50.0f && value.z == 25.0f);
    }
}

// 꽉 찬 chunk는 인스턴스마다가 아니라 구간 하나로 올리고, 맵은 chunk마다 자기 것이다.
TEST(VirtualShadowMeshDraws_FullChunksTakeOneRun) {
    // 전구는 묶음 전체에 닿는다.
    MeshDrawsBench bench(3000.0);
    REQUIRE(bench.ready);
    const RenderMaterialId plain[] = {DrawMaterialId};
    REQUIRE(bench.AddMesh(0, 1, plain) && bench.AddFullGroup(1, 130, 20.0));
    REQUIRE(bench.scene.Apply() && bench.scene.Apply());
    const uint32 rows[] = {0, 1};
    REQUIRE(bench.Build(rows));
    CHECK(bench.MatchesReference(0, rows) && bench.MatchesReference(1, rows));
    const VirtualShadowMeshDrawView view = bench.draws.View();
    REQUIRE(!view.overflowed && bench.candidates.Size() == 2 * 131);
    // 광원마다 낱개 하나와 chunk 셋이다.
    CHECK(view.groups.Size() == 4);
    CHECK(view.batches.Size() == (bench.candidates.Size() + 63) / 64);
    CHECK(view.runs.Size() <= 2 * 4 + view.batches.Size() - 1);

    // 방향광의 단계 셋은 한쪽이 1024, 2048, 4096 cm다. 첫 chunk는 셋 모두에, 둘째(구의 가장 가까운
    // 점이 약 1226 cm)는 뒤의 둘에, 셋째(약 2477 cm)는 마지막 하나에 닿는다. casters에는 마지막으로
    // 모은 방향광의 chunk가 있다.
    const uint32 firstRow = bench.scene.gpu.GroupRowsOf(1).first;
    const Span<const VirtualShadowMeshChunk> chunks = bench.casters->MeshChunks();
    REQUIRE(chunks.Size() == 4);
    CHECK(chunks[1].maps == 7 && chunks[2].maps == 6 && chunks[3].maps == 4);
    CHECK((bench.BoundsMaps(bench.lights.sun, 1) & 1u) != 0);
    uint32 seen = 0;
    for (const VirtualShadowMeshCandidate& candidate : bench.candidates) {
        const uint32 slot = (candidate.row & polyte_layout::PolyteRowMask) - firstRow;
        if (candidate.light == 1 && slot < 130) {
            CHECK(candidate.maps == chunks[1 + slot / 64].maps);
            ++seen;
        }
    }

    CHECK(seen == 130);
}

// 구간이 한도를 넘으면 만들기는 성공하되 목록이 비고, 그 사실이 남는다. GPU가 그것을 보고 atlas로
// 돌아간다.
TEST(VirtualShadowMeshDraws_OverflowIsReported) {
    MeshDrawsBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.AddFullGroup(0, 130) && bench.scene.Apply() && bench.scene.Apply());
    const uint32 rows[] = {0};
    REQUIRE(bench.Collect(bench.lights.lamp, rows));
    const auto build = [&bench](VirtualShadowMeshDraws& draws) noexcept {
        draws.Begin(Vec3d());
        return draws.AddLight(bench.lights.maps, bench.lights.lamp, 0, bench.screens.View(),
                              *bench.casters) &&
               draws.Finish(bench.scene.scene);
    };
    VirtualShadowMeshDraws small(bench.scene.allocator, 2);
    REQUIRE(build(small));
    CHECK(small.HasWork() && small.View().overflowed);
    CHECK(small.View().batches.IsEmpty() && small.View().runs.IsEmpty() &&
          small.View().groups.IsEmpty());
    small.Begin(Vec3d());
    CHECK(!small.HasWork() && !small.View().overflowed);

    VirtualShadowMeshDraws enough(bench.scene.allocator, 3);
    REQUIRE(build(enough));
    CHECK(enough.HasWork() && !enough.View().overflowed && enough.View().runs.Size() == 3);
}

// 할당이 실패하면 결과가 비고, 다시 만들면 온전하다.
TEST(VirtualShadowMeshDraws_SurviveFailedAllocations) {
    MeshDrawsBench bench;
    REQUIRE(bench.ready);
    const RenderMaterialId mixed[] = {DrawMaterialId, PolyteSceneBench::MaskedId};
    REQUIRE(bench.AddMesh(0, SplitMesh, mixed) && bench.AddMirroredGroup(1, SplitMesh, mixed));
    REQUIRE(bench.AddLodGroup(2, PolyteSceneBench::MaskedId, DrawMaterialId));
    REQUIRE(bench.scene.Apply() && bench.scene.Apply() && bench.SelectLods());
    const uint32 rows[] = {0, 1, 2};
    REQUIRE(bench.Build(rows, &bench.nearLods, &bench.nearLods));
    const usize expected = bench.candidates.Size();
    REQUIRE(expected == 20);
    REQUIRE(bench.screens.TryEmplaceBack(bench.scene.allocator));
    REQUIRE(bench.Collect(bench.lights.lamp, rows));
    NFailAllocator allocator(bench.scene.allocator);
    bool finished = false;
    uint32 failures = 0;
    for (uint64 attempt = 1; attempt < 200 && !finished; ++attempt) {
        VirtualShadowMeshDraws draws(allocator);
        const auto run = [&]() noexcept -> Result<void> {
            draws.Begin(Vec3d());
            if (auto added = draws.AddLight(bench.lights.maps, bench.lights.lamp, 0,
                                            bench.screens.View(), *bench.casters, &bench.nearLods);
                !added) {
                return added;
            }

            return draws.Finish(bench.scene.scene);
        };
        allocator.FailOnAttempt(attempt);
        const Result<void> status = run();
        allocator.DisableFailure();
        finished = status.IsOk();
        failures += finished ? 0 : 1;
        CHECK(finished || status.Error() == ErrorCode::OutOfMemory);
        REQUIRE(run());
        CHECK(CandidatesOf(draws, bench.scene.allocator).Size() == expected / 2);
        CHECK(draws.Rows().Size() == 5);
    }

    CHECK(finished && failures >= 8);
}

} // namespace virtual_shadow_mesh_draws_tests_file
