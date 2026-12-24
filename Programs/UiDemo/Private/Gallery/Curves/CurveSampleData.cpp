#include "CurveSampleData.h"

#include <Localization/Loc.h>
#include <UiFramework/Controls/AxisColors.h>

namespace rocks::ui::gallery {

namespace {

constexpr LinearColor SizeColor{0.90f, 0.35f, 0.10f, 1};
constexpr LinearColor RotationColor{0.10f, 0.55f, 0.90f, 1};
constexpr LinearColor StateColor{0.25f, 0.70f, 0.20f, 1};
constexpr LinearColor RedColor{0.80f, 0.05f, 0.03f, 1};
constexpr LinearColor GreenColor{0.10f, 0.55f, 0.05f, 1};
constexpr LinearColor BlueColor{0.05f, 0.20f, 0.85f, 1};
constexpr LinearColor AlphaColor{0.60f, 0.60f, 0.60f, 1};

constexpr DistributionMode ScalarModes[] = {{.form = DistributionForm::Constant},
                                            {.form = DistributionForm::Range},
                                            {.form = DistributionForm::Curve}};
constexpr DistributionMode VectorModes[] = {
    {.form = DistributionForm::Constant},
    {.form = DistributionForm::Constant, .layout = DistributionLayout::PerChannel},
    {.form = DistributionForm::Range},
    {.form = DistributionForm::Range, .layout = DistributionLayout::PerChannel},
    {.form = DistributionForm::Curve},
    {.form = DistributionForm::Curve, .layout = DistributionLayout::PerChannel}};
constexpr DistributionMode ColorModes[] = {
    {.form = DistributionForm::Constant, .layout = DistributionLayout::Color},
    {.form = DistributionForm::Range, .layout = DistributionLayout::Color},
    {.form = DistributionForm::Curve, .layout = DistributionLayout::Color}};

struct SampleKey {
    float time;
    float value;
};

Result<void> AddKeys(TangentCurve& curve, Span<const SampleKey> keys, CurveInterp interp) noexcept {
    for (const SampleKey& key : keys) {
        auto added = curve.TryAddKey(key.time, key.value);
        if (!added) {
            return Result<void>::Failure(added.Error());
        }

        if (auto set = curve.TrySetKeyInterp(added.Value(), interp); !set) {
            return set;
        }
    }

    curve.AutoSetTangents();
    return Result<void>::Success();
}

constexpr SampleKey SizeKeys[] = {{0, 0.2f}, {1, 1.0f}, {2, 0.5f}, {3, 0.8f}, {4, 0}};
constexpr SampleKey RotationKeys[] = {{0, -0.6f}, {1.5f, 0.7f}, {4, -0.3f}};
constexpr SampleKey StateKeys[] = {{0, 0}, {0.5f, 0.4f}, {2.5f, -0.4f}, {3.5f, 0}};
// 노을색이다: 짙은 남색 → 주황 → 밝은 노랑 → 흰색.
constexpr SampleKey GradientRed[] = {{0, 0.02f}, {0.35f, 0.9f}, {0.7f, 1.0f}, {1, 1.0f}};
constexpr SampleKey GradientGreen[] = {{0, 0.02f}, {0.35f, 0.15f}, {0.7f, 0.7f}, {1, 1.0f}};
constexpr SampleKey GradientBlue[] = {{0, 0.2f}, {0.35f, 0.02f}, {0.7f, 0.1f}, {1, 1.0f}};
constexpr SampleKey GradientAlpha[] = {{0, 0}, {0.15f, 1}, {0.8f, 1}, {1, 0}};
constexpr SampleKey ScaleX[] = {{0, 0.1f}, {0.3f, 1}, {1, 0}};
constexpr SampleKey ScaleY[] = {{0, 0}, {0.6f, 0.8f}, {1, 0.4f}};
constexpr SampleKey ScaleZ[] = {{0, 1}, {1, 0.2f}};

} // namespace

CurveSampleData::CurveSampleData(Allocator& allocator) noexcept
    : sizeCurve(allocator), rotationCurve(allocator), stateCurve(allocator),
      size(allocator, sizeCurve, Loc("Gallery.Curves.Size", "Size"), SizeColor),
      rotation(allocator, rotationCurve, Loc("Gallery.Curves.Rotation", "Rotation"), RotationColor),
      state(allocator, stateCurve, Loc("Gallery.Curves.State", "State"), StateColor),
      gradientCurves{TangentCurve(allocator), TangentCurve(allocator), TangentCurve(allocator),
                     TangentCurve(allocator)},
      red(allocator, gradientCurves[0], Loc("Gallery.Curves.Red", "Red"), RedColor),
      green(allocator, gradientCurves[1], Loc("Gallery.Curves.Green", "Green"), GreenColor),
      blue(allocator, gradientCurves[2], Loc("Gallery.Curves.Blue", "Blue"), BlueColor),
      alpha(allocator, gradientCurves[3], Loc("Gallery.Curves.Alpha", "Alpha"), AlphaColor),
      valueChannels{{Invariant("Value"), {1, 1, 1, 1}}},
      axisChannels{
          {Invariant("X"), AxisColorX}, {Invariant("Y"), AxisColorY}, {Invariant("Z"), AxisColorZ}},
      colorChannels{{Loc("Gallery.Curves.Red", "Red"), RedColor},
                    {Loc("Gallery.Curves.Green", "Green"), GreenColor},
                    {Loc("Gallery.Curves.Blue", "Blue"), BlueColor},
                    {Loc("Gallery.Curves.Alpha", "Alpha"), AlphaColor}},
      lifetimeValue(allocator), velocityValue(allocator), scaleValue(allocator),
      tintValue(allocator), lifetime(allocator, lifetimeValue, valueChannels, ScalarModes),
      velocity(allocator, velocityValue, axisChannels, VectorModes),
      scale(allocator, scaleValue, axisChannels, VectorModes),
      tint(allocator, tintValue, colorChannels, ColorModes) {
}

Result<void> CurveSampleData::Fill() noexcept {
    struct Keys {
        TangentCurve& curve;
        Span<const SampleKey> keys;
        CurveInterp interp;
    };
    const Keys all[] = {{sizeCurve, SizeKeys, CurveInterp::Cubic},
                        {rotationCurve, RotationKeys, CurveInterp::Cubic},
                        {stateCurve, StateKeys, CurveInterp::Constant},
                        {gradientCurves[0], GradientRed, CurveInterp::Linear},
                        {gradientCurves[1], GradientGreen, CurveInterp::Linear},
                        {gradientCurves[2], GradientBlue, CurveInterp::Linear},
                        {gradientCurves[3], GradientAlpha, CurveInterp::Linear},
                        {scaleValue.curves[0], ScaleX, CurveInterp::Cubic},
                        {scaleValue.curves[1], ScaleY, CurveInterp::Cubic},
                        {scaleValue.curves[2], ScaleZ, CurveInterp::Linear},
                        {tintValue.curves[0], GradientRed, CurveInterp::Linear},
                        {tintValue.curves[1], GradientGreen, CurveInterp::Linear},
                        {tintValue.curves[2], GradientBlue, CurveInterp::Linear},
                        {tintValue.curves[3], GradientAlpha, CurveInterp::Linear}};
    for (const Keys& keys : all) {
        if (auto added = AddKeys(keys.curve, keys.keys, keys.interp); !added) {
            return added;
        }
    }

    lifetimeValue.mode = {.form = DistributionForm::Range};
    lifetimeValue.constants[0][0] = 0.5;
    lifetimeValue.constants[1][0] = 2;
    velocityValue.mode = {.form = DistributionForm::Constant,
                          .layout = DistributionLayout::PerChannel};
    velocityValue.constants[0][0] = 10;
    velocityValue.constants[0][2] = 250;
    scaleValue.mode = {.form = DistributionForm::Curve, .layout = DistributionLayout::PerChannel};
    tintValue.mode = {.form = DistributionForm::Curve, .layout = DistributionLayout::Color};
    return Result<void>::Success();
}

} // namespace rocks::ui::gallery
