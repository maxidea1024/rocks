#include "RendererTestMaterials.h"

#include <Core/Math/Matrix4.h>
#include <Core/Memory/SystemAllocator.h>
#include <MaterialRuntime/MaterialConstantInputs.h>
#include <MaterialRuntime/MaterialRuntime.h>
#include <RenderData/RendererFramePacket.h>
#include <Renderer/GpuScene.h>
#include <Renderer/InstanceBatches.h>
#include <Renderer/InstanceCullLists.h>
#include <Renderer/RenderMeshTable.h>
#include <Renderer/RenderScene.h>
#include <Base/InitializerList.h>
#include <Renderer/DecalRendering.h>
#include <Renderer/RenderDecalTable.h>
#include <Renderer/RenderView.h>
#include <Renderer/Renderer.h>
#include <Shared/GpuSceneLayout.h>
#include <Task/WorkerScheduler.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// RS0b2 시험이다(Docs/Design/Renderer 23.4절): 적용 순서(다시 묶은 뒤 옛 머티리얼 제거, 사용 중
// 제거 거부), 머티리얼·section 판정, section 수 불일치 거부, Skip section이 모든 pass에서 빠짐,
// 양면·단면 컬 분리, 마스크 section의 머티리얼 velocity, 최대 WPO 변위와 bounds, 묶음 정렬 결정성,
// 렌더 lane 상수, 문맥·텍스처 변화의 다시 만들기.
using namespace rocks;

namespace render_material_tests_file {

// 렌더러가 모르는 shading model 번호다(UE MSM_PreintegratedSkin 자리 — Renderer 14.2절, RS9d3a 뒤
// 모든 정의 모델을 지원해 미지원 예로 비운 번호를 쓴다).
constexpr rocks::uint32 UnsupportedShadingModelBit = 3;

using render::DrawItemKey;
using render::MeshPass;
using render::RenderInstanceAdd;
using render::RenderInstanceId;
using render::RenderMaterialId;
using render::RenderMaterialReason;
using render::RenderMaterialVerdict;
using render::RenderMeshId;
using render::RenderScene;
using render::RenderSceneId;
using render::SceneChangeList;

constexpr RenderSceneId Scene{11, 1, 0};
constexpr uint32 FrameSlots = 2;

RenderInstanceId Instance(uint32 index, uint32 generation = 1) noexcept {
    return RenderInstanceId{SlotHandle{index, generation}};
}

RenderMaterialId Material(uint32 index, uint32 generation = 1) noexcept {
    return RenderMaterialId{SlotHandle{index, generation}};
}

constexpr RenderMeshId Mesh{SlotHandle{0, 1}};

// section 둘인 메시다(위치 stream 하나).
struct TwoSectionMesh {
    TwoSectionMesh() noexcept {
        stream.buffer = render::RenderBufferRef{SlotHandle{0, 1}};
        stream.stride = 12;
        sections[0] = render::RenderMeshSection{0, 36};
        sections[1] = render::RenderMeshSection{36, 36};
        desc.streams = Span<const render::RenderVertexStreamDesc>(&stream, 1);
        desc.indices.buffer = render::RenderBufferRef{SlotHandle{1, 1}};
        desc.sections = Span<const render::RenderMeshSection>(sections, 2);
        desc.bounds.extent = Vec3d(50.0, 50.0, 50.0);
        desc.bounds.sphereRadius = 86.6;
    }

    render::RenderVertexStreamDesc stream;
    render::RenderMeshSection sections[2];
    render::RenderMeshDesc desc;
};

render::RenderInstanceDesc InstanceWith(Span<const RenderMaterialId> materials,
                                        const Mat4d& localToWorld = Mat4d::Identity()) noexcept {
    render::RenderInstanceDesc desc;
    desc.mesh = Mesh;
    desc.localToWorld = localToWorld;
    desc.actorWorldPosition = localToWorld.GetTranslation();
    desc.sectionMaterials = materials;
    return desc;
}

// 머티리얼 테이블·메시 테이블·장면·GPU Scene 묶음이다(장면을 직접 적용한다).
struct Bench {
    Bench() noexcept
        : meshes(allocator), materials(allocator), scene(allocator, Scene),
          gpu(allocator, render::GpuSceneDesc{64, FrameSlots}) {
        materials.SetContext(&context.context);
        ready = meshes.Add(Mesh, mesh.desc).IsOk();
    }

    ~Bench() {
        scene.Clear(meshes, materials);
    }

    bool AddMaterial(RenderMaterialId id, const renderer_test::TestMaterial& material) noexcept {
        return material.ready && materials.Add(id, material.Desc()).IsOk();
    }

    bool Apply(const SceneChangeList& changes) noexcept {
        ++frame;
        // 렌더러와 같은 순서다(머티리얼 변화 반영 뒤 GPU Scene 갱신).
        bool applied = scene.ApplyInstanceChanges(changes, meshes, materials, frame).IsOk();
        scene.ApplyMaterialChanges(materials, true);
        materials.ClearChanged();
        applied = applied && gpu.Update(scene, meshes, frame).IsOk();
        gpu.MarkUploaded();
        return applied;
    }

    bool Add(Span<const RenderInstanceAdd> adds) noexcept {
        SceneChangeList changes;
        changes.adds = adds;
        return Apply(changes);
    }

    // pass의 묶음이다(가시 목록 = 살아 있는 모든 행).
    Array<render::InstanceBatch> Batches(MeshPass pass) noexcept {
        Array<uint32> rows(allocator);
        for (uint32 row = 0; row < scene.RowCount(); ++row) {
            if (scene.IsRowAlive(row)) {
                (void)rows.TryPushBack(row);
            }
        }

        Array<uint32> indices(allocator);
        Array<render::InstanceBatch> batches(allocator);
        (void)render::AppendInstanceBatches(scene, gpu, rows.View(), pass, 1024, allocator, indices,
                                            batches);
        return batches;
    }

    SystemAllocator allocator;
    TwoSectionMesh mesh;
    renderer_test::TestMaterialContext context;
    render::RenderMeshTable meshes;
    render::RenderMaterialTable materials;
    RenderScene scene;
    render::GpuScene gpu;
    uint64 frame = 0;
    bool ready = false;
};

// 시험 1(23.4절 적용 순서): 같은 packet에서 section을 다른 머티리얼로 다시 묶은 뒤 옛 머티리얼을
// 지울 수 있다. 사용 중인 머티리얼 제거는 계약 위반(무시 — 머티리얼은 남는다)이다. 인스턴스 제거와
// 그 머티리얼 제거도 같은 packet에서 된다.
TEST(RenderMaterial_ApplyOrderRebindThenRemove) {
    SystemAllocator allocator;
    WorkerScheduler scheduler(allocator);
    render::Renderer renderer(allocator, {&scheduler, FrameSlots});
    renderer_test::TestMaterialContext context;
    renderer.SetMaterialContext(&context.context);
    renderer_test::TestMaterial unlit(allocator, {});
    REQUIRE(unlit.ready);
    TwoSectionMesh mesh;
    const render::RenderMaterialAdd materialAdds[] = {{Material(0), unlit.Desc()},
                                                      {Material(1), unlit.Desc()}};
    const render::RenderMeshAdd meshAdds[] = {{Mesh, mesh.desc}};
    const RenderMaterialId first[] = {Material(0), Material(0)};
    const RenderInstanceAdd adds[] = {{Instance(0), InstanceWith(first)}};
    render::RendererFramePacket packet;
    packet.scene = Scene;
    packet.changes.materialAdds = materialAdds;
    packet.changes.meshAdds = meshAdds;
    packet.changes.adds = adds;
    REQUIRE(renderer.ApplyFrame(packet, 1));
    CHECK(renderer.Materials().UserCount(Material(0)) == 2);

    // 다시 묶고 같은 packet에서 옛 머티리얼을 지운다.
    const render::RenderMaterialAssignment rebind[] = {{Instance(0), 0, Material(1)},
                                                       {Instance(0), 1, Material(1)}};
    const RenderMaterialId removeFirst[] = {Material(0)};
    render::RendererFramePacket rebound;
    rebound.scene = Scene;
    rebound.changes.materialAssignments = rebind;
    rebound.changes.materialRemoves = removeFirst;
    REQUIRE(renderer.ApplyFrame(rebound, 2));
    CHECK(!renderer.Materials().Contains(Material(0)));
    CHECK(renderer.Materials().UserCount(Material(1)) == 2);
    CHECK(renderer.MaterialContractViolations() == 0);

    // 사용 중 제거는 무시된다.
    const RenderMaterialId removeSecond[] = {Material(1)};
    render::RendererFramePacket busy;
    busy.scene = Scene;
    busy.changes.materialRemoves = removeSecond;
    REQUIRE(renderer.ApplyFrame(busy, 3));
    CHECK(renderer.Materials().Contains(Material(1)));
    CHECK(renderer.MaterialContractViolations() == 1);

    // 인스턴스 제거(순서 4) 뒤 머티리얼 제거(순서 10)는 같은 packet에서 된다.
    const RenderInstanceId removes[] = {Instance(0)};
    render::RendererFramePacket cleared;
    cleared.scene = Scene;
    cleared.changes.removes = removes;
    cleared.changes.materialRemoves = removeSecond;
    REQUIRE(renderer.ApplyFrame(cleared, 4));
    CHECK(!renderer.Materials().Contains(Material(1)));
    CHECK(renderer.MaterialContractViolations() == 1);
}

// 시험 2: 머티리얼 판정(Draw, Skip — 미지원·컬렉션·손상·형식 artifact 없음·텍스처 Failed·묶음
// 불완전, Wait — 텍스처 Pending·문맥 없음)과 section 판정(머티리얼 없음은 Skip NoMaterial).
TEST(RenderMaterial_VerdictsAndSectionStates) {
    Bench bench;
    REQUIRE(bench.ready);
    renderer_test::TestMaterialOptions hair;
    hair.shadingModels = 1u << UnsupportedShadingModelBit;
    renderer_test::TestMaterialOptions collection;
    collection.usesCollection = true;
    renderer_test::TestMaterialOptions corrupt;
    corrupt.corrupt = true;
    renderer_test::TestMaterialOptions otherFormat;
    otherFormat.formatId = "OTHER_FORMAT";
    renderer_test::TestMaterialOptions textured;
    textured.usesTexture = true;
    renderer_test::TestMaterial unlit(bench.allocator, {});
    renderer_test::TestMaterial lit(bench.allocator, hair);
    renderer_test::TestMaterial collected(bench.allocator, collection);
    renderer_test::TestMaterial broken(bench.allocator, corrupt);
    renderer_test::TestMaterial missing(bench.allocator, otherFormat);
    renderer_test::TestMaterial texture(bench.allocator, textured);
    REQUIRE(bench.AddMaterial(Material(0), unlit));
    REQUIRE(bench.AddMaterial(Material(1), lit));
    REQUIRE(bench.AddMaterial(Material(2), collected));
    REQUIRE(bench.AddMaterial(Material(3), broken));
    REQUIRE(bench.AddMaterial(Material(4), missing));
    const auto verdict = [&](RenderMaterialId id) noexcept {
        return bench.materials.Find(id)->verdict;
    };
    const auto reason = [&](RenderMaterialId id) noexcept {
        return bench.materials.Find(id)->reason;
    };
    CHECK(verdict(Material(0)) == RenderMaterialVerdict::Draw);
    CHECK(reason(Material(1)) == RenderMaterialReason::Unsupported);
    CHECK(reason(Material(2)) == RenderMaterialReason::Collections);
    CHECK(reason(Material(3)) == RenderMaterialReason::Failed);
    CHECK(reason(Material(4)) == RenderMaterialReason::Failed);

    // 텍스처 상태: Pending은 Wait, 그 뒤 Ready면 RefreshWaiting이 Draw로, Failed는 Skip.
    bench.context.texture = render::RenderResourceState::Pending;
    REQUIRE(bench.AddMaterial(Material(5), texture));
    CHECK(verdict(Material(5)) == RenderMaterialVerdict::Wait);
    CHECK(reason(Material(5)) == RenderMaterialReason::PendingTexture);
    bench.context.texture = render::RenderResourceState::Ready;
    bench.materials.RefreshWaiting();
    CHECK(verdict(Material(5)) == RenderMaterialVerdict::Draw);
    bench.context.texture = render::RenderResourceState::Failed;
    bench.materials.SetContext(&bench.context.context);
    CHECK(reason(Material(5)) == RenderMaterialReason::Failed);
    bench.context.texture = render::RenderResourceState::Ready;

    // 묶음 불완전과 문맥 없음.
    bench.context.bundle = render::MaterialBundleState::Incomplete;
    bench.materials.SetContext(&bench.context.context);
    CHECK(reason(Material(0)) == RenderMaterialReason::Incomplete);
    bench.materials.SetContext(nullptr);
    CHECK(verdict(Material(0)) == RenderMaterialVerdict::Wait);
    CHECK(reason(Material(0)) == RenderMaterialReason::NoContext);
    bench.context.bundle = render::MaterialBundleState::Complete;
    bench.materials.SetContext(&bench.context.context);
    CHECK(verdict(Material(0)) == RenderMaterialVerdict::Draw);

    // section 판정: section 0 = Draw 머티리얼, section 1 = 머티리얼 없음.
    const RenderMaterialId sections[] = {Material(0), RenderMaterialId{}};
    const RenderInstanceAdd adds[] = {{Instance(0), InstanceWith(sections)}};
    REQUIRE(bench.Add(adds));
    REQUIRE(bench.scene.SectionStates(0).Size() == 2);
    CHECK(bench.scene.SectionStates(0)[0].verdict == RenderMaterialVerdict::Draw);
    CHECK(bench.scene.SectionStates(0)[1].verdict == RenderMaterialVerdict::Skip);
    CHECK(bench.scene.SectionStates(0)[1].reason == RenderMaterialReason::NoMaterial);
}

// Terrain 셰이더만 가진 머티리얼(지형 조합)은 그릴 수 있지만 메시 section은 엔진 기본 머티리얼로
// 바꾸고 이유를 남긴다. 엔진 기본 머티리얼은 메시의 대체라 메시 셰이더가 있어야 한다.
TEST(RenderMaterial_TerrainOnlyShaders) {
    Bench bench;
    REQUIRE(bench.ready);
    renderer_test::TestMaterialOptions fallbackOptions;
    fallbackOptions.shaderSet = 0x5B;
    renderer_test::TestMaterial fallback(bench.allocator, fallbackOptions);
    renderer_test::TestMaterialOptions combinationOptions;
    combinationOptions.shaderSet = 0x5C;
    renderer_test::TestMaterial combination(bench.allocator, combinationOptions);
    REQUIRE(bench.AddMaterial(Material(0), fallback));
    REQUIRE(bench.AddMaterial(Material(1), combination));
    REQUIRE(bench.materials.SetEngineDefault(Material(0)));
    const RenderMaterialId sections[] = {Material(0), Material(1)};
    const RenderInstanceAdd adds[] = {{Instance(0), InstanceWith(sections)}};
    REQUIRE(bench.Add(adds));
    CHECK(bench.materials.Find(Material(1))->meshReady &&
          bench.materials.Find(Material(1))->terrainReady);
    CHECK(bench.scene.SectionStates(0)[1].choice == render::SectionMaterialChoice::Own);

    bench.context.terrainOnlyBundle = bench.materials.Find(Material(1))->bundleId;
    REQUIRE(bench.context.terrainOnlyBundle != 0);
    bench.materials.SetContext(&bench.context.context);
    REQUIRE(bench.Apply(SceneChangeList{}));
    const render::RenderMaterial* terrainOnly = bench.materials.Find(Material(1));
    CHECK(terrainOnly->verdict == RenderMaterialVerdict::Draw && !terrainOnly->meshReady &&
          terrainOnly->terrainReady);
    CHECK(bench.scene.SectionStates(0)[0].choice == render::SectionMaterialChoice::Own);
    CHECK(bench.scene.SectionStates(0)[1].choice == render::SectionMaterialChoice::EngineDefault);
    CHECK(bench.scene.SectionStates(0)[1].reason == RenderMaterialReason::NoMeshShaders);
    for (const DrawItemKey& item : bench.scene.DrawItems(0)) {
        CHECK(item.material.IsNull() || item.material == Material(0));
    }

    // 두 정점 입력 셰이더가 다 없으면 불완전이다.
    bench.context.noTerrainBundle = bench.context.terrainOnlyBundle;
    bench.materials.SetContext(&bench.context.context);
    CHECK(bench.materials.Find(Material(1))->reason == RenderMaterialReason::Incomplete);
    CHECK(StringView(render::RenderMaterialReasonName(RenderMaterialReason::NoMeshShaders)) ==
          StringView("NoMeshShaders"));
}

// render target에 그릴 셰이더만 가진 머티리얼은 그릴 수 있지만 메시 section은 엔진 기본 머티리얼로
// 바꾼다(RenderTargetTexture 7.3절). UserInterface 머티리얼은 메시 셰이더를 묻지 않는다.
TEST(RenderMaterial_TargetDrawOnlyShaders) {
    Bench bench;
    REQUIRE(bench.ready);
    renderer_test::TestMaterialOptions fallbackOptions;
    fallbackOptions.shaderSet = 0x5B;
    renderer_test::TestMaterial fallback(bench.allocator, fallbackOptions);
    REQUIRE(bench.AddMaterial(Material(0), fallback));
    REQUIRE(bench.materials.SetEngineDefault(Material(0)));
    renderer_test::TestMaterialOptions quadOptions;
    quadOptions.shaderSet = 0x5C;
    renderer_test::TestMaterial quad(bench.allocator, quadOptions);
    REQUIRE(bench.AddMaterial(Material(1), quad));
    renderer_test::TestMaterialOptions uiOptions;
    uiOptions.shaderSet = 0x5D;
    uiOptions.domain = MaterialDomain::UserInterface;
    renderer_test::TestMaterial ui(bench.allocator, uiOptions);
    REQUIRE(bench.AddMaterial(Material(2), ui));
    renderer_test::TestMaterialOptions collectionOptions;
    collectionOptions.shaderSet = 0x5C;
    collectionOptions.usesCollection = true;
    renderer_test::TestMaterial collection(bench.allocator, collectionOptions);
    REQUIRE(bench.AddMaterial(Material(3), collection));
    const render::RenderMaterial* const quadMaterial = bench.materials.Find(Material(1));
    const render::RenderMaterial* const uiMaterial = bench.materials.Find(Material(2));
    CHECK(quadMaterial->meshReady && !quadMaterial->quadReady);
    // UI 셰이더가 없는 UserInterface 머티리얼은 불완전이다.
    CHECK(uiMaterial->reason == RenderMaterialReason::Incomplete);
    CHECK(!uiMaterial->meshReady && !uiMaterial->terrainReady && !uiMaterial->quadReady);

    bench.context.targetDrawOnlyBundle = quadMaterial->bundleId;
    REQUIRE(bench.context.targetDrawOnlyBundle != 0);
    bench.materials.SetContext(&bench.context.context);
    CHECK(quadMaterial->verdict == RenderMaterialVerdict::Draw && quadMaterial->quadReady);
    CHECK(!quadMaterial->meshReady && !quadMaterial->terrainReady && !quadMaterial->polyteShaders);
    // 컬렉션을 읽는 머티리얼은 셰이더가 있어도 그리지 않는다.
    CHECK(bench.materials.Find(Material(3))->reason == RenderMaterialReason::Collections);
    CHECK(!bench.materials.Find(Material(3))->quadReady);
    const RenderMaterialId sections[] = {Material(1), Material(2)};
    const RenderInstanceAdd adds[] = {{Instance(0), InstanceWith(sections)}};
    REQUIRE(bench.Add(adds));
    CHECK(bench.scene.SectionStates(0)[0].choice == render::SectionMaterialChoice::EngineDefault);
    CHECK(bench.scene.SectionStates(0)[0].reason == RenderMaterialReason::NoMeshShaders);
    CHECK(bench.scene.SectionStates(0)[1].choice == render::SectionMaterialChoice::EngineDefault);

    bench.context.targetDrawOnlyBundle = uiMaterial->bundleId;
    bench.materials.SetContext(&bench.context.context);
    REQUIRE(bench.Apply(SceneChangeList{}));
    CHECK(uiMaterial->verdict == RenderMaterialVerdict::Draw && uiMaterial->quadReady);
    CHECK(!uiMaterial->meshReady && !uiMaterial->terrainReady);
    CHECK(bench.scene.SectionStates(0)[0].choice == render::SectionMaterialChoice::Own);
    CHECK(bench.scene.SectionStates(0)[1].choice == render::SectionMaterialChoice::EngineDefault);
    CHECK(bench.scene.SectionStates(0)[1].reason == RenderMaterialReason::NotSurfaceDomain);
}

// Polyte 셰이더만 가진 머티리얼(지형의 Polyte 조합)은 RenderInstancePolyteOnly 행만 그린다. 보통
// 행은 엔진 기본 머티리얼로 바꾼다. 플래그가 바뀌면 다시 고른다.
TEST(RenderMaterial_PolyteOnlyShaders) {
    Bench bench;
    REQUIRE(bench.ready);
    renderer_test::TestMaterialOptions fallbackOptions;
    fallbackOptions.shaderSet = 0x5B;
    renderer_test::TestMaterial fallback(bench.allocator, fallbackOptions);
    renderer_test::TestMaterialOptions combinationOptions;
    combinationOptions.shaderSet = 0x5C;
    renderer_test::TestMaterial combination(bench.allocator, combinationOptions);
    renderer_test::TestMaterialOptions engineOptions;
    engineOptions.shaderSet = 0x5D;
    engineOptions.engineDefaultMaterial = true;
    renderer_test::TestMaterial engine(bench.allocator, engineOptions);
    REQUIRE(bench.AddMaterial(Material(0), fallback));
    REQUIRE(bench.AddMaterial(Material(1), combination));
    REQUIRE(bench.AddMaterial(Material(2), engine));
    REQUIRE(bench.materials.SetEngineDefault(Material(0)));
    bench.context.polyteOnlyBundle = bench.materials.Find(Material(1))->bundleId;
    REQUIRE(bench.context.polyteOnlyBundle != 0);
    bench.materials.SetContext(&bench.context.context);
    const render::RenderMaterial* const material = bench.materials.Find(Material(1));
    CHECK(material->verdict == RenderMaterialVerdict::Draw && material->polyteShaders);
    CHECK(!material->meshReady && !material->terrainReady);

    const RenderMaterialId sections[] = {Material(1), Material(1)};
    RenderInstanceAdd adds[] = {{Instance(0), InstanceWith(sections)},
                                {Instance(1), InstanceWith(sections)}};
    adds[1].desc.flags |= render::RenderInstancePolyteOnly;
    REQUIRE(bench.Add(adds));
    CHECK(bench.scene.SectionStates(0)[0].choice == render::SectionMaterialChoice::EngineDefault);
    CHECK(bench.scene.SectionStates(0)[0].reason == RenderMaterialReason::NoMeshShaders);
    CHECK(bench.scene.SectionStates(1)[0].choice == render::SectionMaterialChoice::Own);

    const uint32 plain = adds[0].desc.flags;
    const render::RenderInstanceFlagsUpdate swap[] = {
        {Instance(0), plain | render::RenderInstancePolyteOnly}, {Instance(1), plain}};
    SceneChangeList changes;
    changes.flagUpdates = swap;
    REQUIRE(bench.Apply(changes));
    CHECK(bench.scene.SectionStates(0)[0].choice == render::SectionMaterialChoice::Own);
    CHECK(bench.scene.SectionStates(1)[0].choice == render::SectionMaterialChoice::EngineDefault);

    // Polyte 셰이더가 없으면 그 행도 기본 머티리얼이고, 셰이더가 하나도 없는 묶음은 불완전이다.
    bench.context.polyteShaders = false;
    bench.materials.SetContext(&bench.context.context);
    REQUIRE(bench.Apply(SceneChangeList{}));
    CHECK(material->reason == RenderMaterialReason::Incomplete && !material->polyteShaders);
    CHECK(bench.scene.SectionStates(0)[0].choice == render::SectionMaterialChoice::EngineDefault);
    bench.context.polyteOnlyBundle = 0;
    bench.materials.SetContext(&bench.context.context);
    REQUIRE(bench.Apply(SceneChangeList{}));
    CHECK(material->meshReady && !material->polyteShaders);
    CHECK(bench.scene.SectionStates(0)[0].choice == render::SectionMaterialChoice::EngineDefault);
    CHECK(bench.scene.SectionStates(0)[0].reason == RenderMaterialReason::NoPolyteShaders);
    CHECK(StringView(render::RenderMaterialReasonName(RenderMaterialReason::NoPolyteShaders)) ==
          StringView("NoPolyteShaders"));

    // 엔진 기본 머티리얼은 메시의 대체라 Polyte 셰이더만으로는 불완전이다.
    bench.context.polyteShaders = true;
    CHECK(bench.materials.Find(Material(2))->verdict == RenderMaterialVerdict::Draw);
    bench.context.polyteOnlyBundle = bench.materials.Find(Material(2))->bundleId;
    bench.materials.SetContext(&bench.context.context);
    CHECK(bench.materials.Find(Material(2))->reason == RenderMaterialReason::Incomplete);
}

// 묶음 공급 상태(MaterialSystem 11.6절 MDS-3 세부 MDS7): 묶음이 완결이면 공급자 상태와 무관하게
// Draw다. 불완전이면 공급자가 Pending·Ready일 때 Compiling, Failed일 때 CompileFailed, Unknown일 때
// 지금 규칙 Incomplete다(모두 Skip — section은 엔진 기본 머티리얼).
TEST(RenderMaterial_BundleProvisionRules) {
    Bench bench;
    REQUIRE(bench.ready);
    renderer_test::TestMaterial unlit(bench.allocator, {});
    REQUIRE(bench.AddMaterial(Material(0), unlit));
    const auto judged = [&](render::MaterialBundleProvision provision) noexcept {
        bench.context.provision = provision;
        bench.materials.SetContext(&bench.context.context);
        return bench.materials.Find(Material(0));
    };
    CHECK(judged(render::MaterialBundleProvision::Failed)->verdict == RenderMaterialVerdict::Draw);
    bench.context.bundle = render::MaterialBundleState::Incomplete;
    for (const render::MaterialBundleProvision compiling :
         {render::MaterialBundleProvision::Pending, render::MaterialBundleProvision::Ready}) {
        const render::RenderMaterial* material = judged(compiling);
        CHECK(material->verdict == RenderMaterialVerdict::Skip &&
              material->reason == RenderMaterialReason::Compiling);
    }

    const render::RenderMaterial* failed = judged(render::MaterialBundleProvision::Failed);
    CHECK(failed->verdict == RenderMaterialVerdict::Skip &&
          failed->reason == RenderMaterialReason::CompileFailed);
    CHECK(judged(render::MaterialBundleProvision::Unknown)->reason ==
          RenderMaterialReason::Incomplete);
    CHECK(StringView(render::RenderMaterialReasonName(RenderMaterialReason::Compiling)) ==
          StringView("Compiling"));
    bench.context.bundle = render::MaterialBundleState::Complete;
    CHECK(judged(render::MaterialBundleProvision::Unknown)->verdict == RenderMaterialVerdict::Draw);
}

// 시험 3: section 머티리얼 수가 메시 section 수와 다르거나 살아 있지 않은 머티리얼이면 그 추가를
// 거부한다(계약 위반). 범위 밖 section 배정도 거부한다.
TEST(RenderMaterial_SectionContractViolations) {
    Bench bench;
    REQUIRE(bench.ready);
    renderer_test::TestMaterial unlit(bench.allocator, {});
    REQUIRE(bench.AddMaterial(Material(0), unlit));
    const RenderMaterialId one[] = {Material(0)};
    const RenderMaterialId dead[] = {Material(0), Material(9)};
    const RenderInstanceAdd adds[] = {{Instance(0), InstanceWith(one)},
                                      {Instance(1), InstanceWith(dead)}};
    REQUIRE(bench.Add(adds));
    CHECK(!bench.scene.IsAlive(Instance(0)) && !bench.scene.IsAlive(Instance(1)));
    CHECK(bench.scene.ContractViolations() == 2);
    CHECK(bench.materials.UserCount(Material(0)) == 0);

    const RenderMaterialId two[] = {Material(0), Material(0)};
    const RenderInstanceAdd good[] = {{Instance(2), InstanceWith(two)}};
    REQUIRE(bench.Add(good));
    const render::RenderMaterialAssignment outside[] = {{Instance(2), 2, Material(0)}};
    SceneChangeList changes;
    changes.materialAssignments = outside;
    REQUIRE(bench.Apply(changes));
    CHECK(bench.scene.ContractViolations() == 3);
    CHECK(bench.materials.UserCount(Material(0)) == 2);
}

// 시험 4: Draw가 아닌 section은 depth·velocity·base pass 모두에서 빠진다(23.4절 — 보이지 않는
// occluder·HZB·velocity 오염 방지).
TEST(RenderMaterial_SkipSectionLeavesEveryPass) {
    Bench bench;
    REQUIRE(bench.ready);
    renderer_test::TestMaterial unlit(bench.allocator, {});
    renderer_test::TestMaterialOptions hair;
    hair.shadingModels = 1u << UnsupportedShadingModelBit;
    renderer_test::TestMaterial lit(bench.allocator, hair);
    REQUIRE(bench.AddMaterial(Material(0), unlit));
    REQUIRE(bench.AddMaterial(Material(1), lit));
    const RenderMaterialId sections[] = {Material(0), Material(1)};
    const RenderInstanceAdd adds[] = {{Instance(0), InstanceWith(sections)}};
    REQUIRE(bench.Add(adds));
    // section 0만 항목이 있다(위치 전용 depth·velocity·base pass·그림자 depth·Wireframe·HitProxy —
    // 26.5절, 42.5c절 RN6c, 49.4절 SP-RN2a).
    REQUIRE(bench.scene.DrawItems(0).Size() == 6);
    for (const DrawItemKey& item : bench.scene.DrawItems(0)) {
        CHECK(item.section == 0);
    }

    for (const MeshPass pass : {MeshPass::PositionDepth, MeshPass::Velocity, MeshPass::BasePass,
                                MeshPass::MaterialDepth}) {
        const Array<render::InstanceBatch> batches = bench.Batches(pass);
        for (const render::InstanceBatch& batch : batches) {
            CHECK(batch.section == 0);
        }

        CHECK(batches.Size() == (pass == MeshPass::MaterialDepth ? 0u : 1u));
    }
}

// 시험 5: 양면 section과 단면 section인 메시는 위치 전용 depth 묶음이 컬마다 따로다(None·Back).
// base pass 키는 section 머티리얼을 담는다.
TEST(RenderMaterial_CullSplitsTwoSidedSections) {
    Bench bench;
    REQUIRE(bench.ready);
    renderer_test::TestMaterialOptions twoSidedOptions;
    twoSidedOptions.twoSided = true;
    renderer_test::TestMaterial twoSided(bench.allocator, twoSidedOptions);
    renderer_test::TestMaterial oneSided(bench.allocator, {});
    REQUIRE(bench.AddMaterial(Material(0), twoSided));
    REQUIRE(bench.AddMaterial(Material(1), oneSided));
    const RenderMaterialId sections[] = {Material(0), Material(1)};
    const RenderInstanceAdd adds[] = {
        {Instance(0), InstanceWith(sections)},
        {Instance(1), InstanceWith(sections, Mat4d::Scale(Vec3d(-1.0, 1.0, 1.0)))}};
    REQUIRE(bench.Add(adds));
    const Array<render::InstanceBatch> depth = bench.Batches(MeshPass::PositionDepth);
    // 양면 section은 두 인스턴스가 한 묶음(None), 단면 section은 행렬식마다(Back·Front).
    REQUIRE(depth.Size() == 3);
    CHECK(depth[0].cull == graphics::CullMode::None && depth[0].section == 0 &&
          depth[0].count == 2);
    CHECK(depth[1].cull == graphics::CullMode::Back && depth[1].section == 1 &&
          depth[1].count == 1);
    CHECK(depth[2].cull == graphics::CullMode::Front && depth[2].section == 1 &&
          depth[2].count == 1);
    const Array<render::InstanceBatch> base = bench.Batches(MeshPass::BasePass);
    REQUIRE(base.Size() == 3);
    CHECK(base[0].material == Material(0) && base[1].material == Material(1));
}

// 시험 6: 마스크 section은 머티리얼 depth와 머티리얼 velocity로 간다(53.5절 FU5).
TEST(RenderMaterial_MaskedSectionUsesMaterialVelocity) {
    Bench bench;
    REQUIRE(bench.ready);
    renderer_test::TestMaterialOptions maskedOptions;
    maskedOptions.blendMode = BlendMode::Masked;
    maskedOptions.usesOpacityMask = true;
    renderer_test::TestMaterial masked(bench.allocator, maskedOptions);
    renderer_test::TestMaterial opaque(bench.allocator, {});
    REQUIRE(bench.AddMaterial(Material(0), masked));
    REQUIRE(bench.AddMaterial(Material(1), opaque));
    const RenderMaterialId sections[] = {Material(0), Material(1)};
    const RenderInstanceAdd adds[] = {{Instance(0), InstanceWith(sections)}};
    REQUIRE(bench.Add(adds));
    const Span<const DrawItemKey> items = bench.scene.DrawItems(0);
    // 마스크 section의 그림자는 머티리얼 그림자 depth다(26.5절 — 마스크·WPO).
    // section마다 여섯이다(HitProxy 포함 — 49.4절 SP-RN2a).
    REQUIRE(items.Size() == 12);
    CHECK(items[0] ==
          (DrawItemKey{MeshPass::MaterialDepth, Mesh, graphics::CullMode::Back, Material(0), 0}));
    CHECK(items[1] == (DrawItemKey{MeshPass::MaterialVelocity, Mesh, graphics::CullMode::Back,
                                   Material(0), 0}));
    CHECK(items[2].pass == MeshPass::BasePass && items[2].section == 0);
    CHECK(items[3] ==
          (DrawItemKey{MeshPass::ShadowMaterial, Mesh, graphics::CullMode::Back, Material(0), 0}));
    // 마스크만인(WPO 아님) section의 Wireframe은 머티리얼 없음이다(42.5c절 RN6c — UE도 위치를
    // 바꾸지 않는 머티리얼은 WireframeMaterial로 바꾼다).
    CHECK(items[4] == (DrawItemKey{MeshPass::Wireframe, Mesh, graphics::CullMode::None, {}, 0}));
    // 마스크 section의 hit proxy는 section 머티리얼이다(49.4절 — UE TryAddMeshBatch).
    CHECK(items[5] ==
          (DrawItemKey{MeshPass::HitProxy, Mesh, graphics::CullMode::Back, Material(0), 0}));
    CHECK(items[6].pass == MeshPass::PositionDepth && items[7].pass == MeshPass::Velocity &&
          items[7].section == 1);
    CHECK(items[9].pass == MeshPass::ShadowDepth && items[9].material.IsNull());
    CHECK(items[10].pass == MeshPass::Wireframe && items[10].section == 1);
    CHECK(items[11].pass == MeshPass::HitProxy && items[11].section == 1 &&
          items[11].material.IsNull());
    CHECK(bench.Batches(MeshPass::Velocity).Size() == 1);
    CHECK(bench.Batches(MeshPass::MaterialVelocity).Size() == 1);
    // 마스크만 쓰면 서 있는 동안 velocity가 없다.
    CHECK(!render::HasInstanceVelocity(bench.scene, 0));
}

// 화소 애니메이션(54.1절 TS1): 서 있어도 velocity를 쓴다. 그 section의 위치 전용 항목만 머티리얼
// 번호를 가져 그리기에 표시가 간다. 투명 section은 상관없고, 머티리얼을 바꾸면 사라진다.
TEST(RenderMaterial_PixelAnimationWritesVelocity) {
    Bench bench;
    REQUIRE(bench.ready);
    renderer_test::TestMaterialOptions animatedOptions;
    animatedOptions.hasPixelAnimation = true;
    renderer_test::TestMaterialOptions maskedOptions = animatedOptions;
    maskedOptions.blendMode = BlendMode::Masked;
    maskedOptions.usesOpacityMask = true;
    renderer_test::TestMaterial animated(bench.allocator, animatedOptions);
    renderer_test::TestMaterial masked(bench.allocator, maskedOptions);
    renderer_test::TestMaterial plain(bench.allocator, {});
    REQUIRE(bench.AddMaterial(Material(0), animated));
    REQUIRE(bench.AddMaterial(Material(1), masked));
    REQUIRE(bench.AddMaterial(Material(2), plain));
    const RenderMaterialId mixed[] = {Material(0), Material(2)};
    const RenderMaterialId maskedOnly[] = {Material(1), Material(2)};
    const RenderMaterialId still[] = {Material(2), Material(2)};
    const RenderInstanceAdd adds[] = {{Instance(0), InstanceWith(mixed)},
                                      {Instance(1), InstanceWith(maskedOnly)},
                                      {Instance(2), InstanceWith(still)}};
    REQUIRE(bench.Add(adds));
    CHECK(bench.scene.HasPixelAnimation(0) && render::HasInstanceVelocity(bench.scene, 0));
    CHECK(bench.scene.HasPixelAnimation(1) && render::HasInstanceVelocity(bench.scene, 1));
    CHECK(!bench.scene.HasPixelAnimation(2) && !render::HasInstanceVelocity(bench.scene, 2));
    CHECK(!render::IsInstanceMoving(bench.scene, 0));
    for (uint32 row = 0; row < 3; ++row) {
        for (const DrawItemKey& item : bench.scene.DrawItems(row)) {
            if (item.pass == MeshPass::Velocity) {
                const bool flagged = row == 0 && item.section == 0;
                CHECK(item.material == (flagged ? Material(0) : RenderMaterialId{}));
            } else if (item.pass == MeshPass::PositionDepth || item.pass == MeshPass::ShadowDepth) {
                CHECK(item.material.IsNull());
            } else if (item.pass == MeshPass::MaterialVelocity) {
                CHECK(row == 1 && item.section == 0 && item.material == Material(1));
            }
        }
    }
}

// 반투명 velocity와 temporal 반응성(54.6절 TS5a): 켠 반투명 section만 TranslucentVelocity 항목을
// 갖고 서 있어도 묶음이 있다. 반응성을 내는 불투명 section은 머티리얼 velocity로 그리되 깊이는 위치
// 전용 그대로이고, 서 있어도 velocity를 쓴다.
TEST(RenderMaterial_TranslucentVelocityItems) {
    Bench bench;
    REQUIRE(bench.ready);
    renderer_test::TestMaterialOptions plainOptions;
    plainOptions.blendMode = BlendMode::Translucent;
    renderer_test::TestMaterialOptions velocityOptions = plainOptions;
    velocityOptions.writesVelocity = true;
    renderer_test::TestMaterialOptions responsiveOptions;
    responsiveOptions.usesTemporalResponsiveness = true;
    renderer_test::TestMaterial plain(bench.allocator, plainOptions);
    renderer_test::TestMaterial velocity(bench.allocator, velocityOptions);
    renderer_test::TestMaterial responsive(bench.allocator, responsiveOptions);
    REQUIRE(bench.AddMaterial(Material(0), plain));
    REQUIRE(bench.AddMaterial(Material(1), velocity));
    REQUIRE(bench.AddMaterial(Material(2), responsive));
    const RenderMaterialId glass[] = {Material(0), Material(1)};
    const RenderMaterialId solid[] = {Material(2), Material(2)};
    const RenderInstanceAdd adds[] = {{Instance(0), InstanceWith(glass)},
                                      {Instance(1), InstanceWith(solid)}};
    REQUIRE(bench.Add(adds));
    uint32 velocityItems = 0;
    for (const DrawItemKey& item : bench.scene.DrawItems(0)) {
        CHECK(item.pass != MeshPass::Velocity && item.pass != MeshPass::MaterialVelocity);
        if (item.pass == MeshPass::TranslucentVelocity) {
            ++velocityItems;
            CHECK(item == (DrawItemKey{MeshPass::TranslucentVelocity, Mesh,
                                       graphics::CullMode::Back, Material(1), 1}));
        }
    }

    CHECK(velocityItems == 1);
    CHECK(!render::HasInstanceVelocity(bench.scene, 0));
    CHECK(!bench.scene.HasPixelAnimation(0));

    uint32 materialItems = 0;
    for (const DrawItemKey& item : bench.scene.DrawItems(1)) {
        CHECK(item.pass != MeshPass::Velocity && item.pass != MeshPass::TranslucentVelocity &&
              item.pass != MeshPass::MaterialDepth);
        if (item.pass == MeshPass::MaterialVelocity) {
            ++materialItems;
            CHECK(item.material == Material(2));
        }
    }

    CHECK(materialItems == 2);
    CHECK(bench.scene.HasPixelAnimation(1) && render::HasInstanceVelocity(bench.scene, 1));

    Array<uint32> rows(bench.allocator);
    REQUIRE(rows.TryPushBack(0u) && rows.TryPushBack(1u));
    Array<uint32> indices(bench.allocator);
    Array<render::InstanceBatch> batches(bench.allocator);
    auto skipped = render::AppendTranslucentBatches(bench.scene, bench.gpu, rows.View(),
                                                    render::MeshPass::TranslucentVelocity, Vec3d(),
                                                    1024, bench.allocator, indices, batches);
    REQUIRE(skipped && skipped.Value() == 0);
    REQUIRE(batches.Size() == 1);
    CHECK(batches[0].pass == MeshPass::TranslucentVelocity && batches[0].material == Material(1) &&
          batches[0].section == 1 && batches[0].count == 1);
}

// 앞층 반사(37.5r절 RD9c): 켠, 조명을 받는 반투명 section만 RadiaFrontLayer 항목을 갖는다. 투명
// 항목은 그대로다.
TEST(RenderMaterial_RadiaFrontLayerItems) {
    Bench bench;
    REQUIRE(bench.ready);
    renderer_test::TestMaterialOptions frontOptions;
    frontOptions.blendMode = BlendMode::Translucent;
    frontOptions.shadingModels = 1u << static_cast<uint32>(ShadingModel::DefaultLit);
    frontOptions.frontLayerTranslucency = true;
    renderer_test::TestMaterialOptions offOptions = frontOptions;
    offOptions.frontLayerTranslucency = false;
    renderer_test::TestMaterialOptions unlitOptions = frontOptions;
    unlitOptions.shadingModels = 1u << static_cast<uint32>(ShadingModel::Unlit);
    renderer_test::TestMaterialOptions opaqueOptions = frontOptions;
    opaqueOptions.blendMode = BlendMode::Opaque;
    renderer_test::TestMaterial front(bench.allocator, frontOptions);
    renderer_test::TestMaterial off(bench.allocator, offOptions);
    renderer_test::TestMaterial unlit(bench.allocator, unlitOptions);
    renderer_test::TestMaterial opaque(bench.allocator, opaqueOptions);
    REQUIRE(bench.AddMaterial(Material(0), front));
    REQUIRE(bench.AddMaterial(Material(1), off));
    REQUIRE(bench.AddMaterial(Material(2), unlit));
    REQUIRE(bench.AddMaterial(Material(3), opaque));
    const RenderMaterialId glass[] = {Material(0), Material(1)};
    const RenderMaterialId others[] = {Material(2), Material(3)};
    const RenderInstanceAdd adds[] = {{Instance(0), InstanceWith(glass)},
                                      {Instance(1), InstanceWith(others)}};
    REQUIRE(bench.Add(adds));
    uint32 layerItems = 0;
    uint32 translucentItems = 0;
    for (const uint32 row : {0u, 1u}) {
        for (const DrawItemKey& item : bench.scene.DrawItems(row)) {
            translucentItems += item.pass == MeshPass::Translucent ? 1u : 0u;
            if (item.pass == MeshPass::RadiaFrontLayer) {
                ++layerItems;
                CHECK(row == 0 && item.section == 0 && item.material == Material(0));
            }
        }
    }

    CHECK(layerItems == 1 && translucentItems == 3);
}

// motion vector offset(54.7절 TS5b): 내는 불투명 section은 MotionVectorOffset 항목 하나로
// velocity를 쓰고 서 있어도 그린다. 깊이는 위치 전용 그대로다. 마스크 section도 같은 pass로 가고,
// 반투명은 쓰지 않는다.
TEST(RenderMaterial_MotionVectorOffsetItems) {
    Bench bench;
    REQUIRE(bench.ready);
    renderer_test::TestMaterialOptions offsetOptions;
    offsetOptions.usesMotionVectorOffset = true;
    renderer_test::TestMaterialOptions maskedOptions = offsetOptions;
    maskedOptions.blendMode = BlendMode::Masked;
    maskedOptions.usesOpacityMask = true;
    renderer_test::TestMaterialOptions glassOptions = offsetOptions;
    glassOptions.blendMode = BlendMode::Translucent;
    glassOptions.writesVelocity = true;
    renderer_test::TestMaterial offset(bench.allocator, offsetOptions);
    renderer_test::TestMaterial masked(bench.allocator, maskedOptions);
    renderer_test::TestMaterial glass(bench.allocator, glassOptions);
    REQUIRE(bench.AddMaterial(Material(0), offset));
    REQUIRE(bench.AddMaterial(Material(1), masked));
    REQUIRE(bench.AddMaterial(Material(2), glass));
    const RenderMaterialId solid[] = {Material(0), Material(1)};
    const RenderMaterialId translucent[] = {Material(2), Material(2)};
    const RenderInstanceAdd adds[] = {{Instance(0), InstanceWith(solid)},
                                      {Instance(1), InstanceWith(translucent)}};
    REQUIRE(bench.Add(adds));
    uint32 offsetItems = 0;
    for (const DrawItemKey& item : bench.scene.DrawItems(0)) {
        CHECK(item.pass != MeshPass::Velocity && item.pass != MeshPass::MaterialVelocity);
        if (item.pass == MeshPass::MotionVectorOffset) {
            CHECK(item.material == Material(item.section));
            ++offsetItems;
        } else if (item.pass == MeshPass::PositionDepth) {
            CHECK(item.section == 0);
        }
    }

    CHECK(offsetItems == 2);
    CHECK(bench.scene.HasPixelAnimation(0) && render::HasInstanceVelocity(bench.scene, 0));
    CHECK(!render::IsInstanceMoving(bench.scene, 0));
    for (const DrawItemKey& item : bench.scene.DrawItems(1)) {
        CHECK(item.pass != MeshPass::MotionVectorOffset);
    }

    CHECK(!render::HasInstanceVelocity(bench.scene, 1));
}

// 최대 WPO 변위(53.5절 FU5): 켜진 WPO가 있으면 모든 section의 최댓값만큼 bounds가 늘고, 서 있어도
// velocity를 쓴다. 평가를 끄면 둘 다 없지만 "늘 평가" 머티리얼은 켜진 채다. 켜진 WPO인데 제한이
// 없으면 HZB occlusion에서 빠진다. 머티리얼의 제한이 바뀌면 GPU Scene 행을 다시 올린다.
TEST(RenderMaterial_WorldOffsetBoundsAndVelocity) {
    Bench bench;
    REQUIRE(bench.ready);
    renderer_test::TestMaterialOptions wavingOptions;
    wavingOptions.usesWpo = true;
    wavingOptions.maxWorldPositionOffset = 20.0f;
    renderer_test::TestMaterialOptions stillOptions;
    stillOptions.maxWorldPositionOffset = 30.0f;
    renderer_test::TestMaterialOptions alwaysOptions;
    alwaysOptions.usesWpo = true;
    alwaysOptions.alwaysEvaluatesWpo = true;
    renderer_test::TestMaterial waving(bench.allocator, wavingOptions);
    renderer_test::TestMaterial still(bench.allocator, stillOptions);
    renderer_test::TestMaterial always(bench.allocator, alwaysOptions);
    REQUIRE(bench.AddMaterial(Material(0), waving));
    REQUIRE(bench.AddMaterial(Material(1), still));
    REQUIRE(bench.AddMaterial(Material(2), always));
    const RenderMaterialId mixed[] = {Material(0), Material(1)};
    const RenderMaterialId stillOnly[] = {Material(1), Material(1)};
    const RenderMaterialId unlimited[] = {Material(2), Material(1)};
    render::RenderInstanceDesc off = InstanceWith(mixed);
    off.evaluateWorldPositionOffset = false;
    render::RenderInstanceDesc quiet = InstanceWith(mixed);
    quiet.worldPositionOffsetWritesVelocity = false;
    render::RenderInstanceDesc forced = InstanceWith(unlimited);
    forced.evaluateWorldPositionOffset = false;
    // 끄는 거리가 있어도 "늘 평가" 머티리얼의 section이 하나라도 있으면 꺼지지 않는다.
    render::RenderInstanceDesc stopping = InstanceWith(mixed);
    stopping.worldPositionOffsetDisableDistance = 500.0;
    render::RenderInstanceDesc stubborn = InstanceWith(unlimited);
    stubborn.worldPositionOffsetDisableDistance = 500.0;
    const RenderInstanceAdd adds[] = {
        {Instance(0), stopping}, {Instance(1), off},
        {Instance(2), quiet},    {Instance(3), InstanceWith(stillOnly)},
        {Instance(4), stubborn}, {Instance(5), forced}};
    REQUIRE(bench.Add(adds));
    const struct {
        bool active;
        float extent;
        bool velocity;
        bool exempt;
    } expected[] = {{true, 30.0f, true, false},  {false, 0.0f, false, false},
                    {true, 30.0f, false, false}, {false, 0.0f, false, false},
                    {true, 30.0f, true, false},  {true, 30.0f, true, false}};
    for (uint32 row = 0; row < 6; ++row) {
        CHECK(bench.scene.WorldOffsetActive(row) == expected[row].active);
        CHECK(bench.scene.WorldOffsetExtent(row) == expected[row].extent);
        CHECK(render::HasInstanceVelocity(bench.scene, row) == expected[row].velocity);
        CHECK(bench.scene.OcclusionExempt(row) == expected[row].exempt);
        CHECK(bench.scene.WorldOffsetStopsByDistance(row) == (row == 0));
        const double pad = static_cast<double>(expected[row].extent);
        const BoxSphereBounds<double>& bounds = bench.scene.WorldBounds(row);
        CHECK(bounds.boxExtent == Vec3d(50.0 + pad, 50.0 + pad, 50.0 + pad));
        CHECK(math::Abs(bounds.sphereRadius - (86.6 + pad * math::Sqrt(3.0))) < 1e-9);
    }

    // 두 section 모두 제한이 없으면 bounds는 그대로이고 occlusion에서 뺀다.
    const render::RenderMaterialAssignment rebind[] = {{Instance(4), 1, Material(2)}};
    SceneChangeList changes;
    changes.materialAssignments = rebind;
    REQUIRE(bench.Apply(changes));
    CHECK(bench.scene.WorldOffsetActive(4) && bench.scene.WorldOffsetExtent(4) == 0.0f);
    CHECK(bench.scene.OcclusionExempt(4));
    CHECK(bench.scene.WorldBounds(4).boxExtent == Vec3d(50.0, 50.0, 50.0));
    CHECK(bench.scene.DirtyRows().Size() == 1 && bench.scene.DirtyRows()[0] == 4);

    // 제한만 바꾼 교체다: 그 머티리얼로 켜진 행의 최댓값이 바뀌면 변경 행이다.
    render::RenderMaterialUpdate update;
    update.id = Material(0);
    update.maxWorldPositionOffset = 45.0f;
    REQUIRE(bench.materials.Update(update));
    REQUIRE(bench.Apply(SceneChangeList{}));
    CHECK(bench.scene.WorldOffsetExtent(0) == 45.0f && bench.scene.WorldOffsetExtent(2) == 45.0f);
    CHECK(bench.scene.WorldOffsetExtent(1) == 0.0f && bench.scene.WorldOffsetExtent(5) == 30.0f);
    CHECK(bench.scene.WorldBounds(0).boxExtent == Vec3d(95.0, 95.0, 95.0));

    // 같은 프레임에 이미 적용을 끝낸 장면은 다음 적용의 변경 행이다(뒤 packet이 머티리얼을 바꾼
    // 경우).
    update.maxWorldPositionOffset = 60.0f;
    REQUIRE(bench.materials.Update(update));
    const usize dirtyBefore = bench.scene.DirtyRows().Size();
    bench.scene.ApplyMaterialChanges(bench.materials, false);
    bench.materials.ClearChanged();
    CHECK(bench.scene.DirtyRows().Size() == dirtyBefore);
    CHECK(bench.scene.WorldOffsetExtent(0) == 60.0f);
    REQUIRE(bench.Apply(SceneChangeList{}));
    CHECK(bench.scene.DirtyRows().Size() == 2);
    CHECK(bench.scene.DirtyRows()[0] == 0 && bench.scene.DirtyRows()[1] == 2);
    CHECK(bench.scene.DirtyRows().Size() == 2);
}

// 변위 머티리얼을 쓰는 행의 bounds는 미는 가장 긴 거리에 인스턴스의 가장 큰 배율을 곱한 만큼
// 커진다. WPO처럼 velocity나 occlusion을 바꾸지는 않고, WPO를 자르는 한도도 그대로다. 값이 바뀌면
// bounds와 그림자가 따라간다.
TEST(RenderMaterial_DisplacementGrowsTheBounds) {
    Bench bench;
    REQUIRE(bench.ready);
    renderer_test::TestMaterialOptions options;
    options.usesDisplacement = true;
    options.displacement.magnitude = 8.0f;
    options.displacement.center = 0.25f;
    renderer_test::TestMaterial displacing(bench.allocator, options);
    renderer_test::TestMaterial plain(bench.allocator, {});
    REQUIRE(bench.AddMaterial(Material(0), displacing));
    REQUIRE(bench.AddMaterial(Material(1), plain));
    const RenderMaterialId mixed[] = {Material(1), Material(0)};
    render::RenderInstanceDesc scaled = InstanceWith(mixed);
    scaled.localToWorld = Mat4d::Scale(Vec3d(1.0, 3.0, 2.0));
    const RenderInstanceAdd adds[] = {{Instance(0), InstanceWith(mixed)}, {Instance(1), scaled}};
    REQUIRE(bench.Add(adds));
    CHECK(bench.scene.BoundsPad(0) == 6.0f);
    CHECK(bench.scene.WorldBounds(0).boxExtent == Vec3d(56.0, 56.0, 56.0));
    CHECK(math::Abs(bench.scene.BoundsPad(1) - 18.0f) < 1e-4f);
    CHECK(bench.scene.WorldOffsetExtent(0) == 0.0f && !bench.scene.WorldOffsetActive(0));
    CHECK(!render::HasInstanceVelocity(bench.scene, 0) && !bench.scene.OcclusionExempt(0));

    // GPU Scene도 여유와 WPO 한도를 따로 갖는다. 한도 0은 자르지 않는다는 뜻이다.
    // 올릴 자료에는 바뀐 행만 들어 있으므로, 행이 든 구간에서 자리를 찾는다. 없으면 nullptr다.
    const auto entry = [&](uint32 row) noexcept -> const shader::ShaderFloat4* {
        const uint32 gpuRow = bench.gpu.GpuRowOf(row);
        for (const render::GpuSceneUploadRange& range : bench.gpu.UploadRanges()) {
            if (gpuRow >= range.firstRow && gpuRow - range.firstRow < range.rowCount) {
                return bench.gpu.UploadData().Data() + range.firstFloat4 +
                       usize{gpuRow - range.firstRow} * render::GpuSceneInstanceFloat4Count;
            }
        }

        return nullptr;
    };
    const shader::ShaderFloat4* displaced = entry(0);
    REQUIRE(displaced != nullptr);
    CHECK(displaced[render::GpuSceneBoundsPadFloat4].x == 6.0f);
    CHECK(displaced[render::GpuSceneWorldOffsetFloat4].x == 0.0f);

    const uint64 shadow = bench.materials.Find(Material(0))->shadowRevision;
    const uint64 structure = bench.materials.Find(Material(0))->structureRevision;
    render::RenderMaterialUpdate update;
    update.id = Material(0);
    update.displacement.magnitude = 8.0f;
    update.displacement.center = 1.0f;
    REQUIRE(bench.materials.Update(update));
    CHECK(bench.materials.Find(Material(0))->shadowRevision != shadow);
    CHECK(bench.materials.Find(Material(0))->structureRevision == structure);
    REQUIRE(bench.Apply(SceneChangeList{}));
    CHECK(bench.scene.BoundsPad(0) == 8.0f && bench.scene.DirtyRows().Size() == 2);

    // WPO에 한도가 있으면 여유는 둘의 합이고 한도는 그대로다.
    options.usesWpo = true;
    options.maxWorldPositionOffset = 5.0f;
    renderer_test::TestMaterial moving(bench.allocator, options);
    REQUIRE(bench.AddMaterial(Material(2), moving));
    const RenderMaterialId both[] = {Material(2), Material(2)};
    const RenderInstanceAdd more[] = {{Instance(2), InstanceWith(both)}};
    REQUIRE(bench.Add(more));
    CHECK(bench.scene.WorldOffsetExtent(2) == 5.0f && bench.scene.BoundsPad(2) == 11.0f);
    const shader::ShaderFloat4* limited = entry(2);
    REQUIRE(limited != nullptr);
    CHECK(limited[render::GpuSceneWorldOffsetFloat4].x == 5.0f);
    CHECK(limited[render::GpuSceneBoundsPadFloat4].x == 11.0f);
}

// HZB 판정에서 빼는 행이다(27.10절): 판정 방식 셋 × 보통, custom depth, 한도 없는 정점 이동.
TEST(RenderMaterial_OcclusionTestPicksTheExemptRows) {
    using render::RenderOcclusionTest;
    Bench bench;
    REQUIRE(bench.ready);
    renderer_test::TestMaterialOptions wavingOptions;
    wavingOptions.usesWpo = true;
    const renderer_test::TestMaterial still(bench.allocator, {});
    const renderer_test::TestMaterial waving(bench.allocator, wavingOptions);
    REQUIRE((bench.AddMaterial(Material(0), still) && bench.AddMaterial(Material(1), waving)));
    const RenderMaterialId stillOnly[] = {Material(0), Material(0)};
    const RenderMaterialId wavingOnly[] = {Material(1), Material(1)};
    const RenderOcclusionTest tests[] = {RenderOcclusionTest::Automatic, RenderOcclusionTest::Never,
                                         RenderOcclusionTest::Always};
    RenderInstanceAdd adds[9];
    for (uint32 index = 0; index < 9; ++index) {
        adds[index] = {Instance(index), InstanceWith(index % 3 == 2 ? wavingOnly : stillOnly)};
        adds[index].desc.customDepth.enabled = index % 3 == 1;
        adds[index].desc.occlusionTest = tests[index / 3];
    }

    REQUIRE(bench.Add(adds));
    const bool expected[9] = {false, true, true, true, true, true, false, false, false};
    uint32 rows[9] = {};
    for (uint32 index = 0; index < 9; ++index) {
        rows[index] = index;
        CHECK(bench.scene.OcclusionTest(index) == tests[index / 3]);
        CHECK(bench.scene.OcclusionExempt(index) == expected[index]);
    }

    uint32 candidates[9] = {};
    render::FillInstanceCullCandidates(bench.scene, bench.gpu, rows, candidates);
    for (uint32 index = 0; index < 9; ++index) {
        CHECK(((candidates[index] & render::InstanceCullAlwaysVisibleBit) != 0) == expected[index]);
    }
}

// 투명 section(28.3절 RS5b)은 Translucent 항목 하나다(depth·velocity·base·그림자 없음). 투명 묶음은
// (행, section)마다 인스턴스 하나로 카메라에서 먼 것부터, 같은 거리면 행·section 순이다.
TEST(RenderMaterial_TranslucentSectionsSortBackToFront) {
    Bench bench;
    REQUIRE(bench.ready);
    renderer_test::TestMaterialOptions translucentOptions;
    translucentOptions.blendMode = BlendMode::Translucent;
    renderer_test::TestMaterial translucent(bench.allocator, translucentOptions);
    renderer_test::TestMaterial opaque(bench.allocator, {});
    REQUIRE(bench.AddMaterial(Material(0), translucent));
    REQUIRE(bench.AddMaterial(Material(1), opaque));
    const RenderMaterialId mixed[] = {Material(0), Material(1)};
    const RenderMaterialId both[] = {Material(0), Material(0)};
    // 행 0(가까움, 섞임) · 행 1(멂) · 행 2(행 1과 같은 거리 — 반대편)다.
    const RenderInstanceAdd adds[] = {
        {Instance(0), InstanceWith(mixed, Mat4d::Translation(Vec3d(100.0, 0.0, 0.0)))},
        {Instance(1), InstanceWith(both, Mat4d::Translation(Vec3d(500.0, 0.0, 0.0)))},
        {Instance(2), InstanceWith(both, Mat4d::Translation(Vec3d(-500.0, 0.0, 0.0)))}};
    REQUIRE(bench.Add(adds));
    const Span<const DrawItemKey> items = bench.scene.DrawItems(0);
    REQUIRE(items.Size() == 9);
    CHECK(items[0] ==
          (DrawItemKey{MeshPass::Translucent, Mesh, graphics::CullMode::Back, Material(0), 0}));
    // 투명 section도 Wireframe 항목과 반투명 hit proxy 항목을 갖는다(42.5c절 RN6c, 49.4절).
    CHECK(items[1] == (DrawItemKey{MeshPass::Wireframe, Mesh, graphics::CullMode::None, {}, 0}));
    CHECK(items[2].pass == MeshPass::HitProxyTranslucent && items[2].section == 0);
    CHECK(items[3].pass == MeshPass::PositionDepth && items[3].section == 1);
    CHECK(bench.Batches(MeshPass::BasePass).Size() == 1);

    Array<uint32> rows(bench.allocator);
    REQUIRE(rows.TryPushBack(0u) && rows.TryPushBack(1u) && rows.TryPushBack(2u));
    Array<uint32> indices(bench.allocator);
    Array<uint32> candidates(bench.allocator);
    Array<render::InstanceBatch> batches(bench.allocator);
    auto appended = render::AppendTranslucentBatches(
        bench.scene, bench.gpu, rows.View(), render::MeshPass::Translucent, Vec3d(), 1024,
        bench.allocator, indices, batches, &candidates);
    REQUIRE(appended && appended.Value() == 0u);
    REQUIRE(batches.Size() == 5 && indices.Size() == 5 && candidates.Size() == 5);
    const uint32 expectedRows[] = {1, 1, 2, 2, 0};
    const uint32 expectedSections[] = {0, 1, 0, 1, 0};
    for (usize index = 0; index < batches.Size(); ++index) {
        CHECK(batches[index].pass == MeshPass::Translucent && batches[index].count == 1 &&
              batches[index].offset == index);
        CHECK(batches[index].section == expectedSections[index]);
        CHECK(indices[index] == bench.gpu.GpuRowOf(expectedRows[index]));
        // 판정 입력이 없으면 늘 그린다(27.10절).
        CHECK(candidates[index] ==
              (render::InstanceCandidateFinalGroup | render::InstanceCandidateAlwaysSelected));
        // 카메라가 원점이라 카메라 → 중심이 world bounds 중심이다(51.5.9절 PP2d).
        CHECK(batches[index].cameraToBounds == bench.scene.WorldBounds(expectedRows[index]).origin);
    }

    // 상한이면 넘친 묶음을 센다.
    Array<uint32> limited(bench.allocator);
    Array<render::InstanceBatch> limitedBatches(bench.allocator);
    auto capped = render::AppendTranslucentBatches(bench.scene, bench.gpu, rows.View(),
                                                   render::MeshPass::Translucent, Vec3d(), 2,
                                                   bench.allocator, limited, limitedBatches);
    REQUIRE(capped && capped.Value() == 3u && limitedBatches.Size() == 2);
}

// 시험 7: 같은 packet 열이면 같은 묶음이다(키 순 — 메시·컬·머티리얼·section, 묶음 안 장면 행 순).
TEST(RenderMaterial_BatchOrderIsDeterministic) {
    const auto run = [](Array<render::InstanceBatch>& out, Array<uint32>& indices,
                        Allocator& keep) noexcept {
        Bench bench;
        renderer_test::TestMaterial unlit(bench.allocator, {});
        renderer_test::TestMaterialOptions twoSidedOptions;
        twoSidedOptions.twoSided = true;
        renderer_test::TestMaterial twoSided(bench.allocator, twoSidedOptions);
        (void)bench.AddMaterial(Material(1), unlit);
        (void)bench.AddMaterial(Material(0), twoSided);
        const RenderMaterialId a[] = {Material(1), Material(0)};
        const RenderMaterialId b[] = {Material(0), Material(1)};
        const RenderInstanceAdd adds[] = {{Instance(3), InstanceWith(a)},
                                          {Instance(0), InstanceWith(b)},
                                          {Instance(1), InstanceWith(a)}};
        (void)bench.Add(adds);
        Array<uint32> rows(bench.allocator);
        const uint32 visible[] = {0u, 1u, 3u};
        (void)rows.TryAppend(Span<const uint32>(visible, 3));
        Array<render::InstanceBatch> batches(bench.allocator);
        (void)render::AppendInstanceBatches(bench.scene, bench.gpu, rows.View(), MeshPass::BasePass,
                                            1024, bench.allocator, indices, batches);
        (void)out.TryAppend(batches.View());
        (void)keep;
    };

    SystemAllocator allocator;
    Array<render::InstanceBatch> first(allocator);
    Array<render::InstanceBatch> second(allocator);
    Array<uint32> firstIndices(allocator);
    Array<uint32> secondIndices(allocator);
    run(first, firstIndices, allocator);
    run(second, secondIndices, allocator);
    REQUIRE(first.Size() == 4 && first.Size() == second.Size());
    for (usize index = 0; index < first.Size(); ++index) {
        CHECK(first[index].material == second[index].material &&
              first[index].section == second[index].section &&
              first[index].offset == second[index].offset &&
              first[index].count == second[index].count);
    }

    // 키 순: 머티리얼 0(index 0)이 머티리얼 1보다 앞, 같은 키 안은 행 순.
    CHECK(first[0].material == Material(0) && first[0].section == 0);
    REQUIRE(firstIndices.Size() == secondIndices.Size());
    for (usize index = 0; index < firstIndices.Size(); ++index) {
        CHECK(firstIndices[index] == secondIndices[index]);
    }
}

// 시험 8: 상수는 렌더 lane이 EvaluateMaterialConstants로 채운다 — 게임 lane 없이 같은 입력의 평가와
// byte가 같다.
TEST(RenderMaterial_ConstantsEvaluatedOnRenderLane) {
    Bench bench;
    REQUIRE(bench.ready);
    renderer_test::TestMaterial unlit(bench.allocator, {});
    REQUIRE(bench.AddMaterial(Material(0), unlit));
    const render::RenderMaterial* material = bench.materials.Find(Material(0));
    REQUIRE(material != nullptr && material->constants.Size() == 4);
    material::MaterialConstantWorkspace workspace(bench.allocator);
    REQUIRE(workspace.Prepare(unlit.artifacts[0].program.Size()));
    float expected[4] = {};
    REQUIRE(material::EvaluateMaterialConstants(unlit.artifacts[0],
                                                {unlit.parameters.View(), {}, {}, 0}, workspace,
                                                Span<float>(expected, 4)));
    for (usize index = 0; index < 4; ++index) {
        CHECK(material->constants[index] == expected[index]);
    }

    CHECK(material->constants[0] == 0.25f && material->constants[3] == 1.0f);
}

// 시험 9: 텍스처 Pending → Ready는 다음 프레임 적용이 다시 판정해 항목을 만들고, 문맥을 바꾸면(묶음
// 불완전) 다음 적용에서 모든 장면의 section이 엔진 기본 머티리얼로 그려진다.
TEST(RenderMaterial_ContextAndTextureChangesRebuild) {
    SystemAllocator allocator;
    WorkerScheduler scheduler(allocator);
    render::Renderer renderer(allocator, {&scheduler, FrameSlots});
    renderer_test::TestMaterialContext context;
    context.texture = render::RenderResourceState::Pending;
    renderer.SetMaterialContext(&context.context);
    renderer_test::TestMaterialOptions textured;
    textured.usesTexture = true;
    renderer_test::TestMaterial material(allocator, textured);
    REQUIRE(material.ready);
    TwoSectionMesh mesh;
    const render::RenderMaterialAdd materialAdds[] = {{Material(0), material.Desc()}};
    const render::RenderMeshAdd meshAdds[] = {{Mesh, mesh.desc}};
    const RenderMaterialId sections[] = {Material(0), Material(0)};
    const RenderInstanceAdd adds[] = {{Instance(0), InstanceWith(sections)}};
    render::RendererFramePacket packet;
    packet.scene = Scene;
    packet.changes.materialAdds = materialAdds;
    packet.changes.meshAdds = meshAdds;
    packet.changes.adds = adds;
    REQUIRE(renderer.ApplyFrame(packet, 1));
    const RenderScene* scene = renderer.FindScene(Scene);
    REQUIRE(scene != nullptr);
    CHECK(scene->DrawItems(0).IsEmpty());
    CHECK(scene->SectionStates(0)[0].verdict == RenderMaterialVerdict::Wait);

    context.texture = render::RenderResourceState::Ready;
    render::RendererFramePacket next;
    next.scene = Scene;
    REQUIRE(renderer.ApplyFrame(next, 2));
    // section 둘 × (depth·velocity·base·그림자·Wireframe·HitProxy — 42.5c절 RN6c, 49.4절)이다.
    CHECK(scene->DrawItems(0).Size() == 12);

    // 묶음이 불완전해지면 section 머티리얼은 Skip이고 엔진 기본 머티리얼(다른 묶음 — 늘 Complete)로
    // 그린다(23.6절). 기본 머티리얼은 packet으로 정한다.
    renderer_test::TestMaterialOptions fallbackOptions;
    fallbackOptions.shaderSet = 0x5B;
    renderer_test::TestMaterial fallback(allocator, fallbackOptions);
    REQUIRE(fallback.ready);
    const render::RenderMaterialAdd fallbackAdds[] = {{Material(1), fallback.Desc()}};
    render::RendererFramePacket withDefault;
    withDefault.scene = Scene;
    withDefault.changes.materialAdds = fallbackAdds;
    withDefault.changes.engineDefaultMaterial = Material(1);
    REQUIRE(renderer.ApplyFrame(withDefault, 3));
    context.completeBundle = renderer.Materials().Find(Material(1))->bundleId;
    context.bundle = render::MaterialBundleState::Incomplete;
    renderer.SetMaterialContext(&context.context);
    REQUIRE(renderer.ApplyFrame(next, 4));
    CHECK(scene->SectionStates(0)[1].reason == RenderMaterialReason::Incomplete);
    CHECK(scene->SectionStates(0)[1].choice == render::SectionMaterialChoice::EngineDefault);
    REQUIRE(scene->DrawItems(0).Size() == 12);
    for (const DrawItemKey& item : scene->DrawItems(0)) {
        CHECK(item.material.IsNull() || item.material == Material(1));
    }

    CHECK(scene->MissingDefaultSections() == 0);
}

// 가상 텍스처의 참조는 장면에 있는지 묻지 않는다. slot은 텍스처 상태에 들지 않는다. 같은 값의
// 갱신은 revision이 그대로이고 바꾸면 오른다. 수가 다른 갱신은 거부하고, 표 밖을 가리키는 slot은
// 손상이다 (VirtualTexture 7.7절).
TEST(RenderMaterial_VirtualTextureReferences) {
    using render::RenderMaterial;
    using render::RenderMaterialDesc;
    using render::RenderMaterialTable;
    using render::RenderMaterialUpdate;
    using render::RenderResourceState;
    using render::RenderVirtualTextureId;
    SystemAllocator allocator;
    RenderMaterialTable materials(allocator);
    renderer_test::TestMaterialContext context;
    context.texture = RenderResourceState::Failed;
    materials.SetContext(&context.context);
    renderer_test::TestMaterial test(allocator, renderer_test::TestMaterialOptions{});
    material::MaterialTextureSlot slot;
    slot.kind = material::MaterialTextureKind::RuntimeVirtualTexture;
    slot.texture = 0;
    material::MaterialTextureSample sample;
    sample.kind = material::MaterialTextureSampleKind::NotSampled;
    REQUIRE(test.ready);
    REQUIRE(test.artifacts[0].textures.TryPushBack(slot));
    REQUIRE(test.artifacts[0].textureSamples.TryPushBack(sample));
    const RenderVirtualTextureId ground{AssetId{Guid{0x5254, 1}}};
    const RenderVirtualTextureId other{AssetId{Guid{0x5254, 2}}};
    const RenderMaterialId first{SlotHandle{0, 1}};
    const RenderMaterialId second{SlotHandle{1, 1}};
    RenderMaterialDesc desc = test.Desc();
    desc.virtualTextures = Span<const RenderVirtualTextureId>(&ground, 1);
    REQUIRE(materials.Add(first, desc));
    const RenderMaterial* material = materials.Find(first);
    REQUIRE(material != nullptr);
    CHECK(material->verdict == RenderMaterialVerdict::Draw);
    REQUIRE(material->virtualTextures.Size() == 1);
    CHECK(material->virtualTextures[0] == ground);
    const uint64 revision = material->revision;

    RenderMaterialUpdate update;
    update.id = first;
    update.parameters = test.parameters.View();
    update.textures = test.textures.View();
    update.textureExtents = test.textureExtents.View();
    update.virtualTextures = desc.virtualTextures;
    REQUIRE(materials.Update(update));
    CHECK(material->revision == revision);
    update.virtualTextures = Span<const RenderVirtualTextureId>(&other, 1);
    REQUIRE(materials.Update(update));
    CHECK(material->revision > revision && material->virtualTextures[0] == other);
    update.virtualTextures = {};
    CHECK(materials.Update(update).Error() == ErrorCode::InvalidArgument);
    CHECK(material->virtualTextures[0] == other);

    REQUIRE(materials.Add(second, test.Desc()));
    const RenderMaterial* broken = materials.Find(second);
    REQUIRE(broken != nullptr);
    CHECK(broken->verdict == RenderMaterialVerdict::Skip);
    CHECK(broken->reason == RenderMaterialReason::Failed);
    REQUIRE(materials.Remove(first));
}

// 시험 11: 대체 판정 함수(23.6절) — 넷의 대체와 Wait 비대체, 기본 머티리얼 없음(문맥 있으면
// MissingDefault — 렌더러 Fatal, 문맥 없으면 Wait).
TEST(RenderMaterial_ChooseSectionMaterial) {
    using render::ChooseSectionMaterial;
    using render::SectionMaterialChoice;
    SystemAllocator allocator;
    render::RenderMaterial draw(allocator);
    draw.verdict = RenderMaterialVerdict::Draw;
    render::RenderMaterial skip(allocator);
    skip.verdict = RenderMaterialVerdict::Skip;
    render::RenderMaterial wait(allocator);
    wait.verdict = RenderMaterialVerdict::Wait;
    CHECK(ChooseSectionMaterial(&draw, nullptr, true) == SectionMaterialChoice::Own);
    CHECK(ChooseSectionMaterial(&draw, &skip, true) == SectionMaterialChoice::Own);
    CHECK(ChooseSectionMaterial(&wait, &draw, true) == SectionMaterialChoice::Wait);
    // 대체: 머티리얼 없음과 Skip(미지원·컬렉션·묶음 불완전·자원 Failed는 모두 Skip이다).
    CHECK(ChooseSectionMaterial(nullptr, &draw, true) == SectionMaterialChoice::EngineDefault);
    CHECK(ChooseSectionMaterial(&skip, &draw, true) == SectionMaterialChoice::EngineDefault);
    CHECK(ChooseSectionMaterial(&skip, &wait, true) == SectionMaterialChoice::Wait);
    CHECK(ChooseSectionMaterial(nullptr, nullptr, true) == SectionMaterialChoice::MissingDefault);
    CHECK(ChooseSectionMaterial(&skip, &skip, true) == SectionMaterialChoice::MissingDefault);
    CHECK(ChooseSectionMaterial(nullptr, nullptr, false) == SectionMaterialChoice::Wait);
    // 표면이 아닌 머티리얼(decal)은 Draw여도 메시가 그리지 않고 대체한다(30.5절 개정 133).
    render::RenderMaterial decal(allocator);
    decal.verdict = RenderMaterialVerdict::Draw;
    decal.traits.domain = MaterialDomain::DeferredDecal;
    CHECK(ChooseSectionMaterial(&decal, &draw, true) == SectionMaterialChoice::EngineDefault);
    CHECK(ChooseSectionMaterial(&decal, nullptr, true) == SectionMaterialChoice::MissingDefault);
    CHECK(StringView(render::RenderMaterialReasonName(
              render::RenderMaterialReason::NotSurfaceDomain)) == StringView("NotSurfaceDomain"));
    CHECK(StringView(render::SectionMaterialChoiceName(SectionMaterialChoice::MissingDefault)) ==
          StringView("MissingDefault"));
}

// decal 머티리얼을 쓴 메시 section은 엔진 기본 머티리얼로 그리고 원인은 NotSurfaceDomain이다(30.5절
// 개정 133 — decal 영역 묶음은 아직 Incomplete지만 원인은 영역이 먼저다).
TEST(RenderMaterial_DecalMaterialOnMeshSubstitutes) {
    Bench bench;
    REQUIRE(bench.ready);
    renderer_test::TestMaterialOptions decalOptions;
    decalOptions.domain = MaterialDomain::DeferredDecal;
    decalOptions.blendMode = BlendMode::Translucent;
    renderer_test::TestMaterial decal(bench.allocator, decalOptions);
    renderer_test::TestMaterial fallback(bench.allocator, {});
    REQUIRE(bench.AddMaterial(Material(0), decal));
    REQUIRE(bench.AddMaterial(Material(1), fallback));
    REQUIRE(bench.materials.SetEngineDefault(Material(1)));
    const RenderMaterialId sections[] = {Material(0), Material(0)};
    const RenderInstanceAdd adds[] = {{Instance(0), InstanceWith(sections)}};
    REQUIRE(bench.Add(adds));
    CHECK(bench.scene.SectionStates(0)[0].reason == RenderMaterialReason::NotSurfaceDomain);
    CHECK(bench.scene.SectionStates(0)[0].choice == render::SectionMaterialChoice::EngineDefault);
    uint32 baseItems = 0;
    for (const DrawItemKey& item : bench.scene.DrawItems(0)) {
        CHECK(item.material.IsNull() || item.material == Material(1));
        baseItems += item.pass == MeshPass::BasePass ? 1u : 0u;
    }

    CHECK(baseItems == 2);
}

// view decal 목록(30.5절 RS7d2): 보이는 decal만, 머티리얼 원인(없음·영역·그릴 수 없음)과 행렬
// 원인으로 빼고, stage 정렬(sortOrder → 법선 먼저)과 대상 모드 구간을 나눈다.
TEST(RenderMaterial_ViewDecalList) {
    Bench bench;
    REQUIRE(bench.ready);
    renderer_test::TestMaterialOptions colorOptions;
    colorOptions.domain = MaterialDomain::DeferredDecal;
    colorOptions.blendMode = BlendMode::Translucent;
    colorOptions.decalWrites = material::MaterialDecalWriteBaseColor;
    renderer_test::TestMaterialOptions normalOptions = colorOptions;
    normalOptions.decalWrites = material::MaterialDecalWriteNormal;
    renderer_test::TestMaterialOptions brokenOptions = colorOptions;
    brokenOptions.corrupt = true;
    renderer_test::TestMaterial colorDecal(bench.allocator, colorOptions);
    renderer_test::TestMaterial surface(bench.allocator, {});
    renderer_test::TestMaterial broken(bench.allocator, brokenOptions);
    renderer_test::TestMaterial normalDecal(bench.allocator, normalOptions);
    REQUIRE(bench.AddMaterial(Material(0), colorDecal));
    REQUIRE(bench.AddMaterial(Material(1), surface));
    REQUIRE(bench.AddMaterial(Material(2), broken));
    REQUIRE(bench.AddMaterial(Material(3), normalDecal));
    REQUIRE(bench.materials.Find(Material(0))->verdict == RenderMaterialVerdict::Draw);
    REQUIRE(bench.materials.Find(Material(3))->verdict == RenderMaterialVerdict::Draw);
    REQUIRE(bench.materials.Find(Material(2))->verdict == RenderMaterialVerdict::Skip);

    // 카메라는 원점에서 +X를 본다. decal은 전방 1000cm, 하나는 카메라 뒤, 하나는 축 scale 0.
    const auto at = [](double x, double scale) noexcept {
        return Mat4d::FromRows(Vec4d(scale, 0.0, 0.0, 0.0), Vec4d(0.0, 100.0, 0.0, 0.0),
                               Vec4d(0.0, 0.0, 100.0, 0.0), Vec4d(x, 0.0, 0.0, 1.0));
    };
    const struct {
        double x;
        double scale;
        uint32 material;
        int32 sortOrder;
        bool hasMaterial;
    } specs[] = {
        {1000.0, 50.0, 0, 1, true},  // 0: 그린다(sortOrder 1)
        {1000.0, 50.0, 0, 0, true},  // 1: 그린다(sortOrder 0)
        {1000.0, 50.0, 1, 0, true},  // 2: Surface 머티리얼
        {1000.0, 50.0, 2, 0, true},  // 3: 그릴 수 없는 머티리얼
        {1000.0, 50.0, 0, 0, false}, // 4: 머티리얼을 정하지 않음 — 말없이 목록 밖
        {-1000.0, 50.0, 0, 0, true}, // 5: 카메라 뒤 — 목록 밖
        {1000.0, 0.0, 0, 0, true},   // 6: 축 scale 0 — 행렬
        {1000.0, 50.0, 3, 1, true},  // 7: 법선 decal(sortOrder 1 — 법선 먼저)
        {1000.0, 50.0, 9, 0, true},  // 8: 표에 없는 머티리얼 id — 계약 위반
    };
    render::RenderDecalAdd adds[9];
    for (uint32 index = 0; index < 9; ++index) {
        adds[index].id = render::RenderDecalId{SlotHandle{index, 1}};
        adds[index].desc.decalToWorld = at(specs[index].x, specs[index].scale);
        adds[index].desc.material =
            specs[index].hasMaterial ? Material(specs[index].material) : RenderMaterialId{};
        adds[index].desc.sortOrder = specs[index].sortOrder;
        adds[index].desc.fadeScreenSize = 0.0;
    }

    render::RenderDecalTable decals(bench.allocator);
    SceneChangeList changes;
    changes.decalAdds = adds;
    REQUIRE(decals.Reserve(changes));
    decals.Apply(changes);
    render::ViewDesc viewDesc;
    viewDesc.id = render::ViewId{SlotHandle{0, 1}};
    viewDesc.renderSize = IntVec2(1920, 1080);
    viewDesc.bufferSize = IntVec2(1920, 1080);
    viewDesc.renderPath = render::RenderPath::Deferred;
    auto view = render::MakeRenderView(viewDesc);
    REQUIRE(view);
    Array<render::ViewDecal> list(bench.allocator);
    Array<render::DecalSkip> skipped(bench.allocator);
    REQUIRE(render::BuildViewDecals(decals, bench.materials, view.Value(),
                                    render::DecalPath::GBuffer, false, list, skipped));
    REQUIRE(list.Size() == 3);
    CHECK(list[0].id.slot.index == 0 && list[1].id.slot.index == 1 && list[2].id.slot.index == 7);
    CHECK(list[2].desc.writeNormal && !list[0].desc.writeNormal);
    REQUIRE(skipped.Size() == 4);
    CHECK(skipped[0].reason == render::DecalSkipReason::NotDecalMaterial);
    CHECK(skipped[1].reason == render::DecalSkipReason::MaterialNotDrawable);
    CHECK(skipped[2].reason == render::DecalSkipReason::DegenerateTransform);
    CHECK(skipped[3].reason == render::DecalSkipReason::MissingMaterial);
    CHECK(skipped[3].id.slot.index == 8);
    CHECK(StringView(render::DecalSkipReasonName(skipped[2].reason)) ==
          StringView("DegenerateTransform"));

    // BeforeLighting 정렬: sortOrder 0인 1, 그다음 sortOrder 1에서 법선 decal 7이 0보다 먼저다.
    Array<uint32> order(bench.allocator);
    REQUIRE(render::SortStageDecals(list.View(), render::DecalRenderStage::BeforeLighting, order));
    REQUIRE(order.Size() == 3);
    CHECK(order[0] == 1 && order[1] == 2 && order[2] == 0);
    // 대상 모드: 1은 NoNormal, 7은 GBuffer, 0은 NoNormal — 구간 셋이다.
    CHECK(render::DecalBatchEnd(list.View(), order.View(), render::DecalRenderStage::BeforeLighting,
                                0) == 1);
    CHECK(render::DecalBatchEnd(list.View(), order.View(), render::DecalRenderStage::BeforeLighting,
                                1) == 2);
    CHECK(render::DecalBatchEnd(list.View(), order.View(), render::DecalRenderStage::BeforeLighting,
                                2) == 3);
    // AO를 쓰지 않으니 AO stage는 비었다.
    REQUIRE(
        render::SortStageDecals(list.View(), render::DecalRenderStage::AmbientOcclusion, order));
    CHECK(order.IsEmpty());

    // 광선은 카메라 뒤도 본다(Docs/Design/RayScene 10.15.2절). 거르지 않으면 5가 더해지고 차례의
    // 규칙은 같다.
    REQUIRE(render::BuildViewDecals(decals, bench.materials, view.Value(),
                                    render::DecalPath::DBuffer, false, list, skipped,
                                    render::DecalCulling::None));
    REQUIRE(list.Size() == 4 && skipped.Size() == 4);
    CHECK(list[2].id.slot.index == 5 && list[3].id.slot.index == 7);
    constexpr uint8 Seen = render::DecalStageBit(render::DecalRenderStage::BeforeBasePass) |
                           render::DecalStageBit(render::DecalRenderStage::Emissive);
    REQUIRE(render::SortDecals(list.View(), Seen, order));
    REQUIRE(order.Size() == 4);
    CHECK(order[0] == 2 && order[1] == 1 && order[2] == 3 && order[3] == 0);
    REQUIRE(render::SortDecals(
        list.View(), render::DecalStageBit(render::DecalRenderStage::AmbientOcclusion), order));
    CHECK(order.IsEmpty());
}

// 시험 12: 엔진 기본 머티리얼 — 머티리얼 없음·Skip section의 항목이 기본 머티리얼 id를 쓰고, 정하기
// 전에는 MissingDefault로 세며, 테이블이 붙잡아 지워지지 않는다. 다른 것으로 바꾸면 옛 것은 지울 수
// 있다.
TEST(RenderMaterial_EngineDefaultSubstitutes) {
    Bench bench;
    REQUIRE(bench.ready);
    renderer_test::TestMaterialOptions hair;
    hair.shadingModels = 1u << UnsupportedShadingModelBit;
    renderer_test::TestMaterial unsupported(bench.allocator, hair);
    renderer_test::TestMaterial fallback(bench.allocator, {});
    renderer_test::TestMaterial other(bench.allocator, {});
    REQUIRE(bench.AddMaterial(Material(0), unsupported));
    REQUIRE(bench.AddMaterial(Material(1), fallback));
    REQUIRE(bench.AddMaterial(Material(2), other));
    const RenderMaterialId sections[] = {Material(0), RenderMaterialId{}};
    const RenderInstanceAdd adds[] = {{Instance(0), InstanceWith(sections)}};
    REQUIRE(bench.Add(adds));
    CHECK(bench.scene.MissingDefaultSections() == 2);
    CHECK(bench.scene.DrawItems(0).IsEmpty());

    REQUIRE(bench.materials.SetEngineDefault(Material(1)));
    REQUIRE(bench.Apply({}));
    CHECK(bench.scene.MissingDefaultSections() == 0);
    CHECK(bench.scene.SectionStates(0)[0].reason == RenderMaterialReason::Unsupported);
    CHECK(bench.scene.SectionStates(0)[0].choice == render::SectionMaterialChoice::EngineDefault);
    CHECK(bench.scene.SectionStates(0)[1].choice == render::SectionMaterialChoice::EngineDefault);
    uint32 baseItems = 0;
    for (const DrawItemKey& item : bench.scene.DrawItems(0)) {
        CHECK(item.material.IsNull() || item.material == Material(1));
        baseItems += item.pass == MeshPass::BasePass ? 1u : 0u;
    }

    CHECK(baseItems == 2);
    CHECK(bench.materials.Remove(Material(1)).Error() == ErrorCode::Busy);
    CHECK(bench.materials.SetEngineDefault(Material(9)).Error() == ErrorCode::StaleHandle);
    CHECK(bench.materials.EngineDefault() == Material(1));

    REQUIRE(bench.materials.SetEngineDefault(Material(2)));
    REQUIRE(bench.Apply({}));
    for (const DrawItemKey& item : bench.scene.DrawItems(0)) {
        CHECK(item.material.IsNull() || item.material == Material(2));
    }

    CHECK(bench.materials.Remove(Material(1)).IsOk());
}

// 기본 머티리얼은 붙잡혀 지워지지 않다가 놓으면 지워진다. 놓은 뒤 다시 정할 수 있다.
TEST(RenderMaterial_EngineDefaultReleaseAllowsRemove) {
    Bench bench;
    REQUIRE(bench.ready);
    renderer_test::TestMaterial fallback(bench.allocator, {});
    REQUIRE(bench.AddMaterial(Material(0), fallback));
    // 정하기 전의 놓기는 무동작이다.
    bench.materials.ReleaseEngineDefault();
    REQUIRE(bench.materials.SetEngineDefault(Material(0)));
    CHECK(bench.materials.Remove(Material(0)).Error() == ErrorCode::Busy);
    bench.materials.ReleaseEngineDefault();
    CHECK(bench.materials.EngineDefault().IsNull());
    CHECK(bench.materials.FindEngineDefault() == nullptr);
    CHECK(bench.materials.UserCount(Material(0)) == 0);
    REQUIRE(bench.materials.SetEngineDefault(Material(0)));
    bench.materials.ReleaseEngineDefault();
    CHECK(bench.materials.Remove(Material(0)).IsOk());
    CHECK(bench.materials.LiveCount() == 0);
}

// 시험 10: 텍스처만 바꾼 갱신도 revision을 올리고(GPU 자원이 새 텍스처를 묶는다), 같은 값 갱신은
// 올리지 않는다.
TEST(RenderMaterial_TextureSwapBumpsRevision) {
    Bench bench;
    REQUIRE(bench.ready);
    renderer_test::TestMaterialOptions textured;
    textured.usesTexture = true;
    renderer_test::TestMaterial material(bench.allocator, textured);
    REQUIRE(bench.AddMaterial(Material(0), material));
    const render::RenderMaterial* row = bench.materials.Find(Material(0));
    REQUIRE(row != nullptr && row->verdict == RenderMaterialVerdict::Draw);
    const uint64 added = row->revision;

    render::RenderMaterialUpdate same;
    same.id = Material(0);
    same.parameters = material.parameters.View();
    same.textures = material.textures.View();
    same.textureExtents = material.textureExtents.View();
    REQUIRE(bench.materials.Update(same));
    CHECK(row->revision == added);

    const render::RenderTextureRef swapped[] = {{SlotHandle{8, 1}}};
    render::RenderMaterialUpdate swap = same;
    swap.textures = swapped;
    REQUIRE(bench.materials.Update(swap));
    CHECK(row->revision > added);
    CHECK(row->textures[0] == swapped[0]);
    CHECK(row->verdict == RenderMaterialVerdict::Draw);
}

// 텍스처 id는 같고 내용의 번호만 달라진 갱신은 텍스처 교체와 같다(45.2.12절 개정 650): revision이
// 오르고, 그림자를 자기 셰이더로 그리는 Masked만 그림자 revision이 오른다. 번호가 같으면 아무것도
// 오르지 않는다.
TEST(RenderMaterial_TextureContentRevision) {
    Bench bench;
    REQUIRE(bench.ready);
    renderer_test::TestMaterialOptions textured;
    textured.usesTexture = true;
    renderer_test::TestMaterialOptions maskedOptions = textured;
    maskedOptions.blendMode = BlendMode::Masked;
    maskedOptions.usesOpacityMask = true;
    renderer_test::TestMaterial opaque(bench.allocator, textured);
    renderer_test::TestMaterial masked(bench.allocator, maskedOptions);
    REQUIRE(bench.AddMaterial(Material(0), opaque));
    REQUIRE(bench.AddMaterial(Material(1), masked));
    const renderer_test::TestMaterial* sources[] = {&opaque, &masked};
    for (uint32 index = 0; index < 2; ++index) {
        const render::RenderMaterial& row = *bench.materials.Find(Material(index));
        render::RenderMaterialUpdate update;
        update.id = Material(index);
        update.parameters = sources[index]->parameters.View();
        update.textures = sources[index]->textures.View();
        update.textureExtents = sources[index]->textureExtents.View();
        update.textureContentRevision = 3;
        uint64 revision = row.revision;
        const uint64 structure = row.structureRevision;
        uint64 shadow = row.shadowRevision;
        REQUIRE(bench.materials.Update(update));
        CHECK(row.revision == revision + 1 && row.structureRevision == structure);
        CHECK((row.shadowRevision > shadow) == (index == 1));

        revision = row.revision;
        shadow = row.shadowRevision;
        REQUIRE(bench.materials.Update(update));
        CHECK(row.revision == revision && row.shadowRevision == shadow);
    }
}

// 늦게 바뀐 텍스처의 번호는 받은 값 그대로 남고, 셰이더를 다시 열게 하지 않는다. 가상 텍스처에
// 그리는 머티리얼이라야 바뀐 목록에 든다.
TEST(RenderMaterial_LateTextureRevision) {
    for (const uint8 outputs : {uint8{0}, uint8{1}}) {
        Bench bench;
        REQUIRE(bench.ready);
        renderer_test::TestMaterialOptions options;
        options.usesTexture = true;
        options.virtualTextureOutputs = outputs;
        renderer_test::TestMaterial material(bench.allocator, options);
        REQUIRE(bench.AddMaterial(Material(0), material));
        const render::RenderMaterial& row = *bench.materials.Find(Material(0));
        CHECK(row.lateTextureRevision == 0);
        bench.materials.ClearChanged();

        render::RenderMaterialUpdate update;
        update.id = Material(0);
        update.textures = material.textures.View();
        update.textureExtents = material.textureExtents.View();
        update.lateTextureRevision = 5;
        const uint64 revision = row.revision;
        const uint64 structure = row.structureRevision;
        REQUIRE(bench.materials.Update(update));
        CHECK(row.lateTextureRevision == 5);
        CHECK(row.revision == revision && row.structureRevision == structure);
        CHECK(bench.materials.Changed().IsEmpty() == (outputs == 0));

        bench.materials.ClearChanged();
        REQUIRE(bench.materials.Update(update));
        CHECK(bench.materials.Changed().IsEmpty());

        // 새 판은 그 판의 번호로 시작한다.
        render::RenderMaterialDesc desc = material.Desc();
        desc.lateTextureRevision = 6;
        REQUIRE(bench.materials.Replace(Material(0), desc));
        CHECK(bench.materials.Find(Material(0))->lateTextureRevision == 6);
    }
}

// 바뀜 나누기(45.2.11절 TNR1c0): 값만 바꾸면 structureRevision이 그대로다. 불투명 머티리얼의 값은
// 장면이 보지 않고(Changed·shadowRevision 그대로), 마스크 머티리얼의 값은 쓰는 행의
// MaterialRevision만 올린다. 구조(판정)가 바뀌면 둘 다 오른다. 값이 같은 갱신은 아무것도 올리지
// 않는다.
TEST(RenderMaterial_ValueChangesKeepStructure) {
    Bench bench;
    REQUIRE(bench.ready);
    renderer_test::TestMaterialOptions textured;
    textured.usesTexture = true;
    renderer_test::TestMaterialOptions maskedOptions = textured;
    maskedOptions.blendMode = BlendMode::Masked;
    maskedOptions.usesOpacityMask = true;
    renderer_test::TestMaterial opaque(bench.allocator, textured);
    renderer_test::TestMaterial masked(bench.allocator, maskedOptions);
    REQUIRE(bench.AddMaterial(Material(0), opaque));
    REQUIRE(bench.AddMaterial(Material(1), masked));
    CHECK(bench.materials.ChangeOf(Material(0)) == render::RenderMaterialChange::Structure);
    const RenderMaterialId opaqueSections[] = {Material(0), Material(0)};
    const RenderMaterialId maskedSections[] = {Material(0), Material(1)};
    const RenderInstanceAdd adds[] = {{Instance(0), InstanceWith(opaqueSections)},
                                      {Instance(1), InstanceWith(maskedSections)}};
    REQUIRE(bench.Add(adds));
    CHECK(bench.materials.Changed().IsEmpty());
    CHECK(bench.materials.ChangeOf(Material(0)) == render::RenderMaterialChange::None);
    const render::RenderMaterial& opaqueRow = *bench.materials.Find(Material(0));
    const render::RenderMaterial& maskedRow = *bench.materials.Find(Material(1));
    CHECK(opaqueRow.shadowRevision != maskedRow.shadowRevision);
    const uint64 sceneOpaque = bench.scene.MaterialRevision(0);
    const uint64 sceneMasked = bench.scene.MaterialRevision(1);

    const render::RenderTextureRef swapped[] = {{SlotHandle{8, 1}}};
    render::RenderMaterialUpdate update;
    update.id = Material(0);
    update.textures = swapped;
    const render::RenderTextureExtent extents[] = {{64, 64, 1}};
    update.textureExtents = extents;
    uint64 revision = opaqueRow.revision;
    uint64 structure = opaqueRow.structureRevision;
    uint64 shadow = opaqueRow.shadowRevision;
    REQUIRE(bench.materials.Update(update));
    CHECK(opaqueRow.revision > revision && opaqueRow.structureRevision == structure &&
          opaqueRow.shadowRevision == shadow);
    CHECK(bench.materials.Changed().IsEmpty());
    REQUIRE(bench.Apply({}));
    CHECK(bench.scene.MaterialRevision(0) == sceneOpaque &&
          bench.scene.MaterialRevision(1) == sceneMasked);

    update.id = Material(1);
    revision = maskedRow.revision;
    structure = maskedRow.structureRevision;
    shadow = maskedRow.shadowRevision;
    REQUIRE(bench.materials.Update(update));
    CHECK(maskedRow.revision > revision && maskedRow.structureRevision == structure &&
          maskedRow.shadowRevision > shadow);
    CHECK(bench.materials.ChangeOf(Material(1)) == render::RenderMaterialChange::ShadowValues);
    REQUIRE(bench.materials.Changed().Size() == 1);
    REQUIRE(bench.Apply({}));
    CHECK(bench.scene.MaterialRevision(0) == sceneOpaque);
    CHECK(bench.scene.MaterialRevision(1) == sceneMasked + 1);

    // 같은 값은 바뀜이 아니다.
    shadow = maskedRow.shadowRevision;
    REQUIRE(bench.materials.Update(update));
    CHECK(maskedRow.shadowRevision == shadow && bench.materials.Changed().IsEmpty());

    // 텍스처가 Pending인 채 바꾸면 판정이 Wait가 된다(구조). 값 변화 뒤 구조 변화는 Structure로
    // 남고 목록에는 한 번만 있다.
    const render::RenderTextureRef third[] = {{SlotHandle{9, 1}}};
    update.textures = third;
    REQUIRE(bench.materials.Update(update));
    bench.context.texture = render::RenderResourceState::Pending;
    update.textures = swapped;
    structure = maskedRow.structureRevision;
    REQUIRE(bench.materials.Update(update));
    CHECK(maskedRow.verdict == RenderMaterialVerdict::Wait &&
          maskedRow.structureRevision == structure + 1);
    CHECK(bench.materials.ChangeOf(Material(1)) == render::RenderMaterialChange::Structure);
    CHECK(bench.materials.Changed().Size() == 1);
    REQUIRE(bench.Apply({}));
    CHECK(bench.scene.SectionStates(1)[1].verdict == RenderMaterialVerdict::Wait);
    CHECK(bench.scene.MaterialRevision(1) == sceneMasked + 2);
    CHECK(bench.scene.MaterialRevision(0) == sceneOpaque);
}

// 텍스처 목록은 그대로이고 파라미터가 가리키는 번호나 수만 바뀐 갱신도 값 변화다(렌더러가 텍스처와
// 상수를 다시 묶는다). 값이 옛 것과 같은 다른 파라미터 배열은 바뀜이 아니다.
TEST(RenderMaterial_ParameterOnlyChangesRaiseRevision) {
    Bench bench;
    REQUIRE(bench.ready);
    renderer_test::TestMaterialOptions options;
    options.usesTexture = true;
    options.blendMode = BlendMode::Masked;
    options.usesOpacityMask = true;
    renderer_test::TestMaterial material(bench.allocator, options);
    REQUIRE(material.ready);
    // 파라미터 0은 텍스처(목록의 두 칸 가운데 하나), 파라미터 1은 상수 벡터 0을 채우는 수다.
    REQUIRE((material.textures.TryPushBack(render::RenderTextureRef{SlotHandle{8, 1}}) &&
             material.textureExtents.TryPushBack(render::RenderTextureExtent{64, 64, 1})));
    material.referencedTextureCount = 2;
    material::MaterialArtifact& artifact = material.artifacts[0];
    artifact.textures[0].source = material::MaterialTextureSource::Parameter;
    artifact.textures[0].parameter = 0;
    REQUIRE(artifact.parameters.TryPushBack(0));
    REQUIRE(artifact.parameters.TryPushBack(1));
    artifact.program[0] = material::MaterialConstantInstruction{};
    artifact.program[0].op = material::MaterialConstantOp::Parameter;
    artifact.program[0].components = 4;
    artifact.program[0].immediates[material::MaterialConstantTableImmediate] = 1;
    const auto fill = [&](Array<material::MaterialParameterInfo>& out, uint32 texture,
                          double value) noexcept {
        if (!out.TryEmplaceBack(bench.allocator) || !out.TryEmplaceBack(bench.allocator)) {
            return false;
        }

        out[0].key.parameterId = Guid{1, 0};
        out[0].type = material::MaterialParameterType::Texture;
        out[0].texture = texture;
        out[1].key.parameterId = Guid{2, 0};
        out[1].type = material::MaterialParameterType::Vector;
        out[1].defaults[0] = value;
        return true;
    };
    Array<material::MaterialParameterInfo> same(bench.allocator);
    Array<material::MaterialParameterInfo> otherTexture(bench.allocator);
    Array<material::MaterialParameterInfo> otherValue(bench.allocator);
    REQUIRE((fill(material.parameters, 0, 0.5) && fill(same, 0, 0.5) &&
             fill(otherTexture, 1, 0.5) && fill(otherValue, 1, 0.75)));
    REQUIRE(bench.AddMaterial(Material(0), material));
    const render::RenderMaterial& row = *bench.materials.Find(Material(0));
    REQUIRE(row.verdict == RenderMaterialVerdict::Draw);
    REQUIRE((row.textureReferences.Size() == 1 && row.constants.Size() == 4));
    CHECK(row.textureReferences[0] == 0 && row.constants[0] == 0.5f);
    bench.materials.ClearChanged();

    render::RenderMaterialUpdate update;
    update.id = Material(0);
    update.textures = material.textures.View();
    update.textureExtents = material.textureExtents.View();
    update.parameters = same.View();
    const uint64 structure = row.structureRevision;
    uint64 revision = row.revision;
    uint64 shadow = row.shadowRevision;
    REQUIRE(bench.materials.Update(update));
    CHECK(row.revision == revision && row.shadowRevision == shadow);

    update.parameters = otherTexture.View();
    REQUIRE(bench.materials.Update(update));
    CHECK(row.textureReferences[0] == 1 && row.revision == revision + 1 &&
          row.shadowRevision > shadow);

    revision = row.revision;
    shadow = row.shadowRevision;
    update.parameters = otherValue.View();
    REQUIRE(bench.materials.Update(update));
    CHECK(row.constants[0] == 0.75f && row.revision == revision + 1 && row.shadowRevision > shadow);
    CHECK(row.structureRevision == structure);
    CHECK(bench.materials.ChangeOf(Material(0)) == render::RenderMaterialChange::ShadowValues);
}

// 렌더러는 파라미터 값의 사본을 갖는다: 추가와 갱신에 넘긴 배열을 바꾸거나 놓은 뒤 문맥을 다시
// 걸어도 받은 값으로 다시 계산한다. 배치가 다른 갱신(다른 키)도 사본으로 바뀐다.
TEST(RenderMaterial_ParameterValuesAreCopied) {
    Bench bench;
    REQUIRE(bench.ready);
    renderer_test::TestMaterial material(bench.allocator, {});
    REQUIRE(material.ready);
    material::MaterialArtifact& artifact = material.artifacts[0];
    REQUIRE(artifact.parameters.TryPushBack(0));
    artifact.program[0] = material::MaterialConstantInstruction{};
    artifact.program[0].op = material::MaterialConstantOp::Parameter;
    artifact.program[0].components = 4;
    artifact.program[0].immediates[material::MaterialConstantTableImmediate] = 0;
    REQUIRE(material.parameters.TryEmplaceBack(bench.allocator));
    material.parameters[0].key.parameterId = Guid{1, 0};
    material.parameters[0].type = material::MaterialParameterType::Vector;
    material.parameters[0].defaults[0] = 0.25;
    REQUIRE(bench.AddMaterial(Material(0), material));
    const render::RenderMaterial& row = *bench.materials.Find(Material(0));
    REQUIRE(row.constants.Size() == 4);
    CHECK(row.constants[0] == 0.25f);
    material.parameters[0].defaults[0] = 9.0;
    bench.materials.SetContext(&bench.context.context);
    CHECK(row.constants[0] == 0.25f);

    for (const uint64 key : {1ull, 2ull}) {
        const double value = key == 1 ? 0.5 : 0.75;
        {
            Array<material::MaterialParameterInfo> values(bench.allocator);
            REQUIRE(values.TryEmplaceBack(bench.allocator));
            values[0].key.parameterId = Guid{key, 0};
            values[0].type = material::MaterialParameterType::Vector;
            values[0].defaults[0] = value;
            render::RenderMaterialUpdate update;
            update.id = Material(0);
            update.parameters = values.View();
            REQUIRE(bench.materials.Update(update));
            values[0].defaults[0] = 9.0;
        }

        CHECK(row.constants[0] == static_cast<float>(value));
        bench.materials.SetContext(&bench.context.context);
        CHECK(row.constants[0] == static_cast<float>(value));
        CHECK(row.parameters[0].key.parameterId == (Guid{key, 0}));
    }
}

// 판정 문맥을 다시 걸면 판정이 같아도 모든 머티리얼의 구조 번호와 모든 행의 번호가 오른다(셰이더
// 집합이 바뀌었을 수 있다). 파라미터 수가 다른 갱신은 거부한다. 한 packet에서 지우고 같은 칸에
// 다시 넣으면 목록에는 새 id만 있다.
TEST(RenderMaterial_ContextAndSlotReuseMarkStructure) {
    Bench bench;
    REQUIRE(bench.ready);
    renderer_test::TestMaterial material(bench.allocator, {});
    REQUIRE(bench.AddMaterial(Material(0), material));
    REQUIRE(bench.AddMaterial(Material(1), material));
    const RenderMaterialId sections[] = {Material(0), Material(0)};
    const RenderInstanceAdd adds[] = {{Instance(0), InstanceWith(sections)}};
    REQUIRE(bench.Add(adds));
    const render::RenderMaterial& row = *bench.materials.Find(Material(0));
    const uint64 structure = row.structureRevision;
    const uint64 shadow = row.shadowRevision;
    const uint64 scene = bench.scene.MaterialRevision(0);
    bench.materials.SetContext(&bench.context.context);
    CHECK(row.structureRevision == structure + 1 && row.shadowRevision > shadow);
    REQUIRE(bench.Apply({}));
    CHECK(bench.scene.MaterialRevision(0) == scene + 1);

    Array<material::MaterialParameterInfo> parameters(bench.allocator);
    REQUIRE(parameters.TryEmplaceBack(bench.allocator));
    render::RenderMaterialUpdate wrong;
    wrong.id = Material(0);
    wrong.parameters = parameters.View();
    CHECK(bench.materials.Update(wrong).Error() == ErrorCode::InvalidArgument);

    const RenderMaterialId reused{SlotHandle{Material(1).slot.index, 2}};
    REQUIRE(bench.materials.Remove(Material(1)));
    REQUIRE(bench.AddMaterial(reused, material));
    REQUIRE(bench.materials.Remove(reused));
    const RenderMaterialId again{SlotHandle{Material(1).slot.index, 3}};
    REQUIRE(bench.AddMaterial(again, material));
    REQUIRE(bench.materials.Changed().Size() == 1);
    CHECK(bench.materials.Changed()[0] == again);
    CHECK(bench.materials.ChangeOf(reused) == render::RenderMaterialChange::None);
    CHECK(bench.materials.ChangeOf(again) == render::RenderMaterialChange::Structure);
    bench.materials.ClearChanged();
    CHECK(bench.materials.ChangeOf(again) == render::RenderMaterialChange::None);
}

// 기술 교체(SceneChangeList::materialReplaces — Rocks Strata 49.4절): artifact·칸 수·blend가 달라도
// id와 사용자 수는 그대로이고, 내용이 같아도 revision이 오르며, 장면이 section 판정을 다시 해
// 불투명 → 투명 pass로 옮긴다. 거부된 교체(없는 id·칸 수 불일치·죽은 profile)와 할당 실패는 행을
// 그대로 둔다. 손상된 새 기술은 Failed로 바뀌고, 다음 교체가 되살린다.
TEST(RenderMaterial_ReplaceKeepsIdAndUsers) {
    Bench bench;
    REQUIRE(bench.ready);
    renderer_test::TestMaterial first(bench.allocator, {});
    REQUIRE(bench.AddMaterial(Material(0), first));
    const RenderMaterialId sections[] = {Material(0), Material(0)};
    const RenderInstanceAdd adds[] = {{Instance(0), InstanceWith(sections)}};
    REQUIRE(bench.Add(adds));
    const render::RenderMaterial* row = bench.materials.Find(Material(0));
    REQUIRE(row != nullptr && row->verdict == RenderMaterialVerdict::Draw);
    const uint32 users = bench.materials.UserCount(Material(0));
    REQUIRE(users != 0);
    CHECK(!bench.Batches(MeshPass::BasePass).IsEmpty());
    uint64 revision = row->revision;

    // 같은 내용의 다른 사본도 revision을 올린다(빌린 span이 바뀌었다).
    renderer_test::TestMaterial copy(bench.allocator, {});
    REQUIRE(bench.materials.Replace(Material(0), copy.Desc()));
    CHECK(row->revision > revision && row->artifact == &copy.artifacts[0]);
    CHECK(bench.materials.UserCount(Material(0)) == users);
    REQUIRE(bench.materials.Changed().Size() == 1);
    CHECK(bench.materials.Changed()[0] == Material(0));
    bench.materials.ClearChanged();
    revision = row->revision;

    // 텍스처 칸이 생기고 투명으로 바뀐 판이다.
    renderer_test::TestMaterialOptions changed;
    changed.blendMode = BlendMode::Translucent;
    changed.usesTexture = true;
    changed.shaderSet = 0x5B;
    renderer_test::TestMaterial second(bench.allocator, changed);
    REQUIRE(second.ready);
    const uint64 oldBundle = row->bundleId;
    REQUIRE(bench.materials.Replace(Material(0), second.Desc()));
    REQUIRE(bench.Apply(SceneChangeList{}));
    CHECK(row->verdict == RenderMaterialVerdict::Draw && row->textures.Size() == 1);
    CHECK(row->bundleId != oldBundle && row->revision > revision);
    CHECK(bench.materials.UserCount(Material(0)) == users);
    CHECK(bench.Batches(MeshPass::BasePass).IsEmpty());
    revision = row->revision;

    // 거부는 행을 그대로 둔다.
    CHECK(bench.materials.Replace(Material(0, 2), first.Desc()).Error() == ErrorCode::StaleHandle);
    CHECK(bench.materials.Replace(Material(5), first.Desc()).Error() == ErrorCode::StaleHandle);
    render::RenderMaterialDesc wrongCount = second.Desc();
    wrongCount.textures = {};
    CHECK(bench.materials.Replace(Material(0), wrongCount).Error() == ErrorCode::InvalidArgument);
    render::RenderMaterialDesc deadProfile = first.Desc();
    deadProfile.subsurfaceProfileOverride = render::RenderSubsurfaceProfileId{SlotHandle{3, 1}};
    CHECK(bench.materials.Replace(Material(0), deadProfile).Error() == ErrorCode::NotFound);
    render::RenderMaterialDesc deadToon = first.Desc();
    deadToon.toonProfileOverride = render::RenderToonProfileId{SlotHandle{3, 1}};
    CHECK(bench.materials.Replace(Material(0), deadToon).Error() == ErrorCode::NotFound);
    render::RenderMaterialDesc missingExtents = second.Desc();
    missingExtents.textureExtents = {};
    CHECK(bench.materials.Replace(Material(0), missingExtents).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(row->revision == revision && row->artifact == &second.artifacts[0]);
    CHECK(row->textures.Size() == 1 && bench.materials.Changed().IsEmpty());

    // 손상된 판은 Failed, 고친 판은 다시 그린다.
    renderer_test::TestMaterialOptions broken;
    broken.corrupt = true;
    renderer_test::TestMaterial corrupt(bench.allocator, broken);
    REQUIRE(bench.materials.Replace(Material(0), corrupt.Desc()));
    CHECK(row->reason == RenderMaterialReason::Failed);
    REQUIRE(bench.materials.Replace(Material(0), second.Desc()));
    REQUIRE(row->verdict == RenderMaterialVerdict::Draw && row->artifact != nullptr);

    // 내용 버리기: 빌린 데이터가 남지 않고 Failed다. 사용자는 그대로다.
    bench.materials.DropContent(Material(0));
    CHECK(row->reason == RenderMaterialReason::Failed && row->artifact == nullptr);
    CHECK(row->artifacts.IsEmpty() && row->parameters.IsEmpty() && row->textures.IsEmpty());
    CHECK(bench.materials.UserCount(Material(0)) == users);
    bench.materials.DropContent(Material(5));

    renderer_test::TestMaterialOptions parametric;
    parametric.usesTexture = true;
    parametric.usesParameter = true;
    renderer_test::TestMaterial third(bench.allocator, parametric);
    REQUIRE(third.ready);
    // 버린 뒤에 온 값 갱신은 오류 없이 지나가고 데이터를 빌리지 않는다.
    render::RenderMaterialUpdate late;
    late.id = Material(0);
    late.parameters = third.parameters.View();
    late.textures = third.textures.View();
    late.textureExtents = third.textureExtents.View();
    const uint64 tableRevision = bench.materials.Revision();
    REQUIRE(bench.materials.Update(late));
    CHECK(row->reason == RenderMaterialReason::Failed && row->parameters.IsEmpty());
    CHECK(bench.materials.Revision() == tableRevision);

    // 교체가 성공하면 갱신을 다시 받는다.
    REQUIRE(bench.materials.Replace(Material(0), third.Desc()));
    REQUIRE(row->verdict == RenderMaterialVerdict::Draw);
    CHECK(bench.materials.Revision() > tableRevision);
    REQUIRE(bench.materials.Update(late));
    CHECK(row->verdict == RenderMaterialVerdict::Draw && !row->parameters.IsEmpty());

    REQUIRE(bench.materials.Replace(Material(0), first.Desc()));
    CHECK(row->verdict == RenderMaterialVerdict::Draw && row->textures.IsEmpty());
    // 다시 받으면 검사도 돌아온다(first에는 텍스처가 없다).
    CHECK(bench.materials.Update(late).Error() == ErrorCode::InvalidArgument);
    REQUIRE(bench.Apply(SceneChangeList{}));
    CHECK(!bench.Batches(MeshPass::BasePass).IsEmpty());
}

// 기술 교체의 할당 실패: 어느 할당이 실패해도 머티리얼은 그대로이고 다음 시도가 된다.
TEST(RenderMaterial_ReplaceAllocationFailureKeepsRow) {
    SystemAllocator allocator;
    renderer_test::TestMaterialContext context;
    renderer_test::TestMaterial first(allocator, {});
    renderer_test::TestMaterialOptions textured;
    textured.usesTexture = true;
    renderer_test::TestMaterial second(allocator, textured);
    REQUIRE(first.ready && second.ready);
    test::NFailAllocator failing(allocator);
    render::RenderMaterialTable table(failing);
    table.SetContext(&context.context);
    REQUIRE(table.Add(Material(0), first.Desc()));
    table.ClearChanged();
    const render::RenderMaterial* row = table.Find(Material(0));
    REQUIRE(row != nullptr);
    const uint64 revision = row->revision;
    failing.FailOnAttempt(1);
    const auto failed = table.Replace(Material(0), second.Desc());
    failing.DisableFailure();
    REQUIRE(!failed);
    CHECK(failed.Error() == ErrorCode::OutOfMemory);
    CHECK(row->revision == revision && row->artifact == &first.artifacts[0]);
    CHECK(row->textures.IsEmpty() && row->verdict == RenderMaterialVerdict::Draw);
    REQUIRE(table.Replace(Material(0), second.Desc()));
    CHECK(row->revision > revision && row->artifact == &second.artifacts[0]);
}

// 텍스처 크기는 머티리얼 기술이 싣는다(53.4절 FU4): 상수가 그 값이고, 크기만 바꾼 갱신도 상수를
// 다시 평가한다. 텍스처와 수가 다르면 거부한다.
TEST(RenderMaterial_TextureExtentsFeedConstants) {
    Bench bench;
    REQUIRE(bench.ready);
    renderer_test::TestMaterialOptions sized;
    sized.usesTexture = true;
    sized.textureSizeConstant = true;
    renderer_test::TestMaterial material(bench.allocator, sized);
    REQUIRE(bench.AddMaterial(Material(0), material));
    const render::RenderMaterial* row = bench.materials.Find(Material(0));
    REQUIRE(row != nullptr && row->verdict == RenderMaterialVerdict::Draw);
    REQUIRE(row->constants.Size() >= 3);
    CHECK(row->constants[0] == 256.0f && row->constants[1] == 128.0f && row->constants[2] == 1.0f);

    const render::RenderTextureExtent larger[] = {{512, 64, 6}};
    render::RenderMaterialUpdate update;
    update.id = Material(0);
    update.parameters = material.parameters.View();
    update.textures = material.textures.View();
    update.textureExtents = larger;
    REQUIRE(bench.materials.Update(update));
    CHECK(row->constants[0] == 512.0f && row->constants[1] == 64.0f && row->constants[2] == 6.0f);

    update.textureExtents = {};
    const auto rejected = bench.materials.Update(update);
    REQUIRE(!rejected);
    CHECK(rejected.Error() == ErrorCode::InvalidArgument);
    CHECK(row->constants[0] == 512.0f);

    render::RenderMaterialDesc missing = material.Desc();
    missing.textureExtents = {};
    CHECK(bench.materials.Add(Material(1), missing).Error() == ErrorCode::InvalidArgument);
}

// 시험 13: 판정 문맥을 붙이면 머티리얼 없는 section이 Wait에서 MissingDefault로 바뀌고(리뷰 —
// 문맥 변경은 모든 행을 다시 만든다), 기본 머티리얼의 판정이 Skip으로 바뀌면 대체 section도
// MissingDefault가 되며, own이 Draw로 돌아오면 Own이다. 행을 지우면 0이다.
TEST(RenderMaterial_EngineDefaultFollowsContextAndVerdicts) {
    Bench bench;
    REQUIRE(bench.ready);
    renderer_test::TestMaterialOptions fallbackOptions;
    fallbackOptions.shaderSet = 0x5B;
    renderer_test::TestMaterial own(bench.allocator, {});
    renderer_test::TestMaterial fallback(bench.allocator, fallbackOptions);
    REQUIRE(bench.AddMaterial(Material(0), own));
    REQUIRE(bench.AddMaterial(Material(1), fallback));
    bench.materials.SetContext(nullptr);
    const RenderMaterialId sections[] = {Material(0), RenderMaterialId{}};
    const RenderInstanceAdd adds[] = {{Instance(0), InstanceWith(sections)}};
    REQUIRE(bench.Add(adds));
    CHECK(bench.scene.SectionStates(0)[1].choice == render::SectionMaterialChoice::Wait);
    CHECK(bench.scene.MissingDefaultSections() == 0);

    // 문맥을 붙인다(기본 머티리얼은 아직 없음) — 다음 적용에서 MissingDefault다.
    bench.materials.SetContext(&bench.context.context);
    REQUIRE(bench.Apply({}));
    CHECK(bench.scene.SectionStates(0)[1].choice == render::SectionMaterialChoice::MissingDefault);
    CHECK(bench.scene.MissingDefaultSections() == 1);

    REQUIRE(bench.materials.SetEngineDefault(Material(1)));
    REQUIRE(bench.Apply({}));
    CHECK(bench.scene.MissingDefaultSections() == 0);

    // 모든 묶음이 불완전해지면(기본 머티리얼 포함) own도 Skip이라 두 section 모두 MissingDefault다.
    bench.context.bundle = render::MaterialBundleState::Incomplete;
    bench.materials.SetContext(&bench.context.context);
    REQUIRE(bench.Apply({}));
    CHECK(bench.scene.MissingDefaultSections() == 2);

    // 기본 머티리얼의 묶음만 되살리면 둘 다 대체다.
    bench.context.completeBundle = bench.materials.Find(Material(1))->bundleId;
    bench.materials.SetContext(&bench.context.context);
    REQUIRE(bench.Apply({}));
    CHECK(bench.scene.MissingDefaultSections() == 0);
    CHECK(bench.scene.SectionStates(0)[0].choice == render::SectionMaterialChoice::EngineDefault);

    // own이 Draw로 돌아온다.
    bench.context.bundle = render::MaterialBundleState::Complete;
    bench.materials.SetContext(&bench.context.context);
    REQUIRE(bench.Apply({}));
    CHECK(bench.scene.SectionStates(0)[0].choice == render::SectionMaterialChoice::Own);
    CHECK(bench.scene.SectionStates(0)[1].choice == render::SectionMaterialChoice::EngineDefault);

    // 기본 머티리얼을 다시 없앨 수는 없으므로 MissingDefault 행을 만든 뒤 지워 0을 본다.
    bench.context.bundle = render::MaterialBundleState::Incomplete;
    bench.context.completeBundle = 0;
    bench.materials.SetContext(&bench.context.context);
    REQUIRE(bench.Apply({}));
    CHECK(bench.scene.MissingDefaultSections() == 2);
    SceneChangeList removal;
    const RenderInstanceId removes[] = {Instance(0)};
    removal.removes = removes;
    REQUIRE(bench.Apply(removal));
    CHECK(bench.scene.MissingDefaultSections() == 0);
}

// 시험: decal 수신(30.5절 RS7d0)은 base pass 묶음만 나눈다 — RenderInstanceNoDecals 인스턴스는
// receivesDecals 거짓 묶음이고 위치 depth 묶음은 나누지 않는다. flag 갱신은 draw item을 다시 만들지
// 않아도 다음 묶기에 보인다.
TEST(RenderMaterial_BasePassBatchesSplitByDecalReceive) {
    Bench bench;
    renderer_test::TestMaterial unlit(bench.allocator, {});
    REQUIRE(bench.AddMaterial(Material(0), unlit));
    const RenderMaterialId both[] = {Material(0), Material(0)};
    RenderInstanceAdd adds[] = {{Instance(0), InstanceWith(both)},
                                {Instance(1), InstanceWith(both)}};
    adds[1].desc.flags |= render::RenderInstanceNoDecals;
    REQUIRE(bench.Add(adds));

    const auto count = [](const Array<render::InstanceBatch>& batches, bool receives) noexcept {
        uint32 found = 0;
        for (const render::InstanceBatch& batch : batches) {
            found += batch.receivesDecals == receives ? 1u : 0u;
        }

        return found;
    };
    // section 둘 × 수신 둘이다(묶음마다 인스턴스 하나).
    Array<render::InstanceBatch> base = bench.Batches(MeshPass::BasePass);
    REQUIRE(base.Size() == 4);
    CHECK(count(base, true) == 2 && count(base, false) == 2);
    for (const render::InstanceBatch& batch : base) {
        CHECK(batch.count == 1);
    }

    // 위치 depth는 수신과 무관하게 section마다 둘을 묶는다.
    Array<render::InstanceBatch> depth = bench.Batches(MeshPass::PositionDepth);
    REQUIRE(depth.Size() == 2);
    CHECK(depth[0].count == 2 && depth[1].count == 2 && count(depth, true) == 2);

    // 수신을 다시 켜면 base pass도 section마다 하나로 합쳐진다.
    const render::RenderInstanceFlagsUpdate update{Instance(1), render::RenderInstanceVisible};
    SceneChangeList changes;
    changes.flagUpdates = Span<const render::RenderInstanceFlagsUpdate>(&update, 1);
    REQUIRE(bench.Apply(changes));
    base = bench.Batches(MeshPass::BasePass);
    REQUIRE(base.Size() == 2);
    CHECK(base[0].count == 2 && base[1].count == 2 && count(base, true) == 2);
}

// 시험: custom depth 항목(51.9.5절 PP6b)은 켠 행만 있다. 마스크·WPO·custom depth 쓰기를 켠 반투명은
// section 머티리얼, 나머지 불투명은 머티리얼 없이 그리고, 쓰기를 켜지 않은 반투명은 없다.
TEST(RenderMaterial_CustomDepthItemsFollowMaterials) {
    Bench bench;
    renderer_test::TestMaterialOptions maskedOptions;
    maskedOptions.blendMode = BlendMode::Masked;
    maskedOptions.usesOpacityMask = true;
    renderer_test::TestMaterialOptions wpoOptions;
    wpoOptions.usesWpo = true;
    renderer_test::TestMaterialOptions waterOptions;
    waterOptions.shadingModels = 1u << static_cast<uint32>(ShadingModel::SingleLayerWater);
    waterOptions.usesWpo = true;
    renderer_test::TestMaterialOptions glassOptions;
    glassOptions.blendMode = BlendMode::Translucent;
    renderer_test::TestMaterialOptions writerOptions = glassOptions;
    writerOptions.translucentCustomDepthWrites = true;
    const renderer_test::TestMaterialOptions options[] = {
        {}, maskedOptions, wpoOptions, waterOptions, glassOptions, writerOptions};
    constexpr uint32 MaterialCount = 6;
    renderer_test::TestMaterial materials[MaterialCount] = {
        {bench.allocator, options[0]}, {bench.allocator, options[1]},
        {bench.allocator, options[2]}, {bench.allocator, options[3]},
        {bench.allocator, options[4]}, {bench.allocator, options[5]}};
    for (uint32 index = 0; index < MaterialCount; ++index) {
        REQUIRE(bench.AddMaterial(Material(index), materials[index]));
    }

    // 인스턴스 셋이 section 둘씩 머티리얼 여섯을 나눠 쓴다.
    const RenderMaterialId pairs[3][2] = {
        {Material(0), Material(1)}, {Material(2), Material(3)}, {Material(4), Material(5)}};
    RenderInstanceAdd adds[] = {{Instance(0), InstanceWith(pairs[0])},
                                {Instance(1), InstanceWith(pairs[1])},
                                {Instance(2), InstanceWith(pairs[2])}};
    REQUIRE(bench.Add(adds));
    CHECK(bench.Batches(MeshPass::CustomDepth).IsEmpty());

    const RenderInstanceId removed[] = {Instance(0), Instance(1), Instance(2)};
    SceneChangeList removal;
    removal.removes = removed;
    REQUIRE(bench.Apply(removal));
    RenderInstanceAdd enabled[] = {{Instance(0, 2), InstanceWith(pairs[0])},
                                   {Instance(1, 2), InstanceWith(pairs[1])},
                                   {Instance(2, 2), InstanceWith(pairs[2])}};
    for (RenderInstanceAdd& add : enabled) {
        add.desc.customDepth.enabled = true;
    }

    REQUIRE(bench.Add(enabled));
    uint32 seen[MaterialCount] = {};
    uint32 positionOnly = 0;
    const Array<render::InstanceBatch> batches = bench.Batches(MeshPass::CustomDepth);
    for (const render::InstanceBatch& batch : batches) {
        CHECK(batch.count == 1 && batch.customStencilValue == 0);
        if (batch.material.IsNull()) {
            ++positionOnly;
        } else {
            REQUIRE(batch.material.slot.index < MaterialCount);
            ++seen[batch.material.slot.index];
        }
    }

    CHECK(batches.Size() == 5 && positionOnly == 1);
    CHECK(seen[0] == 0 && seen[1] == 1 && seen[2] == 1 && seen[3] == 1 && seen[4] == 0 &&
          seen[5] == 1);
}

// 시험: custom depth 묶음은 스텐실 값과 쓰기 방식이 같은 인스턴스만 합친다(51.9.5절 PP6b).
TEST(RenderMaterial_CustomDepthBatchesSplitByStencil) {
    Bench bench;
    renderer_test::TestMaterial unlit(bench.allocator, {});
    REQUIRE(bench.AddMaterial(Material(0), unlit));
    const RenderMaterialId both[] = {Material(0), Material(0)};
    RenderInstanceAdd adds[] = {{Instance(0), InstanceWith(both)},
                                {Instance(1), InstanceWith(both)},
                                {Instance(2), InstanceWith(both)},
                                {Instance(3), InstanceWith(both)}};
    for (RenderInstanceAdd& add : adds) {
        add.desc.customDepth.enabled = true;
        add.desc.customDepth.stencilValue = 200;
    }

    adds[2].desc.customDepth.stencilValue = 7;
    adds[3].desc.customDepth.stencilMask = render::RenderStencilMask::Mask128;
    REQUIRE(bench.Add(adds));
    const Array<render::InstanceBatch> batches = bench.Batches(MeshPass::CustomDepth);
    REQUIRE(batches.Size() == 6);
    for (const render::InstanceBatch& batch : batches) {
        const bool low = batch.customStencilValue == 7;
        const bool masked = batch.customStencilMask == render::RenderStencilMask::Mask128;
        CHECK(low || batch.customStencilValue == 200);
        CHECK(batch.count == (low || masked ? 1u : 2u));
        // 스텐실 bit가 base pass 표지로 풀리지 않는다.
        CHECK(batch.receivesDecals && !batch.castContactShadow && !batch.alphaHoldout);
    }

    // 다른 pass는 나누지 않는다.
    CHECK(bench.Batches(MeshPass::PositionDepth).Size() == 2);
}

// 시험: contact shadow 시전(34.2절 RS10e1 — RenderInstanceCastShadow ∧
// RenderInstanceNoContactShadow 아님)도 base pass 묶음만 나눈다. 그림자를 드리우지 않는 인스턴스는
// 시전하지 않는다.
TEST(RenderMaterial_BasePassBatchesSplitByContactShadowCast) {
    Bench bench;
    renderer_test::TestMaterial unlit(bench.allocator, {});
    REQUIRE(bench.AddMaterial(Material(0), unlit));
    const RenderMaterialId both[] = {Material(0), Material(0)};
    RenderInstanceAdd adds[] = {{Instance(0), InstanceWith(both)},
                                {Instance(1), InstanceWith(both)},
                                {Instance(2), InstanceWith(both)}};
    adds[0].desc.flags |= render::RenderInstanceCastShadow;
    adds[1].desc.flags |= render::RenderInstanceCastShadow | render::RenderInstanceNoContactShadow;
    adds[2].desc.flags &= ~static_cast<uint32>(render::RenderInstanceCastShadow);
    REQUIRE(bench.Add(adds));

    // section마다 시전 묶음(인스턴스 0 하나)과 시전하지 않는 묶음(인스턴스 1·2)이다.
    Array<render::InstanceBatch> base = bench.Batches(MeshPass::BasePass);
    REQUIRE(!base.IsEmpty());
    uint32 casting = 0;
    uint32 other = 0;
    for (const render::InstanceBatch& batch : base) {
        casting += batch.castContactShadow ? 1u : 0u;
        other += batch.castContactShadow ? 0u : 1u;
        CHECK(batch.count == (batch.castContactShadow ? 1u : 2u));
    }

    CHECK(casting > 0 && casting == other);
    // 위치 depth는 나누지 않고 시전 마커가 없다.
    for (const render::InstanceBatch& batch : bench.Batches(MeshPass::PositionDepth)) {
        CHECK(batch.count == 3 && !batch.castContactShadow);
    }
}

// 시험: holdout(46.5절 HO2 — RenderInstanceAlphaHoldout)도 base pass 묶음만 나눈다(그리기 flag
// 하나). 위치 depth는 holdout 인스턴스도 같이 그린다(UE도 깊이는 그대로다).
TEST(RenderMaterial_BasePassBatchesSplitByAlphaHoldout) {
    Bench bench;
    renderer_test::TestMaterial unlit(bench.allocator, {});
    REQUIRE(bench.AddMaterial(Material(0), unlit));
    const RenderMaterialId both[] = {Material(0), Material(0)};
    RenderInstanceAdd adds[] = {{Instance(0), InstanceWith(both)},
                                {Instance(1), InstanceWith(both)},
                                {Instance(2), InstanceWith(both)}};
    adds[0].desc.flags |= render::RenderInstanceAlphaHoldout;
    REQUIRE(bench.Add(adds));

    // section마다 holdout 묶음(인스턴스 0 하나)과 보통 묶음(인스턴스 1·2)이다.
    Array<render::InstanceBatch> base = bench.Batches(MeshPass::BasePass);
    REQUIRE(!base.IsEmpty());
    uint32 holdout = 0;
    uint32 other = 0;
    for (const render::InstanceBatch& batch : base) {
        holdout += batch.alphaHoldout ? 1u : 0u;
        other += batch.alphaHoldout ? 0u : 1u;
        CHECK(batch.count == (batch.alphaHoldout ? 1u : 2u));
    }

    CHECK(holdout > 0 && holdout == other);
    for (const render::InstanceBatch& batch : bench.Batches(MeshPass::PositionDepth)) {
        CHECK(batch.count == 3 && !batch.alphaHoldout);
    }
}

// 시험: 물 묶음(46.8절 HO5)도 holdout 인스턴스를 나눠 플래그를 싣는다(UE 물도 불투명 base pass).
TEST(RenderMaterial_WaterBatchesSplitByAlphaHoldout) {
    Bench bench;
    renderer_test::TestMaterialOptions waterOptions;
    waterOptions.shadingModels = 1u << static_cast<uint32>(ShadingModel::SingleLayerWater);
    renderer_test::TestMaterial water(bench.allocator, waterOptions);
    REQUIRE(bench.AddMaterial(Material(0), water));
    const RenderMaterialId both[] = {Material(0), Material(0)};
    RenderInstanceAdd adds[] = {{Instance(0), InstanceWith(both)},
                                {Instance(1), InstanceWith(both)},
                                {Instance(2), InstanceWith(both)}};
    adds[0].desc.flags |= render::RenderInstanceAlphaHoldout;
    REQUIRE(bench.Add(adds));

    Array<render::InstanceBatch> batches = bench.Batches(MeshPass::SingleLayerWater);
    REQUIRE(!batches.IsEmpty());
    uint32 holdout = 0;
    uint32 other = 0;
    for (const render::InstanceBatch& batch : batches) {
        holdout += batch.alphaHoldout ? 1u : 0u;
        other += batch.alphaHoldout ? 0u : 1u;
        CHECK(batch.count == (batch.alphaHoldout ? 1u : 2u));
    }

    CHECK(holdout > 0 && holdout == other);
}

// 반투명 묶음(46.7절 HO4)은 인스턴스마다 하나라 holdout 플래그를 그대로 싣는다.
TEST(RenderMaterial_TranslucentBatchesCarryAlphaHoldout) {
    Bench bench;
    REQUIRE(bench.ready);
    renderer_test::TestMaterialOptions translucentOptions;
    translucentOptions.blendMode = BlendMode::Translucent;
    renderer_test::TestMaterial translucent(bench.allocator, translucentOptions);
    REQUIRE(bench.AddMaterial(Material(0), translucent));
    // 시험 메시는 section 둘이라 section 머티리얼도 둘이다.
    const RenderMaterialId both[] = {Material(0), Material(0)};
    RenderInstanceAdd adds[] = {
        {Instance(0), InstanceWith(both, Mat4d::Translation(Vec3d(100.0, 0.0, 0.0)))},
        {Instance(1), InstanceWith(both, Mat4d::Translation(Vec3d(500.0, 0.0, 0.0)))}};
    adds[0].desc.flags |= render::RenderInstanceAlphaHoldout;
    REQUIRE(bench.Add(adds));

    Array<uint32> rows(bench.allocator);
    REQUIRE(rows.TryPushBack(0u) && rows.TryPushBack(1u));
    Array<uint32> indices(bench.allocator);
    Array<render::InstanceBatch> batches(bench.allocator);
    auto appended = render::AppendTranslucentBatches(bench.scene, bench.gpu, rows.View(),
                                                     render::MeshPass::Translucent, Vec3d(), 1024,
                                                     bench.allocator, indices, batches);
    REQUIRE(appended && appended.Value() == 0u);
    // 뒤 → 앞: 행 1(멂, 보통)의 section 둘 다음 행 0(가까움, holdout)의 section 둘이다.
    REQUIRE(batches.Size() == 4);
    for (usize index = 0; index < 2; ++index) {
        CHECK(indices[index] == bench.gpu.GpuRowOf(1) && !batches[index].alphaHoldout);
        CHECK(indices[index + 2] == bench.gpu.GpuRowOf(0) && batches[index + 2].alphaHoldout);
    }
}

} // namespace render_material_tests_file
