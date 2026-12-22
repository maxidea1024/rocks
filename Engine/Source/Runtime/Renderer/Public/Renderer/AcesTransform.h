#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Renderer/ColorSpaceMath.h>

// ACES 출력 변환의 상수와 표다(Docs/Design/Renderer 51.8.4절 PP5a — UE ACESUtils.cpp·RenderCore.cpp
// ConfigureACESTonemapParams). 셰이더(/Engine/Private/Color/AcesOutputTransform1.rsh·2.rsh)가
// 픽셀마다 계산하지 않도록 CPU가 double로 미리 푼다.
//
// 사용 예(1000 nit P3 화면의 ACES 2.0):
//   render::AcesDisplay display;
//   display.peakNits = 1000.0;
//   display.limiting = render::GamutChromaticities(render::ColorGamut::DisplayP3);
//   display.output = render::ColorGamut::Rec2020;
//   const render::Aces2Constants constants = render::MakeAces2Constants(display);
//   tables.Update(display);            // AcesTransformTables — 화면이 바뀔 때만 다시 만든다
//   Upload(tables.Texels());
namespace rocks::render {

// ACES가 1.0으로 보는 휘도(nit)다. SDR 화면의 최대 휘도이기도 하다.
inline constexpr double AcesReferenceNits = 100.0;

// 출력 화면이다. 색을 limiting 색역과 peakNits 안에 담고 output 색역의 값으로 낸다.
struct AcesDisplay {
    double peakNits = AcesReferenceNits;
    ColorChromaticities limiting = GamutChromaticities(ColorGamut::Srgb);
    ColorGamut output = ColorGamut::Srgb;

    bool operator==(const AcesDisplay&) const noexcept = default;
};

// ACES 2.0의 톤 곡선이다. 입력은 장면 휘도(1 = 100 nit), 출력도 같은 단위다.
struct AcesToneCurve {
    double contrast;
    double toe;
    double middle;
    double scale;
    double offset;
};

ROCKS_RENDERER_API AcesToneCurve MakeAcesToneCurve(double peakNits) noexcept;
ROCKS_RENDERER_API double EvaluateAcesToneCurve(const AcesToneCurve& curve,
                                                double luminance) noexcept;
// 곡선을 되돌릴 수 있는 출력의 상한이다. 화면의 최대 휘도보다 조금 크다.
ROCKS_RENDERER_API double AcesToneCurveLimit(const AcesToneCurve& curve) noexcept;

// ACES 2.0 셰이더의 상수다. 색 외양 모델(Hellwig 2022)의 J·M·h는 0–100(J)·도(h)다.
struct Aces2Constants {
    // AP1(1 = 100 nit) → 순응까지 한 원추 응답 입력(F_L을 곱한 값)이다.
    ColorMatrix ap1ToCone;
    // 원추 응답 입력 → limiting 색역 RGB(1 = 100 nit)다.
    ColorMatrix coneToLimit;
    // limiting 색역 RGB → 출력 색역 RGB(nit)다. 백색이 다르면 흰색이 넘치지 않게 줄인다.
    ColorMatrix limitToOutput;
    // 입력·limiting 백색의 무채색 응답과, 휘도 ↔ J에 쓰는 무채색 응답·지수·F_L이다.
    double inputAchromatic;
    double limitAchromatic;
    double lightnessAchromatic;
    double lightnessExponent;
    double luminanceAdaptation;
    // 자르기 전 AP1의 상한이다.
    double ap1Limit;
    AcesToneCurve tone;
    // 최대 휘도와 중간 회색의 J다.
    double limitJ;
    double middleJ;
    // 채도 압축과 색역 압축의 값이다.
    double saturation;
    double saturationThreshold;
    double compression;
    double chromaScale;
    double focusDistance;
    double lowerHullGamma;
    // limiting 색역 RGB의 상한(최대 휘도 ÷ 100)이다.
    double peak;
};

ROCKS_RENDERER_API Aces2Constants MakeAces2Constants(const AcesDisplay& display) noexcept;

// ACES 1.3의 톤 곡선(SSTS)이다. x는 장면 값, y는 nit이고 계수는 log10 y의 B-spline이다.
struct Aces1ToneCurve {
    double minX;
    double minY;
    double middleX;
    double middleY;
    double middleSlope;
    double maxX;
    double maxY;
    double low[5];
    double high[5];
};

// ACES 1.3 곡선을 정하는 화면 휘도(nit)다(UE r.HDR.Display.MinLuminanceLog10·MidLuminance 기본값과,
// HDR 출력을 켜지 않았을 때의 최대 휘도).
inline constexpr double DefaultAces1MinNits = 1.0e-4;
inline constexpr double DefaultAces1MiddleNits = 15.0;
inline constexpr double DefaultAces1MaxNits = 1000.0;

// middleNits는 18 % 회색이 놓이는 휘도다.
ROCKS_RENDERER_API Aces1ToneCurve MakeAces1ToneCurve(double minNits, double middleNits,
                                                     double maxNits) noexcept;

// ACES 2.0이 색상마다 읽는 표다. 폭 Width 텍스처의 네 줄이고 texel은 float 넷이다.
//   줄 0: (cusp J, cusp M, cusp h, 색역 위쪽 곡면의 gamma). cusp는 h 오름차순이고 첫·끝 칸은 한
//         바퀴 돌아간 값이다. gamma는 칸 i + 1이 h = i도다.
//   줄 1: h = i도에서 최대 휘도의 AP1이 닿는 M(x)이다.
//   줄 2·3: 100 nit·sRGB 화면의 줄 0·1이다. filmic 색을 HDR 화면으로 옮길 때 쓴다.
class ROCKS_RENDERER_API AcesTransformTables {
public:
    static constexpr uint32 HueCount = 360;
    static constexpr uint32 Width = HueCount + 2;
    static constexpr uint32 Height = 4;

    // 화면의 최대 휘도나 limiting 색역이 바뀌었으면 표를 다시 만든다(수 ms). 바뀌었으면 참이다.
    bool Update(const AcesDisplay& display) noexcept;

    Span<const float> Texels() const noexcept {
        return Span<const float>(texels_, TexelFloats);
    }

private:
    static constexpr usize RowFloats = static_cast<usize>(Width) * 4;
    static constexpr usize TexelFloats = RowFloats * Height;

    bool built_ = false;
    double peakNits_ = 0.0;
    ColorChromaticities limiting_{};
    float texels_[TexelFloats]{};
};

} // namespace rocks::render
