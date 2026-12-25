#include "MaterialSceneViewRect.h"

#include <Core/Math/MathUtility.h>
#include <Core/Math/MatrixFactory.h>
#include <Core/Math/Rotator.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <Core/Math/Vector4.h>
#include <Platform/PlatformMath.h>
#include <RenderData/SceneChangeList.h>
#include <Renderer/GBufferEncoding.h>
#include <stdio.h>
#include <string.h>

using namespace rocks;

namespace sandbox {

namespace {

constexpr IntVec2 RenderSize(128, 128);
constexpr IntVec2 OffsetMin(44, 28);
constexpr IntVec2 OffsetBufferSize(208, 176);
constexpr IntVec2 TemporalOutputSize(192, 192);
constexpr IntVec2 TemporalOutputMin(24, 12);
constexpr double NearPlane = 10.0;
constexpr double OrthoWidth = 700.0;
constexpr double DeltaSeconds = 1.0 / 60.0;
// cube·plane 메시의 한 변(cm)이다.
constexpr double MeshSide = 100.0;
constexpr double PanelFront = 300.0;
constexpr double OffsetPanelDepth = 10.0;
constexpr double AfterMotionBlurOpacity = 0.5;

// 자리만 다른 두 영상의 허용 오차다. 사각형 자리가 좌표의 반올림만 바꾼다.
constexpr double RectAbsolute = 0.004;
constexpr double RectRelative = 0.01;
constexpr double RectDepthRelative = 1.0e-4;
// 물체와 그림자의 경계에서는 반올림 하나가 화소를 바꾼다. 그 화소의 몫이다.
constexpr double RectEdgeFraction = 0.01;
// 25.5절 두 경로의 허용 오차와 경계 화소의 몫이다.
constexpr double PathAbsolute = 8.0 / 255.0;
constexpr double PathRelative = 0.02;
constexpr double PathEdgeFraction = 0.02;
constexpr double MinimumNormalCosine = 0.9999;
constexpr double DepthTolerance = 0.05;
constexpr double ComposedTolerance = 0.01;
// 가장 어두운 화소와 가장 밝은 화소가 이만큼은 달라야 비교에 뜻이 있다.
constexpr double MinimumContrast = 0.2;

struct ViewRectBounds {
    Vec3d low;
    Vec3d high;
};

ViewRectBounds BoundsOf(ViewRectObject object) noexcept {
    switch (object) {
    case ViewRectObject::Wall:
        return {Vec3d(600.0, -900.0, -900.0), Vec3d(620.0, 900.0, 900.0)};
    case ViewRectObject::Box:
        return {Vec3d(400.0, -50.0, -120.0), Vec3d(500.0, 50.0, -20.0)};
    case ViewRectObject::BackPanel:
        return {Vec3d(PanelFront, -250.0, -80.0), Vec3d(PanelFront, -90.0, 80.0)};
    case ViewRectObject::OffsetPanel:
        return {Vec3d(PanelFront, 90.0, -80.0), Vec3d(PanelFront + 5.0, 250.0, 80.0)};
    case ViewRectObject::HoldoutPanel:
        return {Vec3d(350.0, -70.0, 100.0), Vec3d(355.0, 70.0, 240.0)};
    case ViewRectObject::AfterMotionBlurPanel:
        return {Vec3d(PanelFront, 0.0, 70.0), Vec3d(PanelFront, 140.0, 220.0)};
    case ViewRectObject::AfterDofPanel:
    case ViewRectObject::Count:
        break;
    }

    return {Vec3d(PanelFront, -230.0, 100.0), Vec3d(PanelFront, -90.0, 220.0)};
}

IntVec2 RectMinOf(uint32 view) noexcept {
    return view % 2 == 0 ? IntVec2(0, 0) : OffsetMin;
}

IntVec2 BufferSizeOf(uint32 view) noexcept {
    return view % 2 == 0 ? RenderSize : OffsetBufferSize;
}

// 한 view의 색 영상에서 사각형 안의 화소를 읽는 자리다.
struct ViewRectColor {
    ViewRectColor(const Array<uint8>& bytes, uint32 view, bool temporal) noexcept
        : halves(reinterpret_cast<const uint16*>(bytes.Data())),
          width(temporal ? TemporalOutputSize.x : BufferSizeOf(view).x),
          first(temporal ? IntVec2(0, 0) : RectMinOf(view)) {
    }

    double At(int32 x, int32 y, uint32 channel) const noexcept {
        const usize pixel = static_cast<usize>(y + first.y) * static_cast<usize>(width) +
                            static_cast<usize>(x + first.x);
        return static_cast<double>(
            platform::PlatformMath::HalfToFloat(halves[pixel * 4 + channel]));
    }

    const uint16* halves;
    int32 width;
    IntVec2 first;
};

double DepthAt(const ViewRectImages& images, uint32 view, int32 x, int32 y) noexcept {
    const IntVec2 min = RectMinOf(view);
    const usize pixel = static_cast<usize>(y + min.y) * static_cast<usize>(BufferSizeOf(view).x) +
                        static_cast<usize>(x + min.x);
    const uint8* at = images.views[view].depth.Data() + pixel * sizeof(uint32);
    if (images.floatDepth) {
        float value = 0.0f;
        memcpy(&value, at, sizeof(value));
        return static_cast<double>(value);
    }

    constexpr uint32 Depth24Mask = 0x00FF'FFFFu;
    uint32 packed = 0;
    memcpy(&packed, at, sizeof(packed));
    return static_cast<double>(packed & Depth24Mask) / static_cast<double>(Depth24Mask);
}

// 사각형 안 화소 가운데의 장치 깊이를 view 공간 점(z = view 깊이, cm)으로 되돌린다.
Vec3d ViewPositionAt(const render::RenderView& view, int32 x, int32 y, double depth) noexcept {
    const Vec4d clip((x + 0.5) / RenderSize.x * 2.0 - 1.0, 1.0 - (y + 0.5) / RenderSize.y * 2.0,
                     depth, 1.0);
    const Vec4d position = view.clipToView.TransformVector4(clip);
    return Vec3d(position.x / position.w, position.y / position.w, position.z / position.w);
}

// world 점(카메라가 원점)의 영상 좌표(px — 사각형 왼쪽 위가 0)다. size는 사각형 크기다.
Vec2d PixelOf(const render::RenderView& view, const Vec3d& position, IntVec2 size) noexcept {
    const Vec4d clip = view.translatedWorldToClipNoJitter.TransformVector4(
        Vec4d(position.x, position.y, position.z, 1.0));
    return Vec2d((clip.x / clip.w * 0.5 + 0.5) * size.x, (0.5 - clip.y / clip.w * 0.5) * size.y);
}

struct PixelRect {
    IntVec2 low;
    IntVec2 high;
};

// 카메라 쪽 면이 화면에서 차지하는 사각형을 margin만큼 안으로 줄인 것이다.
PixelRect PixelsOf(const render::RenderView& view, const ViewRectBounds& bounds, IntVec2 size,
                   int32 margin) noexcept {
    const Vec2d low = PixelOf(view, Vec3d(bounds.low.x, bounds.low.y, bounds.high.z), size);
    const Vec2d high = PixelOf(view, Vec3d(bounds.low.x, bounds.high.y, bounds.low.z), size);
    return {IntVec2(static_cast<int32>(low.x) + 1 + margin, static_cast<int32>(low.y) + 1 + margin),
            IntVec2(static_cast<int32>(high.x) - margin, static_cast<int32>(high.y) - margin)};
}

// 두 영상에서 허용 오차를 넘은 화소의 몫이다. channels는 비교할 채널 수다.
double MismatchFraction(const ViewRectColor& left, const ViewRectColor& right, IntVec2 size,
                        uint32 channels, double absolute, double relative) noexcept {
    uint32 mismatched = 0;
    for (int32 y = 0; y < size.y; ++y) {
        for (int32 x = 0; x < size.x; ++x) {
            bool same = true;
            for (uint32 channel = 0; channel < channels; ++channel) {
                const double a = left.At(x, y, channel);
                const double b = right.At(x, y, channel);
                same = same && math::Abs(a - b) <= absolute + relative * math::Max(a, b);
            }

            mismatched += same ? 0u : 1u;
        }
    }

    return static_cast<double>(mismatched) / (static_cast<double>(size.x) * size.y);
}

void CheckRects(ViewRectFrame frame, const ViewRectImages& images, DecalCheck check) noexcept {
    const bool temporal = ViewRectIsTemporal(frame);
    const IntVec2 size = temporal ? TemporalOutputSize : RenderSize;
    double lowest = 1.0e9;
    double highest = 0.0;
    double rect[2] = {};
    double depth[2] = {};
    for (uint32 path = 0; path < 2; ++path) {
        const uint32 origin = path * 2;
        const ViewRectColor first(images.views[origin].color, origin, temporal);
        const ViewRectColor second(images.views[origin + 1].color, origin + 1, temporal);
        rect[path] = MismatchFraction(first, second, size, 4, RectAbsolute, RectRelative);
        uint32 differs = 0;
        for (int32 y = 0; y < RenderSize.y; ++y) {
            for (int32 x = 0; x < RenderSize.x; ++x) {
                const double a = DepthAt(images, origin, x, y);
                const double b = DepthAt(images, origin + 1, x, y);
                differs += math::Abs(a - b) <= RectDepthRelative * math::Max(a, b) ? 0u : 1u;
            }
        }

        depth[path] =
            static_cast<double>(differs) / (static_cast<double>(RenderSize.x) * RenderSize.y);
        for (int32 y = 0; y < size.y; ++y) {
            for (int32 x = 0; x < size.x; ++x) {
                lowest = math::Min(lowest, first.At(x, y, 1));
                highest = math::Max(highest, first.At(x, y, 1));
            }
        }
    }

    const ViewRectColor deferred(images.views[1].color, 1, temporal);
    const ViewRectColor forward(images.views[3].color, 3, temporal);
    const double paths = MismatchFraction(deferred, forward, size, 3, PathAbsolute, PathRelative);
    printf("    scene VR frame %u: rect color %.4f %.4f, depth %.4f %.4f, paths %.4f, green "
           "[%.3f, %.3f]\n",
           static_cast<uint32>(frame), rect[0], rect[1], depth[0], depth[1], paths, lowest,
           highest);
    check(highest - lowest > MinimumContrast, "scene VR draws lit and shadowed surfaces");
    check(rect[0] <= RectEdgeFraction && rect[1] <= RectEdgeFraction,
          "scene VR color does not depend on the place of the view rectangle");
    check(depth[0] <= RectEdgeFraction && depth[1] <= RectEdgeFraction,
          "scene VR depth does not depend on the place of the view rectangle");
    check(paths <= PathEdgeFraction, "scene VR Deferred and Forward+ colors agree");
}

void CheckPanels(ViewRectFrame frame, const ViewRectImages& images,
                 const render::RenderView (&views)[ViewRectViewCount], DecalCheck check) noexcept {
    constexpr int32 Margin = 2;
    double depthError = 0.0;
    double cosine = 1.0;
    uint32 pixels = 0;
    for (uint32 view = 0; view < ViewRectViewCount; ++view) {
        const PixelRect offset =
            PixelsOf(views[view], BoundsOf(ViewRectObject::OffsetPanel), RenderSize, Margin);
        for (int32 y = offset.low.y; y < offset.high.y; ++y) {
            for (int32 x = offset.low.x; x < offset.high.x; ++x) {
                const Vec3d at = ViewPositionAt(views[view], x, y, DepthAt(images, view, x, y));
                // 원근에서는 시선을 따라 밀므로 깊이는 시선과 카메라 방향 사이 각만큼 준다(UE
                // PODM_CAMERAVECTOR).
                const double facing =
                    frame == ViewRectFrame::Orthographic ? 1.0 : at.z / at.Length();
                depthError =
                    math::Max(depthError, math::Abs(at.z - PanelFront - OffsetPanelDepth * facing));
                ++pixels;
            }
        }

        if (views[view].renderPath != render::RenderPath::Deferred) {
            continue;
        }

        const PixelRect back =
            PixelsOf(views[view], BoundsOf(ViewRectObject::BackPanel), RenderSize, Margin);
        const IntVec2 min = RectMinOf(view);
        for (int32 y = back.low.y; y < back.high.y; ++y) {
            for (int32 x = back.low.x; x < back.high.x; ++x) {
                render::GBufferTexels texels;
                memcpy(
                    &texels.a,
                    images.views[view].gbufferA.Data() +
                        (static_cast<usize>(y + min.y) * static_cast<usize>(BufferSizeOf(view).x) +
                         static_cast<usize>(x + min.x)) *
                            sizeof(uint32),
                    sizeof(texels.a));
                const Vec3 normal = render::DecodeGBuffer(texels, {}).normal;
                cosine = math::Min(cosine, -static_cast<double>(normal.x));
                ++pixels;
            }
        }
    }

    printf("    scene VR panels: %u pixels, depth error %.4f cm, normal cosine %.6f\n", pixels,
           depthError, cosine);
    check(pixels > 0 && depthError <= DepthTolerance,
          "scene VR pixel depth offset moves the depth of a lit surface");
    check(cosine >= MinimumNormalCosine,
          "scene VR stores the flipped normal of a two-sided surface seen from behind");
}

void CheckComposition(ViewRectFrame frame, const ViewRectImages& images,
                      const render::RenderView (&views)[ViewRectViewCount],
                      const Vec3d& holdoutEmissive, DecalCheck check) noexcept {
    // TAA가 경계를 흐리는 폭(출력 화소)이다.
    constexpr int32 Margin = 4;
    const bool temporal = ViewRectIsTemporal(frame);
    const IntVec2 size = temporal ? TemporalOutputSize : RenderSize;
    const Vec3d light = holdoutEmissive * AfterMotionBlurOpacity;
    double coveredError = 0.0;
    double plainError = 0.0;
    uint32 coveredPixels = 0;
    uint32 plainPixels = 0;
    for (uint32 view = 0; view < ViewRectViewCount; ++view) {
        const ViewRectColor color(images.views[view].color, view, temporal);
        const PixelRect holdout =
            PixelsOf(views[view], BoundsOf(ViewRectObject::HoldoutPanel), size, Margin);
        const PixelRect cover =
            PixelsOf(views[view], BoundsOf(ViewRectObject::AfterMotionBlurPanel), size, 0);
        for (int32 y = holdout.low.y; y < holdout.high.y; ++y) {
            for (int32 x = holdout.low.x; x < holdout.high.x; ++x) {
                const bool insideRows = y >= cover.low.y + Margin && y < cover.high.y - Margin;
                const bool covered = insideRows && x >= cover.low.x + Margin;
                const bool plain = x < cover.low.x - Margin;
                if (!covered && !plain) {
                    continue;
                }

                // holdout 알파는 앞의 반투명이 덮은 만큼 준다(46.7절). 합성 pass는 그 알파를 그대로
                // 통과시킨다(46.8절) — 다시 곱하면 0.25가 된다.
                const double expected[4] = {covered ? light.x : 0.0, covered ? light.y : 0.0,
                                            covered ? light.z : 0.0,
                                            covered ? 1.0 - AfterMotionBlurOpacity : 1.0};
                double& error = covered ? coveredError : plainError;
                for (uint32 channel = 0; channel < 4; ++channel) {
                    error =
                        math::Max(error, math::Abs(color.At(x, y, channel) - expected[channel]));
                }

                ++(covered ? coveredPixels : plainPixels);
            }
        }
    }

    printf("    scene VR after motion blur: %u covered pixels error %.4f, %u plain pixels error "
           "%.4f\n",
           coveredPixels, coveredError, plainPixels, plainError);
    check(coveredPixels > 0 && coveredError <= ComposedTolerance,
          "scene VR composes after motion blur translucency at its own pixels and keeps the "
          "holdout alpha");
    check(plainPixels > 0 && plainError <= ComposedTolerance,
          "scene VR holdout pixels beside the translucency stay black with alpha one");
}

} // namespace

render::ViewDesc MakeViewRectView(uint32 view, ViewRectFrame frame) noexcept {
    render::ViewDesc desc;
    desc.id = render::ViewId{SlotHandle{view, 1}};
    desc.renderPath = view < 2 ? render::RenderPath::Deferred : render::RenderPath::ForwardPlus;
    desc.nearPlane = NearPlane;
    desc.renderSize = RenderSize;
    desc.bufferSize = BufferSizeOf(view);
    desc.viewRectMin = RectMinOf(view);
    desc.frameIndex = static_cast<uint32>(frame);
    desc.deltaTime = static_cast<float>(DeltaSeconds);
    desc.realDeltaTime = static_cast<float>(DeltaSeconds);
    desc.realtimeUpdate = true;
    desc.motionBlur = false;
    desc.cut = frame != ViewRectFrame::TemporalContinue;
    desc.post.antiAliasing = render::AntiAliasingMethod::None;
    desc.post.ambientOcclusionIntensity = 0.0f;
    desc.post.screenSpaceReflectionIntensity = 0.0f;
    desc.post.exposureMethod = render::AutoExposureMethod::Manual;
    desc.post.applyPhysicalCameraExposure = false;
    desc.post.propagateAlpha = true;
    if (frame == ViewRectFrame::Orthographic) {
        desc.projection = render::ViewProjection::Orthographic;
        desc.orthoWidth = OrthoWidth;
    }

    if (ViewRectIsTemporal(frame)) {
        desc.post.antiAliasing = render::AntiAliasingMethod::TemporalAA;
        desc.post.temporalUpsampling = true;
        desc.outputSize = TemporalOutputSize;
        desc.outputRectMin = view % 2 == 0 ? IntVec2(0, 0) : TemporalOutputMin;
    }

    return desc;
}

Mat4d ViewRectTransform(ViewRectObject object) noexcept {
    const ViewRectBounds bounds = BoundsOf(object);
    const Vec3d size = (bounds.high - bounds.low) * (1.0 / MeshSide);
    const Vec3d center = (bounds.low + bounds.high) * 0.5;
    if (!ViewRectUsesPlane(object)) {
        return Mat4d::Scale(size) * Mat4d::Translation(center);
    }

    // plane 메시의 앞면(+Z)은 pitch 90에서 카메라(-X), −90에서 그 반대를 본다.
    const double pitch = object == ViewRectObject::BackPanel ? -90.0 : 90.0;
    return Mat4d::Scale(Vec3d(size.z, size.y, 1.0)) *
           MakeRotation(Rotator<double>(pitch, 0.0, 0.0).ToQuaternion()) *
           Mat4d::Translation(center);
}

uint32 ViewRectInstanceFlags(ViewRectObject object) noexcept {
    const bool casts = object == ViewRectObject::Box;
    const bool holdout = object == ViewRectObject::HoldoutPanel;
    return render::RenderInstanceVisible | (casts ? render::RenderInstanceCastShadow : 0u) |
           (holdout ? render::RenderInstanceAlphaHoldout : 0u);
}

render::RenderLightDesc ViewRectLight(uint32 light) noexcept {
    render::RenderLightDesc desc;
    if (light == 0) {
        desc.kind = render::RenderLightKind::Directional;
        desc.direction = Vec3d(-1.0, -0.3, 0.5).TryNormalize().Value();
        desc.tangent = Cross(desc.direction, Vec3d(0.0, 0.0, 1.0)).TryNormalize().Value();
        desc.color = Vec3d(4.0, 3.0, 2.0);
        desc.castShadows = true;
        desc.dynamicShadowDistance = 2000.0;
        return desc;
    }

    desc.kind = render::RenderLightKind::Point;
    desc.position = Vec3d(200.0, 60.0, 40.0);
    desc.attenuationRadius = 700.0;
    desc.color = Vec3d(40000.0, 60000.0, 90000.0);
    return desc;
}

void CheckViewRectScene(ViewRectFrame frame, const ViewRectImages& images,
                        const render::RenderView (&views)[ViewRectViewCount],
                        const Vec3d& holdoutEmissive, DecalCheck check) noexcept {
    CheckRects(frame, images, check);
    CheckComposition(frame, images, views, holdoutEmissive, check);
    // TAA는 투영을 화소 안에서 흔든다. 판의 깊이와 법선은 흔들지 않은 프레임에서 본다.
    if (!ViewRectIsTemporal(frame)) {
        CheckPanels(frame, images, views, check);
    }
}

} // namespace sandbox
