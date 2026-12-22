#include "MountainJudge.h"

#include "MountainAssets.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>

namespace sandbox::mountain {

using namespace rocks;

namespace {

inline constexpr LogCategory LogMountainJudge{"Sandbox.MountainJudge"};

constexpr double FullWeight = 255.0;

// 전경에서 layer 하나가 지형의 이만큼은 차지해야 한다.
constexpr double MinimumLayerShare = 0.02;
// 화면마다 지형이 이만큼은 차지해야 한다.
constexpr double MinimumGroundShare = 0.4;

// 한 layer의 색으로 치는 weight와, 색을 견주는 데 드는 칸 수다.
constexpr uint8 PureWeight = 240;
constexpr uint32 MinimumPureCells = 150;
// 두 layer의 평균 색에서 가장 크게 벌어진 채널의 하한이다(0–255).
constexpr double MinimumColorDistance = 8.0;

// 자홍으로 보는 조건이다: 빨강과 파랑이 초록의 배수와 이 값을 더한 것보다 밝다.
constexpr double GapGreenScale = 1.5;
constexpr double GapMargin = 40.0;

// 지형의 윤곽에서 이만큼 떨어진 칸만 틈을 본다.
constexpr int32 OutlineCells = 2;
// 하늘 자리에서 상자가 보여야 하는 비율과, 그 비율을 믿을 수 있는 픽셀 수다.
constexpr double MinimumShellShare = 0.99;
constexpr uint32 MinimumOpenPixels = 5000;

// layer마다 weight 그림의 색과 하늘의 색이다.
constexpr uint8 LayerPaint[MountainLayerCount][ShowcasePicture::ColorChannels] = {
    {25, 140, 30}, {225, 150, 30}, {100, 100, 125}, {250, 250, 255}};
constexpr uint8 SkyPaint[ShowcasePicture::ColorChannels] = {40, 60, 110};

double ColorDistance(const MountainViewReport::LayerColor& a,
                     const MountainViewReport::LayerColor& b) noexcept {
    double largest = 0.0;
    for (usize channel = 0; channel < ShowcasePicture::ColorChannels; ++channel) {
        largest = math::Max(largest, math::Abs(a.mean[channel] - b.mean[channel]));
    }

    return largest;
}

bool IsShellPixel(const uint8* pixel) noexcept {
    const double limit = pixel[1] * GapGreenScale + GapMargin;
    return pixel[0] > limit && pixel[2] > limit;
}

// 칸과 그 둘레가 모두 지형이거나 모두 하늘인지다. 화면 밖은 보지 않는다.
bool IsInterior(const MountainViewSamples& samples, int32 column, int32 row) noexcept {
    const bool ground = samples.At(column, row).ground;
    const int32 lastRow = math::Min(row + OutlineCells, samples.rows - 1);
    const int32 lastColumn = math::Min(column + OutlineCells, samples.columns - 1);
    for (int32 y = math::Max(row - OutlineCells, 0); y <= lastRow; ++y) {
        for (int32 x = math::Max(column - OutlineCells, 0); x <= lastColumn; ++x) {
            if (samples.At(x, y).ground != ground) {
                return false;
            }
        }
    }

    return true;
}

// 두 layer의 색이 어느 화면에서나 갈리는지 본다.
bool AcceptColors(const MountainViewReport (&reports)[MountainViewCount], usize first,
                  usize second) noexcept {
    bool compared = false;
    bool passed = true;
    for (usize view = 0; view < MountainViewCount; ++view) {
        const MountainViewReport::LayerColor& a = reports[view].colors[first];
        const MountainViewReport::LayerColor& b = reports[view].colors[second];
        if (a.count < MinimumPureCells || b.count < MinimumPureCells) {
            continue;
        }

        compared = true;
        const double distance = ColorDistance(a, b);
        if (distance < MinimumColorDistance) {
            Log::Error(LogMountainJudge,
                       "{First} and {Second} look alike in the {View} view: their mean colors "
                       "differ by {Distance} (at least {Minimum})",
                       MountainLayerNames[first], MountainLayerNames[second],
                       MountainJudge::NameOf(static_cast<MountainViewKind>(view)), distance,
                       MinimumColorDistance);
            passed = false;
        }
    }

    if (!compared) {
        Log::Error(LogMountainJudge, "No view shows enough of both {First} and {Second}",
                   MountainLayerNames[first], MountainLayerNames[second]);
    }

    return compared && passed;
}

} // namespace

MountainViewReport MountainJudge::Measure(const ShowcasePicture& picture,
                                          const MountainViewSamples& samples) noexcept {
    MountainViewReport report;
    double ground = 0.0;
    for (int32 row = 0; row < samples.rows; ++row) {
        for (int32 column = 0; column < samples.columns; ++column) {
            const MountainSample& sample = samples.At(column, row);
            if (!sample.ground) {
                continue;
            }

            ground += 1.0;
            const uint8* const pixel = picture.At(
                column * MountainViewSamples::CellPixels + MountainViewSamples::CellPixels / 2,
                row * MountainViewSamples::CellPixels + MountainViewSamples::CellPixels / 2);
            for (usize layer = 0; layer < MountainLayerCount; ++layer) {
                report.layerShares[layer] += sample.weights[layer] / FullWeight;
                if (sample.weights[layer] < PureWeight) {
                    continue;
                }

                MountainViewReport::LayerColor& color = report.colors[layer];
                ++color.count;
                for (usize channel = 0; channel < ShowcasePicture::ColorChannels; ++channel) {
                    color.mean[channel] += pixel[channel];
                }
            }
        }
    }

    if (ground > 0.0) {
        for (double& share : report.layerShares) {
            share /= ground;
        }

        report.groundShare = ground / static_cast<double>(samples.cells.Size());
    }

    for (MountainViewReport::LayerColor& color : report.colors) {
        for (double& mean : color.mean) {
            mean = color.count != 0 ? mean / color.count : 0.0;
        }
    }

    return report;
}

void MountainJudge::MeasureGaps(const ShowcasePicture& picture, const MountainViewSamples& samples,
                                MountainViewReport& report) noexcept {
    for (int32 row = 0; row < samples.rows; ++row) {
        for (int32 column = 0; column < samples.columns; ++column) {
            if (!IsInterior(samples, column, row)) {
                continue;
            }

            uint32 shell = 0;
            for (int32 y = 0; y < MountainViewSamples::CellPixels; ++y) {
                for (int32 x = 0; x < MountainViewSamples::CellPixels; ++x) {
                    const uint8* const pixel =
                        picture.At(column * MountainViewSamples::CellPixels + x,
                                   row * MountainViewSamples::CellPixels + y);
                    shell += IsShellPixel(pixel) ? 1 : 0;
                }
            }

            if (samples.At(column, row).ground) {
                report.gapPixels += shell;
            } else {
                report.openPixels +=
                    MountainViewSamples::CellPixels * MountainViewSamples::CellPixels;
                report.shellPixels += shell;
            }
        }
    }
}

bool MountainJudge::Accept(const MountainViewReport (&reports)[MountainViewCount]) noexcept {
    bool passed = true;
    uint32 openPixels = 0;
    for (usize view = 0; view < MountainViewCount; ++view) {
        const MountainViewReport& report = reports[view];
        const StringView name = NameOf(static_cast<MountainViewKind>(view));
        Log::Info(LogMountainJudge,
                  "The {View} view: ground {Ground}, grass {Grass}, scree {Scree}, rock {Rock}, "
                  "snow {Snow}, {Gaps} gap pixel(s), {Shell} of {Open} sky pixels show the shell",
                  name, report.groundShare, report.layerShares[0], report.layerShares[1],
                  report.layerShares[2], report.layerShares[3], report.gapPixels,
                  report.shellPixels, report.openPixels);
        for (usize layer = 0; layer < MountainLayerCount; ++layer) {
            const MountainViewReport::LayerColor& color = report.colors[layer];
            if (color.count != 0) {
                Log::Info(LogMountainJudge,
                          "The {View} view: {Layer} is ({Red}, {Green}, {Blue}) over {Cells} cells",
                          name, MountainLayerNames[layer], color.mean[0], color.mean[1],
                          color.mean[2], color.count);
            }
        }

        if (report.gapPixels != 0) {
            Log::Error(LogMountainJudge,
                       "The {View} view shows the shell through the terrain in {Pixels} pixel(s)",
                       name, report.gapPixels);
            passed = false;
        }

        openPixels += report.openPixels;
        if (report.shellPixels < report.openPixels * MinimumShellShare) {
            Log::Error(LogMountainJudge,
                       "The {View} view does not show the shell where the sky is open: {Shell} of "
                       "{Open} pixels (gaps cannot be trusted)",
                       name, report.shellPixels, report.openPixels);
            passed = false;
        }

        if (report.groundShare < MinimumGroundShare) {
            Log::Error(LogMountainJudge,
                       "The {View} view shows too little ground: {Share} (at least {Minimum})",
                       name, report.groundShare, MinimumGroundShare);
            passed = false;
        }
    }

    if (openPixels < MinimumOpenPixels) {
        Log::Error(LogMountainJudge,
                   "The views show too little open sky to prove that gaps would be seen: {Open} "
                   "pixels (at least {Minimum})",
                   openPixels, MinimumOpenPixels);
        passed = false;
    }

    const MountainViewReport& overview = reports[static_cast<usize>(MountainViewKind::Overview)];
    for (usize layer = 0; layer < MountainLayerCount; ++layer) {
        if (overview.layerShares[layer] < MinimumLayerShare) {
            Log::Error(LogMountainJudge,
                       "The overview shows too little {Layer}: {Share} (at least {Minimum})",
                       MountainLayerNames[layer], overview.layerShares[layer], MinimumLayerShare);
            passed = false;
        }

        for (usize other = layer + 1; other < MountainLayerCount; ++other) {
            passed &= AcceptColors(reports, layer, other);
        }
    }

    return passed;
}

Result<void> MountainJudge::PaintWeights(const MountainViewSamples& samples, int32 width,
                                         int32 height, Array<uint8>& pixels) noexcept {
    const usize bytes =
        static_cast<usize>(width) * static_cast<usize>(height) * ShowcasePicture::PixelBytes;
    if (auto sized = pixels.TryResize(bytes); !sized) {
        return sized;
    }

    for (int32 y = 0; y < height; ++y) {
        const int32 row = math::Min(y / MountainViewSamples::CellPixels, samples.rows - 1);
        for (int32 x = 0; x < width; ++x) {
            const int32 column =
                math::Min(x / MountainViewSamples::CellPixels, samples.columns - 1);
            const MountainSample& sample = samples.At(column, row);
            uint8* const pixel =
                pixels.Data() +
                (static_cast<usize>(y) * static_cast<usize>(width) + static_cast<usize>(x)) *
                    ShowcasePicture::PixelBytes;
            for (usize channel = 0; channel < ShowcasePicture::ColorChannels; ++channel) {
                double value = SkyPaint[channel];
                if (sample.ground) {
                    value = 0.0;
                    for (usize layer = 0; layer < MountainLayerCount; ++layer) {
                        value += LayerPaint[layer][channel] * (sample.weights[layer] / FullWeight);
                    }
                }

                pixel[channel] = static_cast<uint8>(math::Clamp(value + 0.5, 0.0, FullWeight));
            }

            pixel[ShowcasePicture::ColorChannels] = 255;
        }
    }

    return Result<void>::Success();
}

StringView MountainJudge::NameOf(MountainViewKind kind) noexcept {
    switch (kind) {
    case MountainViewKind::Overview:
        return "Overview";
    case MountainViewKind::Middle:
        return "Middle";
    case MountainViewKind::Ground:
        return "Ground";
    }

    return "Unknown";
}

} // namespace sandbox::mountain
