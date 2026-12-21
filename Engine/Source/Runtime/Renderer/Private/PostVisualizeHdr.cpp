#include <Renderer/PostVisualizeHdr.h>

#include <Core/Math/MathUtility.h>
#include <Core/Text/StringBuilder.h>
#include <Platform/PlatformMath.h>
#include <RenderData/PostCurve.h>
#include <Renderer/RenderView.h>

namespace rocks::render {

namespace {

// 서식 값이 들어가는 글자 줄 하나의 버퍼다(값 없는 줄은 리터럴을 그대로 넘긴다).
constexpr usize HdrLabelBytes = 96;
// UE 평균 장면 휘도 → 포화 휘도 바꿈(log2(1 ÷ 0.18))의 0.18이다.
constexpr float HdrLabelMiddleGrey = 0.18f;
constexpr LinearColor HdrLabelWhite{1.0f, 1.0f, 1.0f, 1.0f};
constexpr LinearColor HdrLabelBlue{0.3f, 0.3f, 1.0f, 1.0f};
constexpr LinearColor HdrLabelRed{1.0f, 0.3f, 0.3f, 1.0f};

int32 HdrLabelFloor(float value) noexcept {
    return static_cast<int32>(math::Floor(static_cast<double>(value)));
}

// 서식 결과 한 줄을 넣는다(서식이 실패하면 넣지 않는다).
bool AddHdrLabelLine(PostCanvasText& canvas, int32 x, int32 y, const FixedStringBuilder& text,
                     bool formatted, LinearColor color) noexcept {
    return formatted && canvas.AddShadowedString(x, y, text.View(), color);
}

bool AddHdrLabelText(PostCanvasText& canvas, int32 x, int32 y, const char* text,
                     LinearColor color) noexcept {
    return canvas.AddShadowedString(x, y, StringView(text), color);
}

} // namespace

uint32 AddVisualizeHdrLabels(PostCanvasText& canvas, IntVec2 outputSize,
                             const VisualizeHdrLabelInputs& inputs) noexcept {
    if (inputs.settings == nullptr || inputs.eye == nullptr) {
        return 0;
    }

    const PostSettings& settings = *inputs.settings;
    const float luminanceMax = static_cast<float>(inputs.eye->luminanceMax);
    uint32 added = 0;
    auto count = [&added](bool ok) noexcept { added += ok ? 1u : 0u; };

    const int32 x = VisualizeHdrLabelX;
    int32 y = VisualizeHdrLabelY;
    const int32 column = x + VisualizeHdrLabelColumn;
    count(AddHdrLabelText(canvas, x, y += VisualizeHdrLabelStep,
                          "HDR Histogram (EV100, max of RGB)", HdrLabelWhite));
    y += VisualizeHdrLabelChartGap;

    const char* method =
        inputs.eye->manual ? "Manual" : (inputs.eye->basic ? "Basic" : "Histogram");
    count(AddHdrLabelText(canvas, x, y += VisualizeHdrLabelStep,
                          "Auto Exposure Method:", HdrLabelWhite));
    count(AddHdrLabelText(canvas, column, y, method, HdrLabelWhite));

    char storage[HdrLabelBytes];
    {
        FixedStringBuilder line{Span<char>(storage)};
        const bool formatted = line.TryAppendFormat("{:g}% .. {:g}%", settings.exposureLowPercent,
                                                    settings.exposureHighPercent)
                                   .IsOk();
        count(AddHdrLabelText(canvas, x, y += VisualizeHdrLabelStep,
                              "Percent Low/High:", HdrLabelWhite));
        count(AddHdrLabelLine(canvas, column, y, line, formatted, HdrLabelWhite));
    }

    {
        // 확장이면 밝기 설정이 EV100이고, 끄면 휘도라 log2(휘도 ÷ LuminanceMax)로 찍는다(UE
        // LuminanceToEV100).
        float minBrightness = settings.exposureMinEv100;
        float maxBrightness = settings.exposureMaxEv100;
        if (!inputs.extendLuminanceRange) {
            minBrightness = static_cast<float>(
                platform::PlatformMath::Log2(static_cast<double>(minBrightness / luminanceMax)));
            maxBrightness = static_cast<float>(
                platform::PlatformMath::Log2(static_cast<double>(maxBrightness / luminanceMax)));
        }

        FixedStringBuilder line{Span<char>(storage)};
        const bool formatted =
            line.TryAppendFormat("{:.1f} .. {:.1f}", minBrightness, maxBrightness).IsOk();
        count(
            AddHdrLabelText(canvas, x, y += VisualizeHdrLabelStep, "EV100 Min/Max", HdrLabelWhite));
        count(AddHdrLabelLine(canvas, column, y, line, formatted, HdrLabelBlue));
    }

    {
        FixedStringBuilder line{Span<char>(storage)};
        const bool formatted = line.TryAppendFormat("{:g} / {:g}", settings.exposureSpeedUp,
                                                    settings.exposureSpeedDown)
                                   .IsOk();
        count(AddHdrLabelText(canvas, x, y += VisualizeHdrLabelStep,
                              "Speed Up/Down:", HdrLabelWhite));
        count(AddHdrLabelLine(canvas, column, y, line, formatted, HdrLabelWhite));
    }

    float exposureBias = settings.exposureBias;
    {
        float curveExposureBias = 0.0f;
        float averageSceneEv100 = 0.0f;
        if (inputs.lastAverageSceneLuminance > 0.0f) {
            averageSceneEv100 =
                static_cast<float>(platform::PlatformMath::Log2(
                    static_cast<double>(inputs.lastAverageSceneLuminance / luminanceMax))) +
                static_cast<float>(platform::PlatformMath::Log2(1.0 / HdrLabelMiddleGrey));
            if (settings.autoExposureBiasCurve.present) {
                curveExposureBias =
                    EvaluatePostCurve(settings.autoExposureBiasCurve, averageSceneEv100, 0.0f);
            }
        }

        const float values[] = {averageSceneEv100, exposureBias, curveExposureBias};
        const char* const names[] = {"Average Scene EV100:", "Exposure Compensation (Settings):",
                                     "Exposure Compensation (Curve):"};
        for (usize index = 0; index < 3; ++index) {
            FixedStringBuilder line{Span<char>(storage)};
            const bool formatted = line.TryAppendFormat("{:.3g}", values[index]).IsOk();
            count(AddHdrLabelText(canvas, x, y += VisualizeHdrLabelStep, names[index],
                                  HdrLabelWhite));
            count(AddHdrLabelLine(canvas, column, y, line, formatted, HdrLabelWhite));
        }

        const float centerX = static_cast<float>(outputSize.x) * 0.5f;
        const float centerY = static_cast<float>(outputSize.y) * 0.5f;
        const int32 meterX =
            HdrLabelFloor(centerX - static_cast<float>(VisualizeHdrMeterLabelShift));
        const int32 illuminanceY =
            HdrLabelFloor(centerY - static_cast<float>(VisualizeHdrIlluminanceLabelRise));
        if (inputs.illuminanceMeter) {
            count(AddHdrLabelText(canvas, meterX, illuminanceY,
                                  "Illuminance meter - over the hemisphere of the surface patch",
                                  HdrLabelWhite));
            count(AddHdrLabelText(
                canvas, meterX, illuminanceY + VisualizeHdrIlluminanceLabelLine,
                "                    (Forced to be a perfect white diffuse only surface)",
                HdrLabelWhite));
        } else {
            count(AddHdrLabelText(canvas, meterX, illuminanceY,
                                  "Illuminance meter - not available with Forward Shading",
                                  HdrLabelWhite));
        }

        count(AddHdrLabelText(
            canvas, meterX,
            HdrLabelFloor(centerY - static_cast<float>(VisualizeHdrLuminanceLabelRise)),
            "Luminance meter", HdrLabelWhite));
        exposureBias += curveExposureBias;
    }

    // histogram 아래 EV100 눈금(UE — 확장이면 설정 값 그대로, 끄면 log2 휘도 − log2 LuminanceMax인
    // Log2ToEV100).
    const float histogramShift =
        inputs.extendLuminanceRange
            ? 0.0f
            : static_cast<float>(platform::PlatformMath::Log2(static_cast<double>(luminanceMax)));
    {
        const int32 minX = VisualizeHdrTickX;
        const int32 tickY = outputSize.y - VisualizeHdrTickRise + VisualizeHdrLabelStep;
        const float sizeX = static_cast<float>(outputSize.x - VisualizeHdrTickWidthTrim);
        for (int32 index = 0; index < VisualizeHdrTickCount; ++index) {
            const int32 offset = static_cast<int32>(static_cast<float>(index) * sizeX /
                                                    static_cast<float>(VisualizeHdrTickCount - 1));
            const float position =
                static_cast<float>(index) / static_cast<float>(VisualizeHdrTickCount - 1);
            const float ev100 = settings.histogramLogMin +
                                position * (settings.histogramLogMax - settings.histogramLogMin) -
                                histogramShift;
            FixedStringBuilder line{Span<char>(storage)};
            const bool formatted = line.TryAppendFormat("{:.2g}", ev100).IsOk();
            count(AddHdrLabelLine(canvas, minX + offset - VisualizeHdrTickShift, tickY, line,
                                  formatted, HdrLabelRed));
        }
    }

    {
        FixedStringBuilder line{Span<char>(storage)};
        const bool formatted = line.TryAppendFormat("{:.3g}", exposureBias).IsOk();
        count(AddHdrLabelText(canvas, x, y += VisualizeHdrLabelStep,
                              "Exposure Compensation (All): ", HdrLabelWhite));
        count(AddHdrLabelLine(canvas, column, y, line, formatted, HdrLabelRed));
    }

    {
        FixedStringBuilder line{Span<char>(storage)};
        const bool formatted =
            line.TryAppendFormat("{:.1f} .. {:.1f}", settings.histogramLogMin - histogramShift,
                                 settings.histogramLogMax - histogramShift)
                .IsOk();
        count(AddHdrLabelText(canvas, x, y += VisualizeHdrLabelStep,
                              "Histogram EV100 Min/Max:", HdrLabelWhite));
        count(AddHdrLabelLine(canvas, column, y, line, formatted, HdrLabelBlue));
    }

    {
        FixedStringBuilder line{Span<char>(storage)};
        const bool formatted = line.TryAppendFormat("{:.5g}", inputs.preExposure).IsOk();
        count(AddHdrLabelText(canvas, x, y += VisualizeHdrLabelStep,
                              "PreExposure Value:", HdrLabelWhite));
        count(AddHdrLabelLine(canvas, column, y, line, formatted, HdrLabelBlue));
    }

    return added;
}

IlluminanceMeterStamp ComputeIlluminanceMeterStamp(IntVec2 viewRectMin, IntVec2 renderSize,
                                                   float resolutionFraction) noexcept {
    IlluminanceMeterStamp stamp;
    stamp.centerX = static_cast<float>(viewRectMin.x) + static_cast<float>(renderSize.x) * 0.5f;
    stamp.centerY = static_cast<float>(viewRectMin.y) + static_cast<float>(renderSize.y) * 0.5f -
                    IlluminanceMeterOffsetY * resolutionFraction;
    stamp.halfSize = IlluminanceMeterHalfSize * resolutionFraction;
    return stamp;
}

float IlluminanceMeterResolutionFraction(bool temporalUpsampling, IntVec2 renderSize,
                                         IntVec2 outputSize) noexcept {
    return temporalUpsampling && outputSize.x > 0
               ? static_cast<float>(renderSize.x) / static_cast<float>(outputSize.x)
               : 1.0f;
}

bool IlluminanceMeterStampCovers(const IlluminanceMeterStamp& stamp, int32 x, int32 y) noexcept {
    const float pixelX = static_cast<float>(x);
    const float pixelY = static_cast<float>(y);
    return pixelX > stamp.centerX - stamp.halfSize && pixelY > stamp.centerY - stamp.halfSize &&
           pixelX < stamp.centerX + stamp.halfSize && pixelY < stamp.centerY + stamp.halfSize;
}

bool ViewUsesIlluminanceMeter(const RenderView& view, bool captureFaceView) noexcept {
    return view.visualizeHdr && view.renderPath == RenderPath::Deferred && !captureFaceView;
}

} // namespace rocks::render
