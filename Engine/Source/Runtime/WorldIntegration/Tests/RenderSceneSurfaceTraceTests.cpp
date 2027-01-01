#include "SceneMeshTestSupport.h"

#include <Platform/PlatformMath.h>
#include <Core/Math/MathUtility.h>
#include <RenderData/RenderSurfaceMaterialTrace.h>
#include <TestSupport/Test.h>

// 표면 물리 재질 요청 시험이다(Docs/Design/MaterialSystem 21.7절): 렌더러가 이번 packet까지 받아
// 그리는 인스턴스의, 물리 재질 출력이 있는 보이는 섹션만 싣고, 답을 그릴 때의 재질로 풀며, 요청
// 하나에 결과가 꼭 하나 나온다.
namespace rocks::test {

namespace render_scene_surface_trace_tests_file {

using namespace rocks::test::scene_mesh_test_support;

constexpr AssetId TracedMaterial{Guid{0x5253545200000000ull, 1}};
constexpr AssetId Rock{Guid{0x5253545200000000ull, 2}};
constexpr AssetId Snow{Guid{0x5253545200000000ull, 3}};
constexpr AssetId Moss{Guid{0x5253545200000000ull, 4}};
constexpr AssetId Outputs[] = {Rock, Snow};
constexpr AssetId OtherOutputs[] = {Moss};
constexpr uint8 HitAlpha = 255;
// 결과가 없거나 하나가 아니라는 답이다(이 요청의 오류로는 나오지 않는다).
constexpr ErrorCode NoOnlyResult = ErrorCode::StaleHandle;
// packet을 만들지 못했다는 답이다.
constexpr usize NoFrame = 1000;

// 섹션 셋(슬롯 0, 1, 0)인 메시 하나가 있는 장면이다. 슬롯 1의 머티리얼에만 물리 재질 출력이 있다.
struct TraceRig {
    bool Begin() noexcept {
        if (!rig.Begin()) {
            return false;
        }

        rig.resources.sectionCount = 3;
        rig.resources.sectionSlots[1] = 1;
        rig.resources.Ensure(MaterialAsset).state = MaterialRenderState::Ready;
        Traced().state = MaterialRenderState::Ready;
        Traced().physicalOutputs = Outputs;
        component = rig.AddMesh(actor);
        return !component.IsNull() && SetSlots(MaterialAsset, TracedMaterial);
    }

    FakeResources::Entry& Traced() noexcept {
        return rig.resources.Ensure(TracedMaterial);
    }

    // 메시를 다시 읽은 것처럼 렌더 상태를 다시 만든다.
    bool SetSlots(AssetId first, AssetId second) noexcept {
        return IsTrue(rig.world->With<StaticMeshComponent>(
            component, [&](StaticMeshComponent& mesh) noexcept {
                StaticMeshLoadInfo info(rig.allocator);
                info.materialSlotCount = 2;
                info.renderLodCount = MeshLodCount;
                return info.renderSlotMaterials.TryPushBack(first).IsOk() &&
                       info.renderSlotMaterials.TryPushBack(second).IsOk() &&
                       mesh.ApplyLoadedMeshInfo(MeshAsset, info).IsOk();
            }));
    }

    uint32 Request() noexcept {
        auto request = rig.scene->RequestSurfaceMaterialTrace(
            {.components = Span<const ObjectHandle>(&component, 1),
             .start = Vec3d(1.0, 2.0, 3.0),
             .direction = Vec3d(0.0, 3.0, 4.0),
             .maxDistance = 50.0});
        return request ? request.Value() : 0u;
    }

    // 한 프레임을 보내고 실린 요청 수를 돌려준다.
    usize Send(bool accepted = true) noexcept {
        RenderSceneFrame frame;
        draws = 0;
        if (!rig.Frame(frame) || frame.packets.Size() != 1) {
            return NoFrame;
        }

        const render::RendererFramePacket& packet = frame.packets[0];
        if (!packet.changes.adds.IsEmpty()) {
            instance = packet.changes.adds[0].id;
        }

        if (!packet.surfaceMaterialTraces.IsEmpty()) {
            sent = packet.surfaceMaterialTraces[0];
            draws = sent.draws.Size();
            first = sent.draws[0];
        }

        rig.connection->Commit(accepted);
        return packet.surfaceMaterialTraces.Size();
    }

    // 렌더 lane처럼 답을 게시한다.
    bool Post(uint32 request, uint8 draw, uint8 output, uint8 alpha = HitAlpha,
              ErrorCode error = ErrorCode::None) noexcept {
        const uint8 pixel[] = {draw, 0, output, alpha};
        const Span<const uint8> bytes =
            error == ErrorCode::None ? Span<const uint8>(pixel) : Span<const uint8>();
        auto blob = render::RenderBlob::TryCopy(rig.allocator, bytes);
        return blob &&
               rig.lane
                   .PostReadbackResult(Move(blob.Value()),
                                       render::EncodeSurfaceMaterialTraceTag({request, error}))
                   .IsOk();
    }

    // 호스트처럼 통지를 넘긴다.
    bool PassNotices() noexcept {
        Array<render::RenderNotice> notices(rig.allocator);
        if (!rig.lane.Notices().TakeAll(notices)) {
            return false;
        }

        rig.connection->DeliverResults(notices.View());
        return true;
    }

    bool Answer(uint32 request, uint8 draw, uint8 output, uint8 alpha = HitAlpha,
                ErrorCode error = ErrorCode::None) noexcept {
        return Post(request, draw, output, alpha, error) && PassNotices();
    }

    // 결과가 하나뿐이고 request의 것이면 그 오류다. 아니면 NoOnlyResult다.
    ErrorCode TakeOnly(uint32 request) noexcept {
        if (!rig.scene->TakeSurfaceMaterialTrace(result) || result.request != request) {
            return NoOnlyResult;
        }

        SceneSurfaceMaterialTraceResult extra;
        return rig.scene->TakeSurfaceMaterialTrace(extra) ? NoOnlyResult : result.error;
    }

    // 요청 하나를 packet에 싣지 않고 끝낸 오류다. 실렸으면 NoOnlyResult다.
    ErrorCode Refusal() noexcept {
        const uint32 request = Request();
        return Send() == 0 ? TakeOnly(request) : NoOnlyResult;
    }

    SceneRig rig;
    ObjectHandle actor;
    ObjectHandle component;
    render::RenderInstanceId instance;
    // 마지막으로 실린 요청이다(draws span은 다음 프레임에 무효라 첫 값만 따로 둔다).
    render::RenderSurfaceMaterialTraceRequest sent;
    render::RenderSurfaceTraceDraw first;
    usize draws = 0;
    SceneSurfaceMaterialTraceResult result;
};

} // namespace render_scene_surface_trace_tests_file

using namespace render_scene_surface_trace_tests_file;

// 메시의 추가와 같은 packet에 실리고, 거부되면 다시 실리며, 답을 그릴 때의 재질로 푼다.
TEST(WorldIntegration_SurfaceTraceGoesWithItsMesh) {
    TraceRig trace;
    REQUIRE(trace.Begin());
    const uint32 request = trace.Request();
    REQUIRE(request != 0);
    CHECK(trace.Send(false) == 1);
    CHECK(trace.TakeOnly(request) == NoOnlyResult);
    REQUIRE(trace.Send() == 1);
    // 출력이 있는 섹션만 그린다. 방향은 단위 벡터가 된다.
    REQUIRE(trace.draws == 1);
    CHECK(trace.first.instance == trace.instance && trace.first.section == 1);
    CHECK(trace.sent.request == request && trace.sent.maxDistance == 50.0);
    CHECK(trace.sent.start.y == 2.0);
    constexpr double Tolerance = 1e-12;
    CHECK(math::Abs(trace.sent.direction.y - 0.6) < Tolerance);
    CHECK(math::Abs(trace.sent.direction.z - 0.8) < Tolerance);
    // 받아들인 요청은 다시 싣지 않는다.
    CHECK(trace.Send() == 0);

    // 답이 오기 전에 머티리얼이 바뀌어도 그린 때의 목록으로 푼다.
    trace.Traced().physicalOutputs = OtherOutputs;
    REQUIRE(trace.Answer(request, 0, 2));
    REQUIRE(trace.TakeOnly(request) == ErrorCode::None);
    CHECK(trace.result.hit && trace.result.physicalMaterial == Snow);
    CHECK(trace.result.component == trace.component && trace.result.section == 1);

    // 다음 요청은 바뀐 목록이다.
    const uint32 second = trace.Request();
    CHECK(second != request);
    REQUIRE(trace.Send() == 1);
    REQUIRE(trace.Answer(second, 0, 1));
    REQUIRE(trace.TakeOnly(second) == ErrorCode::None);
    CHECK(trace.result.physicalMaterial == Moss);
}

// 요청은 실릴 때의 장면 시간을 가져간다(view와 같은 값이다).
TEST(WorldIntegration_SurfaceTraceCarriesTheSceneTime) {
    TraceRig trace;
    REQUIRE(trace.Begin());
    constexpr double FrameSeconds = 1.0 / 64.0;
    REQUIRE(trace.rig.world->Tick(FrameSeconds));
    // 시간 배율은 게임 시간의 간격만 줄인다.
    REQUIRE(trace.rig.world->Clock().SetTimeScale(0.5));
    REQUIRE(trace.Request() != 0);
    REQUIRE(trace.Send() == 1);
    const GameClock& clock = trace.rig.world->Clock();
    CHECK(trace.sent.time > 0.0f);
    CHECK(trace.sent.time == static_cast<float>(clock.GameTimeSeconds()));
    CHECK(trace.sent.realTime == static_cast<float>(clock.UnscaledTimeSeconds()));
    // Send가 Tick을 한 번 더 돌므로 마지막 걸음의 길이다.
    CHECK(trace.sent.realDeltaTime > 0.0f);
    const double realDelta = trace.rig.world->LastStep().unscaledDeltaSeconds;
    CHECK(trace.sent.realDeltaTime == static_cast<float>(realDelta));
    CHECK(trace.sent.deltaTime == static_cast<float>(realDelta * 0.5));
}

// 맞지 않은 답, 모든 출력이 0 이하인 답, 이 요청에 없는 번호다.
TEST(WorldIntegration_SurfaceTraceReadsAnswers) {
    TraceRig trace;
    REQUIRE(trace.Begin());
    uint32 request = trace.Request();
    REQUIRE(trace.Send() == 1);
    REQUIRE(trace.Answer(request, 0, 0, 0));
    REQUIRE(trace.TakeOnly(request) == ErrorCode::None);
    CHECK(!trace.result.hit && trace.result.component.IsNull());

    request = trace.Request();
    REQUIRE(trace.Send() == 1);
    REQUIRE(trace.Answer(request, 0, 0));
    REQUIRE(trace.TakeOnly(request) == ErrorCode::None);
    CHECK(trace.result.hit && trace.result.physicalMaterial.IsNull());
    CHECK(trace.result.component == trace.component);

    // 그리기는 하나고 출력은 둘이다.
    request = trace.Request();
    REQUIRE(trace.Send() == 1);
    REQUIRE(trace.Answer(request, 1, 1));
    CHECK(trace.TakeOnly(request) == ErrorCode::CorruptData && !trace.result.hit);
    request = trace.Request();
    REQUIRE(trace.Send() == 1);
    REQUIRE(trace.Answer(request, 0, 3));
    CHECK(trace.TakeOnly(request) == ErrorCode::CorruptData && !trace.result.hit);

    // 렌더러가 그리지 못한 까닭은 그대로 나온다.
    request = trace.Request();
    REQUIRE(trace.Send() == 1);
    REQUIRE(trace.Answer(request, 0, 0, 0, ErrorCode::NotFound));
    CHECK(trace.TakeOnly(request) == ErrorCode::NotFound);
}

// 장면에 없는 컴포넌트와 숨긴 섹션은 건너뛰고, 그릴 것이 없으면 Unsupported다.
TEST(WorldIntegration_SurfaceTraceSkipsWhatIsNotDrawn) {
    TraceRig trace;
    REQUIRE(trace.Begin());
    REQUIRE(trace.Send() == 0);

    // 모르는 컴포넌트가 섞여도 나머지를 그린다.
    const ObjectHandle components[] = {ObjectHandle{}, trace.component};
    SceneSurfaceMaterialTrace wanted;
    wanted.components = components;
    wanted.direction = Vec3d(1.0, 0.0, 0.0);
    CHECK(trace.rig.scene->RequestSurfaceMaterialTrace(wanted).IsOk());
    REQUIRE(trace.Send() == 1);
    CHECK(trace.draws == 1 && trace.first.instance == trace.instance);
    wanted.components = Span<const ObjectHandle>(components, 1);
    auto unknown = trace.rig.scene->RequestSurfaceMaterialTrace(wanted);
    REQUIRE(unknown.IsOk());
    REQUIRE(trace.Send() == 0);
    CHECK(trace.TakeOnly(unknown.Value()) == ErrorCode::Unsupported);

    EditorSectionView view;
    view.isolatedSection = 0;
    trace.rig.scene->SetEditorSections(trace.component, view);
    CHECK(trace.Refusal() == ErrorCode::Unsupported);
    trace.rig.scene->SetEditorSections(trace.component, {});

    trace.Traced().physicalOutputs = {};
    CHECK(trace.Refusal() == ErrorCode::Unsupported);
    trace.Traced().physicalOutputs = Outputs;

    // 숨긴 컴포넌트는 렌더 장면에 없다. 다시 보이면 새 인스턴스로 그린다.
    const auto show = [&trace](bool isVisible) noexcept {
        return trace.rig.world
            ->With<StaticMeshComponent>(
                trace.component,
                [isVisible](StaticMeshComponent& mesh) noexcept { mesh.SetVisibility(isVisible); })
            .IsOk();
    };
    REQUIRE(show(false));
    CHECK(trace.Refusal() == ErrorCode::Unsupported);
    REQUIRE(show(true));
    CHECK(trace.Request() != 0);
    CHECK(trace.Send() == 1);
}

// 끝내 준비하지 못한 메시는 화면에 없으므로 기다리지 않고 건너뛴다. 장치 버퍼만 만들지 못한 메시는
// 기술이 있어 장면에 들어가고, 렌더러가 답한다.
TEST(WorldIntegration_SurfaceTraceSkipsFailedMeshes) {
    TraceRig trace;
    trace.rig.resources.waitingLod = 0;
    trace.rig.resources.waitingLodFailed = true;
    REQUIRE(trace.Begin());
    REQUIRE(trace.Send() == 0);
    CHECK(trace.Refusal() == ErrorCode::Unsupported);
}

// 실행 중 만든 메시가 끈 섹션은 넣지 않는다.
TEST(WorldIntegration_SurfaceTraceSkipsHiddenMeshSections) {
    RuntimeMeshScene scene;
    REQUIRE(scene.Begin());
    FakeResources::Entry& material = scene.rig.resources.Ensure(TracedMaterial);
    material.state = MaterialRenderState::Ready;
    material.physicalOutputs = Outputs;
    Quad quad(10.0f, 10.0f);
    const SceneMeshSection sections[] = {{0, 1}, {3, 1}};
    quad.desc.sections = Span<const SceneMeshSection>(sections);
    auto made = SceneMesh::TryCreate(quad.desc);
    REQUIRE(made);
    const SharedPtr<SceneMesh> mesh = made.Value();
    REQUIRE(scene.SetMesh(mesh));
    REQUIRE(scene.rig.world->With<RuntimeMeshComponent>(
        scene.component, [&scene](RuntimeMeshComponent& value) noexcept {
            SoftObjectRef<MaterialBase> traced(scene.rig.allocator);
            traced.asset = TracedMaterial;
            CHECK(value.SetMaterial(0, traced).IsOk());
            CHECK(value.SetMaterial(1, traced).IsOk());
        }));
    auto* subsystem = scene.rig.world->GetSubsystem<RenderSceneSubsystem>();
    REQUIRE(subsystem != nullptr);
    SceneSurfaceMaterialTrace wanted;
    wanted.components = Span<const ObjectHandle>(&scene.component, 1);
    wanted.direction = Vec3d(1.0, 0.0, 0.0);
    REQUIRE(subsystem->RequestSurfaceMaterialTrace(wanted).IsOk());
    REQUIRE(scene.Build() != nullptr);
    Span<const render::RenderSurfaceMaterialTraceRequest> sent =
        scene.frame.packets[0].surfaceMaterialTraces;
    REQUIRE(sent.Size() == 1);
    CHECK(sent[0].draws.Size() == 2);
    REQUIRE(Accept(scene.rig));

    REQUIRE(mesh->SetSectionVisible(0, false));
    REQUIRE(subsystem->RequestSurfaceMaterialTrace(wanted).IsOk());
    REQUIRE(scene.Build() != nullptr);
    sent = scene.frame.packets[0].surfaceMaterialTraces;
    REQUIRE(sent.Size() == 1);
    REQUIRE(sent[0].draws.Size() == 1);
    CHECK(sent[0].draws[0].section == 1);
    REQUIRE(Accept(scene.rig));
}

// 그리기 수의 상한까지는 싣고, 하나라도 넘으면 거절한다.
TEST(WorldIntegration_SurfaceTraceLimitsItsDraws) {
    TraceRig trace;
    REQUIRE(trace.Begin());
    REQUIRE(trace.Send() == 0);
    // 컴포넌트마다 그리기가 하나다.
    Array<ObjectHandle> components(trace.rig.allocator);
    for (uint32 index = 0; index < render::SurfaceMaterialTraceMaxDraws; ++index) {
        REQUIRE(components.TryPushBack(trace.component));
    }

    SceneSurfaceMaterialTrace wanted;
    wanted.components = components.View();
    wanted.direction = Vec3d(1.0, 0.0, 0.0);
    REQUIRE(trace.rig.scene->RequestSurfaceMaterialTrace(wanted).IsOk());
    REQUIRE(trace.Send() == 1);
    CHECK(trace.draws == render::SurfaceMaterialTraceMaxDraws);
    trace.rig.scene->CancelSurfaceMaterialTrace(trace.sent.request);

    REQUIRE(components.TryPushBack(trace.component));
    wanted.components = components.View();
    auto refused = trace.rig.scene->RequestSurfaceMaterialTrace(wanted);
    REQUIRE(refused.IsOk());
    REQUIRE(trace.Send() == 0);
    CHECK(trace.TakeOnly(refused.Value()) == ErrorCode::CapacityExceeded);
}

// 한 번에 온 두 월드의 답은 저마다 청한 월드로 간다.
TEST(WorldIntegration_SurfaceTraceAnswersTheAskingWorld) {
    TraceRig trace;
    REQUIRE(trace.Begin());
    REQUIRE(trace.rig.AttachSecondWorld());
    ObjectHandle otherActor;
    const ObjectHandle other =
        trace.rig.AddMeshTo(*trace.rig.secondWorld, otherActor, TracedMaterial);
    REQUIRE(!other.IsNull());
    const uint32 first = trace.Request();
    SceneSurfaceMaterialTrace wanted;
    wanted.components = Span<const ObjectHandle>(&other, 1);
    wanted.direction = Vec3d(1.0, 0.0, 0.0);
    auto second = trace.rig.secondScene->RequestSurfaceMaterialTrace(wanted);
    REQUIRE((first != 0 && second.IsOk() && second.Value() != first));
    RenderSceneFrame frame;
    REQUIRE((trace.rig.Frame(frame) && frame.packets.Size() == 2));
    for (const render::RendererFramePacket& packet : frame.packets) {
        CHECK(packet.surfaceMaterialTraces.Size() == 1);
    }

    trace.rig.connection->Commit(true);
    REQUIRE((trace.Post(second.Value(), 0, 2) && trace.Post(first, 0, 1) && trace.PassNotices()));
    REQUIRE(trace.TakeOnly(first) == ErrorCode::None);
    CHECK(trace.result.physicalMaterial == Rock && trace.result.component == trace.component);
    REQUIRE(trace.rig.secondScene->TakeSurfaceMaterialTrace(trace.result));
    CHECK(trace.result.request == second.Value() && trace.result.error == ErrorCode::None);
    CHECK(trace.result.physicalMaterial == Snow && trace.result.component == other);
}

// 머티리얼이 저장한 내용 그대로 그려질 때만 싣는다. 텍스처는 화면처럼 지금 올라온 mip이면 된다.
TEST(WorldIntegration_SurfaceTraceWaitsForItsMaterials) {
    TraceRig trace;
    REQUIRE(trace.Begin());
    FakeResources& resources = trace.rig.resources;
    // 메시가 아직 렌더러에 없다.
    trace.Traced().state = MaterialRenderState::Loading;
    CHECK(trace.Refusal() == ErrorCode::NotReady);
    trace.Traced().state = MaterialRenderState::Ready;
    REQUIRE(trace.Send() == 0);

    // 출력이 없는 머티리얼의 새 판에는 출력이 있을 수 있다.
    resources.Ensure(MaterialAsset).refreshPending = true;
    CHECK(trace.Refusal() == ErrorCode::NotReady);
    resources.Ensure(MaterialAsset).refreshPending = false;
    trace.Traced().refreshFailed = true;
    CHECK(trace.Refusal() == ErrorCode::DependencyFailed);
    trace.Traced().refreshFailed = false;

    const AssetId textures[] = {FlatAsset};
    const render::RenderTextureRef slots[] = {{resources.TextureSlot(FlatAsset)}};
    render::RenderMaterialDesc desc = resources.materialDesc;
    desc.textures = slots;
    desc.referencedTextureCount = 1;
    trace.Traced().desc = &desc;
    trace.Traced().textures = textures;
    FakeResources::Entry& texture = resources.Ensure(FlatAsset);
    texture.textureState = TextureRenderState::Uploading;
    CHECK(trace.Refusal() == ErrorCode::NotReady);
    const render::RenderTextureRef ready[] = {{resources.TextureSlot(FlatAsset)}};
    desc.textures = ready;
    texture.textureState = TextureRenderState::Ready;
    texture.textureTailOnly = true;
    const uint32 request = trace.Request();
    CHECK(trace.Send() == 1);
    REQUIRE(trace.Answer(request, 0, 1));
    CHECK(trace.TakeOnly(request) == ErrorCode::None);
    // 모든 mip을 요구하지 않는다.
    CHECK(texture.users == texture.streamedUsers);
    texture.textureState = TextureRenderState::Failed;
    texture.textureTailOnly = false;
    CHECK(trace.Refusal() == ErrorCode::DependencyFailed);
}

// 준비에 실패한 머티리얼은 화면에 기본 머티리얼로 보이지만 답을 알 수 없다.
TEST(WorldIntegration_SurfaceTraceRefusesFailedMaterials) {
    {
        TraceRig trace;
        REQUIRE(trace.Begin());
        trace.rig.resources.Ensure(MaterialAsset).state = MaterialRenderState::Failed;
        CHECK(trace.Refusal() == ErrorCode::DependencyFailed);
    }

    // 요청하지 못한 머티리얼도 같다.
    TraceRig missing;
    missing.rig.resources.missingMaterial = MaterialAsset;
    REQUIRE(missing.Begin());
    CHECK(missing.Refusal() == ErrorCode::DependencyFailed);
}

// 새 모습을 기다리는 동안에는 화면에 남은 앞 인스턴스와 그 머티리얼로 답한다.
TEST(WorldIntegration_SurfaceTraceReadsTheDrawnInstance) {
    TraceRig trace;
    REQUIRE(trace.Begin());
    REQUIRE(trace.Send() == 0);
    const render::RenderInstanceId before = trace.instance;
    FakeResources::Entry& next = trace.rig.resources.Ensure(Moss);
    next.state = MaterialRenderState::Loading;
    next.physicalOutputs = OtherOutputs;
    REQUIRE(trace.SetSlots(Moss, MaterialAsset));
    uint32 request = trace.Request();
    REQUIRE(trace.Send() == 1);
    CHECK(trace.first.instance == before && trace.first.section == 1);
    REQUIRE(trace.Answer(request, 0, 1));
    REQUIRE(trace.TakeOnly(request) == ErrorCode::None);
    CHECK(trace.result.physicalMaterial == Rock);

    // 새 모습이 가는 packet에서는 새 인스턴스다. 섹션 0과 2가 새 머티리얼을 쓴다.
    next.state = MaterialRenderState::Ready;
    request = trace.Request();
    REQUIRE(trace.Send() == 1);
    CHECK(!(trace.first.instance == before) && trace.first.instance == trace.instance);
    CHECK(trace.draws == 2 && trace.first.section == 0);
    REQUIRE(trace.Answer(request, 1, 1));
    REQUIRE(trace.TakeOnly(request) == ErrorCode::None);
    CHECK(trace.result.physicalMaterial == Moss && trace.result.section == 2);
}

// 잘못된 요청은 번호를 주지 않는다.
TEST(WorldIntegration_SurfaceTraceRejectsBadRequests) {
    TraceRig trace;
    REQUIRE(trace.Begin());
    constexpr double Infinity = platform::PlatformMath::Infinity<double>();
    const double notANumber = Infinity - Infinity;
    const auto refusal = [&trace](const SceneSurfaceMaterialTrace& wanted) noexcept {
        return trace.rig.scene->RequestSurfaceMaterialTrace(wanted).Error();
    };
    SceneSurfaceMaterialTrace valid;
    valid.components = Span<const ObjectHandle>(&trace.component, 1);
    valid.direction = Vec3d(0.0, 0.0, -1e-200);
    CHECK(trace.rig.scene->RequestSurfaceMaterialTrace(valid).IsOk());

    SceneSurfaceMaterialTrace wanted = valid;
    wanted.components = {};
    CHECK(refusal(wanted) == ErrorCode::InvalidArgument);
    wanted = valid;
    wanted.direction = Vec3d();
    CHECK(refusal(wanted) == ErrorCode::InvalidArgument);
    wanted.direction = Vec3d(Infinity, 0.0, 0.0);
    CHECK(refusal(wanted) == ErrorCode::InvalidArgument);
    wanted.direction = Vec3d(1.0, notANumber, 0.0);
    CHECK(refusal(wanted) == ErrorCode::InvalidArgument);
    wanted = valid;
    wanted.start.x = Infinity;
    CHECK(refusal(wanted) == ErrorCode::InvalidArgument);
    wanted = valid;
    wanted.maxDistance = 0.0;
    CHECK(refusal(wanted) == ErrorCode::InvalidArgument);
    wanted.maxDistance = -1.0;
    CHECK(refusal(wanted) == ErrorCode::InvalidArgument);
    wanted.maxDistance = notANumber;
    CHECK(refusal(wanted) == ErrorCode::InvalidArgument);
    wanted.maxDistance = Infinity;
    CHECK(refusal(wanted) == ErrorCode::InvalidArgument);
}

// 취소와 잃은 연결이다. 취소하지 않은 요청에는 결과가 꼭 하나 나온다.
TEST(WorldIntegration_SurfaceTraceGivesOneResultPerRequest) {
    TraceRig trace;
    REQUIRE(trace.Begin());
    RenderSceneSubsystem& scene = *trace.rig.scene;
    scene.CancelSurfaceMaterialTrace(trace.Request());
    CHECK(trace.Send() == 0);
    const uint32 cancelled = trace.Request();
    REQUIRE(trace.Send() == 1);
    scene.CancelSurfaceMaterialTrace(cancelled);
    REQUIRE(trace.Answer(cancelled, 0, 1));
    CHECK(!scene.TakeSurfaceMaterialTrace(trace.result));
    CHECK(trace.rig.lane.TakeReadback(1).Error() == ErrorCode::NotFound);

    const uint32 answered = trace.Request();
    REQUIRE(trace.Send() == 1);
    REQUIRE(trace.Answer(answered, 0, 1));
    REQUIRE(trace.Answer(answered, 0, 2));
    CHECK(trace.TakeOnly(answered) == ErrorCode::None);

    // 통지를 잃으면 보낸 것만 끝난다. 기다리던 것은 다음 packet에 실린다.
    const uint32 lost = trace.Request();
    REQUIRE(trace.Send() == 1);
    const uint32 kept = trace.Request();
    scene.NoteNoticesLost();
    CHECK(trace.TakeOnly(lost) == ErrorCode::NotReady);
    REQUIRE(trace.Send() == 1);
    CHECK(trace.sent.request == kept);

    // 연결이 떨어지면 보낸 것과 기다리는 것이 모두 끝나고, 새 요청은 받지 않는다.
    const uint32 waiting = trace.Request();
    REQUIRE(scene.AttachConnection(nullptr));
    REQUIRE(scene.TakeSurfaceMaterialTrace(trace.result));
    CHECK(trace.result.request == kept && trace.result.error == ErrorCode::NotReady);
    CHECK(trace.TakeOnly(waiting) == ErrorCode::NotReady);
    SceneSurfaceMaterialTrace wanted;
    wanted.components = Span<const ObjectHandle>(&trace.component, 1);
    wanted.direction = Vec3d(1.0, 0.0, 0.0);
    CHECK(scene.RequestSurfaceMaterialTrace(wanted).Error() == ErrorCode::NotFound);
}

// 장치를 잃으면 lane이 결과를 보내지 않으므로 기다리는 것까지 모두 끝낸다.
TEST(WorldIntegration_SurfaceTraceEndsWithTheDevice) {
    TraceRig trace;
    REQUIRE(trace.Begin());
    const uint32 sent = trace.Request();
    REQUIRE(trace.Send() == 1);
    const uint32 waiting = trace.Request();
    trace.rig.device.InjectLost();
    REQUIRE(trace.PassNotices());
    REQUIRE(trace.rig.scene->TakeSurfaceMaterialTrace(trace.result));
    CHECK(trace.result.request == sent && trace.result.error == ErrorCode::Destroyed);
    CHECK(trace.TakeOnly(waiting) == ErrorCode::Destroyed);
    // 그 뒤의 요청도 끝난다.
    const uint32 later = trace.Request();
    REQUIRE(trace.PassNotices());
    CHECK(trace.TakeOnly(later) == ErrorCode::Destroyed);
}

} // namespace rocks::test
