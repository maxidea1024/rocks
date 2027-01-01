#include <Renderer/PolyteFallbackRows.h>

#include "PolyteSceneBench.h"

#include <Renderer/PolyteRowSource.h>
#include <Renderer/SceneInstance.h>
#include <Shared/GpuSceneLayout.h>
#include <TestSupport/Test.h>

// 보통 메시로 그린 까닭의 시험이다(Docs/Design/Polyte 6.5.2절).

using namespace rocks;
using namespace rocks::render;

namespace polyte_fallback_rows_tests_file {

using polyte_scene_test::PolyteSceneBench;
using renderer_test::DrawMaterialId;
using renderer_test::InstanceId;
using renderer_test::PlainInstanceFlags;
using Reason = PolyteFallbackReason;

PolyteFallbackInputs InputsOf(const PolyteSceneBench& bench, const DrawRows& rows,
                              bool viewDrawsPolyte = true) {
    return PolyteFallbackInputs{&bench.scene,  &bench.gpu, &bench.meshes,
                                &bench.polyte, rows,       viewDrawsPolyte};
}

uint32 CountOf(const PolyteFallbackRows& rows, Reason reason) {
    return rows.counts[static_cast<uint32>(reason)];
}

// 조건을 하나씩 깨면 그 이유가 나오고, 이유가 없는 행만 Polyte로 그린다.
TEST(PolyteFallback_ReasonsFollowTheConditions) {
    PolyteSceneBench bench;
    REQUIRE(bench.ready && bench.Add(0, DrawMaterialId));
    REQUIRE(bench.Add(1, DrawMaterialId, PlainInstanceFlags, 1));
    REQUIRE(bench.Add(2, DrawMaterialId, PlainInstanceFlags | RenderInstanceNoPolyte));
    REQUIRE(bench.Add(3, PolyteSceneBench::TranslucentId));
    REQUIRE(bench.Add(4, PolyteSceneBench::MaskedId));
    REQUIRE(bench.Add(5, PolyteSceneBench::MaskedId,
                      PlainInstanceFlags | RenderInstancePolyteForceMasked));
    REQUIRE(bench.AddSpline(6, DrawMaterialId));
    REQUIRE(bench.AddSpline(7, DrawMaterialId, PlainInstanceFlags | RenderInstanceNoPolyte));
    PolyteSettings settings = bench.polyte.Settings();
    settings.allowMasked = false;
    bench.polyte.SetSettings(settings);
    REQUIRE(bench.Apply());
    const Reason expected[] = {Reason::None,     Reason::NoData,   Reason::Component,
                               Reason::Material, Reason::Masked,   Reason::None,
                               Reason::None,     Reason::Component};
    const PolyteRowSource source(bench.scene, bench.gpu, bench.meshes, bench.polyte);
    for (uint32 row = 0; row < 8; ++row) {
        CHECK(source.FallbackReasonOf(row) == expected[row]);
        CHECK(source.Draws(row) == (expected[row] == Reason::None));
    }

    // 메시에 데이터가 없으면 머티리얼도 틀렸어도 데이터가 이유다.
    REQUIRE(bench.Assign(1, PolyteSceneBench::TranslucentId));
    CHECK(source.FallbackReasonOf(1) == Reason::NoData);
}

// 스킨 메시는 설정(render.polyte.skinned)이 켜져 있을 때만 Polyte다(8.1절). 컴포넌트가 끄면 그것이
// 이유다.
TEST(PolyteFallback_SkinnedMeshesFollowTheSetting) {
    constexpr uint32 Bones = 6;
    constexpr uint32 SkinnedMeshIndex = 2;
    SystemAllocator allocator;
    polyte_test::TestMesh sphere(allocator);
    polyte_test::MakeSphere(sphere, 24, 48, 1);
    polyte_test::TestSkin skin(allocator);
    skin.Fill(sphere, 4, Bones);
    polyte_streaming_test::StreamedMesh encoded(allocator);
    encoded.Build(sphere, 1, 1, &skin);
    polyte_streaming_test::PageSource pages(allocator, encoded);
    const RenderMeshPolyteDesc desc = encoded.Desc(&pages);
    renderer_test::SkinnedBoxMesh mesh(50.0, Bones);
    mesh.desc.polyte = &desc;

    PolyteSceneBench bench;
    REQUIRE(bench.ready);
    const RenderMeshId id = renderer_test::BoxMeshId(SkinnedMeshIndex);
    REQUIRE(bench.meshes.Add(id, mesh.desc).IsOk());
    REQUIRE(bench.polyte.TrackMesh(SkinnedMeshIndex, desc).IsOk());
    bench.meshes.SetPolyteRow(id, bench.polyte.RowOf(SkinnedMeshIndex), 0);

    RenderInstanceAdd adds[2] = {
        renderer_test::InstanceAddOf(0, renderer_test::TranslationOf(0.0), PlainInstanceFlags, id),
        renderer_test::InstanceAddOf(1, renderer_test::TranslationOf(200.0),
                                     PlainInstanceFlags | RenderInstanceNoPolyte, id)};
    for (RenderInstanceAdd& add : adds) {
        add.desc.kind = RenderInstanceKind::SkinnedMesh;
    }

    SceneChangeList changes;
    changes.adds = adds;
    REQUIRE(bench.Apply(changes));
    const auto reasonOf = [&bench](uint32 row) {
        return PolyteRowSource(bench.scene, bench.gpu, bench.meshes, bench.polyte)
            .FallbackReasonOf(row);
    };
    CHECK(reasonOf(0) == Reason::None && reasonOf(1) == Reason::Component);
    // GPU Scene 항목은 메시 행과 skin 레코드 자리(+ 1)를 갖는다.
    const shader::ShaderFloat4* entry = bench.gpu.UploadData().Data();
    CHECK(entry[GpuSceneWorldOffsetFloat4].z ==
          static_cast<float>(bench.polyte.RowOf(SkinnedMeshIndex) + 1));
    CHECK(entry[GpuSceneBoundsPadFloat4].y == static_cast<float>(bench.scene.SkinSlot(0) + 1));
    CHECK(entry[GpuSceneBoundsExtentFloat4].w == 0.0f);

    PolyteSettings settings = bench.polyte.Settings();
    settings.allowSkinned = false;
    bench.polyte.SetSettings(settings);
    REQUIRE(bench.Apply());
    CHECK(reasonOf(0) == Reason::Skinned && reasonOf(1) == Reason::Component);

    // 정적 메시에는 설정이 닿지 않는다.
    REQUIRE(bench.Add(3, DrawMaterialId));
    CHECK(reasonOf(3) == Reason::None);
    const RenderInstanceId removed[] = {InstanceId(0), InstanceId(1), InstanceId(3)};
    SceneChangeList removes;
    removes.removes = removed;
    REQUIRE(bench.Apply(removes));
    pages.CompleteAll();
}

// 라이트맵을 가진 인스턴스도 Polyte로 그린다(Renderer 30.8절). 라이트맵 행은 GPU Scene의 다음
// 행이고 인스턴스 행에는 Polyte 행이 있다. 스플라인 메시도 같다.
TEST(PolyteFallback_LightmapRowsDrawPolyte) {
    PolyteSceneBench bench;
    REQUIRE(bench.ready && bench.Add(0, PolyteSceneBench::LitId, PlainInstanceFlags, 0, 1,
                                     PolyteSceneBench::AtlasId(0)));
    const PolyteRowSource source(bench.scene, bench.gpu, bench.meshes, bench.polyte);
    REQUIRE(bench.AddSpline(1, PolyteSceneBench::LitId, PlainInstanceFlags,
                            PolyteSceneBench::AtlasId(1)));
    for (uint32 row = 0; row < 2; ++row) {
        CHECK(source.FallbackReasonOf(row) == Reason::None);
        CHECK(source.Draws(row));
        REQUIRE(bench.gpu.GpuRowOf(row) != NoGpuSceneRow);
        CHECK(bench.gpu.LightmapRowOf(row) == bench.gpu.GpuRowOf(row) + 1);
        shader::ShaderFloat4 entry[GpuSceneInstanceFloat4Count];
        PackGpuSceneEntry(bench.scene, row, bench.meshes, entry, bench.Sections());
        CHECK((static_cast<uint32>(entry[GpuSceneCurrentPositionFloat4].w) &
               GpuSceneInstanceFlagLightmap) != 0);
        CHECK(entry[GpuSceneWorldOffsetFloat4].z != 0.0f);
        CHECK(entry[GpuSceneWorldOffsetFloat4].w != 0.0f);
    }
}

// 루트 page가 없거나 렌더러가 Polyte를 끄면 그 이유다.
TEST(PolyteFallback_ReasonsFollowTheRenderer) {
    PolyteSceneBench bench;
    REQUIRE(bench.ready && bench.Add(0, DrawMaterialId));
    const auto reason = [&bench]() {
        return PolyteRowSource(bench.scene, bench.gpu, bench.meshes, bench.polyte)
            .FallbackReasonOf(0);
    };
    CHECK(reason() == Reason::None);
    bench.polyte.Streaming().Reset();
    CHECK(reason() == Reason::NotLoaded);
    bench.polyte.MarkUnavailable("test");
    REQUIRE(bench.Apply());
    CHECK(reason() == Reason::Off);
}

// 상자는 큰 것부터이고, 숨긴 행은 세지 않는다.
TEST(PolyteFallback_CollectsTheBoxes) {
    PolyteSceneBench bench;
    REQUIRE(bench.ready && bench.Add(0, DrawMaterialId));
    REQUIRE(bench.Add(1, DrawMaterialId, PlainInstanceFlags, 1));
    REQUIRE(bench.Add(2, PolyteSceneBench::TranslucentId));
    REQUIRE(bench.Add(3, DrawMaterialId, PlainInstanceFlags | RenderInstanceNoMainPass, 1));
    RenderInstanceTransform grown;
    grown.id = InstanceId(2);
    grown.localToWorld = Mat4d::Scale(Vec3d(3.0, 3.0, 3.0));
    SceneChangeList changes;
    changes.transforms = Span<const RenderInstanceTransform>(&grown, 1);
    REQUIRE(bench.Apply(changes));
    const uint32 rows[] = {1, 2, 3};
    PolyteFallbackRows out(bench.allocator);
    REQUIRE(CollectPolyteFallbacks(InputsOf(bench, rows), out).IsOk());
    REQUIRE(out.boxes.Size() == 2);
    CHECK(out.boxes[0].gpuRow == bench.gpu.GpuRowOf(2));
    CHECK(out.boxes[1].gpuRow == bench.gpu.GpuRowOf(1));
    CHECK(out.boxes[1].color == PolyteFallbackColorOf(Reason::NoData).ToPackedABGR());
    CHECK(CountOf(out, Reason::NoData) == 1 && CountOf(out, Reason::Material) == 1);

    // Polyte로 그릴 수 있는 행도 화면이 쓰지 않으면 보통 메시다.
    const uint32 all[] = {0, 1, 2};
    REQUIRE(CollectPolyteFallbacks(InputsOf(bench, all, false), out).IsOk());
    CHECK(out.boxes.Size() == 3 && CountOf(out, Reason::Off) == 3);
    CHECK(CountOf(out, Reason::NoData) == 0);
}

// 묶음은 그리는 인스턴스마다 상자 하나이고, 상자의 크기는 인스턴스의 것이다.
TEST(PolyteFallback_GroupsHaveABoxPerInstance) {
    PolyteSceneBench bench;
    REQUIRE(bench.ready && bench.Add(0, DrawMaterialId, PlainInstanceFlags, 1));
    REQUIRE(bench.AddGroup(1, PolyteSceneBench::TranslucentId, 70, 100.0) && bench.Apply());
    const uint32 rows[] = {0, 1};
    PolyteFallbackRows out(bench.allocator);
    REQUIRE(CollectPolyteFallbacks(InputsOf(bench, Span<const uint32>(rows)), out).IsOk());
    REQUIRE(out.boxes.Size() == 71);
    CHECK(CountOf(out, Reason::Material) == 70 && CountOf(out, Reason::NoData) == 1);
    // 크기가 모두 같아 GPU 행 순서다.
    for (uint32 slot = 0; slot < 70; ++slot) {
        CHECK(out.boxes[slot].gpuRow == bench.SlotRow(1, slot) ||
              out.boxes[slot + 1].gpuRow == bench.SlotRow(1, slot));
    }

    VisibleInstances only(bench.allocator);
    REQUIRE(only.SetOnly(1, 66).IsOk());
    const DrawRows chosen(Span<const uint32>(&rows[1], 1), &only);
    REQUIRE(CollectPolyteFallbacks(InputsOf(bench, chosen), out).IsOk());
    REQUIRE(out.boxes.Size() == 1 && CountOf(out, Reason::Material) == 1);
    CHECK(out.boxes[0].gpuRow == bench.SlotRow(1, 66));
}

// chunk가 거리의 경계에 걸쳐도 상자와 수는 그리는 인스턴스만이다. 직교 화면은 모두 그린다.
TEST(PolyteFallback_GroupsFollowTheDrawDistance) {
    PolyteSceneBench bench;
    REQUIRE(bench.ready && bench.AddGroup(0, PolyteSceneBench::TranslucentId, 10, 100.0));
    renderer_test::GroupUpdate limits(bench.allocator, InstanceId(0),
                                      renderer_test::GroupValues(10));
    limits.values.minDrawDistance = 150.0f;
    limits.values.fadeEndDistance = 550.0f;
    REQUIRE(bench.Apply(renderer_test::GroupChanges(limits.View())) && bench.Apply());
    const Vec3d camera = SceneInstanceWorldBounds(bench.scene, SceneInstance{0, 0}).origin;
    const uint32 rows[] = {0};
    PolyteFallbackInputs inputs = InputsOf(bench, Span<const uint32>(rows));
    inputs.distanceCamera = &camera;
    PolyteFallbackRows out(bench.allocator);
    REQUIRE(CollectPolyteFallbacks(inputs, out).IsOk());
    // 200, 300, 400, 500 cm다.
    REQUIRE(out.boxes.Size() == 4 && CountOf(out, Reason::Material) == 4);
    for (uint32 index = 0; index < 4; ++index) {
        CHECK(out.boxes[index].gpuRow == bench.SlotRow(0, 2 + index));
    }

    inputs.distanceCamera = nullptr;
    REQUIRE(CollectPolyteFallbacks(inputs, out).IsOk());
    CHECK(out.boxes.Size() == 10 && CountOf(out, Reason::Material) == 10);
}

// GPU 행을 아직 받지 못한 묶음도 낱개처럼 수에 든다.
TEST(PolyteFallback_CountsGroupsWithoutRows) {
    PolyteSceneBench bench;
    REQUIRE(bench.ready && bench.Add(0, DrawMaterialId, PlainInstanceFlags, 1));
    REQUIRE(bench.AddGroup(1, PolyteSceneBench::TranslucentId, 70, 100.0));
    GpuScene empty(bench.allocator, GpuSceneDesc{64, PolyteSceneBench::FrameSlots});
    PolyteFallbackInputs inputs = InputsOf(bench, DrawRows());
    const uint32 rows[] = {0, 1};
    inputs.rows = Span<const uint32>(rows);
    inputs.gpuScene = &empty;
    PolyteFallbackRows out(bench.allocator);
    REQUIRE(CollectPolyteFallbacks(inputs, out).IsOk());
    CHECK(out.boxes.IsEmpty());
    CHECK(CountOf(out, Reason::NoData) == 1 && CountOf(out, Reason::Material) == 70);
}

// 이유마다 색이 다르고, 그리지 못한 이유에는 이름이 있다.
TEST(PolyteFallback_ColorsAreDistinct) {
    for (uint32 a = 0; a < PolyteFallbackReasonCount; ++a) {
        const Reason first = static_cast<Reason>(a);
        CHECK((PolyteFallbackNameOf(first)[0] != 0) == (first != Reason::None));
        for (uint32 b = a + 1; b < PolyteFallbackReasonCount; ++b) {
            CHECK(PolyteFallbackColorOf(first) != PolyteFallbackColorOf(static_cast<Reason>(b)));
        }
    }
}

} // namespace polyte_fallback_rows_tests_file
