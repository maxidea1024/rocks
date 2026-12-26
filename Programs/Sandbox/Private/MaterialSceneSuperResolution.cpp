#include "MaterialSceneSuperResolution.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Rotator.h>
#include <Core/Math/Vector3.h>
#include <Core/Math/Vector4.h>
#include <Platform/PlatformMath.h>
#include <stdio.h>

using namespace rocks;

namespace sandbox {

namespace {

constexpr double MeshSide = 100.0;
// 두 물체의 앞면 거리와 거기서의 출력 화소 하나(cm — 수평 화각 90°)다.
constexpr double FrontDistance = 300.0;
constexpr double PixelCm = 2.0 * FrontDistance / SuperResolutionSceneSize.x;
constexpr double BarRollDegrees = 12.0;
constexpr double BoxHalf = 40.0;
constexpr double BoxStartY = -200.0;
constexpr double BoxStepPixels = 3.0;
constexpr double BoxCenterZ = -60.0;
// 상자가 떠난 뒤 이만큼 지난 자리는 배경 그대로다.
constexpr uint32 SettleFrames = 8;
constexpr double EdgePixels = 2.0;
// 반투명 판이다. 막대를 가로질러 가린다.
constexpr double PlateDistance = 280.0;
constexpr double PlateHalf = 40.0;
constexpr double PlateCenterY = 100.0;
constexpr double PlateCenterZ = 70.0;
constexpr double PlateTolerance = 3.0;
constexpr int32 BackgroundTolerance = 4;
constexpr double MinPsnr = 26.0;

double PixelColumn(double y) noexcept {
    return SuperResolutionSceneSize.x * 0.5 + y / PixelCm;
}

double PixelRow(double z) noexcept {
    return SuperResolutionSceneSize.y * 0.5 - z / PixelCm;
}

double BoxCenterY(uint32 step) noexcept {
    return BoxStartY + BoxStepPixels * PixelCm * step;
}

Mat4d Placed(const Vec3d& halfExtent, double roll, const Vec3d& center) noexcept {
    return Mat4d::Scale(halfExtent * (2.0 / MeshSide)) *
           Rotator<double>(0.0, 0.0, roll).ToQuaternion().ToMatrix() * Mat4d::Translation(center);
}

double SceneViewPsnr(const Array<uint8>& image, const Array<uint8>& reference) noexcept {
    double sum = 0.0;
    uint32 count = 0;
    for (usize index = 0; index < image.Size(); ++index) {
        if (index % 4 == 3) {
            continue;
        }

        sum += math::Square((static_cast<double>(image[index]) - reference[index]) / 255.0);
        ++count;
    }

    const double error = sum / count;
    return error > 0.0
               ? -10.0 * platform::PlatformMath::Log2(error) / platform::PlatformMath::Log2(10.0)
               : 99.0;
}

// 상자가 떠난 자리가 검은 배경인가다.
bool TrailIsClear(const Array<uint8>& image) noexcept {
    const uint32 settled = SuperResolutionSceneFrames - 1 - SettleFrames;
    const int32 left = static_cast<int32>(PixelColumn(BoxStartY - BoxHalf) + EdgePixels);
    const int32 right = static_cast<int32>(PixelColumn(BoxCenterY(settled) - BoxHalf) - EdgePixels);
    const int32 top = static_cast<int32>(PixelRow(BoxCenterZ + BoxHalf) + EdgePixels);
    const int32 bottom = static_cast<int32>(PixelRow(BoxCenterZ - BoxHalf) - EdgePixels);
    for (int32 y = top; y < bottom; ++y) {
        for (int32 x = left; x < right; ++x) {
            const usize texel = (static_cast<usize>(y) * SuperResolutionSceneSize.x + x) * 4;
            for (uint32 channel = 0; channel < 3; ++channel) {
                if (image[texel + channel] > BackgroundTolerance) {
                    return false;
                }
            }
        }
    }

    return right > left;
}

// 판 안쪽의 평균 색이 기준과 같은가다. 두 번 합성하거나 빠뜨리면 다르다.
bool PlateMatches(const Array<uint8>& image, const Array<uint8>& reference, double side) noexcept {
    constexpr double Scale = FrontDistance / PlateDistance;
    const double inside = PlateHalf - EdgePixels * PixelCm;
    const int32 left = static_cast<int32>(PixelColumn((side * PlateCenterY - inside) * Scale));
    const int32 right = static_cast<int32>(PixelColumn((side * PlateCenterY + inside) * Scale));
    const int32 top = static_cast<int32>(PixelRow((PlateCenterZ + inside) * Scale));
    const int32 bottom = static_cast<int32>(PixelRow((PlateCenterZ - inside) * Scale));
    double difference[3] = {};
    for (int32 y = top; y < bottom; ++y) {
        for (int32 x = left; x < right; ++x) {
            const usize texel = (static_cast<usize>(y) * SuperResolutionSceneSize.x + x) * 4;
            for (uint32 channel = 0; channel < 3; ++channel) {
                difference[channel] +=
                    static_cast<double>(image[texel + channel]) - reference[texel + channel];
            }
        }
    }

    const double count = static_cast<double>(right - left) * (bottom - top);
    bool matches = right > left && bottom > top;
    for (const double sum : difference) {
        matches = matches && math::Abs(sum) <= PlateTolerance * count;
    }

    return matches;
}

// 마지막 줄 칸의 이름(노랑)이 있고, 빈 칸은 가시화하지 않은 view와 같은가다.
void CheckOverview(const Array<uint8>& overview, const Array<uint8>& plain,
                   SuperResolutionSceneCheck check) noexcept {
    constexpr int32 TilesPerSide = 4;
    constexpr uint8 LabelBright = 230;
    constexpr uint8 LabelDark = 40;
    const int32 tileWidth = SuperResolutionSceneSize.x / TilesPerSide;
    const int32 tileHeight = SuperResolutionSceneSize.y / TilesPerSide;
    uint32 labels = 0;
    for (int32 y = tileHeight * (TilesPerSide - 1); y < SuperResolutionSceneSize.y; ++y) {
        for (int32 x = 0; x < tileWidth * 2; ++x) {
            const usize texel = (static_cast<usize>(y) * SuperResolutionSceneSize.x + x) * 4;
            labels += overview[texel] >= LabelBright && overview[texel + 1] >= LabelBright &&
                              overview[texel + 2] <= LabelDark
                          ? 1u
                          : 0u;
        }
    }

    check(labels > 0, "scene TS the overview names its tiles");
    // (2, 1) 칸은 비어 있고, 첫 줄 이름은 여기까지 내려오지 않는다. 왼쪽 칸에서 넘어온 이름이
    // 지나가는 아래쪽 줄은 뺀다.
    bool kept = true;
    constexpr int32 LabelRows = 19;
    for (int32 y = tileHeight; y < tileHeight * 2 - LabelRows; ++y) {
        for (int32 x = tileWidth * 2; x < tileWidth * 3; ++x) {
            const usize texel = (static_cast<usize>(y) * SuperResolutionSceneSize.x + x) * 4;
            for (uint32 channel = 0; channel < 3; ++channel) {
                // 가시화 pass를 한 번 더 지나므로 8비트의 반올림이 하나 다를 수 있다.
                kept = kept && math::Abs(static_cast<int32>(overview[texel + channel]) -
                                         static_cast<int32>(plain[texel + channel])) <= 1;
            }
        }
    }

    check(kept, "scene TS empty overview tiles show the scene");
}

} // namespace

render::ViewDesc MakeSuperResolutionSceneView(SuperResolutionSceneView kind) noexcept {
    render::ViewDesc view;
    view.id = render::ViewId{SlotHandle{static_cast<uint32>(kind), 1}};
    const bool reference = kind == SuperResolutionSceneView::Reference;
    view.outputSize = SuperResolutionSceneSize;
    view.renderSize = reference
                          ? SuperResolutionSceneSize * 2
                          : IntVec2(SuperResolutionSceneSize.x / 2, SuperResolutionSceneSize.y / 2);
    view.bufferSize = view.renderSize;
    view.renderPath = kind == SuperResolutionSceneView::ForwardPlus
                          ? render::RenderPath::ForwardPlus
                          : render::RenderPath::Deferred;
    view.realtimeUpdate = true;
    view.motionBlur = false;
    view.post.antiAliasing = reference ? render::AntiAliasingMethod::None
                             : kind == SuperResolutionSceneView::BuiltIn
                                 ? render::AntiAliasingMethod::TemporalAA
                                 : render::AntiAliasingMethod::TemporalSuperResolution;
    view.visualizeSuperResolution = kind == SuperResolutionSceneView::Overview;
    if (kind == SuperResolutionSceneView::Kept || kind == SuperResolutionSceneView::Overview) {
        // 32프레임 안에 남긴 프레임을 한 바퀴 넘게 돈다.
        view.post.superResolution.reprojectionField = true;
        view.post.superResolution.resurrection = true;
        view.post.superResolution.thinGeometry = true;
        view.post.superResolution.resurrectionPersistentFrameInterval = 7;
    }

    // 꼭 절반으로 줄일 때 bilinear는 화소 넷의 평균이다.
    view.post.upscaleMethod = render::UpscaleMethod::Bilinear;
    view.post.ambientOcclusionIntensity = 0.0f;
    view.post.screenSpaceReflectionIntensity = 0.0f;
    view.post.exposureMethod = render::AutoExposureMethod::Manual;
    view.post.applyPhysicalCameraExposure = false;
    view.post.quantizationDither = false;
    view.post.vignetteIntensity = 0.0f;
    view.post.bloomIntensity = 0.0f;
    return view;
}

Mat4d SuperResolutionSceneBar() noexcept {
    constexpr Vec3d Half(0.5, 150.0, 8.0);
    return Placed(Half, BarRollDegrees, Vec3d(FrontDistance + Half.x, 0.0, 70.0));
}

Mat4d SuperResolutionSceneBox(uint32 step) noexcept {
    constexpr Vec3d Half(0.5, BoxHalf, BoxHalf);
    return Placed(Half, 0.0, Vec3d(FrontDistance + Half.x, BoxCenterY(step), BoxCenterZ));
}

Mat4d SuperResolutionScenePlate(bool modulate) noexcept {
    constexpr Vec3d Half(0.5, PlateHalf, PlateHalf);
    return Placed(
        Half, 0.0,
        Vec3d(PlateDistance + Half.x, modulate ? -PlateCenterY : PlateCenterY, PlateCenterZ));
}

void CheckSuperResolutionScene(const Array<uint8> (&images)[SuperResolutionSceneViewCount],
                               SuperResolutionSceneCheck check) noexcept {
    const usize bytes = static_cast<usize>(SuperResolutionSceneSize.x) *
                        static_cast<usize>(SuperResolutionSceneSize.y) * 4;
    bool ready = true;
    for (const Array<uint8>& image : images) {
        ready = ready && image.Size() == bytes;
    }

    check(ready, "scene TS views read back");
    if (!ready) {
        return;
    }

    const Array<uint8>& reference =
        images[static_cast<uint32>(SuperResolutionSceneView::Reference)];
    const Array<uint8>& builtIn = images[static_cast<uint32>(SuperResolutionSceneView::BuiltIn)];
    const double builtInPsnr = SceneViewPsnr(builtIn, reference);
    for (const SuperResolutionSceneView kind :
         {SuperResolutionSceneView::Deferred, SuperResolutionSceneView::ForwardPlus,
          SuperResolutionSceneView::Kept}) {
        const Array<uint8>& image = images[static_cast<uint32>(kind)];
        const double psnr = SceneViewPsnr(image, reference);
        printf("    scene TS %s: %.2f dB (built-in %.2f dB)\n",
               kind == SuperResolutionSceneView::Deferred      ? "Deferred"
               : kind == SuperResolutionSceneView::ForwardPlus ? "Forward+"
                                                               : "with every option",
               psnr, builtInPsnr);
        check(psnr >= MinPsnr, "scene TS super resolution stays close to the reference");
        check(TrailIsClear(image), "scene TS the moving box leaves no trail");
        check(PlateMatches(image, reference, 1.0),
              "scene TS translucency after DOF is composed once by super resolution");
        // 판 뒤의 가는 막대는 AA를 톤매핑 앞에서 하느냐에 따라 밝기가 다르다. 그래서 같은 비율의
        // 내장 TAA와 견준다.
        check(PlateMatches(image, builtIn, -1.0),
              "scene TS modulate translucency after DOF tints the scene");
        bool different = false;
        for (usize index = 0; index < bytes; ++index) {
            different = different || image[index] != builtIn[index];
        }

        check(different, "scene TS super resolution replaces the built-in TAA");
    }

    CheckOverview(images[static_cast<uint32>(SuperResolutionSceneView::Overview)],
                  images[static_cast<uint32>(SuperResolutionSceneView::Kept)], check);
}

} // namespace sandbox
