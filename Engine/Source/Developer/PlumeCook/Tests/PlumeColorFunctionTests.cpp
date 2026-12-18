#include "PlumeColorExpected.h"

#include <Base/InitializerList.h>
#include <Plume/PlumeEngineScriptIds.h>
#include <Plume/PlumeEngineTypes.h>
#include <Plume/PlumeLibraryEnums.h>
#include <TestSupport/Test.h>

// PU4f2d2 색 라이브러리 함수 시험이다(Docs/Design/Plume/06-ScriptGraphAndCompile/
// 06.12.17-InitializeParticle.ko.md "PU4f2d2 색 함수"): Hue Shift Linear Color(Hue 0·¼·−½, 음수
// Saturation·Value, Value 0), RGBToHSV(최대 성분 R·G·B, 동점, 회색, 검정, 음수 성분), HSVToRGB(Use
// Input 둘 × Hue 0·⅓·0.6·0.9, 고르지 않은 쪽 값 무시, 잇지 않은 optional 입력은 피호출 기본값)와 두
// 변환의 왕복. 기대값은 VM 규칙(7.12절)으로 그래프·코드 노드와 같은 차례로 계산한 bit이고, Hue
// Shift의 sin·cos는 같은 시스템 probe의 bit다 (PUD104).
namespace rocks::plume_cook_test {

namespace {

// 왕복 시험의 허용 오차다(범위 안 색 — 06.12.17절 시험 항목).
constexpr float ColorRoundTripTolerance = 1.0e-5f;

// Hue Shift 한 경우다(UE 기본값: 흰색, Hue 0, Saturation 1, Value 1).
struct HueShiftCase {
    ColorValue color{{1.0f, 1.0f, 1.0f, 1.0f}};
    float hue = 0.0f;
    float saturation = 1.0f;
    float value = 1.0f;
};

// HSVToRGB 한 경우다: Use Input, HSV 색 입력, 따로 넣는 (Hue, Saturation, Value, Alpha). 따로 넣는
// 넷은 optional 입력이라 linked면 연산 노드로 잇고, 아니면 호출 핀 저장 값만 두어 피호출 기본값을
// 받는다(UE bDefaultValueIsIgnored — PUD65).
struct HsvToRgbCase {
    int32 useInput = 0;
    ColorValue hsv;
    ColorValue separate;
    bool linked = false;
};

constexpr usize HueShiftCases = 6;
const HueShiftCase HueShiftTable[HueShiftCases] = {
    {{{0.8f, 0.4f, 0.2f, 0.5f}}, 0.0f, 1.0f, 1.0f},
    {{{0.8f, 0.4f, 0.2f, 0.5f}}, 0.25f, 1.0f, 1.0f},
    {{{0.8f, 0.4f, 0.2f, 0.5f}}, -0.5f, 0.6f, 1.5f},
    // 음수 Saturation·Value는 max(·, 0)으로 0이 된다.
    {{{0.3f, 0.9f, 0.1f, 1.0f}}, 0.4f, -1.0f, 1.0f},
    {{{0.3f, 0.9f, 0.1f, 1.0f}}, 0.4f, 1.0f, -2.0f},
    {{{0.3f, 0.9f, 0.1f, 1.0f}}, 0.7f, 1.0f, 0.0f},
};

constexpr usize RgbToHsvCases = 8;
const ColorValue RgbToHsvTable[RgbToHsvCases] = {
    // 최대 성분 R·G·B.
    {{0.8f, 0.4f, 0.2f, 0.7f}},
    {{0.1f, 0.9f, 0.3f, 1.0f}},
    {{0.2f, 0.3f, 0.6f, 0.5f}},
    // R 최대이고 G < B(fmod가 음수 Hue를 감싼다).
    {{0.9f, 0.1f, 0.5f, 1.0f}},
    // R·G 동점(R 갈래가 먼저다).
    {{0.5f, 0.5f, 0.1f, 1.0f}},
    // 회색(Δ = 0 — Hue·Saturation 0, 세 Hue 식은 VM 나눗셈 0).
    {{0.4f, 0.4f, 0.4f, 1.0f}},
    // 검정(M = 0).
    {{0.0f, 0.0f, 0.0f, 0.0f}},
    // 음수 성분.
    {{-0.2f, 0.3f, 0.1f, 1.0f}},
};

constexpr usize HsvToRgbCases = 8;
const HsvToRgbCase HsvToRgbTable[HsvToRgbCases] = {
    // Use Input = Hsv: HSV 색 입력을 쓰고 따로 넣는 값은 무시한다.
    {0, {{0.0f, 1.0f, 1.0f, 1.0f}}, {{0.5f, 0.2f, 0.3f, 0.4f}}, true},
    {0, {{1.0f / 3.0f, 1.0f, 1.0f, 0.5f}}, {{0.5f, 0.2f, 0.3f, 0.4f}}, true},
    {0, {{0.9f, 0.5f, 0.8f, 1.0f}}, {{0.5f, 0.2f, 0.3f, 0.4f}}, false},
    // Use Input = HueSaturationValueAlpha: 따로 넣는 값을 쓰고 HSV 색은 무시한다.
    {1, {{0.5f, 0.5f, 0.5f, 0.5f}}, {{0.0f, 1.0f, 1.0f, 1.0f}}, true},
    {1, {{0.5f, 0.5f, 0.5f, 0.5f}}, {{1.0f / 3.0f, 0.25f, 0.6f, 0.75f}}, true},
    {1, {{0.5f, 0.5f, 0.5f, 0.5f}}, {{0.9f, 0.5f, 0.8f, 0.25f}}, true},
    {1, {{0.5f, 0.5f, 0.5f, 0.5f}}, {{0.6f, 0.75f, 0.5f, 0.5f}}, true},
    // 잇지 않은 optional 넷은 호출 핀 저장 값을 버리고 피호출 기본값(−1, 1, 1, 1)을 쓴다.
    {1, {{0.5f, 0.5f, 0.5f, 0.5f}}, {{0.9f, 0.5f, 0.8f, 0.25f}}, false},
};
// HSVToRGB 따로 넣는 넷의 피호출 기본값이다(UE 그래프 Hue −1, Saturation·Value·Alpha 1).
const ColorValue HsvSeparateDefaults{{-1.0f, 1.0f, 1.0f, 1.0f}};
constexpr StringView HsvSeparatePins[ColorChannels] = {"Hue", "Saturation", "Value", "Alpha"};

// 왕복 시험 색이다(범위 안, 최대 성분과 Hue 구간이 다르다).
constexpr usize RoundTripCases = 5;
const ColorValue RoundTripTable[RoundTripCases] = {
    {{0.8f, 0.4f, 0.2f, 0.7f}}, {{0.1f, 0.9f, 0.3f, 1.0f}},   {{0.2f, 0.3f, 0.6f, 0.5f}},
    {{0.9f, 0.1f, 0.5f, 1.0f}}, {{0.25f, 0.75f, 0.5f, 0.0f}},
};

constexpr usize ColorCallCapacity = 8;

void ColorSet(BenchFunctionEmitter& function, Guid call, StringView pin,
              const ColorValue& color) noexcept {
    function.SetFloats(call, pin, color.v, ColorChannels);
}

Guid HueShiftCall(BenchFunctionEmitter& function, StringView name,
                  const HueShiftCase& test) noexcept {
    const Guid call = function.Call(
        name, PlumeEngineScriptHueShiftLinearColorId,
        {{"LinearColor", "color"}, {"Hue", "float"}, {"Saturation", "float"}, {"Value", "float"}},
        {{"NewOutput", "color"}});
    ColorSet(function, call, "LinearColor", test.color);
    function.SetFloat(call, "Hue", test.hue);
    function.SetFloat(call, "Saturation", test.saturation);
    function.SetFloat(call, "Value", test.value);
    return call;
}

Guid RgbToHsvCall(BenchFunctionEmitter& function, StringView name) noexcept {
    return function.Call(name, PlumeEngineScriptRGBToHSVId, {{"RGB", "color"}},
                         {{"HSV", "color"},
                          {"Hue", "float"},
                          {"Saturation", "float"},
                          {"Value", "float"},
                          {"Alpha", "float"}});
}

Guid HsvToRgbCall(BenchFunctionEmitter& function, StringView name) noexcept {
    return function.Call(name, PlumeEngineScriptHSVToRGBId,
                         {{"Use Input", PlumeHsvToRgbInputTypeName},
                          {"HSV", "color"},
                          {"Hue", "float"},
                          {"Saturation", "float"},
                          {"Value", "float"},
                          {"Alpha", "float"}},
                         {{"RGB", "color"}});
}

// HSVToRGB의 optional 입력 하나를 채운다: linked면 Numeric::Add(value, 0) 결과를 잇고, 아니면 호출
// 핀 저장 값만 둔다(번역기가 버린다).
void HsvSeparateSet(BenchFunctionEmitter& function, Guid call, StringView pin, float value,
                    bool linked) noexcept {
    if (!linked) {
        function.SetFloat(call, pin, value);
        return;
    }

    const Guid source = function.Op("Numeric::Add", {{"A", "float"}, {"B", "float"}});
    function.SetFloat(source, "A", value);
    function.SetFloat(source, "B", 0.0f);
    function.emitter.doc.Connect(source, "Result", call, pin);
}

// 모든 행의 color 결과 name이 expected와 bit까지 같은가.
bool ColorIs(BenchExecution& run, StringView name, const ColorValue& expected) noexcept {
    return BenchFloatsAre(run, name, expected.v, ColorChannels);
}

} // namespace

TEST(PlumeCook_ColorHueShift) {
    const BenchNumberedNames<ColorCallCapacity> calls("Shift");
    const BenchNumberedNames<ColorCallCapacity> targets("Particles.Shift");
    ColorValue expected[HueShiftCases];
    BenchWithProbes(
        false,
        [&](BenchFunctionEmitter& function) {
            for (usize index = 0; index < HueShiftCases; ++index) {
                const Guid call = HueShiftCall(function, calls[index], HueShiftTable[index]);
                function.spawn.Store(call, "NewOutput", targets[index], "color");
            }
        },
        [&](FunctionProbes& probes) {
            for (usize index = 0; index < HueShiftCases; ++index) {
                const HueShiftCase& test = HueShiftTable[index];
                expected[index] =
                    HueShiftOf(test.color, test.hue, test.saturation, test.value, probes);
            }
        },
        [&](BenchExecution& run) {
            for (usize index = 0; index < HueShiftCases; ++index) {
                CHECK(ColorIs(run, targets[index], expected[index]));
            }
        });
    // UE 의미 고정: Value 0은 검정이고 알파는 그대로다.
    CHECK(expected[5].v[0] == 0.0f && expected[5].v[1] == 0.0f && expected[5].v[2] == 0.0f);
    CHECK(expected[5].v[3] == 1.0f);
}

TEST(PlumeCook_ColorRgbToHsv) {
    const BenchNumberedNames<ColorCallCapacity> calls("ToHsv");
    const BenchNumberedNames<ColorCallCapacity> hsvNames("Particles.Hsv");
    const BenchNumberedNames<ColorCallCapacity> hueNames("Particles.Hue");
    const BenchNumberedNames<ColorCallCapacity> saturationNames("Particles.Saturation");
    const BenchNumberedNames<ColorCallCapacity> valueNames("Particles.Value");
    const BenchNumberedNames<ColorCallCapacity> alphaNames("Particles.Alpha");
    BenchWithProbes(
        false,
        [&](BenchFunctionEmitter& function) {
            for (usize index = 0; index < RgbToHsvCases; ++index) {
                const Guid call = RgbToHsvCall(function, calls[index]);
                ColorSet(function, call, "RGB", RgbToHsvTable[index]);
                function.spawn.Store(call, "HSV", hsvNames[index], "color");
                function.spawn.Store(call, "Hue", hueNames[index], "float");
                function.spawn.Store(call, "Saturation", saturationNames[index], "float");
                function.spawn.Store(call, "Value", valueNames[index], "float");
                function.spawn.Store(call, "Alpha", alphaNames[index], "float");
            }
        },
        [](FunctionProbes&) {},
        [&](BenchExecution& run) {
            for (usize index = 0; index < RgbToHsvCases; ++index) {
                const ColorValue expected = RgbToHsvOf(RgbToHsvTable[index]);
                CHECK(ColorIs(run, hsvNames[index], expected));
                CHECK(BenchFloatsAre(run, hueNames[index], &expected.v[0], 1));
                CHECK(BenchFloatsAre(run, saturationNames[index], &expected.v[1], 1));
                CHECK(BenchFloatsAre(run, valueNames[index], &expected.v[2], 1));
                CHECK(BenchFloatsAre(run, alphaNames[index], &expected.v[3], 1));
            }
        });
    // UE 의미 고정: R·G 동점은 R 갈래(Hue = (G − B)/Δ × 60 = 60도), 회색·검정은 Hue·Saturation 0,
    // 음수 성분은 그대로 계산한다(최대 G = 0.3, Saturation = Δ ÷ M = 0.5 ÷ 0.3).
    const ColorValue tie = RgbToHsvOf(RgbToHsvTable[4]);
    CHECK(tie.v[0] == VmDiv(60.0f, ColorFullTurnDegrees));
    const ColorValue gray = RgbToHsvOf(RgbToHsvTable[5]);
    CHECK(gray.v[0] == 0.0f && gray.v[1] == 0.0f && gray.v[2] == 0.4f);
    const ColorValue black = RgbToHsvOf(RgbToHsvTable[6]);
    CHECK(black.v[0] == 0.0f && black.v[1] == 0.0f && black.v[2] == 0.0f);
    const ColorValue negative = RgbToHsvOf(RgbToHsvTable[7]);
    CHECK(negative.v[2] == 0.3f && 1.0f < negative.v[1]);
}

TEST(PlumeCook_ColorHsvToRgb) {
    const BenchNumberedNames<ColorCallCapacity> calls("ToRgb");
    const BenchNumberedNames<ColorCallCapacity> targets("Particles.Rgb");
    BenchWithProbes(
        false,
        [&](BenchFunctionEmitter& function) {
            for (usize index = 0; index < HsvToRgbCases; ++index) {
                const HsvToRgbCase& test = HsvToRgbTable[index];
                const Guid call = HsvToRgbCall(function, calls[index]);
                function.SetInt(call, "Use Input", test.useInput);
                ColorSet(function, call, "HSV", test.hsv);
                for (usize channel = 0; channel < ColorChannels; ++channel) {
                    HsvSeparateSet(function, call, HsvSeparatePins[channel],
                                   test.separate.v[channel], test.linked);
                }

                function.spawn.Store(call, "RGB", targets[index], "color");
            }
        },
        [](FunctionProbes&) {},
        [&](BenchExecution& run) {
            for (usize index = 0; index < HsvToRgbCases; ++index) {
                const HsvToRgbCase& test = HsvToRgbTable[index];
                const ColorValue& separate = test.linked ? test.separate : HsvSeparateDefaults;
                const ColorValue expected = HsvToRgbOf(test.useInput == 0 ? test.hsv : separate);
                CHECK(ColorIs(run, targets[index], expected));
            }
        });
    // UE 의미 고정: Hue 0은 빨강, 알파는 고른 쪽 값이다.
    const ColorValue red = HsvToRgbOf(HsvToRgbTable[0].hsv);
    CHECK(red.v[0] == 1.0f && red.v[1] == 0.0f && red.v[2] == 0.0f && red.v[3] == 1.0f);
}

TEST(PlumeCook_ColorRoundTrip) {
    // RGBToHSV의 HSV를 HSVToRGB(Use Input = Hsv)에 이어 원래 색으로 돌아오는가.
    const BenchNumberedNames<ColorCallCapacity> toHsv("ToHsv");
    const BenchNumberedNames<ColorCallCapacity> toRgb("ToRgb");
    const BenchNumberedNames<ColorCallCapacity> targets("Particles.Back");
    BenchWithProbes(
        false,
        [&](BenchFunctionEmitter& function) {
            for (usize index = 0; index < RoundTripCases; ++index) {
                const Guid forward = RgbToHsvCall(function, toHsv[index]);
                ColorSet(function, forward, "RGB", RoundTripTable[index]);
                const Guid back = HsvToRgbCall(function, toRgb[index]);
                function.SetInt(back, "Use Input", 0);
                function.emitter.doc.Connect(forward, "HSV", back, "HSV");
                function.spawn.Store(back, "RGB", targets[index], "color");
            }
        },
        [](FunctionProbes&) {},
        [&](BenchExecution& run) {
            for (usize index = 0; index < RoundTripCases; ++index) {
                const ColorValue& original = RoundTripTable[index];
                const ColorValue expected = HsvToRgbOf(RgbToHsvOf(original));
                CHECK(ColorIs(run, targets[index], expected));
                for (usize channel = 0; channel < ColorChannels; ++channel) {
                    const float actual =
                        run.particleSpawn.OutFloat(targets[index], static_cast<uint32>(channel), 0);
                    const float difference = actual - original.v[channel];
                    CHECK(-ColorRoundTripTolerance <= difference &&
                          difference <= ColorRoundTripTolerance);
                }
            }
        });
}

} // namespace rocks::plume_cook_test
