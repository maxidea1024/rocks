#include "PlumeColorExpected.h"

#include <Base/InitializerList.h>
#include <Plume/PlumeEngineScriptIds.h>
#include <Plume/PlumeEngineTypes.h>
#include <Plume/PlumeLibraryEnums.h>
#include <TestSupport/Test.h>

// PU4f2d2 색 라이브러리 함수 시험이다(Docs/Design/Plume/06-ScriptGraphAndCompile/
// 06.12.17-InitializeParticle.ko.md "PU4f2d2 색 함수"): Hue Shift Linear Color(Hue 0·¼·−½, 음수
// Saturation·Value, Value 0), RGBToHSV(최대 성분 R·G·B, 동점 셋, 회색, 검정, 음수 성분, 작은 Δ로
// Select 사슬 차례, NaN·무한대), HSVToRGB(Use Input 둘·범위 밖 × Hue 0·⅓·0.6·0.9·범위 밖·NaN,
// saturate 경계, 자르지 않는 S·V, 고르지 않은 쪽 값 무시, 잇지 않은 optional 입력은 피호출 기본값),
// 행마다 다른 입력, 두 변환의 왕복. 기대값은 VM 규칙(7.12절)으로 그래프·코드 노드와 같은 차례로
// 계산한 bit이고, Hue Shift의 sin·cos는 같은 시스템 probe의 bit다 (PUD104).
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
// 받는다(UE bDefaultValueIsIgnored — 6.12.7절 optional 규칙).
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

// 조용한 NaN·양의 무한대다(정의역 밖 입력 — 동작을 고정한다).
constexpr float ColorQuietNaN = platform::BitCast<float>(0x7FC00000u);
constexpr float ColorInfinity = platform::BitCast<float>(0x7F800000u);
// VM 나눗셈 보호 문턱(1e−8)보다 작은 0 아닌 Δ다: Hue 식 셋이 0·120·240이 되어 Select 사슬 차례가
// 결과를 가른다(동점은 갈래마다 값이 같아 차례를 가리지 못한다).
constexpr float ColorTinyDelta = 2.0e-9f;

constexpr usize RgbToHsvCases = 15;
const ColorValue RgbToHsvTable[RgbToHsvCases] = {
    // 최대 성분 R·G·B.
    {{0.8f, 0.4f, 0.2f, 0.7f}},
    {{0.1f, 0.9f, 0.3f, 1.0f}},
    {{0.2f, 0.3f, 0.6f, 0.5f}},
    // R 최대이고 G < B(fmod가 음수 Hue를 감싼다).
    {{0.9f, 0.1f, 0.5f, 1.0f}},
    // R·G 동점(갈래와 무관하게 같은 값 — 차례는 작은 Δ 경우가 고정한다).
    {{0.5f, 0.5f, 0.1f, 1.0f}},
    // 회색(Δ = 0 — Hue·Saturation 0. VM 나눗셈 보호 때문에 바깥 Select 없이도 같은 값이다).
    {{0.4f, 0.4f, 0.4f, 1.0f}},
    // 검정(M = 0).
    {{0.0f, 0.0f, 0.0f, 0.0f}},
    // 음수 성분.
    {{-0.2f, 0.3f, 0.1f, 1.0f}},
    // R 최대이고 G = B(fmod(360, 360) = 0 — Hue가 1이 아니라 0).
    {{0.9f, 0.3f, 0.3f, 1.0f}},
    // G·B 동점 최대.
    {{0.3f, 0.9f, 0.9f, 1.0f}},
    // 작은 Δ: R·G 최대(R 갈래 0), G·B 최대(G 갈래 ⅓), R·B 최대(R 갈래 0).
    {{ColorTinyDelta, ColorTinyDelta, 0.0f, 1.0f}},
    {{0.0f, ColorTinyDelta, ColorTinyDelta, 1.0f}},
    {{ColorTinyDelta, 0.0f, ColorTinyDelta, 1.0f}},
    // NaN 성분(max·min은 NaN이면 b), 무한대 성분(Saturation = ∞ ÷ ∞ = NaN).
    {{ColorQuietNaN, 0.5f, 0.2f, 1.0f}},
    {{ColorInfinity, 0.0f, 0.0f, 1.0f}},
};

constexpr usize HsvToRgbCases = 16;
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
    // Hue를 감싸지 않는다(1.5·−0.25·1은 HueToRGB가 그대로 받는다), saturate 경계(⅙ — 0·1이 정확),
    // Saturation·Value를 자르지 않는다(2·−0.5), NaN Hue는 saturate가 0으로 만든다.
    {0, {{1.5f, 1.0f, 1.0f, 1.0f}}, {{0.5f, 0.2f, 0.3f, 0.4f}}, false},
    {0, {{-0.25f, 1.0f, 1.0f, 1.0f}}, {{0.5f, 0.2f, 0.3f, 0.4f}}, false},
    {0, {{1.0f, 1.0f, 1.0f, 1.0f}}, {{0.5f, 0.2f, 0.3f, 0.4f}}, false},
    {0, {{1.0f / 6.0f, 0.5f, 0.8f, 1.0f}}, {{0.5f, 0.2f, 0.3f, 0.4f}}, false},
    {0, {{0.5f, 2.0f, -0.5f, 1.0f}}, {{0.5f, 0.2f, 0.3f, 0.4f}}, false},
    {0, {{ColorQuietNaN, 0.5f, 0.8f, 1.0f}}, {{0.5f, 0.2f, 0.3f, 0.4f}}, false},
    // 범위 밖 Use Input은 첫 경우(Hsv)다(UE Select — 첫 값을 두고 맞는 경우만 덮는다).
    {2, {{0.9f, 0.5f, 0.8f, 1.0f}}, {{0.2f, 0.4f, 0.6f, 0.8f}}, true},
    {-1, {{0.9f, 0.5f, 0.8f, 1.0f}}, {{0.2f, 0.4f, 0.6f, 0.8f}}, true},
};
// 행마다 다른 입력(Engine.ExecIndex 코드 노드)이다: 접히지 않는 실행 길. RGB는 R = 0.2 + 행 × 0.3
// (G 최대 → R·G 동점 → R 최대), HSV는 Hue = 행 × 0.3.
constexpr StringView ColorRowRgbCode = "C.r = 0.2 + Index * 0.3; C.g = 0.5; C.b = 0.1; C.a = 1.0;";
constexpr StringView ColorRowHsvCode = "C.r = Index * 0.3; C.g = 0.75; C.b = 0.5; C.a = 1.0;";
constexpr float ColorRowBase = 0.2f;
constexpr float ColorRowStep = 0.3f;
// HSVToRGB 따로 넣는 넷의 피호출 기본값이다(UE 그래프 Hue −1, Saturation·Value·Alpha 1).
const ColorValue HsvSeparateDefaults{{-1.0f, 1.0f, 1.0f, 1.0f}};
constexpr StringView HsvSeparatePins[ColorChannels] = {"Hue", "Saturation", "Value", "Alpha"};

// 왕복 시험 색이다(범위 안, 최대 성분과 Hue 구간이 다르다).
constexpr usize RoundTripCases = 5;
const ColorValue RoundTripTable[RoundTripCases] = {
    {{0.8f, 0.4f, 0.2f, 0.7f}}, {{0.1f, 0.9f, 0.3f, 1.0f}},   {{0.2f, 0.3f, 0.6f, 0.5f}},
    {{0.9f, 0.1f, 0.5f, 1.0f}}, {{0.25f, 0.75f, 0.5f, 0.0f}},
};

constexpr usize ColorCallCapacity = 16;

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

// 기대값이 NaN이면 실행 값도 NaN, 아니면 bit까지 같은가(NaN payload는 연산 경로마다 다를 수 있다).
bool ColorSame(float actual, float expected) noexcept {
    if (expected != expected) {
        return actual != actual;
    }

    return plume_compiler_test::FloatBits(actual) == plume_compiler_test::FloatBits(expected);
}

// 행 row의 결과 name 성분 count개가 expected와 같은가(ColorSame).
bool ColorRowIs(BenchExecution& run, StringView name, usize row, const float* expected,
                usize count) noexcept {
    for (usize component = 0; component < count; ++component) {
        const float actual = run.particleSpawn.OutFloat(name, static_cast<uint32>(component), row);
        if (!ColorSame(actual, expected[component])) {
            return false;
        }
    }

    return true;
}

// 모든 행의 결과 name 성분 count개가 expected와 같은가(저장 값 입력).
bool ColorRowsAre(BenchExecution& run, StringView name, const float* expected,
                  usize count) noexcept {
    for (usize row = 0; row < BenchRows; ++row) {
        if (!ColorRowIs(run, name, row, expected, count)) {
            return false;
        }
    }

    return true;
}

bool ColorIs(BenchExecution& run, StringView name, const ColorValue& expected) noexcept {
    return ColorRowsAre(run, name, expected.v, ColorChannels);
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
                CHECK(ColorRowsAre(run, hueNames[index], &expected.v[0], 1));
                CHECK(ColorRowsAre(run, saturationNames[index], &expected.v[1], 1));
                CHECK(ColorRowsAre(run, valueNames[index], &expected.v[2], 1));
                CHECK(ColorRowsAre(run, alphaNames[index], &expected.v[3], 1));
            }
        });
    // UE 의미 고정: R·G 동점은 60도, 회색·검정은 Hue·Saturation 0, 음수 성분은 그대로 계산한다(최대
    // G = 0.3, Saturation = Δ ÷ M = 0.5 ÷ 0.3). Select 사슬 차례 R → G → B는 작은 Δ가 고정한다.
    const ColorValue tie = RgbToHsvOf(RgbToHsvTable[4]);
    CHECK(tie.v[0] == VmDiv(60.0f, ColorFullTurnDegrees));
    CHECK(RgbToHsvOf(RgbToHsvTable[8]).v[0] == 0.0f);
    CHECK(RgbToHsvOf(RgbToHsvTable[10]).v[0] == 0.0f);
    CHECK(RgbToHsvOf(RgbToHsvTable[11]).v[0] ==
          VmDiv(ColorGreenStartDegrees, ColorFullTurnDegrees));
    CHECK(RgbToHsvOf(RgbToHsvTable[12]).v[0] == 0.0f);
    const ColorValue infinite = RgbToHsvOf(RgbToHsvTable[14]);
    CHECK(infinite.v[0] == 0.0f && infinite.v[1] != infinite.v[1] &&
          infinite.v[2] == ColorInfinity);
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
                const ColorValue expected = HsvToRgbOf(test.useInput == 1 ? separate : test.hsv);
                CHECK(ColorIs(run, targets[index], expected));
            }
        });
    // UE 의미 고정: Hue 0·1·1.5는 빨강(감싸지 않아도 HueToRGB 식이 같은 색), 알파는 고른 쪽 값,
    // NaN Hue는 회색 (1 − S) × V다.
    for (const usize index : {usize{0}, usize{8}, usize{10}}) {
        const ColorValue red = HsvToRgbOf(HsvToRgbTable[index].hsv);
        CHECK(red.v[0] == 1.0f && red.v[1] == 0.0f && red.v[2] == 0.0f && red.v[3] == 1.0f);
    }

    const ColorValue nanHue = HsvToRgbOf(HsvToRgbTable[13].hsv);
    CHECK(nanHue.v[0] == nanHue.v[1] && nanHue.v[1] == nanHue.v[2] &&
          nanHue.v[0] == ((0.0f - 1.0f) * 0.5f + 1.0f) * 0.8f);
}

TEST(PlumeCook_ColorRows) {
    // 행마다 다른 입력은 상수 접기를 지나지 않는다(실행 중 Select·비교 — 행마다 갈래가 다르다).
    BenchWithProbes(
        false,
        [&](BenchFunctionEmitter& function) {
            const Guid rgb = function.RowCode(ColorRowRgbCode, {{"C", "color"}});
            const Guid forward = RgbToHsvCall(function, "RowsToHsv");
            function.emitter.doc.Connect(rgb, "C", forward, "RGB");
            function.spawn.Store(forward, "HSV", "Particles.RowHsv", "color");
            const Guid hsv = function.RowCode(ColorRowHsvCode, {{"C", "color"}});
            const Guid back = HsvToRgbCall(function, "RowsToRgb");
            function.SetInt(back, "Use Input", 0);
            function.emitter.doc.Connect(hsv, "C", back, "HSV");
            function.spawn.Store(back, "RGB", "Particles.RowRgb", "color");
        },
        [](FunctionProbes&) {},
        [&](BenchExecution& run) {
            for (usize row = 0; row < BenchRows; ++row) {
                const float scaled = static_cast<float>(row) * ColorRowStep;
                const ColorValue rgb{{ColorRowBase + scaled, 0.5f, 0.1f, 1.0f}};
                const ColorValue hsv{{scaled, 0.75f, 0.5f, 1.0f}};
                CHECK(ColorRowIs(run, "Particles.RowHsv", row, RgbToHsvOf(rgb).v, ColorChannels));
                CHECK(ColorRowIs(run, "Particles.RowRgb", row, HsvToRgbOf(hsv).v, ColorChannels));
            }
        });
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
