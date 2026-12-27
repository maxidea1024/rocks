#include "MaterialSceneDecalSupply.h"

#include <Core/Math/MathUtility.h>
#include <Core/Math/MatrixFactory.h>
#include <Core/Math/Rotator.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <Core/Math/Vector4.h>
#include <MaterialSchema/Nodes/Texture/TextureNodeEnums.h>
#include <Platform/PlatformMath.h>
#include <Renderer/Distortion.h>
#include <Renderer/SceneSupply.h>
#include <stdio.h>

using namespace rocks;

namespace sandbox {

namespace {

constexpr IntVec2 RenderSize(256, 128);
// view 사각형이 버퍼 원점에 있지 않아야 texel과 view 좌표를 섞은 셰이더를 찾는다.
constexpr IntVec2 RectMin(32, 16);
constexpr IntVec2 BufferSize(320, 160);
constexpr double NearPlane = 10.0;
// 판의 중심 거리, 기울기(도), 판 안 반변과 두께의 반(cm)이다.
constexpr double PlateDistance = 500.0;
constexpr double PlateYaw = 30.0;
constexpr double PlatePitch = 10.0;
constexpr double PlateHalf = 2500.0;
constexpr double PlateHalfThickness = 5.0;
// 가려진 상자의 앞면 거리와 반변(cm), 스텐실이다. 화면 가운데 절반을 덮는다.
constexpr double HiddenFront = 2000.0;
constexpr double HiddenHalf = 1000.0;
constexpr uint8 HiddenStencil = 128;
// 굴절 판의 앞면 거리와 반변(cm)이다.
constexpr double RefractionFront = 150.0;
constexpr double RefractionHalf = 300.0;
constexpr double RefractionHalfThickness = 5.0;
// decal 상자의 투영 축(X) 중심과 반 두께(cm)다. 판의 깊이가 fade가 1인 범위 안에 든다.
constexpr double DecalCenterX = 750.0;
constexpr double DecalHalfDepth = 700.0;
constexpr double DecalHalfHeight = 700.0;
constexpr double DecalFadeStart = 0.75;
// cube 메시의 한 변(cm)이다.
constexpr double MeshSide = 100.0;
// 재질의 값 창(M_DecalSupply*·M_RefractionSupply)이다.
constexpr double DepthWindowStart = 300.0;
constexpr double DepthWindowSize = 1000.0;
constexpr double CustomWindowStart = 1000.0;
constexpr double CustomWindowSize = 2000.0;
// view 화소 (64, 64)의 중심이다.
constexpr Vec2d FixedViewportUv(0.251953125, 0.50390625);
constexpr double RefractionBase = 0.25;
constexpr double RefractionHalfWeight = 0.5;
constexpr double DecalOcclusionValue = 0.25;
// 상자 경계와 화면 경계에서 이만큼 떨어진 화소만 본다.
constexpr double BoxMargin = 0.02;
constexpr int32 PixelMargin = 2;
constexpr int32 ColorByteTolerance = 2;
constexpr double EmissiveTolerance = 1.5e-3;
constexpr double DistortionTolerance = 1.0e-3;

double HalfAt(const Array<uint8>& image, usize pixel, uint32 channel) noexcept {
    const uint16* halves = reinterpret_cast<const uint16*>(image.Data());
    return static_cast<double>(platform::PlatformMath::HalfToFloat(halves[pixel * 4 + channel]));
}

double DepthAt(const Array<uint8>& image, usize pixel) noexcept {
    const float value = reinterpret_cast<const float*>(image.Data())[pixel];
    return value > 0.0f ? NearPlane / static_cast<double>(value) : 1.0e30;
}

usize PixelIndex(int32 x, int32 y) noexcept {
    return static_cast<usize>(y) * static_cast<usize>(BufferSize.x) + static_cast<usize>(x);
}

// 버퍼 화소를 지나는 시선(앞 성분 1)이다. 수평 화각 90°다.
Vec3d RayAt(int32 x, int32 y) noexcept {
    const double u = (x + 0.5 - RectMin.x) / static_cast<double>(RenderSize.x);
    const double v = (y + 0.5 - RectMin.y) / static_cast<double>(RenderSize.y);
    const double aspect = static_cast<double>(RenderSize.x) / static_cast<double>(RenderSize.y);
    return Vec3d(1.0, u * 2.0 - 1.0, (1.0 - v * 2.0) / aspect);
}

// 판의 카메라 쪽 면이다: 단위 법선과 원점에서의 부호 있는 거리다.
struct Plate {
    Vec3d normal;
    double distance = 0.0;
};

Plate PlateFace() noexcept {
    const Mat4d transform = DecalSupplyObjectTransform(DecalSupplyObject::Receiver);
    Plate plate;
    plate.normal = transform.TransformVector(Vec3d(-1.0, 0.0, 0.0)).NormalizedOr(Vec3d());
    plate.distance = Dot(plate.normal, transform.TransformPoint(Vec3d(-MeshSide / 2.0, 0.0, 0.0)));
    return plate;
}

double PlateDepth(const Plate& plate, const Vec3d& ray) noexcept {
    return plate.distance / Dot(plate.normal, ray);
}

// 화소의 표면이 decal 상자 안(여유 포함)인가다. fade가 1인 깊이만 받는다.
bool InsideDecal(DecalSupplyDecal decal, const Vec3d& position) noexcept {
    const Mat4d box = DecalSupplyDecalBox(decal);
    const Vec3d local = position - box.GetTranslation();
    return math::Abs(local.x) < box.m[0] * (DecalFadeStart - BoxMargin) &&
           math::Abs(local.y) < box.m[5] * (1.0 - BoxMargin) &&
           math::Abs(local.z) < box.m[10] * (1.0 - BoxMargin);
}

double DepthWindow(double depth) noexcept {
    return math::Clamp((depth - DepthWindowStart) / DepthWindowSize, 0.0, 1.0);
}

int32 SrgbByte(double linear) noexcept {
    const float value = static_cast<float>(math::Clamp(linear, 0.0, 1.0));
    const float encoded = value <= 0.0031308f
                              ? value * 12.92f
                              : 1.055f * platform::PlatformMath::Pow(value, 1.0f / 2.4f) - 0.055f;
    return static_cast<int32>(encoded * 255.0f + 0.5f);
}

// base color 대상(sRGB byte)이 법선 × 0.5 + 0.5인가다. 가장 큰 byte 차이를 돌려준다.
int32 NormalByteError(const Array<uint8>& image, usize pixel, const Vec3d& normal) noexcept {
    const double channels[] = {normal.x, normal.y, normal.z};
    int32 error = 0;
    for (uint32 channel = 0; channel < 3; ++channel) {
        const int32 expected = SrgbByte(channels[channel] * 0.5 + 0.5);
        error =
            math::Max(error, math::Abs(static_cast<int32>(image[pixel * 4 + channel]) - expected));
    }

    return error;
}

struct DecalErrors {
    uint32 pixels = 0;
    int32 normal = 0;
    double emissive = 0.0;
};

void CheckDecals(const DecalFrameReadback& frame, DecalCheck check) noexcept {
    const bool deferred = frame.view.renderPath == render::RenderPath::Deferred;
    const Array<uint8>& baseColor = deferred ? frame.gbufferC : frame.dbufferA;
    const usize pixels = static_cast<usize>(BufferSize.x) * static_cast<usize>(BufferSize.y);
    const bool complete = baseColor.Size() == pixels * 4 && frame.color.Size() == pixels * 8 &&
                          frame.depth.Size() == pixels * 4;
    check(complete, "scene DS decal targets read back");
    if (!complete) {
        return;
    }

    const Plate plate = PlateFace();
    const Vec3d stored(0.0, 0.0, 1.0);
    const double preExposure = static_cast<double>(frame.view.preExposure);
    const int32 fixedX = RectMin.x + static_cast<int32>(FixedViewportUv.x * RenderSize.x);
    const int32 fixedY = RectMin.y + static_cast<int32>(FixedViewportUv.y * RenderSize.y);
    const double fixedDepth = PlateDepth(plate, RayAt(fixedX, fixedY));
    DecalErrors probe;
    DecalErrors writer;
    uint32 hiddenPixels = 0;
    uint32 openPixels = 0;
    double depthError = 0.0;
    for (int32 y = RectMin.y + PixelMargin; y < RectMin.y + RenderSize.y - PixelMargin; ++y) {
        for (int32 x = RectMin.x + PixelMargin; x < RectMin.x + RenderSize.x - PixelMargin; ++x) {
            const usize pixel = PixelIndex(x, y);
            const Vec3d ray = RayAt(x, y);
            const double depth = PlateDepth(plate, ray);
            const Vec3d position = ray * depth;
            depthError =
                math::Max(depthError, math::Abs(DepthAt(frame.depth, pixel) - depth) / depth);
            const auto emissiveError = [&](const Vec3d& expected) noexcept {
                const double channels[] = {expected.x, expected.y, expected.z};
                double error = 0.0;
                for (uint32 channel = 0; channel < 3; ++channel) {
                    error = math::Max(error, math::Abs(HalfAt(frame.color, pixel, channel) -
                                                       channels[channel] * preExposure));
                }

                return error;
            };
            if (InsideDecal(DecalSupplyDecal::Probe, position)) {
                // 가려진 상자의 앞면이 이 화소를 덮는가다. 가장자리 한 화소는 뺀다.
                const double reach = math::Max(math::Abs(ray.y), math::Abs(ray.z)) * HiddenFront;
                const double pixelSize = 2.0 * HiddenFront / RenderSize.x;
                if (math::Abs(reach - HiddenHalf) < pixelSize) {
                    continue;
                }

                const bool covered = reach < HiddenHalf;
                hiddenPixels += covered ? 1u : 0u;
                openPixels += covered ? 0u : 1u;
                const double custom =
                    covered ? (HiddenFront - CustomWindowStart) / CustomWindowSize : 1.0;
                const double stencil = covered ? HiddenStencil / 255.0 : 0.0;
                ++probe.pixels;
                // Deferred의 이 decal은 GBuffer A를 쓰지 않아 저장된 법선을 읽는다.
                probe.normal =
                    math::Max(probe.normal,
                              NormalByteError(baseColor, pixel, deferred ? stored : plate.normal));
                probe.emissive = math::Max(
                    probe.emissive, emissiveError(Vec3d(DepthWindow(depth), custom, stencil)));
            } else if (InsideDecal(DecalSupplyDecal::NormalWriter, position)) {
                const double window = DepthWindow(fixedDepth);
                ++writer.pixels;
                writer.normal =
                    math::Max(writer.normal, NormalByteError(baseColor, pixel, plate.normal));
                writer.emissive =
                    math::Max(writer.emissive, emissiveError(Vec3d(window, window, window)));
            }
        }
    }

    const char* const path = deferred ? "Deferred" : "Forward+";
    printf(
        "    scene DS %s: depth error %.6f, probe %u pixels (custom depth %u, none %u) normal %d "
        "emissive %.5f, normal writer %u pixels normal %d emissive %.5f\n",
        path, depthError, probe.pixels, hiddenPixels, openPixels, probe.normal, probe.emissive,
        writer.pixels, writer.normal, writer.emissive);
    check(depthError <= 1.0e-4, "scene DS draws the tilted plate at its analytic depth");
    check(hiddenPixels > 0 && openPixels > 0 && writer.pixels > 0,
          "scene DS decals cover pixels with and without custom depth");
    check(probe.normal <= ColorByteTolerance,
          deferred ? "scene DS a decal without a normal output reads the GBuffer normal"
                   : "scene DS a DBuffer decal reads the face normal from depth");
    check(probe.emissive <= EmissiveTolerance,
          "scene DS a decal reads scene depth, custom depth and custom stencil");
    check(writer.normal <= ColorByteTolerance,
          "scene DS a decal that writes the normal reads the face normal from depth");
    check(writer.emissive <= EmissiveTolerance,
          "scene DS a decal reads scene depth at another viewport position");
}

void CheckRefraction(const DecalFrameReadback& frame, const Array<uint8>& distortion,
                     DecalCheck check) noexcept {
    const bool deferred = frame.view.renderPath == render::RenderPath::Deferred;
    const usize pixels = static_cast<usize>(BufferSize.x) * static_cast<usize>(BufferSize.y);
    const bool complete = distortion.Size() == pixels * 8 && frame.depth.Size() == pixels * 4 &&
                          (!deferred || (frame.gbufferA.Size() == pixels * 4 &&
                                         frame.screenAmbientOcclusion.Size() == pixels * 4));
    check(complete, "scene DS refraction targets read back");
    if (!complete) {
        return;
    }

    render::DistortionView view;
    view.renderWidth = RenderSize.x;
    view.renderHeight = RenderSize.y;
    // 렌더 배율이 1이라 출력 크기도 같다.
    view.outputWidth = RenderSize.x;
    view.outputHeight = RenderSize.y;
    view.bufferWidth = BufferSize.x;
    view.bufferHeight = BufferSize.y;
    view.viewToClip00 = frame.view.viewToClip.m[0];
    const Plate plate = PlateFace();
    double error = 0.0;
    double decalOcclusion = 0.0;
    double openOcclusion = 0.0;
    double leftNormal = 0.0;
    double rightNormal = 0.0;
    uint32 decalPixels = 0;
    for (int32 y = RectMin.y + PixelMargin; y < RectMin.y + RenderSize.y - PixelMargin; ++y) {
        for (int32 x = RectMin.x + PixelMargin; x < RectMin.x + RenderSize.x - PixelMargin; ++x) {
            const usize pixel = PixelIndex(x, y);
            render::SceneTextureLookupInputs inputs;
            inputs.sceneDepth = DepthAt(frame.depth, pixel);
            if (!frame.screenAmbientOcclusion.IsEmpty()) {
                inputs.ambientOcclusion = frame.screenAmbientOcclusion[pixel * 4] / 255.0;
            }

            if (deferred) {
                const uint32 packed = reinterpret_cast<const uint32*>(frame.gbufferA.Data())[pixel];
                inputs.gbuffer.a =
                    Vec4d((packed & 1023u) / 1023.0, ((packed >> 10) & 1023u) / 1023.0,
                          ((packed >> 20) & 1023u) / 1023.0, 0.0);
            }

            const auto lookup = [&](material::SceneTextureId id) noexcept {
                return render::SceneTextureLookupValue(static_cast<uint32>(id), inputs);
            };
            const double normalZ = lookup(material::SceneTextureId::WorldNormal).z;
            const double occlusion = lookup(material::SceneTextureId::AmbientOcclusion).x;
            render::DistortionSurface surface;
            surface.method = material::RefractionMethod::Offset2D;
            surface.data = Vec2d(RefractionBase + DepthWindow(inputs.sceneDepth),
                                 RefractionHalfWeight * occlusion + RefractionHalfWeight * normalZ);
            const render::DistortionOffset offset = render::ComputeDistortionOffset(surface, view);
            // 판이 굴절 판보다 어디서나 1 cm 넘게 뒤라 깊이 가중은 1이다.
            const double x4 = offset.clipped ? 0.0 : offset.offset.x * render::DistortionScaleBias;
            const double y4 = offset.clipped ? 0.0 : offset.offset.y * render::DistortionScaleBias;
            const double expected[] = {math::Max(x4, 0.0), math::Max(y4, 0.0), math::Max(-x4, 0.0),
                                       math::Max(-y4, 0.0)};
            for (uint32 channel = 0; channel < 4; ++channel) {
                error = math::Max(
                    error, math::Abs(HalfAt(distortion, pixel, channel) - expected[channel]));
            }

            const Vec3d ray = RayAt(x, y);
            const Vec3d position = ray * PlateDepth(plate, ray);
            if (InsideDecal(DecalSupplyDecal::Occlusion, position)) {
                ++decalPixels;
                decalOcclusion = math::Max(decalOcclusion, occlusion);
            } else if (math::Abs(position.y) >
                       DecalSupplyDecalBox(DecalSupplyDecal::Occlusion).m[5] * (1.0 + BoxMargin)) {
                openOcclusion = math::Max(openOcclusion, occlusion);
            }

            if (InsideDecal(DecalSupplyDecal::Probe, position)) {
                leftNormal = normalZ;
            } else if (InsideDecal(DecalSupplyDecal::NormalWriter, position)) {
                rightNormal = normalZ;
            }
        }
    }

    printf("    scene DS %s refraction: error %.6f, occlusion decal %.3f open %.3f, normal z %.3f "
           "%.3f\n",
           deferred ? "Deferred" : "Forward+", error, decalOcclusion, openOcclusion, leftNormal,
           rightNormal);
    check(error <= DistortionTolerance,
          "scene DS refraction reads the scene depth, ambient occlusion and world normal");
    if (deferred) {
        check(decalPixels > 0 && decalOcclusion <= DecalOcclusionValue + 0.01 &&
                  openOcclusion > DecalOcclusionValue + 0.25,
              "scene DS refraction sees the ambient occlusion after its decal");
        check(leftNormal > 0.99 && math::Abs(rightNormal - leftNormal) > 0.05,
              "scene DS refraction sees the normal a decal wrote");
    }
}

} // namespace

render::ViewDesc MakeDecalSupplyView(render::RenderPath path, uint32 frame) noexcept {
    render::ViewDesc view;
    view.id = render::ViewId{SlotHandle{0, 1}};
    view.nearPlane = NearPlane;
    view.viewRectMin = RectMin;
    view.renderSize = RenderSize;
    view.bufferSize = BufferSize;
    view.outputSize = RenderSize;
    view.renderPath = path;
    view.preExposure = DecalTestPreExposure;
    // 기본값(1)은 깊이만 남긴다. 이 장면은 custom stencil도 읽는다.
    view.customDepthSettings.mode = 3;
    view.realtimeUpdate = true;
    view.motionBlur = false;
    view.post.antiAliasing = render::AntiAliasingMethod::None;
    view.post.ambientOcclusionIntensity = frame == 0 ? 0.0f : 1.0f;
    view.post.screenSpaceReflectionIntensity = 0.0f;
    view.post.exposureMethod = render::AutoExposureMethod::Manual;
    view.post.applyPhysicalCameraExposure = false;
    return view;
}

Mat4d DecalSupplyObjectTransform(DecalSupplyObject object) noexcept {
    const auto box = [](const Vec3d& half, const Vec3d& center) noexcept {
        const Vec3d scale = half * (2.0 / MeshSide);
        return Mat4d::FromRows(Vec4d(scale.x, 0.0, 0.0, 0.0), Vec4d(0.0, scale.y, 0.0, 0.0),
                               Vec4d(0.0, 0.0, scale.z, 0.0),
                               Vec4d(center.x, center.y, center.z, 1.0));
    };
    switch (object) {
    case DecalSupplyObject::Receiver:
        return box(Vec3d(PlateHalfThickness, PlateHalf, PlateHalf), Vec3d()) *
               MakeRotation(Rotator<double>(PlatePitch, PlateYaw, 0.0).ToQuaternion()) *
               Mat4d::Translation(Vec3d(PlateDistance, 0.0, 0.0));
    case DecalSupplyObject::Hidden:
        return box(Vec3d(HiddenHalf, HiddenHalf, HiddenHalf),
                   Vec3d(HiddenFront + HiddenHalf, 0.0, 0.0));
    default:
        return box(Vec3d(RefractionHalfThickness, RefractionHalf, RefractionHalf),
                   Vec3d(RefractionFront + RefractionHalfThickness, 0.0, 0.0));
    }
}

render::RenderCustomDepthDesc DecalSupplyCustomDepth(DecalSupplyObject object) noexcept {
    render::RenderCustomDepthDesc desc;
    desc.enabled = object == DecalSupplyObject::Hidden;
    desc.stencilValue = desc.enabled ? HiddenStencil : uint8{0};
    return desc;
}

Mat4d DecalSupplyDecalBox(DecalSupplyDecal decal) noexcept {
    double centerY = 0.0;
    double halfWidth = 0.0;
    switch (decal) {
    case DecalSupplyDecal::Probe:
        centerY = -505.0;
        halfWidth = 495.0;
        break;
    case DecalSupplyDecal::NormalWriter:
        centerY = 1005.0;
        halfWidth = 995.0;
        break;
    default:
        halfWidth = 100.0;
        break;
    }

    return Mat4d::FromRows(Vec4d(DecalHalfDepth, 0.0, 0.0, 0.0), Vec4d(0.0, halfWidth, 0.0, 0.0),
                           Vec4d(0.0, 0.0, DecalHalfHeight, 0.0),
                           Vec4d(DecalCenterX, centerY, 0.0, 1.0));
}

void CheckDecalSupplyScene(const DecalFrameReadback& decals, const DecalFrameReadback& refraction,
                           const Array<uint8>& distortion, DecalCheck check) noexcept {
    CheckDecals(decals, check);
    CheckRefraction(refraction, distortion, check);
}

} // namespace sandbox
