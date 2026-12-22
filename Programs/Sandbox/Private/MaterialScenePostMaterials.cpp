#include "MaterialScenePostMaterials.h"

#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector2.h>
#include <Renderer/PostExposure.h>
#include <stdio.h>
#include <string.h>

namespace sandbox {

namespace {

using namespace rocks;
using Location = material::BlendableLocation;
using Source = PostMaterialSceneSource;

constexpr double WallDistance = 300.0;
constexpr double BoxDistance = 200.0;
constexpr double BoxStep = 40.0;
// 원본의 상수다: M_PostOffset, M_PostUserRead, 섞는 머티리얼의 색과 opacity, M_PostPixel의 깊이
// 나눗수, M_PostVelocity의 노출 배율.
constexpr double Offset = 0.25;
// view만의 값으로 준 M_PostOffset의 값이다.
constexpr double ViewOffset = 0.5;
constexpr Vec4d ViewOffsetValues[] = {Vec4d(ViewOffset, 0.0, 0.0, 0.0)};
constexpr double UserOffset = 0.1;
constexpr double BlendColor[3] = {0.2, 0.4, 0.6};
constexpr double BlendOpacity = 0.25;
constexpr double PixelDepthScale = 500.0;
constexpr double ExposureShow = 0.25;
constexpr double Tolerance = 2.0 / 255.0;
// velocity는 half 둘이고 부호화 간격이 넓어 조금 더 준다.
constexpr double VelocityTolerance = 3.0 / 255.0;
// 거울 바닥의 녹색 하한과, 다른 채널이 녹색의 이 비율보다 작다는 한계다.
constexpr double ReflectedGreen = 0.05;
constexpr double ReflectedOther = 0.25;

enum Variant : uint32 {
    OffsetBeforeDof,
    ScaleBeforeDof,
    OffsetAfterDof,
    ScaleBeforeBloom,
    OffsetReplace,
    ShowReplaceLate,
    ScaleAfterTonemapping,
    Show,
    BlendTranslucentUse,
    BlendAdditiveUse,
    BlendModulateUse,
    BlendAlphaCompositeUse,
    BlendAlphaHoldoutUse,
    ScaleStencil,
    PixelReplace,
    VelocityReplace,
    TranslucencyUse,
    ScaleToUser,
    UserReadUse,
    GreenSsr,
    OffsetBeforeBloom,
    VariantCount
};

constexpr PostMaterialSceneVariant Variants[] = {
    {Source::Offset, Location::SceneColorBeforeDepthOfField, 0},
    {Source::Scale, Location::SceneColorBeforeDepthOfField, 1},
    {Source::Offset, Location::SceneColorAfterDepthOfField, 0},
    {Source::Scale, Location::SceneColorBeforeBloom, 0},
    {Source::Offset, Location::ReplacingTonemapper, -1},
    {Source::Show, Location::ReplacingTonemapper, 5},
    {Source::Scale, Location::SceneColorAfterTonemapping, 0},
    {Source::Show, Location::ReplacingTonemapper, 0},
    {Source::BlendTranslucent, Location::SceneColorBeforeBloom, 0},
    {Source::BlendAdditive, Location::SceneColorBeforeBloom, 0},
    {Source::BlendModulate, Location::SceneColorBeforeBloom, 0},
    {Source::BlendAlphaComposite, Location::SceneColorBeforeBloom, 0},
    {Source::BlendAlphaHoldout, Location::SceneColorBeforeBloom, 0},
    {Source::Scale, Location::SceneColorBeforeBloom, 0, true},
    {Source::Pixel, Location::ReplacingTonemapper, 0},
    {Source::Velocity, Location::ReplacingTonemapper, 0},
    {Source::Translucency, Location::TranslucencyAfterDepthOfField, 0},
    {Source::Scale, Location::SceneColorBeforeBloom, 0, false, true},
    {Source::UserRead, Location::SceneColorBeforeBloom, 1},
    {Source::Green, Location::ScreenSpaceReflectionInput, 0},
    {Source::Offset, Location::SceneColorBeforeBloom, 0}};
static_assert(sizeof(Variants) / sizeof(Variants[0]) == VariantCount,
              "Variants has one row per scene PM variant");

constexpr uint32 OrderList[] = {ShowReplaceLate,  ScaleAfterTonemapping, ScaleBeforeDof,
                                ScaleBeforeBloom, OffsetReplace,         OffsetAfterDof,
                                OffsetBeforeDof};
constexpr uint32 BlendTranslucentList[] = {Show, BlendTranslucentUse};
constexpr uint32 BlendAdditiveList[] = {Show, BlendAdditiveUse};
constexpr uint32 BlendModulateList[] = {Show, BlendModulateUse};
constexpr uint32 BlendAlphaCompositeList[] = {Show, BlendAlphaCompositeUse};
constexpr uint32 BlendAlphaHoldoutList[] = {Show, BlendAlphaHoldoutUse};
constexpr uint32 StencilList[] = {Show, ScaleStencil};
constexpr uint32 PixelList[] = {PixelReplace};
constexpr uint32 VelocityList[] = {VelocityReplace};
constexpr uint32 TranslucencyList[] = {Show, TranslucencyUse};
constexpr uint32 UserTextureList[] = {Show, UserReadUse, ScaleToUser};
constexpr uint32 UserTextureMissingList[] = {Show, UserReadUse};
constexpr uint32 SsrInputList[] = {Show, GreenSsr};
constexpr uint32 PreExposedList[] = {Show, OffsetBeforeBloom};
constexpr uint32 ParameterValuesList[] = {Show, OffsetBeforeBloom, OffsetAfterDof};
constexpr uint32 DisabledList[] = {ScaleBeforeBloom, ScaleAfterTonemapping};

constexpr const char* ViewNames[] = {"order",
                                     "translucent blend",
                                     "additive blend",
                                     "modulate blend",
                                     "alpha composite blend",
                                     "alpha holdout blend",
                                     "stencil test",
                                     "pixel values",
                                     "velocity and exposure",
                                     "translucency after DOF",
                                     "user scene texture",
                                     "missing user scene texture",
                                     "SSR input",
                                     "pre-exposure",
                                     "view parameter values",
                                     "no materials",
                                     "materials disabled"};
static_assert(sizeof(ViewNames) / sizeof(ViewNames[0]) == PostMaterialSceneViewCount,
              "ViewNames has one name per scene PM view");

// 거리 distance의 평면 위 점 (y, z)가 보이는 픽셀이다(가로 화각 90도, 정사각 픽셀).
IntVec2 PixelOf(double distance, double y, double z) noexcept {
    const double half = PostMaterialSceneSize.x * 0.5;
    return IntVec2(
        static_cast<int32>(math::Floor(half + y / distance * half)),
        static_cast<int32>(math::Floor(PostMaterialSceneSize.y * 0.5 - z / distance * half)));
}

IntVec2 FrontPixelOf(PostMaterialSceneObject object) noexcept {
    const Vec3d front = PostMaterialSceneBoxOf(object, PostMaterialSceneFrames - 1).front;
    return PixelOf(front.x, front.y, front.z);
}

struct ViewCheck {
    Span<const Array<uint8>> images;
    const char* path;
    uint32 samples;
    PostMaterialSceneCheck check;

    Vec3d At(PostMaterialSceneView view, IntVec2 pixel) const noexcept {
        const uint8* bytes = images[static_cast<usize>(view)].Data() +
                             (static_cast<usize>(pixel.y) * PostMaterialSceneSize.x + pixel.x) * 4;
        return Vec3d(bytes[0], bytes[1], bytes[2]) * (1.0 / 255.0);
    }

    void Report(PostMaterialSceneView view, const char* what, bool ok) const noexcept {
        char text[192];
        snprintf(text, sizeof(text), "scene PM %s (%u samples) %s: %s", path, samples,
                 ViewNames[static_cast<usize>(view)], what);
        check(ok, text);
    }

    void Expect(PostMaterialSceneView view, const char* what, IntVec2 pixel, const Vec3d& expected,
                double tolerance = Tolerance) const noexcept {
        const Vec3d got = At(view, pixel);
        const Vec3d wanted(math::Clamp(expected.x, 0.0, 1.0), math::Clamp(expected.y, 0.0, 1.0),
                           math::Clamp(expected.z, 0.0, 1.0));
        const bool ok = math::Abs(got.x - wanted.x) <= tolerance &&
                        math::Abs(got.y - wanted.y) <= tolerance &&
                        math::Abs(got.z - wanted.z) <= tolerance;
        if (!ok) {
            printf("    scene PM %s (%u samples) %s %s at (%d, %d): (%.4f %.4f %.4f), expected "
                   "(%.4f %.4f %.4f)\n",
                   path, samples, ViewNames[static_cast<usize>(view)], what, pixel.x, pixel.y,
                   got.x, got.y, got.z, wanted.x, wanted.y, wanted.z);
        }

        Report(view, what, ok);
    }
};

constexpr Vec3d Splat(double value) noexcept {
    return Vec3d(value, value, value);
}

Vec3d Modulated(const Vec3d& a, const Vec3d& b) noexcept {
    return Vec3d(a.x * b.x, a.y * b.y, a.z * b.z);
}

} // namespace

render::ViewDesc MakePostMaterialSceneView(PostMaterialSceneView kind,
                                           render::RenderPath path) noexcept {
    render::ViewDesc view;
    view.id = render::ViewId{SlotHandle{static_cast<uint32>(kind), 1}};
    view.renderSize = PostMaterialSceneSize;
    view.bufferSize = PostMaterialSceneSize;
    view.renderPath = path;
    view.realtimeUpdate = true;
    view.motionBlur = false;
    view.post.antiAliasing = render::AntiAliasingMethod::None;
    view.post.ambientOcclusionIntensity = 0.0f;
    view.post.exposureMethod = render::AutoExposureMethod::Manual;
    view.post.applyPhysicalCameraExposure = false;
    view.post.quantizationDither = false;
    view.post.vignetteIntensity = 0.0f;
    view.post.bloomIntensity = 0.0f;
    view.customDepthSettings.mode = 3;
    if (kind != PostMaterialSceneView::SsrInput) {
        view.post.screenSpaceReflectionIntensity = 0.0f;
    }

    if (kind == PostMaterialSceneView::Velocity) {
        view.post.exposureBias = 3.0f;
    }

    if (kind == PostMaterialSceneView::PreExposed) {
        view.preExposure = 4.0f;
    }

    view.postMaterialSettings.enabled = kind != PostMaterialSceneView::Disabled;
    return view;
}

Span<const PostMaterialSceneVariant> PostMaterialSceneVariants() noexcept {
    return Variants;
}

Span<const uint32> PostMaterialSceneList(PostMaterialSceneView kind) noexcept {
    switch (kind) {
    case PostMaterialSceneView::Order:
        return OrderList;
    case PostMaterialSceneView::BlendTranslucent:
        return BlendTranslucentList;
    case PostMaterialSceneView::BlendAdditive:
        return BlendAdditiveList;
    case PostMaterialSceneView::BlendModulate:
        return BlendModulateList;
    case PostMaterialSceneView::BlendAlphaComposite:
        return BlendAlphaCompositeList;
    case PostMaterialSceneView::BlendAlphaHoldout:
        return BlendAlphaHoldoutList;
    case PostMaterialSceneView::Stencil:
        return StencilList;
    case PostMaterialSceneView::Pixel:
        return PixelList;
    case PostMaterialSceneView::Velocity:
        return VelocityList;
    case PostMaterialSceneView::Translucency:
        return TranslucencyList;
    case PostMaterialSceneView::UserTexture:
        return UserTextureList;
    case PostMaterialSceneView::UserTextureMissing:
        return UserTextureMissingList;
    case PostMaterialSceneView::SsrInput:
        return SsrInputList;
    case PostMaterialSceneView::PreExposed:
        return PreExposedList;
    case PostMaterialSceneView::ParameterValues:
        return ParameterValuesList;
    case PostMaterialSceneView::Disabled:
        return DisabledList;
    default:
        return {};
    }
}

Span<const Vec4d> PostMaterialSceneValues(PostMaterialSceneView kind, uint32 variant) noexcept {
    return kind == PostMaterialSceneView::ParameterValues && variant == OffsetAfterDof
               ? Span<const Vec4d>(ViewOffsetValues)
               : Span<const Vec4d>();
}

uint32 PostMaterialSceneDrawCount() noexcept {
    uint32 count = 0;
    for (uint32 index = 0; index < PostMaterialSceneViewCount; ++index) {
        const auto kind = static_cast<PostMaterialSceneView>(index);
        if (kind == PostMaterialSceneView::Disabled) {
            continue;
        }

        for (const uint32 variant : PostMaterialSceneList(kind)) {
            // tone mapper를 바꾸는 것은 priority가 가장 작은 하나만 돈다.
            count += variant != ShowReplaceLate && !Variants[variant].writesUserTexture ? 1u : 0u;
        }
    }

    return count;
}

PostMaterialSceneBox PostMaterialSceneBoxOf(PostMaterialSceneObject object, uint32 step) noexcept {
    switch (object) {
    case PostMaterialSceneObject::Wall:
        return {Vec3d(WallDistance, 0.0, 0.0), Vec3d(5.0, 400.0, 250.0)};
    case PostMaterialSceneObject::StencilBox:
        return {Vec3d(BoxDistance, -100.0, 0.0), Vec3d(10.0, 30.0, 30.0)};
    case PostMaterialSceneObject::MovingBox:
        return {Vec3d(BoxDistance, BoxStep * (static_cast<double>(step) - 1.0), 60.0),
                Vec3d(10.0, 25.0, 25.0)};
    case PostMaterialSceneObject::Glass:
        return {Vec3d(BoxDistance, 100.0, 0.0), Vec3d(5.0, 30.0, 30.0)};
    case PostMaterialSceneObject::Mirror:
        return {Vec3d(150.0, 0.0, -75.0), Vec3d(70.0, 300.0, 5.0)};
    default:
        return {};
    }
}

void CheckPostMaterialScene(Span<const Array<uint8>> images, render::RenderPath path,
                            uint32 samples, const Vec3d& wall, const Vec3d& glass,
                            double glassOpacity, bool reflections,
                            PostMaterialSceneCheck check) noexcept {
    using View = PostMaterialSceneView;
    const usize bytes = static_cast<usize>(PostMaterialSceneSize.x) *
                        static_cast<usize>(PostMaterialSceneSize.y) * 4;
    bool ready = images.Size() == PostMaterialSceneViewCount;
    for (const Array<uint8>& image : images) {
        ready &= image.Size() == bytes;
    }

    check(ready, "scene PM views read back");
    if (!ready) {
        return;
    }

    const ViewCheck run{images, path == render::RenderPath::Deferred ? "Deferred" : "Forward+",
                        samples, check};
    const IntVec2 wallPixel = PixelOf(WallDistance, 0.0, 0.0);
    const IntVec2 stencilPixel = FrontPixelOf(PostMaterialSceneObject::StencilBox);
    const IntVec2 movingPixel = FrontPixelOf(PostMaterialSceneObject::MovingBox);
    const IntVec2 glassPixel = FrontPixelOf(PostMaterialSceneObject::Glass);
    const Vec3d blend(BlendColor[0], BlendColor[1], BlendColor[2]);

    // BeforeDof(+, ×), AfterDof(+), BeforeBloom(×), tone map 대신(+), tone map 뒤(×)다.
    const Vec3d scene = ((wall + Splat(Offset)) * 0.5 + Splat(Offset)) * 0.5;
    run.Expect(View::Order, "runs the locations and priorities in order", wallPixel,
               (scene + Splat(Offset)) * 0.5);

    const double keep = 1.0 - BlendOpacity;
    run.Expect(View::BlendTranslucent, "blends over the scene color", wallPixel,
               (blend * BlendOpacity + wall * keep) * 0.5);
    run.Expect(View::BlendAdditive, "blends over the scene color", wallPixel, (blend + wall) * 0.5);
    run.Expect(View::BlendModulate, "blends over the scene color", wallPixel,
               Modulated(blend, wall) * 0.5);
    run.Expect(View::BlendAlphaComposite, "blends over the scene color", wallPixel,
               (blend + wall * keep) * 0.5);
    run.Expect(View::BlendAlphaHoldout, "blends over the scene color", wallPixel,
               wall * (keep * 0.5));

    run.Expect(View::Stencil, "draws where the custom stencil matches", stencilPixel, wall * 0.25);
    run.Expect(View::Stencil, "keeps the scene color elsewhere", wallPixel, wall * 0.5);

    const auto pixelValue = [](IntVec2 pixel, double distance) noexcept {
        return Vec3d((pixel.x + 0.5) / PostMaterialSceneSize.x,
                     (pixel.y + 0.5) / PostMaterialSceneSize.y, distance / PixelDepthScale);
    };
    run.Expect(View::Pixel, "reads the viewport position and depth of the wall", wallPixel,
               pixelValue(wallPixel, WallDistance));
    run.Expect(View::Pixel, "reads the viewport position and depth of the box", stencilPixel,
               pixelValue(stencilPixel, BoxDistance));

    const render::ViewDesc exposed = MakePostMaterialSceneView(View::Velocity, path);
    const double exposure = render::FixedExposureScale(
        render::ComputeEyeAdaptationParameters(exposed.post, render::EyeAdaptationOptions{}));
    run.Report(View::Velocity, "uses an exposure the display can show",
               exposure * ExposureShow > 0.1 && exposure * ExposureShow < 0.9);
    run.Expect(View::Velocity, "reads no motion on the wall", wallPixel,
               Vec3d(0.5, 0.5, exposure * ExposureShow), VelocityTolerance);
    run.Expect(View::Velocity, "reads the motion of the moving box", movingPixel,
               Vec3d(0.5 + BoxStep / BoxDistance, 0.5, exposure * ExposureShow), VelocityTolerance);

    // 판의 색만 절반이 되고 배경 가시도는 그대로다.
    const double behind = 1.0 - glassOpacity;
    run.Expect(View::Translucency, "scales the separate translucency only", glassPixel,
               (wall * behind + glass * (glassOpacity * 0.5)) * 0.5);
    run.Expect(View::Translucency, "keeps the scene color without translucency", wallPixel,
               wall * 0.5);
    run.Expect(View::Stencil, "keeps the separate translucency", glassPixel,
               (wall * behind + glass * glassOpacity) * 0.5);

    run.Expect(View::UserTexture, "reads the texture another material wrote", wallPixel,
               (wall * 0.5 + Splat(UserOffset)) * 0.5);
    run.Expect(View::UserTextureMissing, "reads black for a name nothing wrote", wallPixel,
               Splat(UserOffset * 0.5));

    run.Expect(View::PreExposed, "undoes and applies the pre-exposure", wallPixel,
               (wall + Splat(Offset)) * 0.5);

    run.Expect(View::ParameterValues, "draws one material with its own and with view values",
               wallPixel, (wall + Splat(ViewOffset + Offset)) * 0.5);

    run.Expect(View::SsrInput, "keeps the displayed scene color", wallPixel, wall * 0.5);
    if (reflections) {
        // 거울 바닥 가운데에서 반사 광선은 벽의 보이는 곳에 닿는다.
        const Vec3d mirror = run.At(View::SsrInput, PixelOf(200.0, 0.0, -70.0));
        const bool green = mirror.y > ReflectedGreen && mirror.x < mirror.y * ReflectedOther &&
                           mirror.z < mirror.y * ReflectedOther;
        if (!green) {
            printf("    scene PM %s mirror: (%.4f %.4f %.4f)\n", run.path, mirror.x, mirror.y,
                   mirror.z);
        }

        run.Report(View::SsrInput, "reflects the color the material wrote", green);
    }

    run.Report(View::Disabled, "matches the view without materials",
               memcmp(images[static_cast<usize>(View::Disabled)].Data(),
                      images[static_cast<usize>(View::None)].Data(), bytes) == 0);
}

} // namespace sandbox
