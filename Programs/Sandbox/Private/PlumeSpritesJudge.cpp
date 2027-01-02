#include "PlumeSpritesJudge.h"

#include "PlumeSpritesScene.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Rotator.h>
#include <Core/Text/StringView.h>

namespace sandbox {

using namespace rocks;

namespace {

inline constexpr LogCategory LogPlumeSpritesJudge{"Sandbox.PlumeSpritesCheck"};

// 입자 픽셀: 배경색과의 채널 차 합(0–765)이 이 값보다 크다.
constexpr int32 JudgeParticleDistance = 48;
// 배경 띠(화면 너비·높이 비율)와 그 안 픽셀이 평균에서 벗어나도 되는 채널 차다.
constexpr double JudgeBackgroundLeft = 0.3;
constexpr double JudgeBackgroundRight = 0.7;
constexpr double JudgeBackgroundTop = 0.04;
constexpr double JudgeBackgroundBottom = 0.12;
constexpr int32 JudgeBackgroundTolerance = 16;
// 효과 자리에 있어야 하는 입자 픽셀 수다.
constexpr int64 JudgeMinParticlePixels = 40;
// 빈자리에 있어도 되는 입자 픽셀 비율이다(sprite 가장자리 번짐).
constexpr double JudgeGapParticleRatio = 0.005;
// 붉은 정도(r − b 평균, 8 bit) 비교의 여유다.
constexpr double JudgeColorMargin = 24.0;
// 정지 화면의 Basic 입자(주황)는 배경보다 이만큼 붉다.
constexpr double JudgeOrangeRedness = 48.0;
// 카메라 이동: 무게중심이 화면 너비의 이 비율보다 많이 왼쪽으로 옮겨 간다.
constexpr double JudgeMoveShiftRatio = 0.05;
// 많은 입자: 자리 사각형 안 입자 픽셀 비율 범위와 초록 정도(g − (r + b) / 2) 여유다.
constexpr double JudgeManyRatioMin = 0.2;
constexpr double JudgeManyRatioMax = 0.9;
constexpr double JudgeManyGreenness = 16.0;

// 화면 사각형이다(픽셀, [x0, x1) × [y0, y1)).
struct JudgeRect {
    int32 x0 = 0;
    int32 y0 = 0;
    int32 x1 = 0;
    int32 y1 = 0;

    bool IsEmpty() const noexcept {
        return x1 <= x0 || y1 <= y0;
    }

    int64 Area() const noexcept {
        return IsEmpty() ? 0 : static_cast<int64>(x1 - x0) * static_cast<int64>(y1 - y0);
    }
};

// 사각형 안 입자 픽셀의 모음이다.
struct JudgeStats {
    int64 particles = 0;
    int64 area = 0;
    double sumX = 0.0;
    double redness = 0.0;
    double greenness = 0.0;

    double MeanRedness() const noexcept {
        return particles != 0 ? redness / static_cast<double>(particles) : 0.0;
    }

    double MeanGreenness() const noexcept {
        return particles != 0 ? greenness / static_cast<double>(particles) : 0.0;
    }

    double Ratio() const noexcept {
        return area != 0 ? static_cast<double>(particles) / static_cast<double>(area) : 0.0;
    }
};

struct JudgeColor {
    double r = 0.0;
    double g = 0.0;
    double b = 0.0;
};

int32 JudgeAbsolute(int32 value) noexcept {
    return value < 0 ? -value : value;
}

int32 JudgeClampPixel(double value, int32 limit) noexcept {
    if (value < 0.0) {
        return 0;
    }

    return value > static_cast<double>(limit) ? limit : static_cast<int32>(value);
}

// 세계 점을 화면 픽셀로 옮긴다(UE 투영 — 수평 시야각이 화면 너비에 맞는다). 카메라 뒤면 거짓이다.
bool JudgeProject(const PlumeSpritesShot& shot, const Vec3d& point, double& x, double& y) noexcept {
    const CameraView& camera = shot.camera;
    const Quatd rotation = camera.rotation.ToQuaternion();
    const Vec3d ray = point - camera.location;
    const double depth = Dot(ray, rotation.GetAxisX());
    if (depth <= 1.0) {
        return false;
    }

    const double halfWidth = math::Tan(math::DegreesToRadians(camera.fov) * 0.5);
    const double sx = Dot(ray, rotation.GetAxisY()) / (depth * halfWidth);
    const double sy = Dot(ray, rotation.GetAxisZ()) / (depth * halfWidth);
    const double width = static_cast<double>(shot.picture.width);
    x = (sx + 1.0) * 0.5 * width;
    y = static_cast<double>(shot.picture.height) * 0.5 - sy * 0.5 * width;
    return true;
}

// 세계 상자(center ± half)의 화면 사각형이다(화면 밖은 자른다). 모서리가 카메라 뒤면 빈 사각형이다.
JudgeRect JudgeBoxRect(const PlumeSpritesShot& shot, const Vec3d& center,
                       const Vec3d& half) noexcept {
    double minX = 0.0;
    double minY = 0.0;
    double maxX = 0.0;
    double maxY = 0.0;
    for (int32 corner = 0; corner < 8; ++corner) {
        const Vec3d point(center.x + ((corner & 1) != 0 ? half.x : -half.x),
                          center.y + ((corner & 2) != 0 ? half.y : -half.y),
                          center.z + ((corner & 4) != 0 ? half.z : -half.z));
        double x = 0.0;
        double y = 0.0;
        if (!JudgeProject(shot, point, x, y)) {
            return JudgeRect{};
        }

        minX = corner == 0 || x < minX ? x : minX;
        minY = corner == 0 || y < minY ? y : minY;
        maxX = corner == 0 || x > maxX ? x : maxX;
        maxY = corner == 0 || y > maxY ? y : maxY;
    }

    return JudgeRect{
        JudgeClampPixel(minX, shot.picture.width), JudgeClampPixel(minY, shot.picture.height),
        JudgeClampPixel(maxX, shot.picture.width), JudgeClampPixel(maxY, shot.picture.height)};
}

// 시스템 index 효과의 세계 상자 중심이다.
Vec3d JudgeEffectCenter(usize index, double z) noexcept {
    return Vec3d(PlumeSpritesEffectX, PlumeSpritesEffectY[index], z);
}

// 효과 자리(10.20.3절 표의 이미터 모양에서 — sprite 반지름을 더한 둘레, 입자가 다 있는 안쪽)다.
// Basic: 위로 60 cm/s × 2초(Z 100–220), sprite 20.
JudgeRect JudgeBasicRect(const PlumeSpritesShot& shot) noexcept {
    return JudgeBoxRect(shot, JudgeEffectCenter(PlumeSpritesBasic, PlumeSpritesEffectZ + 60.0),
                        Vec3d(15.0, 15.0, 75.0));
}

// DepthSort 안쪽: 두 묶음이 화면에서 겹치는 Y·Z ±50 cm(X 0 평면).
JudgeRect JudgeDepthRect(const PlumeSpritesShot& shot) noexcept {
    return JudgeBoxRect(shot, JudgeEffectCenter(PlumeSpritesDepthSort, PlumeSpritesEffectZ),
                        Vec3d(0.0, 50.0, 50.0));
}

// OrderHint 안쪽: 상자 80 cm의 ±40 cm(X 0 평면).
JudgeRect JudgeOrderRect(const PlumeSpritesShot& shot) noexcept {
    return JudgeBoxRect(shot, JudgeEffectCenter(PlumeSpritesOrderHint, PlumeSpritesEffectZ),
                        Vec3d(0.0, 40.0, 40.0));
}

// Many 둘레: 상자 300 cm에 sprite 반지름과 여유 40 cm.
JudgeRect JudgeManyRect(const PlumeSpritesShot& shot) noexcept {
    return JudgeBoxRect(shot, JudgeEffectCenter(PlumeSpritesMany, PlumeSpritesEffectZ),
                        Vec3d(196.0, 196.0, 196.0));
}

// Basic(Y ≤ −435)과 DepthSort(카메라 A에서 가장 가까운 앞 모서리 Y −230) 사이 빈자리다.
JudgeRect JudgeGapRect(const PlumeSpritesShot& shot) noexcept {
    return JudgeBoxRect(shot, Vec3d(PlumeSpritesEffectX, -350.0, 150.0), Vec3d(0.0, 60.0, 90.0));
}

// 배경 띠의 평균색과 가장 큰 채널 차다. 띠가 비었으면 거짓이다.
bool JudgeBackground(const ShowcasePicture& picture, JudgeColor& mean, int32& spread) noexcept {
    const double width = static_cast<double>(picture.width);
    const double height = static_cast<double>(picture.height);
    const JudgeRect band{JudgeClampPixel(width * JudgeBackgroundLeft, picture.width),
                         JudgeClampPixel(height * JudgeBackgroundTop, picture.height),
                         JudgeClampPixel(width * JudgeBackgroundRight, picture.width),
                         JudgeClampPixel(height * JudgeBackgroundBottom, picture.height)};
    if (band.IsEmpty()) {
        return false;
    }

    double r = 0.0;
    double g = 0.0;
    double b = 0.0;
    for (int32 y = band.y0; y < band.y1; ++y) {
        for (int32 x = band.x0; x < band.x1; ++x) {
            const uint8* pixel = picture.At(x, y);
            r += pixel[0];
            g += pixel[1];
            b += pixel[2];
        }
    }

    const double count = static_cast<double>(band.Area());
    mean = JudgeColor{r / count, g / count, b / count};
    spread = 0;
    for (int32 y = band.y0; y < band.y1; ++y) {
        for (int32 x = band.x0; x < band.x1; ++x) {
            const uint8* pixel = picture.At(x, y);
            const int32 channels[] = {static_cast<int32>(pixel[0] - mean.r),
                                      static_cast<int32>(pixel[1] - mean.g),
                                      static_cast<int32>(pixel[2] - mean.b)};
            for (const int32 channel : channels) {
                spread = JudgeAbsolute(channel) > spread ? JudgeAbsolute(channel) : spread;
            }
        }
    }

    return true;
}

// rect 안 입자 픽셀을 모은다.
JudgeStats JudgeCollect(const ShowcasePicture& picture, const JudgeColor& background,
                        const JudgeRect& rect) noexcept {
    JudgeStats stats;
    stats.area = rect.Area();
    for (int32 y = rect.y0; y < rect.y1; ++y) {
        for (int32 x = rect.x0; x < rect.x1; ++x) {
            const uint8* pixel = picture.At(x, y);
            const double r = pixel[0];
            const double g = pixel[1];
            const double b = pixel[2];
            const double distance = (r > background.r ? r - background.r : background.r - r) +
                                    (g > background.g ? g - background.g : background.g - g) +
                                    (b > background.b ? b - background.b : background.b - b);
            if (distance <= static_cast<double>(JudgeParticleDistance)) {
                continue;
            }

            ++stats.particles;
            stats.sumX += static_cast<double>(x);
            stats.redness += r - b;
            stats.greenness += g - (r + b) * 0.5;
        }
    }

    return stats;
}

// 한 장의 공통 준비: 화면이 온전하고 배경 띠가 고르다.
bool JudgeBegin(const PlumeSpritesShot& shot, StringView stage, JudgeColor& background) noexcept {
    if (!shot.picture.IsComplete()) {
        Log::Error(LogPlumeSpritesJudge,
                   "Plume sprites {Stage}: the capture is missing or incomplete ({Width}x{Height}, "
                   "{Bytes} bytes)",
                   stage, shot.picture.width, shot.picture.height, shot.picture.pixels.Size());
        return false;
    }

    int32 spread = 0;
    if (!JudgeBackground(shot.picture, background, spread)) {
        Log::Error(LogPlumeSpritesJudge, "Plume sprites {Stage}: the background band is empty",
                   stage);
        return false;
    }

    if (spread > JudgeBackgroundTolerance) {
        Log::Error(LogPlumeSpritesJudge,
                   "Plume sprites {Stage}: the wall band is not uniform (mean ({R}, {G}, {B}), a "
                   "channel is {Spread} away, expected at most {Tolerance})",
                   stage, background.r, background.g, background.b, spread,
                   JudgeBackgroundTolerance);
        return false;
    }

    return true;
}

// 효과 자리에 입자 픽셀이 충분하다.
bool JudgeHasParticles(StringView stage, StringView effect, const JudgeRect& rect,
                       const JudgeStats& stats) noexcept {
    if (rect.IsEmpty() || stats.particles < JudgeMinParticlePixels) {
        Log::Error(LogPlumeSpritesJudge,
                   "Plume sprites {Stage}: {Effect} in ({X0}, {Y0})-({X1}, {Y1}) has {Count} "
                   "particle pixels, expected at least {Minimum}",
                   stage, effect, rect.x0, rect.y0, rect.x1, rect.y1, stats.particles,
                   JudgeMinParticlePixels);
        return false;
    }

    return true;
}

} // namespace

bool JudgePlumeSpritesStill(const PlumeSpritesShot& still) noexcept {
    constexpr StringView stage = "still";
    JudgeColor background;
    if (!JudgeBegin(still, stage, background)) {
        return false;
    }

    const JudgeRect basic = JudgeBasicRect(still);
    const JudgeStats stats = JudgeCollect(still.picture, background, basic);
    if (!JudgeHasParticles(stage, "PS_SpriteBasic", basic, stats)) {
        return false;
    }

    const double redness = stats.MeanRedness() - (background.r - background.b);
    if (redness < JudgeOrangeRedness) {
        Log::Error(LogPlumeSpritesJudge,
                   "Plume sprites still: PS_SpriteBasic particles are not orange (r - b is "
                   "{Redness} above the wall, expected at least {Minimum})",
                   redness, JudgeOrangeRedness);
        return false;
    }

    const JudgeRect gap = JudgeGapRect(still);
    const JudgeStats gapStats = JudgeCollect(still.picture, background, gap);
    if (gap.IsEmpty() || gapStats.Ratio() > JudgeGapParticleRatio) {
        Log::Error(LogPlumeSpritesJudge,
                   "Plume sprites still: the gap ({X0}, {Y0})-({X1}, {Y1}) between the basic and "
                   "depth effects has {Count} particle pixels of {Area}, expected the wall",
                   gap.x0, gap.y0, gap.x1, gap.y1, gapStats.particles, gapStats.area);
        return false;
    }

    Log::Info(LogPlumeSpritesJudge,
              "Plume sprites still: {Count} basic particle pixels, r - b {Redness} above the wall, "
              "{Gap} pixels in the gap",
              stats.particles, redness, gapStats.particles);
    return true;
}

bool JudgePlumeSpritesDepthSort(const PlumeSpritesShot& cameraA,
                                const PlumeSpritesShot& cameraB) noexcept {
    JudgeColor backgroundA;
    JudgeColor backgroundB;
    if (!JudgeBegin(cameraA, "depth sort A", backgroundA) ||
        !JudgeBegin(cameraB, "depth sort B", backgroundB)) {
        return false;
    }

    const JudgeRect rectA = JudgeDepthRect(cameraA);
    const JudgeRect rectB = JudgeDepthRect(cameraB);
    const JudgeStats a = JudgeCollect(cameraA.picture, backgroundA, rectA);
    const JudgeStats b = JudgeCollect(cameraB.picture, backgroundB, rectB);
    if (!JudgeHasParticles("depth sort A", "PS_SpriteDepthSort", rectA, a) ||
        !JudgeHasParticles("depth sort B", "PS_SpriteDepthSort", rectB, b)) {
        return false;
    }

    if (a.MeanRedness() - b.MeanRedness() < JudgeColorMargin) {
        Log::Error(LogPlumeSpritesJudge,
                   "Plume sprites depth sort: the red cluster is nearer to camera A but its "
                   "overlap is not redder (r - b {A} from A, {B} from B, expected A to exceed B by "
                   "{Margin})",
                   a.MeanRedness(), b.MeanRedness(), JudgeColorMargin);
        return false;
    }

    Log::Info(LogPlumeSpritesJudge,
              "Plume sprites depth sort: r - b {A} from camera A, {B} from camera B",
              a.MeanRedness(), b.MeanRedness());
    return true;
}

bool JudgePlumeSpritesOrderHint(const PlumeSpritesShot& cameraA,
                                const PlumeSpritesShot& cameraB) noexcept {
    JudgeColor backgroundA;
    JudgeColor backgroundB;
    if (!JudgeBegin(cameraA, "renderer order A", backgroundA) ||
        !JudgeBegin(cameraB, "renderer order B", backgroundB)) {
        return false;
    }

    const JudgeRect rectA = JudgeOrderRect(cameraA);
    const JudgeRect rectB = JudgeOrderRect(cameraB);
    const JudgeStats a = JudgeCollect(cameraA.picture, backgroundA, rectA);
    const JudgeStats b = JudgeCollect(cameraB.picture, backgroundB, rectB);
    const JudgeStats depth = JudgeCollect(cameraA.picture, backgroundA, JudgeDepthRect(cameraA));
    if (!JudgeHasParticles("renderer order A", "PS_SpriteOrderHint", rectA, a) ||
        !JudgeHasParticles("renderer order B", "PS_SpriteOrderHint", rectB, b)) {
        return false;
    }

    const double difference = a.MeanRedness() - b.MeanRedness();
    if (difference > JudgeColorMargin || difference < -JudgeColorMargin) {
        Log::Error(LogPlumeSpritesJudge,
                   "Plume sprites renderer order: the order changed with the camera (r - b {A} "
                   "from A, {B} from B, expected within {Margin})",
                   a.MeanRedness(), b.MeanRedness(), JudgeColorMargin);
        return false;
    }

    if (depth.MeanRedness() - a.MeanRedness() < JudgeColorMargin) {
        Log::Error(
            LogPlumeSpritesJudge,
            "Plume sprites renderer order: blue (order hint 1) is not on top (r - b {Order} "
            "for the order effect, {Depth} for the red-front depth effect, expected {Margin} "
            "less)",
            a.MeanRedness(), depth.MeanRedness(), JudgeColorMargin);
        return false;
    }

    Log::Info(LogPlumeSpritesJudge,
              "Plume sprites renderer order: r - b {A} from camera A, {B} from camera B, {Depth} "
              "for the red-front depth effect",
              a.MeanRedness(), b.MeanRedness(), depth.MeanRedness());
    return true;
}

bool JudgePlumeSpritesMove(const PlumeSpritesShot& before, const PlumeSpritesShot& after) noexcept {
    JudgeColor backgroundBefore;
    JudgeColor backgroundAfter;
    if (!JudgeBegin(before, "camera move before", backgroundBefore) ||
        !JudgeBegin(after, "camera move after", backgroundAfter)) {
        return false;
    }

    const JudgeRect wholeBefore{0, 0, before.picture.width, before.picture.height};
    const JudgeRect wholeAfter{0, 0, after.picture.width, after.picture.height};
    const JudgeStats a = JudgeCollect(before.picture, backgroundBefore, wholeBefore);
    const JudgeStats b = JudgeCollect(after.picture, backgroundAfter, wholeAfter);
    if (!JudgeHasParticles("camera move before", "the effects", wholeBefore, a) ||
        !JudgeHasParticles("camera move after", "the effects", wholeAfter, b)) {
        return false;
    }

    const double centerBefore = a.sumX / static_cast<double>(a.particles);
    const double centerAfter = b.sumX / static_cast<double>(b.particles);
    const double expected = -JudgeMoveShiftRatio * static_cast<double>(before.picture.width);
    if (centerAfter - centerBefore > expected) {
        Log::Error(LogPlumeSpritesJudge,
                   "Plume sprites camera move: the effects did not move left on screen (center x "
                   "{Before} before, {After} after, expected a shift below {Expected})",
                   centerBefore, centerAfter, expected);
        return false;
    }

    Log::Info(LogPlumeSpritesJudge,
              "Plume sprites camera move: the effects moved from x {Before} to {After}",
              centerBefore, centerAfter);
    return true;
}

bool JudgePlumeSpritesMany(const PlumeSpritesShot& many) noexcept {
    constexpr StringView stage = "many particles";
    JudgeColor background;
    if (!JudgeBegin(many, stage, background)) {
        return false;
    }

    const JudgeRect rect = JudgeManyRect(many);
    const JudgeStats stats = JudgeCollect(many.picture, background, rect);
    if (!JudgeHasParticles(stage, "PS_SpriteMany", rect, stats)) {
        return false;
    }

    const double ratio = stats.Ratio();
    if (ratio < JudgeManyRatioMin || ratio > JudgeManyRatioMax) {
        Log::Error(LogPlumeSpritesJudge,
                   "Plume sprites many particles: {Count} of {Area} pixels in ({X0}, {Y0})-({X1}, "
                   "{Y1}) are particles (ratio {Ratio}, expected {Minimum}-{Maximum})",
                   stats.particles, stats.area, rect.x0, rect.y0, rect.x1, rect.y1, ratio,
                   JudgeManyRatioMin, JudgeManyRatioMax);
        return false;
    }

    const double greenness =
        stats.MeanGreenness() - (background.g - (background.r + background.b) * 0.5);
    if (greenness < JudgeManyGreenness) {
        Log::Error(LogPlumeSpritesJudge,
                   "Plume sprites many particles: the cloud is not green (g - (r + b) / 2 is "
                   "{Greenness} above the wall, expected at least {Minimum})",
                   greenness, JudgeManyGreenness);
        return false;
    }

    Log::Info(LogPlumeSpritesJudge,
              "Plume sprites many particles: ratio {Ratio}, g - (r + b) / 2 {Greenness} above the "
              "wall",
              ratio, greenness);
    return true;
}

} // namespace sandbox
