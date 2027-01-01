#include "RaySceneTestBench.h"
#include "../../RenderBase/Tests/CapturedLogs.h"

#include <Base/InitializerList.h>
#include <RenderBase/RenderLane.h>
#include <RenderData/RenderInstanceMeshPrepare.h>
#include <Renderer/Renderer.h>
#include <Renderer/RendererRayScenes.h>
#include <Task/WorkerScheduler.h>
#include <Shared/RaySceneLayout.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 메시를 바꾸기 전의 준비 요청 시험이다(Docs/Design/Renderer 53.14.8절 FU14d): 요청을 받고 버리는
// 규칙, 끝나는 조건마다의 판정, 메시를 바꾼 움직이는 표면의 급한 빌드.
using namespace rocks;
using namespace rocks::render;

namespace render_mesh_prepare_tests_file {

using namespace ray_scene_test;

constexpr RenderMeshId SplitMesh{SlotHandle{1, 1}};
constexpr RenderMeshId SkinnedMesh{SlotHandle{2, 1}};
constexpr RenderMaterialId OpaqueSections[3] = {
    MaterialId(OpaqueMaterial), MaterialId(OpaqueMaterial), MaterialId(OpaqueMaterial)};
// 가운데 section은 삼각형이 없다.
constexpr RenderMaterialId MaskedSections[3] = {
    MaterialId(OpaqueMaterial), MaterialId(MaskedMaterial), MaterialId(MaskedMaterial)};
constexpr RenderMaterialId TranslucentSections[3] = {
    MaterialId(TranslucentMaterial), MaterialId(OpaqueMaterial), MaterialId(OpaqueMaterial)};

using Prepare = SharedPtr<RenderMeshPrepare>;

RenderInstanceAdd AddOf(uint32 row, RenderInstanceKind kind = RenderInstanceKind::StaticMesh,
                        RenderMeshId mesh = BoxMeshId()) noexcept {
    RenderInstanceAdd add = InstanceAddOf(row, TranslationOf(0.0), PlainInstanceFlags, mesh);
    add.desc.kind = kind;
    return add;
}

struct PrepareBench : Bench {
    PrepareBench() noexcept {
        ready = ready && Add(AddOf(0));
        BuildAll();
    }

    // 요청 하나를 보내고 그 프레임을 판정한다. 만들지 못하면 null이다.
    Prepare Send(RenderMeshId mesh, Span<const RenderMaterialId> sections,
                 RenderInstanceId id = InstanceId(0)) noexcept {
        auto prepare = Prepare::TryMake(allocator);
        if (!prepare) {
            return {};
        }

        auto source = SharedPtr<RenderMeshPrepareSource>::TryMake(allocator, prepare.Value());
        if (!source) {
            return {};
        }

        const RenderInstanceMeshPrepare request{id, mesh, sections, source.Value()};
        SceneChangeList changes;
        changes.meshPrepares = Span<const RenderInstanceMeshPrepare>(&request, 1);
        return Apply(changes) ? prepare.Value() : Prepare{};
    }

    // 기다리는 BLAS를 모두 빌드한 것으로 한다.
    void BuildAll() noexcept {
        for (const uint32 slot : geometries.Pending()) {
            geometries.MarkBuilt(slot);
        }
    }

    // 기다리는 테이블을 모두 평가한 것으로 하거나(그 수를 돌려준다), 평가하지 못한 것으로 한다.
    uint32 EvaluateAll() noexcept {
        uint32 count = 0;
        RayOpacityJob job;
        while (opacity.NextJob(MaxRayTriangles, job)) {
            opacity.Accept(job);
            ++count;
        }

        return count;
    }

    uint32 DeclineAll(bool isImpossible) noexcept {
        uint32 count = 0;
        RayOpacityJob job;
        while (opacity.NextJob(MaxRayTriangles, job)) {
            opacity.Decline(job, isImpossible);
            ++count;
        }

        return count;
    }
};

bool IsWaiting(const Prepare& prepare) noexcept {
    return prepare->State() == RenderRequestState::Waiting;
}

bool IsDone(const Prepare& prepare) noexcept {
    return prepare->State() == RenderRequestState::Done;
}

bool HasFailed(const Prepare& prepare, ErrorCode error) noexcept {
    return prepare->State() == RenderRequestState::Failed && prepare->Error() == error;
}

// 새 메시의 BLAS가 빌드될 때까지 기다린다. 끝나면 메시와 머티리얼을 놓는다. 이미 화면에 있는 물체의
// BLAS가 목록의 앞이다.
TEST(RenderMeshPrepare_WaitsForTheGeometry) {
    PrepareBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.Add(AddOf(1, RenderInstanceKind::StaticMesh, SplitMesh)) && bench.Remove(1));
    bench.geometries.RemoveMesh(SplitMesh);
    REQUIRE(bench.meshes.UserCount(SplitMesh) == 0);
    const uint32 users = bench.materials.table.UserCount(MaterialId(MaskedMaterial));
    const Prepare prepare = bench.Send(SplitMesh, OpaqueSections);
    REQUIRE(prepare && IsWaiting(prepare));
    CHECK(bench.scene.HasWaitingMeshPrepares() && bench.meshes.UserCount(SplitMesh) == 1);
    REQUIRE(bench.geometries.Pending().Size() == 1);
    const uint32 slot = bench.geometries.Pending()[0];
    CHECK(bench.geometries.Slot(slot).mesh == SplitMesh);

    // 갱신마다 다시 요청하므로 요청이 없는 것을 놓는 규칙에 걸리지 않는다.
    REQUIRE(bench.Apply());
    CHECK(IsWaiting(prepare) && bench.geometries.Slot(slot).requestedFrame == bench.frame);
    bench.BuildAll();
    REQUIRE(bench.Apply());
    CHECK(IsDone(prepare) && !bench.scene.HasWaitingMeshPrepares());
    REQUIRE(bench.Apply());
    CHECK(bench.scene.MeshPrepares().IsEmpty() && bench.meshes.UserCount(SplitMesh) == 0);
    CHECK(bench.materials.table.UserCount(MaterialId(MaskedMaterial)) == users);
}

// 광선으로 그릴 수 없는 메시면 기다릴 것이 없다.
TEST(RenderMeshPrepare_UnusableGeometryIsDone) {
    PrepareBench bench;
    REQUIRE(bench.ready);
    const Prepare prepare = bench.Send(SplitMesh, MaskedSections);
    REQUIRE(prepare && IsWaiting(prepare) && bench.geometries.Pending().Size() == 1);
    bench.geometries.MarkUnusable(bench.geometries.Pending()[0]);
    REQUIRE(bench.Apply());
    CHECK(IsDone(prepare));
}

// 삼각형 테이블이 가득 차 칸을 얻지 못한 메시도 기다리지 않는다.
TEST(RenderMeshPrepare_FullTriangleTableIsDone) {
    PrepareBench bench;
    REQUIRE(bench.ready);
    render::testing::CapturedLogs logs;
    LogInstallScope installed(logs.logs);
    // 남은 자리를 메시 하나로 채운다.
    const uint32 used = bench.geometries.Slot(0).triangleCount;
    RenderMesh filler(bench.allocator);
    REQUIRE(filler.sections.TryPushBack(RenderMeshSection{0, (MaxRayTriangles - used) * 3}));
    auto filled = bench.geometries.Request(BoxMeshId(9), filler, bench.frame);
    REQUIRE(filled && filled.Value() != NoRayGeometry);
    const Prepare prepare = bench.Send(SplitMesh, OpaqueSections);
    CHECK(prepare && IsDone(prepare));
    CHECK(logs.CountAll(LogLevel::Error) == 1);
}

// 지금 광선 장면에 없는 물체는 지킬 그림이 없다: 옛 BLAS가 없거나, 숨었거나, 너무 멀다.
TEST(RenderMeshPrepare_UntracedInstancesAreDone) {
    PrepareBench bench;
    REQUIRE(bench.ready);
    RenderInstanceAdd hidden = AddOf(2);
    hidden.desc.flags = 0;
    RenderInstanceAdd far = AddOf(3);
    far.desc.localToWorld = TranslationOf(1.0e7);
    REQUIRE(bench.Add(AddOf(1, RenderInstanceKind::SkinnedMesh, SkinnedMesh)));
    REQUIRE(bench.Add(hidden) && bench.Add(far));
    REQUIRE(bench.instances.Candidates().Size() == 2);
    for (const uint32 row : {2u, 3u}) {
        const Prepare prepare = bench.Send(SplitMesh, OpaqueSections, InstanceId(row));
        CHECK(prepare && IsDone(prepare));
    }

    // 뼈대가 있는 물체의 BLAS는 아직 빌드하지 않았다.
    const Prepare unbuilt =
        bench.Send(SkinnedMesh, Span<const RenderMaterialId>(&MaskedSections[1], 1), InstanceId(1));
    CHECK(unbuilt && IsDone(unbuilt));

    // 앞에서 추적했어도 이번 갱신에서 멀어졌으면 같다.
    bench.origin = Vec3d(1.0e7, 0.0, 0.0);
    const Prepare left = bench.Send(SplitMesh, OpaqueSections);
    CHECK(left && IsDone(left));
}

// 마스크 section의 테이블도 다 구해져야 한다. 빈 section의 테이블은 요청하지 않는다.
TEST(RenderMeshPrepare_WaitsForTheOpacityTable) {
    PrepareBench bench;
    REQUIRE(bench.ready && bench.Add(AddOf(1)));
    const uint32 gpuRow = bench.gpu.GpuRowOf(1);
    REQUIRE(gpuRow != 0);
    const Prepare prepare = bench.Send(SplitMesh, MaskedSections, InstanceId(1));
    REQUIRE(prepare && IsWaiting(prepare) && bench.opacity.TableCount() == 1);
    bench.BuildAll();
    REQUIRE(bench.Apply());
    CHECK(IsWaiting(prepare));
    // 물체의 값을 줄 GPU Scene 행은 지금 그리는 인스턴스의 것이다.
    RayOpacityJob job;
    REQUIRE(bench.opacity.NextJob(MaxRayTriangles, job));
    CHECK(job.key.mesh == SplitMesh && job.key.section == 2 && !job.key.transmission);
    CHECK(job.gpuRow == gpuRow && job.triangleCount == 8);
    bench.opacity.Accept(job);
    REQUIRE(bench.Apply());
    CHECK(IsDone(prepare));
}

// 뒤 section의 테이블이 먼저 끝나도 앞 section의 것을 기다린다.
TEST(RenderMeshPrepare_WaitsForEverySection) {
    PrepareBench bench;
    REQUIRE(bench.ready);
    const RenderMaterialId sections[3] = {MaterialId(MaskedMaterial), MaterialId(OpaqueMaterial),
                                          MaterialId(MaskedMaterial)};
    const Prepare prepare = bench.Send(SplitMesh, sections);
    REQUIRE(prepare && bench.opacity.TableCount() == 2);
    bench.BuildAll();
    RayOpacityJob first;
    RayOpacityJob last;
    REQUIRE(bench.opacity.NextJob(MaxRayTriangles, first));
    REQUIRE(bench.opacity.NextJob(MaxRayTriangles, last));
    REQUIRE(first.key.section == 0 && last.key.section == 2);
    bench.opacity.Accept(last);
    REQUIRE(bench.Apply());
    CHECK(IsWaiting(prepare));
    // 다 구한 뒤 section의 테이블도 프레임마다 다시 구하므로 수를 견주지 않는다.
    REQUIRE(bench.EvaluateAll() != 0);
    REQUIRE(bench.Apply());
    CHECK(IsDone(prepare));
}

// 테이블이 먼저 끝나도 BLAS를 기다린다.
TEST(RenderMeshPrepare_OpacityAloneIsNotEnough) {
    PrepareBench bench;
    REQUIRE(bench.ready);
    const Prepare prepare = bench.Send(SplitMesh, MaskedSections);
    REQUIRE(prepare && bench.EvaluateAll() == 1);
    REQUIRE(bench.Apply());
    CHECK(IsWaiting(prepare));
    CHECK(bench.opacity.Slot(0).requestedFrame == bench.frame);
    bench.BuildAll();
    REQUIRE(bench.Apply());
    CHECK(IsDone(prepare));
}

// 평가할 수 없는 테이블과 자리를 잡지 못한 테이블, 끈 설정은 기다리지 않는다. 아직 준비 중인 것은
// 기다린다.
TEST(RenderMeshPrepare_ImpossibleTablesAreDone) {
    for (const bool isImpossible : {false, true}) {
        PrepareBench bench;
        REQUIRE(bench.ready);
        const Prepare prepare = bench.Send(SplitMesh, MaskedSections);
        REQUIRE(prepare);
        bench.BuildAll();
        REQUIRE(bench.DeclineAll(isImpossible) == 1);
        REQUIRE(bench.Apply());
        CHECK(IsDone(prepare) == isImpossible && IsWaiting(prepare) != isImpossible);
    }

    for (const bool noRoom : {false, true}) {
        PrepareBench bench;
        REQUIRE(bench.ready);
        bench.settings.opacity = noRoom;
        bench.opacity.SetLimits(noRoom ? 4u : 1u << 20, 1u << 20);
        const Prepare prepare = bench.Send(SplitMesh, MaskedSections);
        REQUIRE(prepare && IsWaiting(prepare) && bench.opacity.TableCount() == 0);
        bench.BuildAll();
        REQUIRE(bench.Apply());
        CHECK(IsDone(prepare));
    }
}

// 반투명 section의 투과 테이블은 경로 추적 view가 있을 때만 기다린다.
TEST(RenderMeshPrepare_PathTracedViewsWaitForTransmission) {
    for (const bool pathTraced : {false, true}) {
        PrepareBench bench;
        REQUIRE(bench.ready);
        bench.pathTraced = pathTraced;
        const Prepare prepare = bench.Send(SplitMesh, TranslucentSections);
        REQUIRE(prepare && bench.opacity.TableCount() == (pathTraced ? 1u : 0u));
        bench.BuildAll();
        REQUIRE(bench.Apply());
        CHECK(IsWaiting(prepare) == pathTraced);
        CHECK(!pathTraced || bench.opacity.Slot(0).key.transmission);
        REQUIRE(bench.EvaluateAll() == (pathTraced ? 1u : 0u));
        REQUIRE(bench.Apply());
        CHECK(IsDone(prepare));
    }
}

// 광선이 보지 않을 section의 테이블은 기다리지 않는다. 광선 추적에서 뺀 section과 끈 section의
// 마스크, 그림자를 끈 section의 투과가 그렇다.
TEST(RenderMeshPrepare_SectionSettingsNeedNoTable) {
    constexpr RenderMeshId SettingMesh{SlotHandle{9, 1}};
    for (uint32 setting = 0; setting < 4; ++setting) {
        PrepareBench bench;
        REQUIRE(bench.ready);
        RenderMeshSection sections[3] = {{0, 12}, {12, 12}, {24, 12}};
        sections[0].visibleInRayTracing = setting != 1;
        sections[0].disabled = setting == 2;
        sections[0].castShadow = setting != 3;
        RenderMeshDesc mesh = bench.single.desc;
        mesh.sections = sections;
        REQUIRE(bench.meshes.Add(SettingMesh, mesh));
        // 투과는 경로 추적 view에서만 필요하다.
        for (const bool pathTraced : {false, true}) {
            bench.pathTraced = pathTraced;
            const RenderMaterialId used[3] = {
                MaterialId(pathTraced ? TranslucentMaterial : MaskedMaterial),
                MaterialId(OpaqueMaterial), MaterialId(OpaqueMaterial)};
            const uint32 before = bench.opacity.TableCount();
            const Prepare prepare = bench.Send(SettingMesh, used);
            // 그림자를 끈 section도 마스크는 카메라 광선이 본다.
            const bool needs = setting == 0 || (setting == 3 && !pathTraced);
            REQUIRE(prepare);
            CHECK(bench.opacity.TableCount() - before == (needs ? 1u : 0u));
        }
    }
}

// 머티리얼이 준비되지 않은 section은 바꾼 뒤에 그려지지 않으므로 기다린다.
TEST(RenderMeshPrepare_WaitsForTheMaterials) {
    PrepareBench bench;
    REQUIRE(bench.ready);
    TestMaterialOptions options;
    options.usesTexture = true;
    TestMaterial textured(bench.allocator, options);
    const RenderMaterialId id = MaterialId(20);
    bench.materials.context.texture = RenderResourceState::Pending;
    REQUIRE(textured.ready && bench.materials.table.Add(id, textured.Desc()));
    const RenderMaterialId sections[3] = {MaterialId(OpaqueMaterial), MaterialId(OpaqueMaterial),
                                          id};
    const Prepare prepare = bench.Send(SplitMesh, sections);
    REQUIRE(prepare);
    bench.BuildAll();
    REQUIRE(bench.Apply());
    CHECK(IsWaiting(prepare));
    bench.materials.context.texture = RenderResourceState::Ready;
    bench.materials.table.RefreshWaiting();
    REQUIRE(bench.Apply());
    CHECK(IsDone(prepare));
    REQUIRE(bench.Apply());
    CHECK(bench.materials.table.Remove(id));
}

// 움직이는 표면의 BLAS는 미리 만들지 않는다. 마스크 테이블은 기다린다.
TEST(RenderMeshPrepare_DeformedSurfacesWaitForTablesOnly) {
    PrepareBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.Add(AddOf(1, RenderInstanceKind::SkinnedMesh, SkinnedMesh)));
    bench.BuildAll();
    const uint32 slots = bench.geometries.SlotCount();
    const Prepare opaque =
        bench.Send(SkinnedMesh, Span<const RenderMaterialId>(&OpaqueSections[0], 1), InstanceId(1));
    CHECK(opaque && IsDone(opaque) && bench.geometries.SlotCount() == slots);
    const Prepare masked =
        bench.Send(SkinnedMesh, Span<const RenderMaterialId>(&MaskedSections[1], 1), InstanceId(1));
    REQUIRE(masked && IsWaiting(masked) && bench.EvaluateAll() == 1);
    REQUIRE(bench.Apply());
    CHECK(IsDone(masked) && bench.geometries.SlotCount() == slots);
}

// 끝내 준비되지 않아도 정한 횟수를 보면 끝낸다. 장면에 한 번만 알린다.
TEST(RenderMeshPrepare_StopsWaitingAfterTheLimit) {
    PrepareBench bench;
    REQUIRE(bench.ready);
    render::testing::CapturedLogs logs;
    LogInstallScope installed(logs.logs);
    for (uint32 round = 0; round < 2; ++round) {
        const Prepare prepare = bench.Send(SplitMesh, OpaqueSections);
        REQUIRE(prepare);
        for (uint32 check = 2; check < RenderMeshPrepareRequest::MaxChecks; ++check) {
            REQUIRE(bench.Apply());
        }

        CHECK(IsWaiting(prepare));
        REQUIRE(bench.Apply());
        CHECK(IsDone(prepare));
    }

    CHECK(logs.CountAll(LogLevel::Info) == 1);
}

// view가 없는 packet은 무엇이 보이는지 말해 주지 않으므로 판정하지 않는다. 광선을 쏘는 view가
// 없으면 준비할 장면이 없다.
TEST(RenderMeshPrepare_JudgedOnlyWithViews) {
    PrepareBench bench;
    REQUIRE(bench.ready);
    bench.traced = false;
    ViewDesc view;
    view.id = MainView;
    view.cameraLocation = bench.origin;
    view.raySceneVisualization = RaySceneVisualization::Normals;
    RendererRayScenes scenes(bench.allocator);
    scenes.SetCaps(RaySceneCaps{true});
    const auto update = [&](uint32 viewCount) noexcept {
        ++bench.frame;
        return scenes
            .Update(bench.scene, bench.gpu, bench.meshes, bench.materials,
                    Span<const ViewDesc>(&view, viewCount), {}, bench.frame, {},
                    bench.scene.MeshPrepares())
            .IsOk();
    };
    REQUIRE(update(1) && scenes.Geometries().Pending().Size() == 1);
    scenes.Geometries().MarkBuilt(scenes.Geometries().Pending()[0]);

    // Bench의 장면은 추적하지 않으므로 요청을 끝낸다. 렌더러의 장면이 보게 다시 보낸다.
    auto prepare = Prepare::TryMake(bench.allocator);
    REQUIRE(prepare);
    auto source = SharedPtr<RenderMeshPrepareSource>::TryMake(bench.allocator, prepare.Value());
    REQUIRE(source);
    const RenderInstanceMeshPrepare request{InstanceId(0), SplitMesh, OpaqueSections,
                                            source.Value()};
    SceneChangeList changes;
    changes.meshPrepares = Span<const RenderInstanceMeshPrepare>(&request, 1);
    REQUIRE(
        bench.scene.ApplyInstanceChanges(changes, bench.meshes, bench.materials, ++bench.frame));
    REQUIRE(update(0));
    CHECK(IsWaiting(prepare.Value()) && scenes.Geometries().Pending().IsEmpty());
    REQUIRE(update(1));
    CHECK(IsWaiting(prepare.Value()) && scenes.Geometries().Pending().Size() == 1);
    REQUIRE(update(0));
    CHECK(IsWaiting(prepare.Value()));
    view.raySceneVisualization = RaySceneVisualization::None;
    REQUIRE(update(1));
    CHECK(IsDone(prepare.Value()));
}

// 렌더러가 요청을 광선 장면에 넘기고, 끝난 요청의 메시는 다른 장면의 packet도 지울 수 있다. 경로
// 추적의 누적은 이어진다. packet을 받지 못하면 그 까닭으로 끝난다.
TEST(RenderMeshPrepare_RendererJudgesAndReleases) {
    SystemAllocator allocator;
    test::NFailAllocator failing(allocator);
    WorkerScheduler scheduler(allocator);
    Renderer renderer(failing, {&scheduler, DefaultFrameSlots});
    renderer_test::TestMaterialContext context;
    renderer.SetMaterialContext(&context.context);
    TestMaterial opaque(allocator, {});
    const BoxMesh mesh(50.0);
    REQUIRE(opaque.ready);
    const RenderMaterialAdd materialAdd{renderer_test::DrawMaterialId, opaque.Desc()};
    const RenderMeshAdd meshAdds[] = {{BoxMeshId(), mesh.desc}, {BoxMeshId(1), mesh.desc}};
    const RenderInstanceAdd add = InstanceAddOf(0, TranslationOf(300.0));
    ViewDesc view;
    view.id = MainView;
    view.renderSize = view.bufferSize = view.outputSize = IntVec2(32, 32);
    view.raySceneVisualization = RaySceneVisualization::Normals;
    const Span<const ViewDesc> views(&view, 1);
    RaySceneCaps caps;
    caps.supported = true;
    renderer.SetRaySceneCaps(caps);

    auto prepare = Prepare::TryMake(allocator);
    auto refused = Prepare::TryMake(allocator);
    REQUIRE(prepare && refused);
    auto source = SharedPtr<RenderMeshPrepareSource>::TryMake(allocator, prepare.Value());
    auto refusedSource = SharedPtr<RenderMeshPrepareSource>::TryMake(allocator, refused.Value());
    REQUIRE(source && refusedSource);
    RenderInstanceMeshPrepare request{InstanceId(0), BoxMeshId(1),
                                      renderer_test::DrawSectionMaterials, refusedSource.Value()};
    RendererFramePacket packet;
    packet.scene = Scene;
    packet.changes.meshPrepares = Span<const RenderInstanceMeshPrepare>(&request, 1);
    failing.FailOnAttempt(1);
    CHECK(!renderer.ApplyFrame(packet, 1));
    failing.DisableFailure();
    CHECK(HasFailed(refused.Value(), ErrorCode::OutOfMemory));

    packet.views = views;
    packet.changes = {};
    packet.changes.materialAdds = Span<const RenderMaterialAdd>(&materialAdd, 1);
    packet.changes.meshAdds = meshAdds;
    packet.changes.adds = Span<const RenderInstanceAdd>(&add, 1);
    REQUIRE(renderer.ApplyFrame(packet, 1));
    RayGeometryCache& geometries = renderer.RayScenes().Geometries();
    REQUIRE(geometries.Pending().Size() == 1);
    geometries.MarkBuilt(geometries.Pending()[0]);
    const uint64 accumulation = renderer.PathTracingInvalidation();

    // view가 없는 packet의 요청은 다음에 그리는 프레임이 판정한다.
    request.source = source.Value();
    packet.views = {};
    packet.changes = {};
    packet.changes.meshPrepares = Span<const RenderInstanceMeshPrepare>(&request, 1);
    REQUIRE(renderer.ApplyFrame(packet, 2));
    CHECK(IsWaiting(prepare.Value()));
    packet.views = views;
    packet.changes = {};
    REQUIRE(renderer.ApplyFrame(packet, 3));
    REQUIRE(IsWaiting(prepare.Value()) && geometries.Pending().Size() == 1);
    CHECK(renderer.PathTracingInvalidation() == accumulation);
    geometries.MarkBuilt(geometries.Pending()[0]);
    REQUIRE(renderer.ApplyFrame(packet, 4));
    CHECK(IsDone(prepare.Value()));

    const RenderMeshId removed = BoxMeshId(1);
    RendererFramePacket other;
    other.scene = RenderSceneId{13, 1, 0};
    other.changes.meshRemoves = Span<const RenderMeshId>(&removed, 1);
    REQUIRE(renderer.ApplyFrame(other, 5));
    CHECK(renderer.Meshes().Find(removed) == nullptr);
}

// 게임이 취소하면 다음 적용이 메시와 머티리얼을 놓는다. 같은 인스턴스의 새 요청은 앞의 것을
// 대신한다.
TEST(RenderMeshPrepare_CancelledRequestsAreReleased) {
    PrepareBench bench;
    REQUIRE(bench.ready);
    const Prepare first = bench.Send(SplitMesh, MaskedSections);
    REQUIRE(first && IsWaiting(first));
    const uint32 users = bench.materials.table.UserCount(MaterialId(MaskedMaterial));
    CHECK(users == 2 && bench.meshes.UserCount(SplitMesh) == 1);
    const Prepare second = bench.Send(SplitMesh, OpaqueSections);
    REQUIRE(second && IsWaiting(second));
    CHECK(first->State() == RenderRequestState::Cancelled);
    CHECK(bench.scene.MeshPrepares().Size() == 1 && bench.meshes.UserCount(SplitMesh) == 1);
    CHECK(bench.materials.table.UserCount(MaterialId(MaskedMaterial)) == 0);

    second->Cancel();
    CHECK(!bench.scene.HasWaitingMeshPrepares());
    REQUIRE(bench.Apply());
    CHECK(bench.scene.MeshPrepares().IsEmpty() && bench.meshes.UserCount(SplitMesh) == 0);
    CHECK(second->State() == RenderRequestState::Cancelled);
}

// 인스턴스를 빼거나 장면을 지우면 실패로 끝난다. 다른 인스턴스의 요청은 그대로다.
TEST(RenderMeshPrepare_RemovedInstancesFail) {
    PrepareBench bench;
    REQUIRE(bench.ready && bench.Add(AddOf(1)));
    // 목록의 맨 앞이 아닌 요청의 인스턴스를 먼저 뺀다.
    const Prepare second = bench.Send(SplitMesh, MaskedSections, InstanceId(1));
    const Prepare first = bench.Send(SplitMesh, MaskedSections);
    REQUIRE(first && second && IsWaiting(first) && IsWaiting(second));
    REQUIRE(bench.meshes.UserCount(SplitMesh) == 2);
    REQUIRE(bench.Remove(0));
    CHECK(HasFailed(first, ErrorCode::NotFound) && IsWaiting(second));
    CHECK(bench.meshes.UserCount(SplitMesh) == 1);
    bench.scene.Clear(bench.meshes, bench.materials);
    CHECK(HasFailed(second, ErrorCode::NotFound) && bench.meshes.UserCount(SplitMesh) == 0);
    CHECK(bench.materials.table.UserCount(MaterialId(MaskedMaterial)) == 0);
}

// 맞지 않는 요청은 그것만 실패하고 앞의 요청이 남는다.
TEST(RenderMeshPrepare_InvalidRequestsFail) {
    PrepareBench bench;
    REQUIRE(bench.ready);
    RenderInstanceAdd particles;
    particles.id = InstanceId(1);
    particles.desc.kind = RenderInstanceKind::Particles;
    particles.desc.localBounds = bench.single.desc.bounds;
    REQUIRE(bench.Add(particles));
    const Prepare first = bench.Send(SplitMesh, OpaqueSections);
    REQUIRE(first);
    render::testing::CapturedLogs logs;
    LogInstallScope installed(logs.logs);
    struct Case {
        RenderMeshId mesh;
        usize sections;
        RenderInstanceId id;
    };
    const Case cases[] = {{SplitMesh, 3, InstanceId(7)},    {SplitMesh, 3, InstanceId(0, 2)},
                          {SplitMesh, 3, InstanceId(1)},    {SplitMesh, 2, InstanceId(0)},
                          {BoxMeshId(9), 3, InstanceId(0)}, {SkinnedMesh, 1, InstanceId(0)}};
    for (const Case& each : cases) {
        const Prepare prepare = bench.Send(
            each.mesh, Span<const RenderMaterialId>(OpaqueSections, each.sections), each.id);
        CHECK(prepare && HasFailed(prepare, ErrorCode::InvalidArgument));
    }

    CHECK(logs.CountAll(LogLevel::Error) == 6);
    CHECK(IsWaiting(first) && bench.scene.MeshPrepares().Size() == 1);
}

// 할당에 실패한 요청은 OutOfMemory로 끝나고 사용자를 남기지 않는다. 앞의 요청은 그대로다.
TEST(RenderMeshPrepare_AllocationFailuresFail) {
    PrepareBench bench;
    REQUIRE(bench.ready);
    uint64 attempt = 1;
    for (bool done = false; !done; ++attempt) {
        REQUIRE(attempt < 16);
        test::NFailAllocator failing(bench.allocator);
        RenderScene scene(failing, RenderSceneId{13, 1, 0});
        const RenderInstanceAdd add = AddOf(0);
        SceneChangeList changes;
        changes.adds = Span<const RenderInstanceAdd>(&add, 1);
        REQUIRE(scene.ApplyInstanceChanges(changes, bench.meshes, bench.materials, 1));
        auto prepare = Prepare::TryMake(bench.allocator);
        REQUIRE(prepare);
        auto source = SharedPtr<RenderMeshPrepareSource>::TryMake(bench.allocator, prepare.Value());
        REQUIRE(source);
        const RenderInstanceMeshPrepare request{InstanceId(0), SplitMesh, MaskedSections,
                                                source.Value()};
        changes = {};
        changes.meshPrepares = Span<const RenderInstanceMeshPrepare>(&request, 1);
        failing.FailOnAttempt(attempt);
        const bool applied =
            scene.ApplyInstanceChanges(changes, bench.meshes, bench.materials, 2).IsOk();
        failing.DisableFailure();
        done = applied && IsWaiting(prepare.Value());
        if (!done) {
            CHECK(!applied || HasFailed(prepare.Value(), ErrorCode::OutOfMemory));
            CHECK(scene.MeshPrepares().IsEmpty() && bench.meshes.UserCount(SplitMesh) == 0);
            CHECK(bench.materials.table.UserCount(MaterialId(MaskedMaterial)) == 0);
        }

        scene.Clear(bench.meshes, bench.materials);
    }

    CHECK(attempt > 3);
}

// 보이던 움직이는 표면이 메시를 바꾸면 새 BLAS를 상한과 상관없이 가장 먼저 빌드한다. 아직 보이지
// 않던 것은 보통 순서다.
TEST(RayGeometryCache_ReplacedDeformedGeometryIsUrgent) {
    Bench bench;
    REQUIRE(bench.ready);
    RayGeometryCache& cache = bench.geometries;
    cache.SetTriangleBudget(12);
    const RenderMesh& single = *bench.meshes.Find(BoxMeshId(0));
    const RenderMesh& split = *bench.meshes.Find(SplitMesh);
    RayDeformedGeometryRef shown;
    RayDeformedGeometryRef unseen;
    cache.BeginRequests(1);
    REQUIRE(cache.RequestDeformed(shown, BoxMeshId(0), single, 0, 0, 1));
    REQUIRE(cache.RequestDeformed(unseen, BoxMeshId(0), single, 1, 1, 1));
    CHECK(!cache.Slot(shown.slot).urgent);
    cache.MarkBuilt(shown.slot);

    cache.BeginRequests(2);
    auto still = cache.Request(BoxMeshId(0), single, 2);
    REQUIRE(still && cache.RequestDeformed(unseen, SplitMesh, split, 1, 1, 2));
    REQUIRE(cache.RequestDeformed(shown, SplitMesh, split, 0, 0, 2));
    REQUIRE(cache.Pending().Size() == 3);
    CHECK(cache.Pending()[0] == shown.slot && cache.Pending()[1] == still.Value() &&
          cache.Pending()[2] == unseen.slot);
    CHECK(cache.Slot(shown.slot).urgent && !cache.Slot(unseen.slot).urgent);
    CHECK(cache.CanBuild(shown.slot, 1, 12) && !cache.CanBuild(unseen.slot, 1, 12));

    // 빌드하지 못한 급한 칸은 다음 프레임에도 앞이고, 급한 것끼리는 요청 순이다.
    cache.BeginRequests(3);
    REQUIRE(cache.Request(BoxMeshId(0), single, 3));
    REQUIRE(cache.RequestDeformed(shown, SplitMesh, split, 0, 0, 3));
    CHECK(cache.Pending()[0] == shown.slot);
    cache.MarkBuilt(shown.slot);
    CHECK(!cache.Slot(shown.slot).urgent);

    cache.MarkBuilt(still.Value());
    cache.BeginRequests(4);
    REQUIRE(cache.RequestDeformed(unseen, SplitMesh, split, 1, 1, 4));
    cache.MarkBuilt(unseen.slot);
    cache.BeginRequests(5);
    REQUIRE(cache.RequestDeformed(shown, BoxMeshId(0), single, 0, 0, 5));
    REQUIRE(cache.RequestDeformed(unseen, BoxMeshId(0), single, 1, 1, 5));
    REQUIRE(cache.Pending().Size() == 2);
    CHECK(cache.Slot(shown.slot).urgent && cache.Slot(unseen.slot).urgent);
    CHECK(cache.Pending()[0] == shown.slot && cache.Pending()[1] == unseen.slot);
}

// 이어서 구할 테이블만 센다: 다 구한 것, 평가할 수 없는 것, 버퍼에 들지 않는 것은 빼고, 이번에
// 요청하지 않은 것도 뺀다.
TEST(RayOpacityCache_UnfinishedTablesCanStillProgress) {
    Bench bench;
    REQUIRE(bench.ready);
    RayOpacityCache& cache = bench.opacity;
    const RayOpacityKey key{SplitMesh, 0, MaterialId(MaskedMaterial)};
    RayOpacityRef ref;
    CHECK(!cache.IsSettled(ref));
    cache.BeginRequests(1);
    REQUIRE(cache.Request(ref, key, {4, 0}));
    CHECK(cache.HasUnfinishedTables(MaxRayTriangles) && !cache.HasUnfinishedTables(1));
    CHECK(!cache.IsSettled(ref));
    RayOpacityJob job;
    REQUIRE(cache.NextJob(MaxRayTriangles, job));
    cache.Decline(job, true);
    CHECK(!cache.HasUnfinishedTables(MaxRayTriangles) && cache.IsSettled(ref));

    // 평가할 수 없던 것도 프레임마다 다시 내준다.
    cache.BeginRequests(2);
    REQUIRE(cache.Request(ref, key, {4, 0}) && cache.NextJob(MaxRayTriangles, job));
    cache.Decline(job, false);
    CHECK(cache.HasUnfinishedTables(MaxRayTriangles) && !cache.IsSettled(ref));
    cache.BeginRequests(3);
    CHECK(!cache.HasUnfinishedTables(MaxRayTriangles));
    REQUIRE(cache.Request(ref, key, {4, 0}) && cache.NextJob(MaxRayTriangles, job));
    cache.Decline(job, true);
    cache.BeginRequests(4);
    REQUIRE(cache.Request(ref, key, {4, 0}) && cache.NextJob(MaxRayTriangles, job));
    cache.Accept(job);
    CHECK(cache.Slot(ref.slot).ready && !cache.Slot(ref.slot).isUnevaluable);
    CHECK(!cache.HasUnfinishedTables(MaxRayTriangles) && cache.IsSettled(ref));
}

} // namespace render_mesh_prepare_tests_file
