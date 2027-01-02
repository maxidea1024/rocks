#include "RendererTestMaterials.h"

#include "../../../../Shaders/Shared/SubsurfaceProfileLayout.h"

#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/MatrixFactory.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Vector4.h>
#include <Core/Memory/SystemAllocator.h>
#include <RenderBase/RenderLane.h>
#include <RenderBase/SharedConstantSlotTable.h>
#include <RenderData/RendererFramePacket.h>
#include <RendererShaders/RendererShaderTypes.h>
#include <Renderer/GpuScene.h>
#include <Renderer/InstanceBatches.h>
#include <Renderer/RenderMeshTable.h>
#include <Renderer/RenderScene.h>
#include <Renderer/RenderView.h>
#include <Renderer/Renderer.h>
#include <Renderer/RendererGpu.h>
#include <Renderer/RendererSharedSlots.h>
#include <Renderer/SceneVisibility.h>
#include <Task/WorkerScheduler.h>
#include <TestSupport/Test.h>

// RS0a2b 시험이다(Docs/Design/Renderer 22.4·22.6절, 22.11절 (b)): view 행렬·투영이 UE
// 규약(translated world, view +X 오른쪽·+Y 위·+Z 전방, reversed-Z), FOV 칸, ViewDesc 검사,
// double-float 분할, View 상수의 이전 칸과 ViewHistory(처음·cut·빠진 프레임·버림), 가시성 V1 = 직렬
// 참조(원근·직교, 무작위 장면, 큰 월드).
using namespace rocks;

namespace render_view_tests_file {

using render::Renderer;
using render::RendererFramePacket;
using render::RenderInstanceAdd;
using render::RenderInstanceId;
using render::RenderMeshAdd;
using render::RenderMeshId;
using render::RenderScene;
using render::RenderSceneId;
using render::RenderView;
using render::ViewDesc;
using render::ViewId;
using render::ViewProjection;

constexpr RenderSceneId Scene{3, 1, 0};
constexpr double Tolerance = 1e-9;

ViewDesc PerspectiveView(uint32 index = 0) noexcept {
    ViewDesc desc;
    desc.id = ViewId{SlotHandle{index, 1}};
    desc.horizontalFov = math::HalfPi<double>;
    desc.nearPlane = 10.0;
    desc.renderSize = IntVec2(1920, 1080);
    desc.bufferSize = IntVec2(1920, 1080);
    return desc;
}

ViewDesc OrthographicView() noexcept {
    ViewDesc desc = PerspectiveView();
    desc.projection = ViewProjection::Orthographic;
    desc.orthoWidth = 1000.0;
    desc.orthoNearPlane = 0.0;
    desc.orthoFarPlane = 5000.0;
    desc.renderSize = IntVec2(100, 100);
    desc.bufferSize = IntVec2(100, 100);
    return desc;
}

// translated world 점의 NDC다(clip / w).
Vec3d ToNdc(const RenderView& view, const Vec3d& translated) noexcept {
    const Vec4d clip = view.translatedWorldToClip.TransformVector4(Vec4d::Point(translated));
    return Vec3d(clip.x / clip.w, clip.y / clip.w, clip.z / clip.w);
}

bool Near(double value, double expected, double tolerance = Tolerance) noexcept {
    return math::Abs(value - expected) <= tolerance;
}

// 위치 stream 하나·section 하나의 메시다(local bounds 중심 원점, 반 크기 50).
struct TestMesh {
    TestMesh() noexcept {
        stream.buffer = render::RenderBufferRef{SlotHandle{0, 1}};
        stream.stride = 12;
        section = render::RenderMeshSection{0, 36};
        desc.streams = Span<const render::RenderVertexStreamDesc>(&stream, 1);
        desc.indices.buffer = render::RenderBufferRef{SlotHandle{1, 1}};
        desc.sections = Span<const render::RenderMeshSection>(&section, 1);
        desc.bounds.extent = Vec3d(50.0, 50.0, 50.0);
        desc.bounds.sphereRadius = 86.6;
    }

    render::RenderVertexStreamDesc stream;
    render::RenderMeshSection section;
    render::RenderMeshDesc desc;
};

render::RenderInstanceDesc InstanceAt(const Mat4d& localToWorld,
                                      double maxDrawDistance = 0.0) noexcept {
    render::RenderInstanceDesc desc;
    desc.mesh = RenderMeshId{SlotHandle{0, 1}};
    desc.localToWorld = localToWorld;
    desc.actorWorldPosition = localToWorld.GetTranslation();
    desc.maxDrawDistance = maxDrawDistance;
    desc.sectionMaterials = renderer_test::DrawSectionMaterials;
    return desc;
}

// 시험 1: 원근 view — 카메라 (100, 0, 0) yaw 0은 world +X를 본다. 전방 점은 view z = 거리, NDC z =
// near / 거리(reversed-Z 무한 원평면), world +Y는 화면 오른쪽(NDC x > 0), +Z는 위(NDC y > 0). FOV
// 칸은 UE 식이다.
// view 출력 대상(41.6a절 RS14a): 출력 사각형(native면 render 사각형)이 대상 크기 안이어야 하고,
// 지우기 색은 유한해야 한다. 통과한 값은 RenderView로 옮겨진다.
TEST(RenderView_OutputTargetRectangleMustFit) {
    ViewDesc desc = PerspectiveView();
    desc.outputTarget = render::RenderTextureRef{SlotHandle{3, 1}};
    desc.outputTargetSize = IntVec2(1920, 1080);
    desc.outputClear = LinearColor(1.0f, 0.0f, 0.0f, 1.0f);
    CHECK(render::ValidateViewDesc(desc) == nullptr);
    auto made = render::MakeRenderView(desc);
    REQUIRE(made);
    CHECK(made.Value().outputTarget.slot == desc.outputTarget.slot);
    CHECK(made.Value().outputTargetSize == IntVec2(1920, 1080));
    CHECK(made.Value().outputClear == desc.outputClear);

    // 분할: 오른쪽 반 출력 사각형은 맞고, 대상이 그보다 좁으면 거부한다.
    ViewDesc split = desc;
    split.renderSize = IntVec2(960, 1080);
    split.bufferSize = IntVec2(960, 1080);
    split.outputRectMin = IntVec2(960, 0);
    split.outputSize = IntVec2(960, 1080);
    CHECK(render::ValidateViewDesc(split) == nullptr);
    split.outputTargetSize = IntVec2(1919, 1080);
    CHECK(render::ValidateViewDesc(split) != nullptr);

    // 크기 0·아래로 넘침·native render 사각형이 대상보다 큼·지우기 색 무한.
    ViewDesc bad = desc;
    bad.outputTargetSize = IntVec2(0, 1080);
    CHECK(render::ValidateViewDesc(bad) != nullptr);
    bad = desc;
    bad.outputTargetSize = IntVec2(1920, 1079);
    CHECK(render::ValidateViewDesc(bad) != nullptr);
    bad = desc;
    bad.outputTargetSize = IntVec2(1000, 1080);
    CHECK(render::ValidateViewDesc(bad) != nullptr);
    bad = desc;
    bad.outputClear.g = NumericLimits<float>::Max() * 2.0f;
    CHECK(render::ValidateViewDesc(bad) != nullptr);

    // 대상이 없으면 크기는 보지 않는다.
    ViewDesc none = PerspectiveView();
    none.outputTargetSize = IntVec2(0, 0);
    CHECK(render::ValidateViewDesc(none) == nullptr);
}

TEST(RenderView_PerspectiveFollowsUeConventions) {
    ViewDesc desc = PerspectiveView();
    desc.cameraLocation = Vec3d(100.0, 0.0, 0.0);
    REQUIRE(render::ValidateViewDesc(desc) == nullptr);
    const RenderView view = render::MakeRenderView(desc).Value();

    const Vec3d viewPoint = view.translatedWorldToView.TransformPoint(Vec3d(500.0, 0.0, 0.0));
    CHECK(Near(viewPoint.x, 0.0) && Near(viewPoint.y, 0.0) && Near(viewPoint.z, 500.0));
    const Vec3d ahead = ToNdc(view, Vec3d(500.0, 0.0, 0.0));
    CHECK(Near(ahead.x, 0.0) && Near(ahead.y, 0.0) && Near(ahead.z, 10.0 / 500.0));
    CHECK(ToNdc(view, Vec3d(500.0, 100.0, 0.0)).x > 0.0);
    CHECK(ToNdc(view, Vec3d(500.0, 0.0, 100.0)).y > 0.0);
    // near 평면 위 점은 NDC z = 1이다.
    CHECK(Near(ToNdc(view, Vec3d(10.0, 0.0, 0.0)).z, 1.0));

    CHECK(Near(view.fieldOfViewX, math::HalfPi<double>));
    CHECK(Near(view.tanHalfFov[0], 1.0) && Near(view.tanHalfFov[1], 1080.0 / 1920.0));
    CHECK(Near(view.fieldOfViewY, 2.0 * math::Atan(1080.0 / 1920.0)));
    CHECK(view.frustum.planeCount == render::PerspectiveFrustumPlanes);
    const Mat4d identity = view.translatedWorldToClip * view.clipToTranslatedWorld;
    CHECK(identity.Equals(Mat4d::Identity(), 1e-9));
}

// 렌더러 밖에서 구한 보이는 영역은 view의 것과 같다(텍스처 스트리밍이 쓴다).
TEST(RenderView_FrustumAloneMatchesTheView) {
    ViewDesc descs[] = {PerspectiveView(), OrthographicView(), PerspectiveView(),
                        OrthographicView(), PerspectiveView()};
    descs[2].maxViewDistance = 2000.0;
    descs[3].maxViewDistance = 2000.0;
    descs[4].maxViewDistance = 2000.0;
    descs[4].finiteFarPlane = true;
    for (ViewDesc& desc : descs) {
        desc.cameraLocation = Vec3d(100.0, -40.0, 30.0);
        desc.cameraRotation = Rotator<double>(-20.0, 35.0, 5.0);
        const RenderView view = render::MakeRenderView(desc).Value();
        const auto alone = render::TryMakeViewFrustum(desc);
        REQUIRE(alone);
        REQUIRE(alone.Value().planeCount == view.frustum.planeCount);
        for (uint32 index = 0; index < view.frustum.planeCount; ++index) {
            CHECK(alone.Value().planes[index].normal == view.frustum.planes[index].normal);
            CHECK(alone.Value().planes[index].distance == view.frustum.planes[index].distance);
        }
    }
}

// 먼 거리(Renderer 53.9절 FU9): maxViewDistance는 frustum에 먼 평면을 더하고 투영은 그대로다.
// finiteFarPlane이면 투영의 먼 평면도 그 거리라 NDC z가 0이 되고 깊이 복원이 따라간다.
TEST(RenderView_MaxViewDistanceAndFiniteFarPlane) {
    constexpr double Far = 2000.0;
    ViewDesc desc = PerspectiveView();
    desc.maxViewDistance = Far;
    const RenderView culled = render::MakeRenderView(desc).Value();
    CHECK(culled.frustum.planeCount == render::PerspectiveFrustumPlanes + 1);
    CHECK(Near(ToNdc(culled, Vec3d(Far, 0.0, 0.0)).z, desc.nearPlane / Far));

    desc.finiteFarPlane = true;
    const RenderView finite = render::MakeRenderView(desc).Value();
    CHECK(finite.frustum.planeCount == render::PerspectiveFrustumPlanes + 1);
    CHECK(Near(ToNdc(finite, Vec3d(desc.nearPlane, 0.0, 0.0)).z, 1.0));
    CHECK(Near(ToNdc(finite, Vec3d(Far, 0.0, 0.0)).z, 0.0));
    CHECK(ToNdc(finite, Vec3d(Far * 1.01, 0.0, 0.0)).z < 0.0);
    const double middleDepth = ToNdc(finite, Vec3d(500.0, 0.0, 0.0)).z;
    const Vec4 restore = render::ComputeInvDeviceZToWorldZTransform(finite.viewToClip);
    const double middle =
        middleDepth * restore.x + restore.y + 1.0 / (middleDepth * restore.z - restore.w);
    CHECK(math::Abs(middle - 500.0) < 0.05);

    // near보다 멀지 않은 거리는 유한한 투영이 되지 않는다.
    desc.maxViewDistance = desc.nearPlane;
    const RenderView tooNear = render::MakeRenderView(desc).Value();
    CHECK(Near(ToNdc(tooNear, Vec3d(500.0, 0.0, 0.0)).z, desc.nearPlane / 500.0));
    desc.maxViewDistance = -1.0;
    CHECK(render::ValidateViewDesc(desc) != nullptr);
    desc.maxViewDistance = NumericLimits<double>::Max() * 2.0;
    CHECK(render::ValidateViewDesc(desc) != nullptr);
}

// 시험 2: 직교 view — 폭 1000, 정사각 100×100이면 view x 500이 NDC 1, far 평면이 있다(평면 여섯),
// FOV는 0· tan 1이다.
TEST(RenderView_OrthographicFollowsUeConventions) {
    const RenderView view = render::MakeRenderView(OrthographicView()).Value();
    const Vec3d edge = ToNdc(view, Vec3d(100.0, 500.0, 500.0));
    CHECK(Near(edge.x, 1.0) && Near(edge.y, 1.0));
    CHECK(Near(ToNdc(view, Vec3d(0.0, 0.0, 0.0)).z, 1.0));
    CHECK(Near(ToNdc(view, Vec3d(5000.0, 0.0, 0.0)).z, 0.0));
    CHECK(view.frustum.planeCount == render::OrthographicFrustumPlanes);
    CHECK(view.fieldOfViewX == 0.0 && view.tanHalfFov[0] == 1.0 && view.invTanHalfFov[1] == 1.0);
}

// 시험 3: ViewDesc 계약 위반은 이유를 돌려준다.
TEST(RenderView_ValidateRejectsContractViolations) {
    CHECK(render::ValidateViewDesc(PerspectiveView()) == nullptr);
    CHECK(render::ValidateViewDesc(OrthographicView()) == nullptr);

    ViewDesc desc = PerspectiveView();
    desc.id = ViewId{};
    CHECK(render::ValidateViewDesc(desc) != nullptr);
    desc = PerspectiveView();
    desc.renderSize = IntVec2(0, 1080);
    CHECK(render::ValidateViewDesc(desc) != nullptr);
    desc = PerspectiveView();
    desc.viewRectMin = IntVec2(1, 0);
    CHECK(render::ValidateViewDesc(desc) != nullptr);
    desc = PerspectiveView();
    desc.cullingSign = -1.0f;
    CHECK(render::ValidateViewDesc(desc) != nullptr);
    desc = PerspectiveView();
    desc.horizontalFov = math::Pi<double>;
    CHECK(render::ValidateViewDesc(desc) != nullptr);
    desc = PerspectiveView();
    desc.nearPlane = 0.0;
    CHECK(render::ValidateViewDesc(desc) != nullptr);
    desc = PerspectiveView();
    desc.cameraLocation.x = NumericLimits<double>::Max() * 2.0;
    CHECK(render::ValidateViewDesc(desc) != nullptr);
    desc = PerspectiveView();
    desc.preExposure = 0.0f;
    CHECK(render::ValidateViewDesc(desc) != nullptr);
    // 노출 전 배율 방식·고정값(51.4.1절 PP1a): 모르는 방식과 유한하지 않은 고정값은 거부하고
    // Automatic이어도 preExposure 규칙은 그대로다.
    desc = PerspectiveView();
    desc.preExposureMode = static_cast<render::PreExposureMode>(render::LastPreExposureMode + 1);
    CHECK(render::ValidateViewDesc(desc) != nullptr);
    desc = PerspectiveView();
    desc.preExposureMode = render::PreExposureMode::Automatic;
    desc.preExposureOverride = NumericLimits<float>::Max() * 2.0f;
    CHECK(render::ValidateViewDesc(desc) != nullptr);
    desc.preExposureOverride = 2.0f;
    CHECK(render::ValidateViewDesc(desc) == nullptr);
    desc.preExposure = 0.0f;
    CHECK(render::ValidateViewDesc(desc) != nullptr);
    // 고정 노출 EV100(51.4.6절 PP1f1)은 유한해야 한다.
    desc = PerspectiveView();
    CHECK(desc.eyeAdaptation && !desc.fixedExposure && desc.fixedExposureEv100 == 1.0f);
    desc.fixedExposureEv100 = NumericLimits<float>::Max() * 2.0f;
    CHECK(render::ValidateViewDesc(desc) != nullptr);
    desc.fixedExposureEv100 = -4.0f;
    CHECK(render::ValidateViewDesc(desc) == nullptr);
    desc = OrthographicView();
    desc.orthoFarPlane = desc.orthoNearPlane;
    CHECK(render::ValidateViewDesc(desc) != nullptr);
    desc = OrthographicView();
    desc.orthoWidth = 0.0;
    CHECK(render::ValidateViewDesc(desc) != nullptr);
    desc = OrthographicView();
    desc.orthoNearPlane = -1.0;
    CHECK(render::ValidateViewDesc(desc) != nullptr);
    desc = PerspectiveView();
    desc.horizontalFov = 0.0;
    CHECK(render::ValidateViewDesc(desc) != nullptr);
    desc = PerspectiveView();
    desc.cameraRotation.yaw = NumericLimits<double>::Max() * 2.0;
    CHECK(render::ValidateViewDesc(desc) != nullptr);
    desc = PerspectiveView();
    desc.time = NumericLimits<float>::Max() * 2.0f;
    CHECK(render::ValidateViewDesc(desc) != nullptr);
    // 렌더 경로(25.4절): 기본은 Forward+, Deferred도 받고 view로 옮겨지며, 모르는 값은 거부한다.
    CHECK(PerspectiveView().renderPath == render::RenderPath::ForwardPlus);
    desc = PerspectiveView();
    desc.renderPath = render::RenderPath::Deferred;
    CHECK(render::ValidateViewDesc(desc) == nullptr);
    auto deferredView = render::MakeRenderView(desc);
    REQUIRE(deferredView);
    CHECK(deferredView.Value().renderPath == render::RenderPath::Deferred);
    desc.renderPath = static_cast<render::RenderPath>(2);
    CHECK(render::ValidateViewDesc(desc) != nullptr);

    // 검사를 통과한 극단 입력은 MakeRenderView가 InvalidArgument다(Fatal이 아니다).
    desc = PerspectiveView();
    desc.horizontalFov = 1e-300;
    CHECK(render::ValidateViewDesc(desc) == nullptr);
    CHECK(render::MakeRenderView(desc).Error() == ErrorCode::InvalidArgument);
    desc = PerspectiveView();
    desc.nearPlane = 1e-310;
    CHECK(render::MakeRenderView(desc).Error() == ErrorCode::InvalidArgument);
    desc = OrthographicView();
    desc.orthoWidth = 1e300;
    CHECK(render::MakeRenderView(desc).Error() == ErrorCode::InvalidArgument);
}

// 시험 3b: 출력 사각형(29.8절 RS6c) — (0, 0)이면 render 사각형과 같고, 지정하면 그대로 옮겨진다.
// 출력 크기 없이 min만 있음, 음수 min, render 크기가 출력의 1%–400% 밖이면 거부한다.
TEST(RenderView_OutputRectResolvesAndValidates) {
    ViewDesc desc = PerspectiveView();
    desc.frameIndex = 7;
    const RenderView native = render::MakeRenderView(desc).Value();
    CHECK(native.outputRectMin == IntVec2(0, 0));
    CHECK(native.outputSize == IntVec2(1920, 1080));
    CHECK(native.frameIndex == 7u);

    desc.renderSize = IntVec2(960, 540);
    desc.outputRectMin = IntVec2(3, 5);
    desc.outputSize = IntVec2(1920, 1080);
    CHECK(render::ValidateViewDesc(desc) == nullptr);
    const RenderView scaled = render::MakeRenderView(desc).Value();
    CHECK(scaled.outputRectMin == IntVec2(3, 5));
    CHECK(scaled.outputSize == IntVec2(1920, 1080));
    CHECK(scaled.renderSize == IntVec2(960, 540));

    desc = PerspectiveView();
    desc.outputRectMin = IntVec2(1, 0);
    CHECK(render::ValidateViewDesc(desc) != nullptr);
    desc = PerspectiveView();
    desc.outputRectMin = IntVec2(-1, 0);
    desc.outputSize = IntVec2(1920, 1080);
    CHECK(render::ValidateViewDesc(desc) != nullptr);
    // 1920 × 0.01 = 19.2 -> 최소 20, 최대 × 4.
    desc = PerspectiveView();
    desc.renderSize = IntVec2(20, 11);
    desc.outputSize = IntVec2(1920, 1080);
    CHECK(render::ValidateViewDesc(desc) == nullptr);
    desc.renderSize = IntVec2(19, 11);
    CHECK(render::ValidateViewDesc(desc) != nullptr);
    desc.renderSize = IntVec2(1920, 1080);
    desc.outputSize = IntVec2(480, 270);
    CHECK(render::ValidateViewDesc(desc) == nullptr);
    desc.outputSize = IntVec2(479, 270);
    CHECK(render::ValidateViewDesc(desc) != nullptr);
    desc.outputSize = IntVec2(0, 270);
    CHECK(render::ValidateViewDesc(desc) != nullptr);
}

// 시험 4: double-float 분할은 high = float(v), low = float(v − high)다(2^24 cm 밖 0.25 cm가 low에
// 남는다).
TEST(RenderView_SplitDoubleFloatKeepsLargeWorldPrecision) {
    shader::ShaderFloat3 high;
    shader::ShaderFloat3 low;
    render::SplitDoubleFloat(Vec3d(16777216.25, -33554432.5, 1.0), high, low);
    CHECK(high.x == 16777216.0f && low.x == 0.25f);
    CHECK(high.y == -33554432.0f && low.y == -0.5f);
    CHECK(high.z == 1.0f && low.z == 0.0f);
}

// 시험 5: View 상수 — 이전 칸은 ViewHistory 값이다. 처음은 이전 = 현재, 다음 프레임은 직전 값,
// cut은 이전 = 현재, 그 장면의 직전 적용에 없던 view도 이전 = 현재다. 오지 않은 view의 history는
// ViewHistoryIdleFrames 적용 뒤 버린다. 잘못된 view·같은 packet 중복 id는 그 view만 빠지고 Error다.
TEST(Renderer_ViewHistoryAndViewConstants) {
    SystemAllocator allocator;
    WorkerScheduler scheduler(allocator);
    Renderer renderer(allocator, {&scheduler, render::DefaultFrameSlots});

    ViewDesc desc = PerspectiveView();
    desc.cameraLocation = Vec3d(1.0, 2.0, 3.0);
    desc.time = 1.0f;
    RendererFramePacket packet;
    packet.scene = Scene;
    packet.views = Span<const ViewDesc>(&desc, 1);
    REQUIRE(renderer.ApplyFrame(packet, renderer.FrameNumber() + 1));
    REQUIRE(renderer.Views().Size() == 1);
    CHECK(renderer.Views()[0].historyReset);
    CHECK(renderer.Views()[0].constants.prevCameraPositionHigh.x == 1.0f);
    CHECK(renderer.Views()[0].constants.stateFrameIndex == 1);

    desc.cameraLocation = Vec3d(5.0, 2.0, 3.0);
    desc.time = 2.0f;
    REQUIRE(renderer.ApplyFrame(packet, renderer.FrameNumber() + 1));
    const render::ViewConstants& second = renderer.Views()[0].constants;
    CHECK(!renderer.Views()[0].historyReset);
    CHECK(second.cameraPositionHigh.x == 5.0f && second.prevCameraPositionHigh.x == 1.0f);
    CHECK(second.time == 2.0f && second.prevTime == 1.0f);
    CHECK(second.frameIndexMod8 == 2);

    desc.cut = true;
    desc.cameraLocation = Vec3d(9.0, 2.0, 3.0);
    REQUIRE(renderer.ApplyFrame(packet, renderer.FrameNumber() + 1));
    CHECK(renderer.Views()[0].historyReset);
    CHECK(renderer.Views()[0].constants.prevCameraPositionHigh.x == 9.0f);
    desc.cut = false;

    // view 없는 적용 하나 뒤에는 이전 = 현재다.
    RendererFramePacket empty;
    empty.scene = Scene;
    REQUIRE(renderer.ApplyFrame(empty, renderer.FrameNumber() + 1));
    CHECK(renderer.Views().IsEmpty());
    REQUIRE(renderer.ApplyFrame(packet, renderer.FrameNumber() + 1));
    CHECK(renderer.Views()[0].historyReset);

    // 버림: IdleFrames보다 많이 오지 않으면 history가 사라진다.
    CHECK(renderer.ViewHistoryCount() == 1);
    for (uint32 frame = 0; frame <= renderer.ViewHistoryIdleFrames(); ++frame) {
        REQUIRE(renderer.ApplyFrame(empty, renderer.FrameNumber() + 1));
    }

    CHECK(renderer.ViewHistoryCount() == 0);

    // 버림 경계: 마지막 적용 뒤 IdleFrames번까지는 남고 IdleFrames + 1번째에 버린다.
    REQUIRE(renderer.ApplyFrame(packet, renderer.FrameNumber() + 1));
    for (uint32 frame = 0; frame < renderer.ViewHistoryIdleFrames(); ++frame) {
        REQUIRE(renderer.ApplyFrame(empty, renderer.FrameNumber() + 1));
    }

    CHECK(renderer.ViewHistoryCount() == 1);
    REQUIRE(renderer.ApplyFrame(empty, renderer.FrameNumber() + 1));
    CHECK(renderer.ViewHistoryCount() == 0);

    // 검사를 통과한 극단 입력(아주 작은 화각)은 Fatal이 아니라 그 view만 뺀다.
    ViewDesc extreme = PerspectiveView(5);
    extreme.horizontalFov = 1e-300;
    RendererFramePacket extremePacket;
    extremePacket.scene = Scene;
    extremePacket.views = Span<const ViewDesc>(&extreme, 1);
    REQUIRE(renderer.ApplyFrame(extremePacket, renderer.FrameNumber() + 1));
    CHECK(renderer.Views().IsEmpty());
    CHECK(renderer.ViewContractViolations() == 1);

    // 잘못된 view(거울)와 같은 id 두 번째는 빠진다.
    ViewDesc views[3] = {PerspectiveView(0), PerspectiveView(1), PerspectiveView(0)};
    views[1].cullingSign = -1.0f;
    RendererFramePacket mixed;
    mixed.scene = Scene;
    mixed.views = Span<const ViewDesc>(views, 3);
    REQUIRE(renderer.ApplyFrame(mixed, renderer.FrameNumber() + 1));
    CHECK(renderer.Views().Size() == 1);
    CHECK(renderer.ViewContractViolations() == 3);
}

// 시험 5b: 장면 둘을 번갈아 적용하면 렌더러 프레임은 장면마다 연속이 아니지만 history는 장면 적용
// 번호로 이어진다(이전 칸 = 직전 값 — 행렬·FOV 포함). 장면을 버리면 그 장면 history만 사라진다.
TEST(Renderer_ViewHistoryPerSceneAndPreviousMatrices) {
    SystemAllocator allocator;
    WorkerScheduler scheduler(allocator);
    Renderer renderer(allocator, {&scheduler, render::DefaultFrameSlots});
    constexpr RenderSceneId Other{3, 2, 0};

    ViewDesc first = PerspectiveView();
    first.cameraRotation = Rotator<double>(0.0, 30.0, 0.0);
    RendererFramePacket a;
    a.scene = Scene;
    a.views = Span<const ViewDesc>(&first, 1);
    RendererFramePacket b;
    b.scene = Other;
    b.views = Span<const ViewDesc>(&first, 1);
    REQUIRE(renderer.ApplyFrame(a, renderer.FrameNumber() + 1));
    REQUIRE(renderer.ApplyFrame(b, renderer.FrameNumber() + 1));
    const shader::ShaderFloat4x4 firstClip = renderer.Views()[0].constants.translatedWorldToClip;
    const shader::ShaderFloat4x4 firstProjection = renderer.Views()[0].constants.viewToClip;
    const shader::ShaderFloat4 firstTan = renderer.Views()[0].constants.tanAndInvTanHalfFov;

    ViewDesc second = first;
    second.cameraRotation = Rotator<double>(10.0, 60.0, 0.0);
    second.horizontalFov = math::DegreesToRadians(60.0);
    a.views = Span<const ViewDesc>(&second, 1);
    b.views = Span<const ViewDesc>(&second, 1);
    REQUIRE(renderer.ApplyFrame(a, renderer.FrameNumber() + 1));
    CHECK(!renderer.Views()[0].historyReset);
    REQUIRE(renderer.ApplyFrame(b, renderer.FrameNumber() + 1));
    const render::ViewConstants& constants = renderer.Views()[0].constants;
    CHECK(!renderer.Views()[0].historyReset);
    bool samePrevious = true;
    for (uint32 row = 0; row < 4; ++row) {
        for (uint32 column = 0; column < 4; ++column) {
            samePrevious =
                samePrevious &&
                constants.prevTranslatedWorldToClip.m[row][column] == firstClip.m[row][column] &&
                constants.prevViewToClip.m[row][column] == firstProjection.m[row][column];
        }
    }

    CHECK(samePrevious);
    CHECK(constants.prevTanAndInvTanHalfFov.x == firstTan.x &&
          constants.prevTanAndInvTanHalfFov.w == firstTan.w);
    CHECK(constants.tanAndInvTanHalfFov.x != firstTan.x);
    CHECK(Near(constants.prevFieldOfView.x, math::HalfPi<double>, 1e-6));
    CHECK(renderer.ViewHistoryCount() == 2);
    REQUIRE(renderer.RemoveScene(Other));
    CHECK(renderer.ViewHistoryCount() == 1);
}

// 시험 5c: 직교 View 상수(nearPlane = orthoNearPlane, fieldOfView 0, tan 1)와 view 사각형·버퍼 크기
// 칸.
TEST(RenderView_OrthographicConstantsAndViewRect) {
    ViewDesc desc = OrthographicView();
    desc.orthoNearPlane = 25.0;
    desc.viewRectMin = IntVec2(10, 20);
    desc.bufferSize = IntVec2(200, 400);
    const RenderView view = render::MakeRenderView(desc).Value();
    render::ViewConstants constants;
    render::FillViewConstants(view, view, 9, constants);
    CHECK(constants.nearPlane == 25.0f);
    CHECK(constants.fieldOfView.x == 0.0f && constants.fieldOfView.y == 0.0f);
    CHECK(constants.tanAndInvTanHalfFov.x == 1.0f && constants.tanAndInvTanHalfFov.w == 1.0f);
    CHECK(constants.viewRectMin.x == 10.0f && constants.viewRectMin.y == 20.0f);
    CHECK(constants.invBufferSize.x == 1.0f / 200.0f && constants.invBufferSize.y == 1.0f / 400.0f);
    CHECK(constants.renderSize.x == 100.0f && constants.invRenderSize.y == 1.0f / 100.0f);
    CHECK(constants.stateFrameIndex == 9 && constants.frameIndexMod8 == 1);
    // Subsurface 투과 기준 거리(32.3절 RS9a1): 기본 0.15 m, [0.05, 1]로 자르고 유한하지 않으면
    // 거부한다.
    CHECK(constants.subsurfaceTransmittanceDistance ==
          render::DefaultSubsurfaceTransmittanceDistance);
    desc.subsurfaceTransmittanceDistance = 0.4f;
    render::FillViewConstants(render::MakeRenderView(desc).Value(), view, 9, constants);
    CHECK(constants.subsurfaceTransmittanceDistance == 0.4f);
    desc.subsurfaceTransmittanceDistance = 0.01f;
    CHECK(render::MakeRenderView(desc).Value().subsurfaceTransmittanceDistance ==
          render::MinSubsurfaceTransmittanceDistance);
    desc.subsurfaceTransmittanceDistance = 3.0f;
    CHECK(render::MakeRenderView(desc).Value().subsurfaceTransmittanceDistance ==
          render::MaxSubsurfaceTransmittanceDistance);
    desc.subsurfaceTransmittanceDistance = NumericLimits<float>::Max() * 2.0f;
    CHECK(render::ValidateViewDesc(desc) != nullptr);
    // subsurface view 표지(32.6.13절 RS9b2a·RS9b2b): Deferred view만 profile 이중 반사 lobe이고,
    // 산란은 Deferred ∧ enable ∧ 배율 > 0이다(Forward+는 enable이어도 끔).
    desc.subsurfaceTransmittanceDistance = render::DefaultSubsurfaceTransmittanceDistance;
    desc.renderPath = render::RenderPath::ForwardPlus;
    desc.post.antiAliasing = render::AntiAliasingMethod::Fxaa;
    CHECK(!render::MakeRenderView(desc).Value().subsurfaceScattering);
    render::FillViewConstants(render::MakeRenderView(desc).Value(), view, 9, constants);
    CHECK(constants.viewFlags == 0u);
    // Deferred bit(34.2절 RS10f — 반투명 머티리얼 contact shadow)도 Deferred view만 켠다.
    CHECK((constants.viewFlags & render::ViewFlagDeferred) == 0u);
    desc.renderPath = render::RenderPath::Deferred;
    CHECK(render::MakeRenderView(desc).Value().subsurfaceScattering);
    render::FillViewConstants(render::MakeRenderView(desc).Value(), view, 9, constants);
    CHECK(constants.viewFlags == (render::SubsurfaceViewDualSpecular |
                                  render::SubsurfaceViewScattering | render::ViewFlagDeferred));
    // 시간 누적이 있는 view만 가상 텍스처의 level에 noise를 더한다(VirtualTexture 7.8절).
    CHECK((constants.viewFlags & render::ViewFlagVirtualTextureNoise) == 0u);
    desc.realtimeUpdate = true;
    desc.post.antiAliasing = render::AntiAliasingMethod::TemporalAA;
    render::FillViewConstants(render::MakeRenderView(desc).Value(), view, 9, constants);
    CHECK((constants.viewFlags & render::ViewFlagVirtualTextureNoise) != 0u);
    desc.realtimeUpdate = false;
    desc.post.antiAliasing = render::AntiAliasingMethod::Fxaa;
    desc.subsurfaceEnable = false;
    CHECK(!render::MakeRenderView(desc).Value().subsurfaceScattering);
    render::FillViewConstants(render::MakeRenderView(desc).Value(), view, 9, constants);
    CHECK(constants.viewFlags == (render::SubsurfaceViewDualSpecular | render::ViewFlagDeferred));
    desc.subsurfaceEnable = true;
    desc.subsurfaceScale = 0.0f;
    CHECK(!render::MakeRenderView(desc).Value().subsurfaceScattering);
    desc.subsurfaceScale = -2.0f;
    CHECK(render::MakeRenderView(desc).Value().subsurfaceScale == render::MinSubsurfaceScale);
    CHECK(!render::MakeRenderView(desc).Value().subsurfaceScattering);
    desc.subsurfaceScale = 4.0f;
    // UE r.SSS.Scale처럼 1보다 큰 배율은 자르지 않는다(산란 반경을 키운다).
    CHECK(render::MakeRenderView(desc).Value().subsurfaceScale == 4.0f);
    CHECK(render::MakeRenderView(desc).Value().subsurfaceScattering);
    desc.subsurfaceScale = NumericLimits<float>::Max() * 2.0f;
    CHECK(render::ValidateViewDesc(desc) != nullptr);
    desc.subsurfaceScale = render::DefaultSubsurfaceScale;
    // 늘 분리형(32.9.2절 RS9b4 — UE bForceRunningInSeparable): HalfRes ∧ force_separable이거나
    // burley.quality 0이다. FullRes 기본은 Burley AFIS다. 표본 수 고정값은 64로 자른다.
    CHECK(render::MakeRenderView(desc).Value().subsurfaceForceSeparable);
    desc.subsurfaceHalfResForceSeparable = false;
    CHECK(!render::MakeRenderView(desc).Value().subsurfaceForceSeparable);
    desc.subsurfaceHalfResForceSeparable = true;
    desc.subsurfaceHalfRes = false;
    CHECK(!render::MakeRenderView(desc).Value().subsurfaceForceSeparable);
    desc.subsurfaceBurleyQuality = 0;
    CHECK(render::MakeRenderView(desc).Value().subsurfaceForceSeparable);
    desc.subsurfaceScatteringPass = false;
    desc.subsurfaceBurleyQuality = 1;
    CHECK(!render::MakeRenderView(desc).Value().subsurfaceForceSeparable);
    desc.subsurfaceBurleyNumSamplesOverride = 200;
    CHECK(render::MakeRenderView(desc).Value().subsurfaceBurleyNumSamplesOverride ==
          render::MaxSubsurfaceBurleyNumSamplesOverride);
}

// 시험 5d: 공유 slot 등록 — 빈 테이블에 View·Scene·ShadowDepth·Fog·SkyAtmosphere·SkyLight·
// ForwardScreenSpaceReflections·VoxelMaterial·VolumetricCloud·VolumetricCloudShadow·
// CloudShadowSampling·CloudSkyAoSampling·TranslucencyLightingVolume·TranslucencyVolumeMark·
// TranslucentShadowDepth·PostMaterial·RuntimeVirtualTexturePass 열일곱(26.6절·28장·30.2절·34.2절
// RS10d·36.4b절 VC4a·44.5b절 VC2·44.5d절 VC4·VC4b·44.5e절 VC5b·52.5절 TLV1·52.11절 TLV5b2·52.12절
// TLV6c2·51.9.6절 PP6c·VirtualTexture 6.3절), 다시 부르면 같은 선언이라 그대로(재시작), Freeze 뒤
// 빈 테이블은 실패, 같은 이름 다른 선언은 실패다.
TEST(Renderer_SharedConstantSlotRegistration) {
    constexpr usize RendererSlotCount = 17;
    render::SharedConstantSlotTable table;
    REQUIRE(render::RegisterRendererSharedConstantSlots(table));
    CHECK(table.Count() == RendererSlotCount);
    REQUIRE(render::RegisterRendererSharedConstantSlots(table));
    CHECK(table.Count() == RendererSlotCount);
    table.Freeze();
    REQUIRE(render::RegisterRendererSharedConstantSlots(table));

    render::SharedConstantSlotTable frozen;
    frozen.Freeze();
    CHECK(render::RegisterRendererSharedConstantSlots(frozen).Error() == ErrorCode::ScopeClosed);

    render::SharedConstantSlotTable conflicting;
    const Span<const render::SharedConstantSlotDesc> slots = render::RendererSharedConstantSlots();
    REQUIRE(conflicting.Register({"View", slots[1].layout, slots[1].lifetime}));
    CHECK(!render::RegisterRendererSharedConstantSlots(conflicting));
}

// 시험 6: V1 손 사례 — 앞은 보이고 뒤는 안 보인다(원근), 옆 평면 밖·최대 그리기 거리 밖·Visible
// 플래그 끔은 안 보인다, 거리 = 상한은 보인다, 직교 far 밖은 안 보인다, 2^30 cm 밖 큰 월드에서도
// 카메라 앞 물체가 보인다.
TEST(SceneVisibility_HandCases) {
    SystemAllocator allocator;
    WorkerScheduler scheduler(allocator);
    render::RenderMeshTable meshes(allocator);
    renderer_test::ReadyMaterials materials(allocator);
    REQUIRE(materials.ready);
    RenderScene scene(allocator, Scene);
    TestMesh mesh;
    REQUIRE(meshes.Add(RenderMeshId{SlotHandle{0, 1}}, mesh.desc));

    const double far = 1073741824.0;
    render::RenderInstanceDesc hidden = InstanceAt(Mat4d::Translation(Vec3d(500.0, 0.0, 0.0)));
    hidden.flags = 0;
    const RenderInstanceAdd adds[] = {
        {RenderInstanceId{SlotHandle{0, 1}},
         InstanceAt(Mat4d::Translation(Vec3d(500.0, 0.0, 0.0)))},
        {RenderInstanceId{SlotHandle{1, 1}},
         InstanceAt(Mat4d::Translation(Vec3d(-500.0, 0.0, 0.0)))},
        {RenderInstanceId{SlotHandle{2, 1}},
         InstanceAt(Mat4d::Translation(Vec3d(5000.0, 0.0, 0.0)), 1000.0)},
        {RenderInstanceId{SlotHandle{3, 1}}, hidden},
        {RenderInstanceId{SlotHandle{4, 1}},
         InstanceAt(Mat4d::Translation(Vec3d(far + 500.0, far, 2.0 * far)))},
        {RenderInstanceId{SlotHandle{5, 1}},
         InstanceAt(Mat4d::Translation(Vec3d(8000.0, 0.0, 0.0)))},
        {RenderInstanceId{SlotHandle{6, 1}},
         InstanceAt(Mat4d::Translation(Vec3d(500.0, 2000.0, 0.0)))},
        {RenderInstanceId{SlotHandle{7, 1}},
         InstanceAt(Mat4d::Translation(Vec3d(1000.0, 0.0, 0.0)), 1000.0)}};
    render::SceneChangeList changes;
    changes.adds = adds;
    REQUIRE(scene.ApplyInstanceChanges(changes, meshes, materials, 1));

    Array<uint32> visible(allocator);
    const RenderView perspective = render::MakeRenderView(PerspectiveView()).Value();
    REQUIRE(render::ComputeVisibleRows(scene, perspective, scheduler, allocator, visible));
    // 행 6은 옆 평면 밖, 행 7은 거리 = 최대 그리기 거리라 보인다(UE와 같은 > 비교).
    REQUIRE(visible.Size() == 3);
    CHECK(visible[0] == 0 && visible[1] == 5 && visible[2] == 7);

    ViewDesc largeWorld = PerspectiveView();
    largeWorld.cameraLocation = Vec3d(far, far, 2.0 * far);
    REQUIRE(render::ComputeVisibleRows(scene, render::MakeRenderView(largeWorld).Value(), scheduler,
                                       allocator, visible));
    CHECK(visible.Contains(4));

    // 직교 far 5000: 8000의 행 5는 버리고 500의 행 0은 보인다. UE 주 view처럼 near 평면이 없어
    // 카메라 뒤 행 1도 보인다(SceneView.cpp:807).
    REQUIRE(render::ComputeVisibleRows(scene, render::MakeRenderView(OrthographicView()).Value(),
                                       scheduler, allocator, visible));
    CHECK(visible.Contains(0) && visible.Contains(1) && visible.Contains(7));
    CHECK(!visible.Contains(5) && !visible.Contains(6));
    scene.Clear(meshes, materials);
}

// 그리기 거리(53.5절 FU5): 최대와 최소는 경계에서 보이고, 배율이 둘 다에 곱해진다. 그림자 후보는
// 원근 view 하나라도 거리 안이면 남고, 직교 view는 거리로 거르지 않는다.
TEST(SceneVisibility_DrawDistanceScalesBothEnds) {
    SystemAllocator allocator;
    const BoxSphereBounds<double> bounds{Vec3d(1000.0, 0.0, 0.0), Vec3d(50.0, 50.0, 50.0), 86.6};
    RenderView view = render::MakeRenderView(PerspectiveView()).Value();
    view.cameraLocation = Vec3d();
    const auto visible = [&](double minimum, double maximum, double scale) noexcept {
        view.viewDistanceScale = scale;
        return render::IsInstanceVisible(bounds, render::RenderInstanceVisible,
                                         render::DrawDistanceRange{minimum, maximum}, view);
    };
    CHECK(visible(0.0, 0.0, 1.0) && visible(1000.0, 1000.0, 1.0));
    CHECK(!visible(0.0, 999.0, 1.0) && !visible(1001.0, 0.0, 1.0));
    CHECK(visible(0.0, 500.0, 2.0) && !visible(0.0, 500.0, 1.0));
    CHECK(!visible(600.0, 0.0, 2.0) && visible(600.0, 0.0, 1.0));
    // 배율 0은 최대 거리가 있는 것을 모두 뺀다. 거리가 없는 것은 남는다.
    CHECK(!visible(0.0, 5000.0, 0.0) && visible(0.0, 0.0, 0.0));

    Array<render::RenderViewResult> views(allocator);
    REQUIRE(views.TryEmplaceBack(allocator) && views.TryEmplaceBack(allocator));
    views[0].view = render::MakeRenderView(PerspectiveView()).Value();
    views[0].view.cameraLocation = Vec3d();
    views[1].view = views[0].view;
    views[1].view.cameraLocation = Vec3d(900.0, 0.0, 0.0);
    const render::DrawDistanceRange range{0.0, 500.0};
    const auto casts = [&](usize first, usize count) noexcept {
        return render::ShadowCasterInDrawDistance(
            bounds.origin, range,
            Span<const render::RenderViewResult>(views.Data() + first, count));
    };
    CHECK(!casts(0, 1) && casts(1, 1) && casts(0, 2));
    views[0].view.projection = ViewProjection::Orthographic;
    CHECK(casts(0, 1));
}

// 작게 보이는 물체는 그림자를 드리우지 않는다(UE r.Shadow.RadiusThreshold). 화면 하나에서라도 크면
// 남고, LOD 거리 배율이 거리에 곱해진다.
TEST(SceneVisibility_SmallShadowCasters) {
    SystemAllocator allocator;
    Array<render::RenderViewResult> views(allocator);
    REQUIRE(views.TryEmplaceBack(allocator) && views.TryEmplaceBack(allocator));
    views[0].view = render::MakeRenderView(PerspectiveView()).Value();
    views[0].view.cameraLocation = Vec3d();
    views[0].view.lodDistanceFactor = 1.0;
    views[1].view = views[0].view;
    views[1].view.cameraLocation = Vec3d(9000.0, 0.0, 0.0);
    const Vec3d origin(10000.0, 0.0, 0.0);
    const auto casts = [&](double radius, double threshold, usize first, usize count) noexcept {
        return render::ShadowCasterIsLargeEnough(
            origin, radius, threshold,
            Span<const render::RenderViewResult>(views.Data() + first, count));
    };
    // 거리 100 m, 문턱 0.01이면 반지름 1 m가 경계다.
    CHECK(casts(101.0, 0.01, 0, 1) && !casts(99.0, 0.01, 0, 1));
    CHECK(casts(99.0, 0.01, 0, 2) && !casts(9.0, 0.01, 0, 2));
    CHECK(casts(0.0, 0.0, 0, 1) && casts(0.0, 0.01, 0, 0));
    views[0].view.lodDistanceFactor = 0.5;
    CHECK(casts(51.0, 0.01, 0, 1) && !casts(49.0, 0.01, 0, 1));
    views[0].view.projection = ViewProjection::Orthographic;
    CHECK(casts(1.0, 0.01, 0, 1));
}

// 시험 7(22.11절 (b)): 무작위 장면(위치·회전·비균일·음수 scale·거리 상한·플래그)에서 ParallelFor
// 결과 = 직렬 참조(같은 식), 원근·직교 view 여러 개. worker 셋으로 batch를 나눠도 같다.
TEST(SceneVisibility_ParallelMatchesSerialReference) {
    SystemAllocator allocator;
    WorkerScheduler scheduler(allocator);
    WorkerSchedulerConfig config;
    config.workerCount = 3;
    REQUIRE(scheduler.Start(config));
    render::RenderMeshTable meshes(allocator);
    renderer_test::ReadyMaterials materials(allocator);
    REQUIRE(materials.ready);
    RenderScene scene(allocator, Scene);
    TestMesh mesh;
    REQUIRE(meshes.Add(RenderMeshId{SlotHandle{0, 1}}, mesh.desc));

    uint64 state = 987654321;
    const auto next = [&state]() noexcept {
        state = state * 6364136223846793005ull + 1442695040888963407ull;
        return static_cast<double>(state >> 11) / 9007199254740992.0;
    };

    constexpr uint32 Count = 5000;
    Array<RenderInstanceAdd> adds(allocator);
    REQUIRE(adds.TryResize(Count));
    for (uint32 index = 0; index < Count; ++index) {
        const Vec3d scale(0.2 + next() * 3.0, 0.2 + next() * 3.0,
                          (next() < 0.2 ? -1.0 : 1.0) * (0.2 + next()));
        const Rotator<double> rotation(next() * 360.0, next() * 360.0, next() * 360.0);
        const Vec3d at((next() - 0.5) * 40000.0, (next() - 0.5) * 40000.0,
                       (next() - 0.5) * 40000.0);
        const Mat4d localToWorld =
            Mat4d::Scale(scale) * MakeRotation(rotation.ToQuaternion()) * Mat4d::Translation(at);
        adds[index] = {RenderInstanceId{SlotHandle{index, 1}},
                       InstanceAt(localToWorld, next() < 0.3 ? 5000.0 + next() * 10000.0 : 0.0)};
        if (next() < 0.1) {
            adds[index].desc.flags = 0;
        }
    }

    render::SceneChangeList changes;
    changes.adds = adds.View();
    REQUIRE(scene.ApplyInstanceChanges(changes, meshes, materials, 1));

    ViewDesc views[4] = {PerspectiveView(), PerspectiveView(), OrthographicView(),
                         OrthographicView()};
    views[1].cameraLocation = Vec3d(3000.0, -2000.0, 500.0);
    views[1].cameraRotation = Rotator<double>(-20.0, 135.0, 10.0);
    views[1].horizontalFov = math::DegreesToRadians(60.0);
    // 직교 view는 무작위 장면(한 변 40000 cm)에 비해 영역이 작으면 비므로 넓힌다.
    views[2].orthoWidth = 16000.0;
    views[2].orthoFarPlane = 30000.0;
    views[3].cameraLocation = Vec3d(-5000.0, 0.0, 8000.0);
    views[3].cameraRotation = Rotator<double>(-60.0, 45.0, 0.0);
    views[3].orthoWidth = 20000.0;
    views[3].orthoFarPlane = 30000.0;

    Array<uint32> visible(allocator);
    for (const ViewDesc& desc : views) {
        const RenderView view = render::MakeRenderView(desc).Value();
        REQUIRE(render::ComputeVisibleRows(scene, view, scheduler, allocator, visible));
        usize at = 0;
        bool same = true;
        for (uint32 row = 0; row < scene.RowCount(); ++row) {
            if (!render::IsInstanceVisible(scene.WorldBounds(row), scene.Flags(row),
                                           scene.DrawDistance(row), view)) {
                continue;
            }

            same = same && at < visible.Size() && visible[at] == row;
            ++at;
        }

        CHECK(same && at == visible.Size());
        CHECK(!visible.IsEmpty());

        // 독립 참조(평면 추출과 무관한 clip 변환): 중심이 NDC 안쪽(여유 10%)이면 반드시 보이고,
        // 상자 8꼭짓점이 모두 같은 clip 경계 밖이면 반드시 안 보인다.
        uint32 checkedInside = 0;
        uint32 checkedOutside = 0;
        for (uint32 row = 0; row < scene.RowCount(); ++row) {
            const BoxSphereBounds<double>& bounds = scene.WorldBounds(row);
            const double maxDraw = scene.DrawDistance(row).maximum;
            const Vec3d origin = bounds.origin - view.cameraLocation;
            if ((scene.Flags(row) & render::RenderInstanceVisible) == 0 ||
                (maxDraw > 0.0 && origin.Length() > maxDraw)) {
                continue;
            }

            const Vec4d center = view.translatedWorldToClip.TransformVector4(Vec4d::Point(origin));
            if (center.w > 0.0 && math::Abs(center.x) < 0.9 * center.w &&
                math::Abs(center.y) < 0.9 * center.w && center.z > 0.0 && center.z < center.w) {
                CHECK(visible.Contains(row));
                ++checkedInside;
            }

            uint32 outside[5] = {};
            for (uint32 corner = 0; corner < 8; ++corner) {
                const Vec3d point(
                    origin.x + ((corner & 1) ? bounds.boxExtent.x : -bounds.boxExtent.x),
                    origin.y + ((corner & 2) ? bounds.boxExtent.y : -bounds.boxExtent.y),
                    origin.z + ((corner & 4) ? bounds.boxExtent.z : -bounds.boxExtent.z));
                const Vec4d clip = view.translatedWorldToClip.TransformVector4(Vec4d::Point(point));
                outside[0] += clip.x < -clip.w ? 1 : 0;
                outside[1] += clip.x > clip.w ? 1 : 0;
                outside[2] += clip.y < -clip.w ? 1 : 0;
                outside[3] += clip.y > clip.w ? 1 : 0;
                outside[4] += clip.z < 0.0 ? 1 : 0;
            }

            const bool farApplies = desc.projection == ViewProjection::Orthographic;
            if (outside[0] == 8 || outside[1] == 8 || outside[2] == 8 || outside[3] == 8 ||
                (farApplies && outside[4] == 8)) {
                CHECK(!visible.Contains(row));
                ++checkedOutside;
            }
        }

        CHECK(checkedInside > 0 && checkedOutside > 0);
    }

    scene.Clear(meshes, materials);
}

// 시험 8(22.9절 RA8, 개정 29): velocity 묶음은 이어지는 view의 움직인 행만이다. 처음 프레임은 없다.
// 이동(1 cm)은 들고, 허용 오차(1e-4) 이하 이동·teleport는 뺀다. 이동 다음 프레임(갱신 없음)과 cut
// 프레임은 없다.
TEST(Renderer_VelocityBatchesHoldMovingRowsOnly) {
    SystemAllocator allocator;
    WorkerScheduler scheduler(allocator);
    Renderer renderer(allocator, {&scheduler, render::DefaultFrameSlots});
    renderer_test::TestMaterialContext context;
    renderer.SetMaterialContext(&context.context);
    renderer_test::TestMaterial material(allocator, {});
    REQUIRE(material.ready);
    const render::RenderMaterialAdd materialAdds[] = {
        {renderer_test::DrawMaterialId, material.Desc()}};
    TestMesh mesh;
    const RenderMeshAdd meshAdd{RenderMeshId{SlotHandle{0, 1}}, mesh.desc};
    const RenderInstanceAdd adds[] = {{RenderInstanceId{SlotHandle{0, 1}},
                                       InstanceAt(Mat4d::Translation(Vec3d(500.0, 0.0, 0.0)))},
                                      {RenderInstanceId{SlotHandle{1, 1}},
                                       InstanceAt(Mat4d::Translation(Vec3d(600.0, 100.0, 0.0)))},
                                      {RenderInstanceId{SlotHandle{2, 1}},
                                       InstanceAt(Mat4d::Translation(Vec3d(700.0, -100.0, 0.0)))}};
    ViewDesc view = PerspectiveView();
    RendererFramePacket packet;
    packet.scene = Scene;
    packet.views = Span<const ViewDesc>(&view, 1);
    packet.changes.materialAdds = materialAdds;
    packet.changes.meshAdds = Span<const RenderMeshAdd>(&meshAdd, 1);
    packet.changes.adds = adds;
    REQUIRE(renderer.ApplyFrame(packet, 1));
    REQUIRE(renderer.Views().Size() == 1);
    CHECK(renderer.Views()[0].historyReset);
    CHECK(!renderer.Views()[0].batches.IsEmpty());
    CHECK(renderer.Views()[0].velocityBatches.IsEmpty());

    const Vec3d movedTo(500.0, 1.0, 0.0);
    const Vec3d nudgedTo(600.0, 100.00001, 0.0);
    const Vec3d teleportedTo(700.0, -50.0, 0.0);
    const render::RenderInstanceTransform moves[] = {
        {adds[0].id, Mat4d::Translation(movedTo), movedTo, false},
        {adds[1].id, Mat4d::Translation(nudgedTo), nudgedTo, false},
        {adds[2].id, Mat4d::Translation(teleportedTo), teleportedTo, true}};
    packet.changes = render::SceneChangeList{};
    packet.changes.transforms = moves;
    REQUIRE(renderer.ApplyFrame(packet, 2));
    const RenderScene& scene = *renderer.FindScene(Scene);
    CHECK(render::IsInstanceMoving(scene, 0));
    CHECK(!render::IsInstanceMoving(scene, 1));
    CHECK(!render::IsInstanceMoving(scene, 2));
    const render::RenderViewResult& moved = renderer.Views()[0];
    CHECK(!moved.historyReset);
    REQUIRE(moved.velocityBatches.Size() == 1);
    CHECK(moved.velocityBatches[0].pass == render::MeshPass::Velocity);
    REQUIRE(moved.velocityBatches[0].count == 1);
    CHECK(renderer.InstanceIndices()[moved.velocityBatches[0].offset] ==
          renderer.FindGpuScene(Scene)->GpuRowOf(0));

    // 이동 다음 프레임: 이전 = 현재.
    packet.changes = render::SceneChangeList{};
    REQUIRE(renderer.ApplyFrame(packet, 3));
    CHECK(!renderer.Views()[0].historyReset);
    CHECK(!render::IsInstanceMoving(*renderer.FindScene(Scene), 0));
    CHECK(renderer.Views()[0].velocityBatches.IsEmpty());

    // cut: 움직여도 velocity 묶음이 없다.
    view.cut = true;
    const Vec3d cutTo(500.0, 50.0, 0.0);
    const render::RenderInstanceTransform cutMove[] = {
        {adds[0].id, Mat4d::Translation(cutTo), cutTo, false}};
    packet.changes.transforms = cutMove;
    REQUIRE(renderer.ApplyFrame(packet, 4));
    CHECK(renderer.Views()[0].historyReset);
    CHECK(render::IsInstanceMoving(*renderer.FindScene(Scene), 0));
    CHECK(renderer.Views()[0].velocityBatches.IsEmpty());
}

// 간추리기 네 목록(위치 depth·머티리얼 depth·base·velocity)은 InstanceIndices에서 잇닿고 투명
// 묶음은 그 뒤다(28.4.2절 RS5c3 구현에서 고침 — velocity가 투명 뒤에 붙으면 RendererGpu가 view
// 항목 범위가 끊겼다고 view를 그리지 않았다). 움직이는 불투명 행과 투명 행이 같이 있는 view다.
TEST(Renderer_VelocityBatchesPrecedeTranslucentBatches) {
    SystemAllocator allocator;
    WorkerScheduler scheduler(allocator);
    Renderer renderer(allocator, {&scheduler, render::DefaultFrameSlots});
    renderer_test::TestMaterialContext context;
    renderer.SetMaterialContext(&context.context);
    renderer_test::TestMaterial opaque(allocator, {});
    renderer_test::TestMaterialOptions translucentOptions;
    translucentOptions.blendMode = BlendMode::Translucent;
    renderer_test::TestMaterial translucent(allocator, translucentOptions);
    REQUIRE(opaque.ready && translucent.ready);
    const render::RenderMaterialId translucentId{SlotHandle{1, 1}};
    const render::RenderMaterialAdd materialAdds[] = {
        {renderer_test::DrawMaterialId, opaque.Desc()}, {translucentId, translucent.Desc()}};
    TestMesh mesh;
    const RenderMeshAdd meshAdd{RenderMeshId{SlotHandle{0, 1}}, mesh.desc};
    render::RenderInstanceDesc translucentDesc =
        InstanceAt(Mat4d::Translation(Vec3d(400.0, 0.0, 0.0)));
    translucentDesc.sectionMaterials = Span<const render::RenderMaterialId>(&translucentId, 1);
    const RenderInstanceAdd adds[] = {{RenderInstanceId{SlotHandle{0, 1}},
                                       InstanceAt(Mat4d::Translation(Vec3d(500.0, 0.0, 0.0)))},
                                      {RenderInstanceId{SlotHandle{1, 1}}, translucentDesc}};
    ViewDesc view = PerspectiveView();
    RendererFramePacket packet;
    packet.scene = Scene;
    packet.views = Span<const ViewDesc>(&view, 1);
    packet.changes.materialAdds = materialAdds;
    packet.changes.meshAdds = Span<const RenderMeshAdd>(&meshAdd, 1);
    packet.changes.adds = adds;
    REQUIRE(renderer.ApplyFrame(packet, 1));

    const Vec3d movedTo(500.0, 1.0, 0.0);
    const render::RenderInstanceTransform moves[] = {
        {adds[0].id, Mat4d::Translation(movedTo), movedTo, false}};
    packet.changes = render::SceneChangeList{};
    packet.changes.transforms = moves;
    REQUIRE(renderer.ApplyFrame(packet, 2));
    const render::RenderViewResult& result = renderer.Views()[0];
    REQUIRE(!result.velocityBatches.IsEmpty());
    REQUIRE(!result.translucentBatches.IsEmpty());
    const Array<render::InstanceBatch>* culled[] = {&result.batches,
                                                    &result.materialDepthBatches,
                                                    &result.baseBatches,
                                                    &result.velocityBatches,
                                                    &result.materialVelocityBatches,
                                                    &result.motionVectorOffsetBatches};
    uint32 begin = ~0u;
    uint32 end = 0;
    uint32 covered = 0;
    for (const Array<render::InstanceBatch>* list : culled) {
        for (const render::InstanceBatch& batch : *list) {
            begin = batch.offset < begin ? batch.offset : begin;
            end = batch.offset + batch.count > end ? batch.offset + batch.count : end;
            covered += batch.count;
        }
    }

    CHECK(covered == end - begin);
    for (const render::InstanceBatch& batch : result.translucentBatches) {
        CHECK(batch.offset >= end);
    }
}

// 시험 9(22.9절, 개정 29 리뷰): velocity 묶음의 경계. 성분 차가 정확히 1e-4인 이동은 빼고(UE
// FMatrix::Equals와 같은 엄격한 >), 회전만 바뀐 행은 든다. GPU 행이 없는(용량 초과로 대기 중인)
// 행은 움직여도 넣지 않는다. cut 다음 프레임은 이어짐이 다시 시작돼 움직인 행을 넣는다.
TEST(Renderer_VelocityBatchBoundaries) {
    SystemAllocator allocator;
    WorkerScheduler scheduler(allocator);
    render::RendererDesc desc{&scheduler, render::DefaultFrameSlots};
    desc.gpuSceneCapacity = 3;
    Renderer renderer(allocator, desc);
    renderer_test::TestMaterialContext context;
    renderer.SetMaterialContext(&context.context);
    renderer_test::TestMaterial material(allocator, {});
    REQUIRE(material.ready);
    const render::RenderMaterialAdd materialAdds[] = {
        {renderer_test::DrawMaterialId, material.Desc()}};
    TestMesh mesh;
    const RenderMeshAdd meshAdd{RenderMeshId{SlotHandle{0, 1}}, mesh.desc};
    const RenderInstanceAdd adds[] = {{RenderInstanceId{SlotHandle{0, 1}},
                                       InstanceAt(Mat4d::Translation(Vec3d(600.0, 0.0, 0.0)))},
                                      {RenderInstanceId{SlotHandle{1, 1}},
                                       InstanceAt(Mat4d::Translation(Vec3d(700.0, 100.0, 0.0)))},
                                      {RenderInstanceId{SlotHandle{2, 1}},
                                       InstanceAt(Mat4d::Translation(Vec3d(800.0, -100.0, 0.0)))},
                                      {RenderInstanceId{SlotHandle{3, 1}},
                                       InstanceAt(Mat4d::Translation(Vec3d(900.0, 0.0, 100.0)))}};
    ViewDesc view = PerspectiveView();
    RendererFramePacket packet;
    packet.scene = Scene;
    packet.views = Span<const ViewDesc>(&view, 1);
    packet.changes.materialAdds = materialAdds;
    packet.changes.meshAdds = Span<const RenderMeshAdd>(&meshAdd, 1);
    packet.changes.adds = adds;
    REQUIRE(renderer.ApplyFrame(packet, 1));
    const render::GpuScene& gpu = *renderer.FindGpuScene(Scene);
    // 용량 3이라 마지막 행(3)은 GPU 행이 없다(행 순서 배정).
    REQUIRE(gpu.GpuRowOf(3) == render::NoGpuSceneRow);
    REQUIRE(gpu.GpuRowOf(2) != render::NoGpuSceneRow);

    // 행 0: y 0 → 1e-4(성분 차 정확히 1e-4 — 빼기). 행 1: 회전만(넣기). 행 2: 1 cm 이동(넣기).
    // 대기 중인 행 3도 1 cm 움직인다(빼기).
    const Mat4d atBoundary = Mat4d::Translation(Vec3d(600.0, 1e-4, 0.0));
    const Mat4d rotated = MakeRotation(Rotator<double>(0.0, 5.0, 0.0).ToQuaternion()) *
                          Mat4d::Translation(Vec3d(700.0, 100.0, 0.0));
    const Mat4d shifted = Mat4d::Translation(Vec3d(800.0, -99.0, 0.0));
    const Mat4d pendingMoved = adds[3].desc.localToWorld * Mat4d::Translation(Vec3d(0.0, 1.0, 0.0));
    render::RenderInstanceTransform moves[] = {
        {adds[0].id, atBoundary, atBoundary.GetTranslation(), false},
        {adds[1].id, rotated, rotated.GetTranslation(), false},
        {adds[2].id, shifted, shifted.GetTranslation(), false},
        {adds[3].id, pendingMoved, pendingMoved.GetTranslation(), false}};
    packet.changes = render::SceneChangeList{};
    packet.changes.transforms = moves;
    REQUIRE(renderer.ApplyFrame(packet, 2));
    const RenderScene& scene = *renderer.FindScene(Scene);
    CHECK(!render::IsInstanceMoving(scene, 0));
    CHECK(render::IsInstanceMoving(scene, 1));
    CHECK(render::IsInstanceMoving(scene, 2));
    CHECK(render::IsInstanceMoving(scene, 3));
    // 묶음에는 행 1·2의 GPU 행만 있다.
    uint32 listed = 0;
    for (const render::InstanceBatch& batch : renderer.Views()[0].velocityBatches) {
        for (uint32 index = 0; index < batch.count; ++index) {
            const uint32 gpuRow = renderer.InstanceIndices()[batch.offset + index];
            CHECK(gpuRow == gpu.GpuRowOf(1) || gpuRow == gpu.GpuRowOf(2));
            ++listed;
        }
    }

    CHECK(listed == 2);

    // cut 프레임은 묶음이 없고, 그 다음 프레임은 이어짐이 다시 시작돼 움직인 행을 넣는다.
    view.cut = true;
    const Mat4d cutAt = Mat4d::Translation(Vec3d(800.0, -90.0, 0.0));
    render::RenderInstanceTransform cutMove[] = {
        {adds[2].id, cutAt, cutAt.GetTranslation(), false}};
    packet.changes.transforms = cutMove;
    REQUIRE(renderer.ApplyFrame(packet, 3));
    CHECK(renderer.Views()[0].historyReset);
    CHECK(renderer.Views()[0].velocityBatches.IsEmpty());
    view.cut = false;
    const Mat4d resumedAt = Mat4d::Translation(Vec3d(800.0, -80.0, 0.0));
    render::RenderInstanceTransform resumedMove[] = {
        {adds[2].id, resumedAt, resumedAt.GetTranslation(), false}};
    packet.changes.transforms = resumedMove;
    REQUIRE(renderer.ApplyFrame(packet, 4));
    CHECK(!renderer.Views()[0].historyReset);
    uint32 resumed = 0;
    for (const render::InstanceBatch& batch : renderer.Views()[0].velocityBatches) {
        resumed += batch.count;
    }

    CHECK(resumed == 1);
}

// 시험 10(22.9.1절 개정 30): HZB 크기는 renderSize를 2의 거듭제곱으로 올린 절반(최소 1), mip 수는
// max(floor(log2(max)), 1)이다(UE SceneTextureReductions.cpp:136–140).
TEST(Renderer_HzbSizeFollowsUe) {
    CHECK(render::HzbSizeFor(IntVec2(1920, 1080)) == IntVec2(1024, 1024));
    CHECK(render::HzbMipCountFor(IntVec2(1024, 1024)) == 10);
    CHECK(render::HzbSizeFor(IntVec2(61, 50)) == IntVec2(32, 32));
    CHECK(render::HzbMipCountFor(IntVec2(32, 32)) == 5);
    CHECK(render::HzbSizeFor(IntVec2(64, 16)) == IntVec2(32, 8));
    CHECK(render::HzbMipCountFor(IntVec2(32, 8)) == 5);
    CHECK(render::HzbSizeFor(IntVec2(3, 2)) == IntVec2(2, 1));
    CHECK(render::HzbMipCountFor(IntVec2(2, 1)) == 1);
    CHECK(render::HzbSizeFor(IntVec2(1, 1)) == IntVec2(1, 1));
    CHECK(render::HzbMipCountFor(IntVec2(1, 1)) == 1);
}

// MakeRenderView가 노출 선택을 채우고 결정된 방식을 쓴다(51.4.6절 PP1f1·개정 549).
TEST(RenderView_FillsEyeAdaptationOptions) {
    ViewDesc desc = PerspectiveView();
    desc.post.exposureMethod = render::AutoExposureMethod::Basic;
    RenderView view = render::MakeRenderView(desc).Value();
    CHECK(view.post.exposureMethod == render::AutoExposureMethod::Basic);
    CHECK(view.eyeAdaptation.showFlag && !view.eyeAdaptation.debugView);
    CHECK(!view.eyeAdaptation.fixedExposure);
    CHECK(view.eyeAdaptation.methodOverride == render::ExposureNoMethodOverride);
    CHECK(view.eyeAdaptation.quality == render::ExposureDefaultQuality);
    CHECK(view.eyeAdaptation.extendLuminanceRange);

    desc.eyeAdaptation = false;
    view = render::MakeRenderView(desc).Value();
    CHECK(!view.eyeAdaptation.showFlag);
    CHECK(view.post.exposureMethod == render::AutoExposureMethod::Manual);

    desc.eyeAdaptation = true;
    desc.fixedExposure = true;
    desc.fixedExposureEv100 = 2.5f;
    view = render::MakeRenderView(desc).Value();
    CHECK(view.eyeAdaptation.fixedExposure && view.eyeAdaptation.fixedEv100 == 2.5f);
    CHECK(view.post.exposureMethod == render::AutoExposureMethod::Basic);

    // 호스트 노출 설정(ViewDesc::exposureSettings — 개정 549)이 선택과 결정된 방식으로 간다.
    desc = PerspectiveView();
    desc.post.exposureMethod = render::AutoExposureMethod::Histogram;
    desc.exposureSettings.quality = 0;
    view = render::MakeRenderView(desc).Value();
    CHECK(!view.eyeAdaptation.showFlag);
    CHECK(view.post.exposureMethod == render::AutoExposureMethod::Manual);
    desc.exposureSettings.quality = render::ExposureDefaultQuality;
    desc.exposureSettings.methodOverride = render::ExposureOverrideBasic;
    desc.exposureSettings.lensAttenuation = 0.65f;
    desc.exposureSettings.blackHistogramBucketInfluence = 0.25f;
    desc.exposureSettings.exponentialTransitionDistance = 3.0f;
    desc.exposureSettings.extendLuminanceRange = false;
    desc.exposureSettings.luminanceMethod = render::ExposureLuminanceMethodNtsc;
    desc.exposureSettings.curveLut = false;
    desc.exposureSettings.curveLutSamples = 16;
    desc.exposureSettings.curveLutMinX = -5.0f;
    desc.exposureSettings.curveLutMaxX = 15.0f;
    desc.exposureSettings.ignoreMaterials = true;
    desc.exposureSettings.ignoreMaterialsReconstruct = false;
    desc.exposureSettings.ignoreMaterialsPositionBias = 25.0f;
    desc.exposureSettings.ignoreMaterialsLuminanceScale = 0.5f;
    desc.exposureSettings.ignoreMaterialsMinBaseColorLuminance = 0.25f;
    desc.exposureSettings.ignoreMaterialsPrecalculated = false;
    desc.exposureSettings.ignoreMaterialsDownscaleFactor = 4;
    desc.exposureSettings.ignoreMaterialsDebug = true;
    view = render::MakeRenderView(desc).Value();
    CHECK(view.post.exposureMethod == render::AutoExposureMethod::Basic);
    CHECK(view.eyeAdaptation.methodOverride == render::ExposureOverrideBasic);
    CHECK(view.eyeAdaptation.lensAttenuation == 0.65f);
    CHECK(view.eyeAdaptation.blackBucketInfluence == 0.25f);
    CHECK(view.eyeAdaptation.transitionDistance == 3.0f);
    CHECK(!view.eyeAdaptation.extendLuminanceRange);
    CHECK(view.eyeAdaptation.luminanceMethod == render::ExposureLuminanceMethodNtsc);
    CHECK(!view.eyeAdaptation.curveLut && view.eyeAdaptation.curveLutSamples == 16);
    CHECK(view.eyeAdaptation.curveLutMinX == -5.0 && view.eyeAdaptation.curveLutMaxX == 15.0);
    const render::ExposureIlluminanceOptions& illuminance = view.eyeAdaptation.illuminance;
    CHECK(illuminance.ignoreMaterials && !illuminance.reconstructFromSceneColor);
    CHECK(illuminance.evaluationPositionBias == 25.0f && illuminance.luminanceScale == 0.5f);
    CHECK(illuminance.minBaseColorLuminance == 0.25f && !illuminance.usePrecalculatedIlluminance);
    CHECK(illuminance.downscaleFactor == 4 && illuminance.debugOutput);
    // PostProcessing 끔(Unlit)은 override가 있어도 수동이다(리뷰 S3-1).
    desc.viewMode = render::RenderViewMode::Unlit;
    view = render::MakeRenderView(desc).Value();
    CHECK(view.post.exposureMethod == render::AutoExposureMethod::Manual);
    CHECK(view.eyeAdaptation.debugView);

    // 범위 밖 노출 설정은 거부한다(CVar 범위와 같다).
    const auto rejects = [](void (*mutate)(render::ViewExposureSettings&)) noexcept {
        ViewDesc bad = PerspectiveView();
        mutate(bad.exposureSettings);
        return render::ValidateViewDesc(bad) != nullptr;
    };
    CHECK(rejects([](render::ViewExposureSettings& s) noexcept { s.methodOverride = 4; }));
    CHECK(rejects([](render::ViewExposureSettings& s) noexcept { s.quality = -1; }));
    CHECK(rejects([](render::ViewExposureSettings& s) noexcept { s.lensAttenuation = -0.1f; }));
    CHECK(rejects(
        [](render::ViewExposureSettings& s) noexcept { s.exponentialTransitionDistance = 0.0f; }));
    CHECK(rejects([](render::ViewExposureSettings& s) noexcept { s.luminanceMethod = 3; }));
    CHECK(rejects([](render::ViewExposureSettings& s) noexcept { s.curveLutSamples = 0; }));
    CHECK(rejects([](render::ViewExposureSettings& s) noexcept {
        s.curveLutMaxX = NumericLimits<float>::Max() * 2.0f;
    }));
    CHECK(rejects(
        [](render::ViewExposureSettings& s) noexcept { s.ignoreMaterialsPositionBias = -1.0f; }));
    CHECK(rejects(
        [](render::ViewExposureSettings& s) noexcept { s.ignoreMaterialsLuminanceScale = -0.1f; }));
    CHECK(rejects([](render::ViewExposureSettings& s) noexcept {
        s.ignoreMaterialsMinBaseColorLuminance = NumericLimits<float>::Max() * 2.0f;
    }));
    CHECK(rejects(
        [](render::ViewExposureSettings& s) noexcept { s.ignoreMaterialsDownscaleFactor = 0; }));
    CHECK(rejects(
        [](render::ViewExposureSettings& s) noexcept { s.ignoreMaterialsDownscaleFactor = 17; }));
}

// DOF 선택(51.5.2절 PP2)은 그대로 옮기고 범위 밖 설정은 거부한다(값 규칙은
// Renderer_PostDepthOfFieldValidation).
TEST(RenderView_CopiesDepthOfFieldSettings) {
    ViewDesc desc = PerspectiveView();
    RenderView view = render::MakeRenderView(desc).Value();
    CHECK(view.depthOfField && !view.visualizeDepthOfField);
    CHECK(view.depthOfFieldSettings == render::ViewDepthOfFieldSettings{});
    desc.depthOfField = false;
    desc.visualizeDepthOfField = true;
    desc.depthOfFieldSettings.gatherRingCount = 3;
    desc.depthOfFieldSettings.maxBackgroundRadius = 0.05f;
    desc.post.depthOfField.focalDistance = 300.0f;
    view = render::MakeRenderView(desc).Value();
    CHECK(!view.depthOfField && view.visualizeDepthOfField);
    CHECK(view.depthOfFieldSettings == desc.depthOfFieldSettings);
    CHECK(view.post.depthOfField.focalDistance == 300.0f);
    desc.depthOfFieldSettings.gatherRingCount = 6;
    CHECK(!render::MakeRenderView(desc));
}

// 이력을 쌓는 방식은 이어서 갱신하는 view만 쓴다(54.10절 TS5e). 공간 방식은 그대로다.
TEST(RenderView_TemporalAntiAliasingNeedsRealtimeUpdate) {
    using Method = render::AntiAliasingMethod;
    CHECK(render::PostSettings{}.antiAliasing == Method::TemporalSuperResolution);
    struct Row {
        Method wanted;
        Method still;
    };
    const Row rows[] = {{Method::None, Method::None},
                        {Method::Fxaa, Method::Fxaa},
                        {Method::Smaa, Method::Smaa},
                        {Method::TemporalAA, Method::Fxaa},
                        {Method::TemporalSuperResolution, Method::Fxaa}};
    for (const Row& row : rows) {
        ViewDesc desc = PerspectiveView();
        desc.post.antiAliasing = row.wanted;
        desc.realtimeUpdate = true;
        CHECK(render::MakeRenderView(desc).Value().post.antiAliasing == row.wanted);
        desc.realtimeUpdate = false;
        CHECK(render::MakeRenderView(desc).Value().post.antiAliasing == row.still);
    }
}

// 시험 10b(42.5a절 RN6a): 보기 모드의 파생값이다. Lit·DetailLighting·LightingOnly·Reflections는
// lighting·postProcessing 켬이고 post를 바꾸지 않는다. Unlit·Wireframe은 둘 다 끄고 AO·SSR·GI와
// AA·bloom·sharpen·vignette·dither·자동 노출·물리 카메라 노출을 끈다. 모르는 값은 거부하고 View
// 상수 viewMode는 enum 값이다.
TEST(RenderView_ViewModeDerivesLightingAndPost) {
    ViewDesc desc = PerspectiveView();
    desc.post.ambientOcclusionIntensity = 0.5f;
    desc.post.screenSpaceReflectionIntensity = 1.0f;
    desc.post.dynamicGlobalIlluminationMethod = render::DynamicGiMethod::VoxelConeTracing;
    desc.realtimeUpdate = true;
    desc.post.antiAliasing = render::AntiAliasingMethod::TemporalAA;
    desc.post.bloomIntensity = 0.675f;
    desc.post.sharpen = 0.5f;
    desc.post.vignetteIntensity = 0.4f;
    desc.post.quantizationDither = true;
    desc.post.exposureMethod = render::AutoExposureMethod::Histogram;
    desc.post.applyPhysicalCameraExposure = true;
    desc.showVolumeLightmapSamples = true;
    struct Row {
        render::RenderViewMode mode;
        bool lit;
        // 직접광(42.5b절 RN6b — Reflections만 거짓, 조명 없는 모드도 거짓)이다.
        bool direct;
        // Wireframe pass(42.5c절 RN6c)다.
        bool wire;
    };
    const Row rows[] = {{render::RenderViewMode::Lit, true, true, false},
                        {render::RenderViewMode::Unlit, false, false, false},
                        {render::RenderViewMode::Wireframe, false, false, true},
                        {render::RenderViewMode::DetailLighting, true, true, false},
                        {render::RenderViewMode::LightingOnly, true, true, false},
                        {render::RenderViewMode::Reflections, true, false, false},
                        {render::RenderViewMode::LightmapDensity, false, false, false},
                        {render::RenderViewMode::StationaryLightOverlap, false, false, false},
                        {render::RenderViewMode::LightmapTexels, false, false, false},
                        {render::RenderViewMode::VirtualTextureResidency, false, false, false},
                        {render::RenderViewMode::VirtualTexturePages, false, false, false}};
    for (const Row& row : rows) {
        desc.viewMode = row.mode;
        REQUIRE(render::ValidateViewDesc(desc) == nullptr);
        const RenderView view = render::MakeRenderView(desc).Value();
        CHECK(view.viewMode == row.mode);
        CHECK(view.lighting == row.lit);
        CHECK(view.postProcessing == row.lit);
        CHECK(view.directLighting == row.direct);
        CHECK(view.wireframe == row.wire);
        CHECK(view.lightmapDensity == (row.mode == render::RenderViewMode::LightmapDensity ||
                                       row.mode == render::RenderViewMode::LightmapTexels));
        CHECK(view.stationaryLightOverlap ==
              (row.mode == render::RenderViewMode::StationaryLightOverlap));
        // 볼륨 라이트맵 표본 구는 조명이 있는 보기 모드에서만 그린다(Ignis 14.19.5절).
        CHECK(view.showVolumeLightmapSamples == row.lit);
        CHECK(view.IsViewModePass() ==
              (view.wireframe || view.lightmapDensity || view.stationaryLightOverlap));
        CHECK(view.post.ambientOcclusionIntensity == (row.lit ? 0.5f : 0.0f));
        CHECK(view.post.screenSpaceReflectionIntensity == (row.lit ? 1.0f : 0.0f));
        CHECK(
            view.post.dynamicGlobalIlluminationMethod ==
            (row.lit ? render::DynamicGiMethod::VoxelConeTracing : render::DynamicGiMethod::None));
        CHECK(view.post.antiAliasing == (row.lit ? render::AntiAliasingMethod::TemporalAA
                                                 : render::AntiAliasingMethod::None));
        CHECK(view.post.bloomIntensity == (row.lit ? 0.675f : 0.0f));
        CHECK(view.post.sharpen == (row.lit ? 0.5f : 0.0f));
        CHECK(view.post.vignetteIntensity == (row.lit ? 0.4f : 0.0f));
        CHECK(view.post.quantizationDither == row.lit);
        CHECK(view.post.exposureMethod == (row.lit ? render::AutoExposureMethod::Histogram
                                                   : render::AutoExposureMethod::Manual));
        CHECK(view.post.applyPhysicalCameraExposure == row.lit);
        render::ViewConstants constants;
        render::FillViewConstants(view, view, 0, constants);
        CHECK(constants.viewMode == static_cast<uint32>(row.mode));
        // 노출 디버그 보기(51.4.6절 PP1f1 — UE IsAutoExposureDebugMode의 !Lighting)다.
        CHECK(view.eyeAdaptation.debugView == !row.lit);
    }

    desc.viewMode = static_cast<render::RenderViewMode>(render::LastRenderViewMode + 1);
    CHECK(render::ValidateViewDesc(desc) != nullptr);
    CHECK(render::MakeRenderView(desc).Error() == ErrorCode::InvalidArgument);
    // Wireframe 배경(42.5c절 RN6c): view로 옮기고, 음수·유한하지 않은 값은 거부한다.
    desc.viewMode = render::RenderViewMode::Wireframe;
    desc.wireframeBackground = LinearColor(0.25f, 0.5f, 1.0f, 1.0f);
    REQUIRE(render::ValidateViewDesc(desc) == nullptr);
    CHECK(render::MakeRenderView(desc).Value().wireframeBackground == desc.wireframeBackground);
    desc.wireframeBackground.g = -0.01f;
    CHECK(render::ValidateViewDesc(desc) != nullptr);
    desc.wireframeBackground.g = NumericLimits<float>::Max() * 2.0f;
    CHECK(render::ValidateViewDesc(desc) != nullptr);
}

// 시험 11(27.4–27.5절 RS4a): 후보 목록은 InstanceIndices와 나란하고 항목마다 (가시 행 번호 |
// 간추리기 묶음 — depth·머티리얼 depth는 P1·P2, base·velocity는 F)이다. occlusion 허용의 CPU 몫은
// 설정 켬 ∧ historyReset 아님 ∧ 직전 renderSize가 같음이다.
TEST(Renderer_InstanceCandidatesAndOcclusionHistory) {
    const bool modes[] = {true, false};
    for (const bool enabled : modes) {
        SystemAllocator allocator;
        WorkerScheduler scheduler(allocator);
        render::RendererDesc desc{&scheduler, render::DefaultFrameSlots};
        desc.occlusion = enabled;
        Renderer renderer(allocator, desc);
        renderer_test::TestMaterialContext context;
        renderer.SetMaterialContext(&context.context);
        renderer_test::TestMaterial material(allocator, {});
        REQUIRE(material.ready);
        const render::RenderMaterialAdd materialAdds[] = {
            {renderer_test::DrawMaterialId, material.Desc()}};
        TestMesh mesh;
        const RenderMeshAdd meshAdd{RenderMeshId{SlotHandle{0, 1}}, mesh.desc};
        const RenderInstanceAdd adds[] = {
            {RenderInstanceId{SlotHandle{0, 1}},
             InstanceAt(Mat4d::Translation(Vec3d(500.0, 0.0, 0.0)))},
            {RenderInstanceId{SlotHandle{1, 1}},
             InstanceAt(Mat4d::Translation(Vec3d(600.0, 100.0, 0.0)))},
            {RenderInstanceId{SlotHandle{2, 1}},
             InstanceAt(Mat4d::Translation(Vec3d(-600.0, 0.0, 0.0)))}};
        ViewDesc view = PerspectiveView();
        RendererFramePacket packet;
        packet.scene = Scene;
        packet.views = Span<const ViewDesc>(&view, 1);
        packet.changes.materialAdds = materialAdds;
        packet.changes.meshAdds = Span<const RenderMeshAdd>(&meshAdd, 1);
        packet.changes.adds = adds;
        REQUIRE(renderer.ApplyFrame(packet, 1));
        CHECK(!renderer.Views()[0].occlusionFromHistory);
        REQUIRE(renderer.InstanceCandidates().Size() == renderer.InstanceIndices().Size());
        const render::RenderViewResult& result = renderer.Views()[0];
        const render::GpuScene& gpuScene = *renderer.FindGpuScene(Scene);
        const auto checkGroup = [&](const Array<render::InstanceBatch>& batches,
                                    uint32 group) noexcept {
            uint32 entries = 0;
            for (const render::InstanceBatch& batch : batches) {
                for (uint32 index = 0; index < batch.count; ++index) {
                    const uint32 candidate = renderer.InstanceCandidates()[batch.offset + index];
                    const uint32 visible = candidate & render::InstanceCandidateIndexMask;
                    CHECK((candidate & ~render::InstanceCandidateIndexMask) == group);
                    if (visible >= result.visibleRows.Size()) {
                        CHECK(false);
                        continue;
                    }

                    CHECK(gpuScene.GpuRowOf(result.visibleRows[visible]) ==
                          renderer.InstanceIndices()[batch.offset + index]);
                    ++entries;
                }
            }

            return entries;
        };
        CHECK(checkGroup(result.batches, render::InstanceCandidateDepthGroup) == 2);
        CHECK(checkGroup(result.materialDepthBatches, render::InstanceCandidateDepthGroup) == 0);
        CHECK(checkGroup(result.baseBatches, render::InstanceCandidateFinalGroup) == 2);

        packet.changes = render::SceneChangeList{};
        REQUIRE(renderer.ApplyFrame(packet, 2));
        CHECK(renderer.Views()[0].occlusionFromHistory == enabled);
        // renderSize가 바뀌면 직전 HZB가 맞지 않는다.
        view.renderSize = IntVec2(1280, 720);
        view.bufferSize = IntVec2(1280, 720);
        REQUIRE(renderer.ApplyFrame(packet, 3));
        CHECK(!renderer.Views()[0].occlusionFromHistory);
        REQUIRE(renderer.ApplyFrame(packet, 4));
        CHECK(renderer.Views()[0].occlusionFromHistory == enabled);
        view.cut = true;
        REQUIRE(renderer.ApplyFrame(packet, 5));
        CHECK(!renderer.Views()[0].occlusionFromHistory);
    }
}

} // namespace render_view_tests_file
