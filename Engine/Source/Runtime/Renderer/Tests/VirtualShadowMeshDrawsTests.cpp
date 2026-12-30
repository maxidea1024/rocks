#include "PolyteSceneBench.h"
#include "VirtualShadowCasterBench.h"

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <RenderData/SceneChangeList.h>
#include <Renderer/InstanceBatches.h>
#include <Renderer/Renderer.h>
#include <Renderer/VirtualShadowMeshDraws.h>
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
using virtual_shadow_test::CasterBench;

constexpr MeshPass ShadowPasses[] = {MeshPass::ShadowDepth, MeshPass::ShadowMaterial};

// 섹션이 둘인 정적 메시와 뼈대가 있는 메시의 번호다(0은 Polyte, 1은 섹션이 하나인 메시).
constexpr uint32 SplitMesh = 2;
constexpr uint32 SkinnedMesh = 3;

bool SameDraw(const InstanceBatch& left, const InstanceBatch& right) noexcept {
    return left.pass == right.pass && left.mesh == right.mesh && left.cull == right.cull &&
           left.material == right.material && left.section == right.section &&
           left.skinRow == right.skinRow && left.splineMesh == right.splineMesh;
}

struct MeshDrawsBench : CasterBench {
    MeshDrawsBench()
        : split(50.0), skinned(50.0, 2), draws(scene.allocator), screens(scene.allocator) {
        sections[0] = RenderMeshSection{0, 12};
        sections[1] = RenderMeshSection{12, 24};
        split.desc.sections = Span<const RenderMeshSection>(sections, 2);
        ready = scene.ready && lights.ready &&
                scene.meshes.Add(renderer_test::BoxMeshId(SplitMesh), split.desc).IsOk() &&
                scene.meshes.Add(renderer_test::BoxMeshId(SkinnedMesh), skinned.desc).IsOk();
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

    bool AddSplineMesh(uint32 index, RenderMaterialId material) {
        RenderInstanceAdd add = renderer_test::SplineAddOf(
            index, TranslationOf(0.0, 30.0 * index, 0.0), renderer_test::BentSpline(100.0f));
        add.desc.mesh = renderer_test::BoxMeshId(1);
        add.desc.sectionMaterials = Span<const RenderMaterialId>(&material, 1);
        SceneChangeList changes;
        changes.adds = Span<const RenderInstanceAdd>(&add, 1);
        return scene.Apply(changes);
    }

    // 두 광원의 물체를 모아 그리기를 만든다.
    bool Build(Span<const uint32> rows) {
        draws.Begin(Vec3d());
        const uint32 order[] = {lights.lamp, lights.sun};
        for (const uint32 light : order) {
            if (!Collect(light, rows) ||
                !draws.AddLight(lights.maps, light, 0, screens.View(), *casters)) {
                return false;
            }
        }

        return draws.Finish(scene.scene).IsOk();
    }

    // light(Lights의 번호)의 인스턴스 gpuRow가 draw에 몇 번 드는가다.
    uint32 CountOf(uint32 light, uint32 draw, uint32 gpuRow) const {
        uint32 found = 0;
        for (const VirtualShadowMeshCandidate& candidate : draws.Candidates()) {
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

    // 광원 light(Lights의 번호)의 모든 그리기가 rows로 만든 기준과 같은가다.
    bool MatchesReference(uint32 light, Span<const uint32> rows) {
        usize expected = 0;
        for (const MeshPass pass : ShadowPasses) {
            Array<uint32> indices(scene.allocator);
            Array<InstanceBatch> batches(scene.allocator);
            const auto undrawn = AppendInstanceBatches(scene.scene, scene.gpu, rows, pass, 4096,
                                                       scene.allocator, indices, batches);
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
        for (const VirtualShadowMeshCandidate& candidate : draws.Candidates()) {
            listed += candidate.light == light ? candidate.drawCount : 0u;
        }

        return expected != 0 && listed == expected;
    }

    renderer_test::BoxMesh split;
    renderer_test::SkinnedBoxMesh skinned;
    RenderMeshSection sections[2];
    VirtualShadowMeshDraws draws;
    Array<RenderViewResult> screens;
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
    for (const VirtualShadowMeshCandidate& candidate : bench.draws.Candidates()) {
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
    CHECK(bench.draws.Candidates().IsEmpty() && bench.draws.Draws().IsEmpty());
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

// 할당이 실패하면 결과가 비고, 다시 만들면 온전하다.
TEST(VirtualShadowMeshDraws_SurviveFailedAllocations) {
    MeshDrawsBench bench;
    REQUIRE(bench.ready);
    const RenderMaterialId mixed[] = {DrawMaterialId, PolyteSceneBench::MaskedId};
    REQUIRE(bench.AddMesh(0, SplitMesh, mixed) && bench.AddMirroredGroup(1, SplitMesh, mixed));
    REQUIRE(bench.scene.Apply() && bench.scene.Apply());
    const uint32 rows[] = {0, 1};
    REQUIRE(bench.Build(rows));
    const usize expected = bench.draws.Candidates().Size();
    REQUIRE(expected == 8);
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
                                            bench.screens.View(), *bench.casters);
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
        CHECK(draws.Candidates().Size() == expected / 2 && draws.Rows().Size() == 2);
    }

    CHECK(finished && failures >= 8);
}

} // namespace virtual_shadow_mesh_draws_tests_file
