#include "PlumeCurveModuleRig.h"
#include "PlumeUpdateExpected.h"

#include <Base/InitializerList.h>
#include <Plume/PlumeLibraryEnums.h>
#include <Plume/PlumeLibraryVisibility.h>
#include <Plume/PlumeModuleDependency.h>
#include <Plume/PlumeModuleDependencyConstraint.h>
#include <Plume/PlumeModuleDependencyType.h>
#include <Plume/PlumeModuleDependencyUsage.h>
#include <Plume/PlumeScriptVersion.h>
#include <Plume/PlumePortSourceKind.h>
#include <Plume/PlumeTypeRegistry.h>
#include <TestSupport/Test.h>

#include <stdio.h>

// PU4f4a 외형 모듈 golden이다(Docs/Design/Plume/06-ScriptGraphAndCompile/
// 06.12.21-UpdateAppearanceModules.ko.md "PU4f4a 시험"): 엔진 원본 Modules/Update/Color/ScaleColor·
// Size/ScaleSpriteSize·Orientation/SpriteRotationRate를 입자 갱신에 부르고 여러 프레임(BenchFrames)
// 돌려, 프레임마다 행의 Particles.Color·SpriteSize·SpriteRotation과 Transient 배율(시험이
// Particles. probe로 옮김)을 판독 식 차례로 계산한 값과 bit로 비교한다. 입자 생성은 행마다 다른
// 값을 쓴다(Engine.ExecIndex Select). 커브 모드는 PU8e3부터 컴파일되고, 값 golden(PU8e3b
// PlumeCurveModule_*)은 포트 실행 객체가 필요해 호스트로 돈다(PlumeCurveModuleRig.h).
namespace rocks::plume_cook_test {

namespace {

namespace pct = plume_compiler_test;

// 프레임 수다(Engine.DeltaTime 0.25).
constexpr usize ApFrames = 3;
// 한 갱신 사슬의 같은 모듈 호출 수 상한이다(Transient 누적 시험).
constexpr usize ApMaxCalls = 2;
constexpr StringView ApColorName = "Particles.Color";
constexpr StringView ApColorFactorName = "Transient.ParticleColorScaleFactor";
constexpr StringView ApColorFactorProbe = "Particles.ColorFactorProbe";
constexpr StringView ApSizeName = "Particles.SpriteSize";
constexpr StringView ApSizeFactorName = "Transient.SpriteSizeScaleFactor";
constexpr StringView ApSizeFactorProbe = "Particles.SizeFactorProbe";
constexpr StringView ApInitialSizeName = "Particles.Initial.SpriteSize";
constexpr StringView ApRotationName = "Particles.SpriteRotation";

// 호출 이름(입력 이름공간)과 그 입력 이름이다 — 호출마다 한 줄.
constexpr StringView ApColorCalls[ApMaxCalls] = {"ScaleColor", "ScaleColor001"};
constexpr StringView ApColorRgbNames[ApMaxCalls] = {"ScaleColor.Scale RGB",
                                                    "ScaleColor001.Scale RGB"};
constexpr StringView ApColorAlphaNames[ApMaxCalls] = {"ScaleColor.Scale Alpha",
                                                      "ScaleColor001.Scale Alpha"};
constexpr StringView ApColorRgbaNames[ApMaxCalls] = {"ScaleColor.Scale RGBA",
                                                     "ScaleColor001.Scale RGBA"};
constexpr StringView ApColorScaleNames[ApMaxCalls] = {"ScaleColor.Color Scale",
                                                      "ScaleColor001.Color Scale"};
constexpr StringView ApColorValueName = "ScaleColor.Color Value To Scale";
constexpr StringView ApSizeCalls[ApMaxCalls] = {"ScaleSpriteSize", "ScaleSpriteSize001"};
constexpr StringView ApSizeUniformNames[ApMaxCalls] = {"ScaleSpriteSize.Uniform Scale Factor",
                                                       "ScaleSpriteSize001.Uniform Scale Factor"};
constexpr StringView ApSizeFactorNames[ApMaxCalls] = {"ScaleSpriteSize.Scale Factor",
                                                      "ScaleSpriteSize001.Scale Factor"};
constexpr StringView ApRotationCall = "SpriteRotationRate";
constexpr StringView ApRotationRateName = "SpriteRotationRate.Rotation Rate";
constexpr StringView ApRotationDeltaName = "SpriteRotationRate.Delta Time";

// static 핀 이름이다.
constexpr StringView ApColorModePin = "Scale Mode";
constexpr StringView ApColorRgbPin = "ScaleRGB";
constexpr StringView ApColorAlphaPin = "ScaleA";
constexpr StringView ApColorRgbaPin = "ScaleRGBA";
constexpr StringView ApSizeModePin = "Scale Sprite Size Mode";

// 입자 생성이 행마다 쓰는 값이다(2의 거듭제곱이 아닌 값 — 곱의 반올림이 드러난다).
constexpr float ApColors[BenchRows * VmVector4] = {0.3f,  0.6f,  0.9f, 0.7f,  0.15f, 0.45f,
                                                   0.85f, 0.35f, 1.2f, 0.05f, 0.5f,  1.0f};
constexpr float ApSizes[BenchRows * VmVector2] = {12.5f, 30.0f, 7.3f, 9.1f, 100.0f, 3.3f};
constexpr float ApRotations[BenchRows] = {10.0f, -45.5f, 270.25f};
// 커브 경우의 행마다 색인(Particles.NormalizedAge)이다: 표본 격자에 맞지 않는 값과 범위 밖(LUT
// 끝 Clamp).
constexpr StringView ApAgeName = "Particles.NormalizedAge";
constexpr float ApCurveAges[BenchRows] = {0.137f, 1.25f, 0.871f};
// Scale Sprite Size 커브 배율 입력이다(호출 이름공간).
constexpr StringView ApUniformCurveScaleName = "ScaleSpriteSize.Uniform Curve Scale";
constexpr StringView ApNonUniformCurveScaleName = "ScaleSpriteSize.Non-Uniform Curve Scale";
constexpr float ApUniformCurveScale = 1.37f;
constexpr float ApNonUniformCurveScale[VmVector2] = {0.83f, 1.61f};

VmVec4 ApSpawnColor(usize row) noexcept {
    VmVec4 out;
    for (usize component = 0; component < VmVector4; ++component) {
        out.v[component] = ApColors[row * VmVector4 + component];
    }

    return out;
}

VmVec2 ApSpawnSize(usize row) noexcept {
    VmVec2 out;
    for (usize component = 0; component < VmVector2; ++component) {
        out.v[component] = ApSizes[row * VmVector2 + component];
    }

    return out;
}

// a와 b(성분 count개)가 bit로 다른가.
bool ApDiffers(const float* a, const float* b, usize count) noexcept {
    for (usize component = 0; component < count; ++component) {
        if (pct::FloatBits(a[component]) != pct::FloatBits(b[component])) {
            return true;
        }
    }

    return false;
}

Array<uint8> ApBytes(const float* values, usize count) noexcept {
    Array<uint8> bytes(pct::TestAllocator());
    for (usize component = 0; component < count; ++component) {
        const Array<uint8> next = pct::FloatBytes({values[component]});
        pct::Need(bytes.TryAppend(next.View()).IsOk(), "appearance bytes failed");
    }

    return bytes;
}

// 실행 run의 행 row에서 name(성분 count개)이 expected와 bit로 같은가. 다르면 stderr에 찍는다.
bool ApRowIs(pct::VmRun& run, StringView name, usize row, const float* expected, usize count,
             usize frame) noexcept {
    bool same = true;
    for (usize component = 0; component < count; ++component) {
        same = same && pct::FloatBits(run.OutFloat(name, static_cast<uint32>(component), row)) ==
                           pct::FloatBits(expected[component]);
    }

    if (!same) {
        fprintf(stderr, "%.*s frame %u row %u:", static_cast<int>(name.ByteCount()), name.Data(),
                static_cast<uint32>(frame), static_cast<uint32>(row));
        for (usize component = 0; component < count; ++component) {
            fprintf(stderr, " %.9g (expected %.9g)",
                    run.OutFloat(name, static_cast<uint32>(component), row), expected[component]);
        }

        fprintf(stderr, "\n");
    }

    return same;
}

// ---- Scale Color ----

// golden 경우다.
struct ApColorCase {
    ScaleColorCall calls[ApMaxCalls];
    usize count = 1;
    // 거짓이면 호출 노드의 static 핀에 값을 저장하지 않는다(모듈 기본값 — calls의 static도
    // 기본값이어야 한다).
    bool declareStatics = true;
    // 참이면 첫 호출의 Color Value To Scale을 value로 덮는다(아니면 Particles.Initial.Color).
    bool overrideValue = false;
    VmVec4 value{{0.62f, 1.7f, 0.21f, 0.33f}};
};

// 호출 index의 입력 override다(모듈 기본값과 다른 값만 쓴다).
void ApColorInputs(BenchChain& update, usize index, const ScaleColorCall& call) noexcept {
    const ScaleColorCall base;
    if (ApDiffers(call.rgb.v, base.rgb.v, VmVector3)) {
        update.Write(ApColorRgbNames[index], "vec3", ApBytes(call.rgb.v, VmVector3));
    }

    if (ApDiffers(&call.alpha, &base.alpha, 1)) {
        update.Write(ApColorAlphaNames[index], "float", pct::FloatBytes({call.alpha}));
    }

    if (ApDiffers(call.rgba.v, base.rgba.v, VmVector4)) {
        update.Write(ApColorRgbaNames[index], "vec4", ApBytes(call.rgba.v, VmVector4));
    }

    if (ApDiffers(call.colorScale.v, base.colorScale.v, VmVector4)) {
        update.Write(ApColorScaleNames[index], "color", ApBytes(call.colorScale.v, VmVector4));
    }
}

// Scale Color 호출 노드다(declareStatics면 static 넷을 저장한다).
Guid ApColorCall(BenchFunctionEmitter& function, usize index, const ScaleColorCall& call,
                 bool declareStatics) noexcept {
    if (!declareStatics) {
        const ScaleColorCall base;
        pct::Need(call.mode == base.mode && call.scaleRgb && call.scaleA && call.scaleRgba,
                  "scale color case without statics expects defaults");
        // 핀은 두되 저장 값이 없다(피호출 static 기본값 — 6.12.7절 PUD65. 핀이 아예 없으면
        // StaticSwitch는 0이다).
        return function.Call(ApColorCalls[index], PlumeEngineScriptScaleColorId,
                             {{"Source", "parameterMap"},
                              {ApColorModePin, "int", true},
                              {ApColorRgbPin, "bool", true},
                              {ApColorAlphaPin, "bool", true},
                              {ApColorRgbaPin, "bool", true}},
                             {{"Dest", "parameterMap"}});
    }

    const Guid node = function.Call(ApColorCalls[index], PlumeEngineScriptScaleColorId,
                                    {{"Source", "parameterMap"},
                                     {ApColorModePin, "int", true},
                                     {ApColorRgbPin, "bool", true},
                                     {ApColorAlphaPin, "bool", true},
                                     {ApColorRgbaPin, "bool", true}},
                                    {{"Dest", "parameterMap"}});
    function.SetInt(node, ApColorModePin, call.mode);
    function.SetBool(node, ApColorRgbPin, call.scaleRgb);
    function.SetBool(node, ApColorAlphaPin, call.scaleA);
    function.SetBool(node, ApColorRgbaPin, call.scaleRgba);
    return node;
}

void ApColorBuild(BenchFunctionEmitter& function, const ApColorCase& test) noexcept {
    BenchWriteRows(function, ApColorName, "color", ApColors, VmVector4);
    BenchChain& update = function.update;
    if (test.overrideValue) {
        update.Write(ApColorValueName, "color", ApBytes(test.value.v, VmVector4));
    }

    for (usize index = 0; index < test.count; ++index) {
        ApColorInputs(update, index, test.calls[index]);
        update.Then(ApColorCall(function, index, test.calls[index], test.declareStatics));
    }

    update.Copy(ApColorFactorName, ApColorFactorProbe, "color");
}

// 행 row의 기대 값이다(호출 차례로 k를 넘긴다 — 둘째 호출의 Color Value To Scale은 초기 색).
ScaleColorResult ApColorExpected(const ApColorCase& test, usize row) noexcept {
    ScaleColorResult result{AppearanceWhite, ApSpawnColor(row)};
    for (usize index = 0; index < test.count; ++index) {
        const VmVec4 value = index == 0 && test.overrideValue ? test.value : ApSpawnColor(row);
        result = ScaleColorOf(test.calls[index], result.factor, value);
    }

    return result;
}

void ApColorCheck(const ApColorCase& test) noexcept {
    ModuleBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.ImportAll());
    BenchFunctionEmitter function(bench);
    ApColorBuild(function, test);
    BenchFunctionCompile compiled(function, false);
    REQUIRE(compiled.Clean());

    usize visited = 0;
    bool rowsMatch = true;
    const auto prepare = [](usize, pct::VmRun&) noexcept {};
    // 갱신은 프레임마다 초기 색에서 다시 곱한다(누적하지 않는다) — 프레임마다 같은 기대 값이다.
    const auto visit = [&](usize frame, pct::VmRun& run, usize alive) noexcept {
        visited = frame + 1;
        rowsMatch = rowsMatch && alive == BenchRows;
        for (usize row = 0; row < alive; ++row) {
            const ScaleColorResult expected = ApColorExpected(test, row);
            rowsMatch =
                ApRowIs(run, ApColorName, row, expected.color.v, VmVector4, frame) && rowsMatch;
            rowsMatch =
                ApRowIs(run, ApColorFactorProbe, row, expected.factor.v, VmVector4, frame) &&
                rowsMatch;
        }
    };

    BenchFrames(compiled.compiled.data, BenchValues, ApFrames, prepare, visit);
    CHECK(rowsMatch);
    CHECK(visited == ApFrames);
}

// ---- Scale Sprite Size ----

struct ApSizeCase {
    ScaleSpriteSizeCall calls[ApMaxCalls];
    usize count = 1;
    // 거짓이면 입자 생성이 Particles.SpriteSize를 쓰지 않는다(초기 크기 Binding을 읽을 수 없어
    // 컴파일 오류 — PlumeCook_ScaleSpriteSizeNeedsSpawnSize).
    bool spawnSize = true;
};

void ApSizeBuild(BenchFunctionEmitter& function, const ApSizeCase& test) noexcept {
    if (test.spawnSize) {
        BenchWriteRows(function, ApSizeName, "vec2", ApSizes, VmVector2);
    }

    BenchChain& update = function.update;
    for (usize index = 0; index < test.count; ++index) {
        const ScaleSpriteSizeCall& call = test.calls[index];
        const ScaleSpriteSizeCall base;
        if (ApDiffers(&call.uniform, &base.uniform, 1)) {
            update.Write(ApSizeUniformNames[index], "float", pct::FloatBytes({call.uniform}));
        }

        if (ApDiffers(call.factor.v, base.factor.v, VmVector2)) {
            update.Write(ApSizeFactorNames[index], "vec2", ApBytes(call.factor.v, VmVector2));
        }

        const Guid node = function.Call(
            ApSizeCalls[index], PlumeEngineScriptScaleSpriteSizeId,
            {{"Source", "parameterMap"}, {ApSizeModePin, PlumeScaleSpriteSizeTypeName, true}},
            {{"Dest", "parameterMap"}});
        function.SetInt(node, ApSizeModePin, call.mode);
        update.Then(node);
    }

    update.Copy(ApSizeFactorName, ApSizeFactorProbe, "vec2");
}

ScaleSpriteSizeResult ApSizeExpected(const ApSizeCase& test, usize row) noexcept {
    const VmVec2 initial = ApSpawnSize(row);
    ScaleSpriteSizeResult result{SpriteSizeUnit, initial};
    for (usize index = 0; index < test.count; ++index) {
        result = ScaleSpriteSizeOf(test.calls[index], result.factor, initial);
    }

    return result;
}

void ApSizeCheck(const ApSizeCase& test) noexcept {
    ModuleBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.ImportAll());
    BenchFunctionEmitter function(bench);
    ApSizeBuild(function, test);
    BenchFunctionCompile compiled(function, false);
    REQUIRE(compiled.Clean());

    usize visited = 0;
    bool rowsMatch = true;
    const auto prepare = [](usize, pct::VmRun&) noexcept {};
    const auto visit = [&](usize frame, pct::VmRun& run, usize alive) noexcept {
        visited = frame + 1;
        rowsMatch = rowsMatch && alive == BenchRows;
        for (usize row = 0; row < alive; ++row) {
            const ScaleSpriteSizeResult expected = ApSizeExpected(test, row);
            rowsMatch =
                ApRowIs(run, ApSizeName, row, expected.size.v, VmVector2, frame) && rowsMatch;
            rowsMatch = ApRowIs(run, ApSizeFactorProbe, row, expected.factor.v, VmVector2, frame) &&
                        rowsMatch;
        }
    };

    BenchFrames(compiled.compiled.data, BenchValues, ApFrames, prepare, visit);
    CHECK(rowsMatch);
    CHECK(visited == ApFrames);
}

// ---- Sprite Rotation Rate ----

struct ApRotationCase {
    // 입력(모듈 기본값 1 — 다르면 덮는다).
    float rate = 1.0f;
    // 참이면 Delta Time을 deltaTime 상수로 덮는다(아니면 Engine.DeltaTime).
    bool overrideDelta = false;
    float deltaTime = 0.0333f;
};

void ApRotationCheck(const ApRotationCase& test) noexcept {
    ModuleBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.ImportAll());
    BenchFunctionEmitter function(bench);
    BenchWriteRows(function, ApRotationName, "float", ApRotations, 1);
    BenchChain& update = function.update;
    const ApRotationCase base;
    if (ApDiffers(&test.rate, &base.rate, 1)) {
        update.Write(ApRotationRateName, "float", pct::FloatBytes({test.rate}));
    }

    if (test.overrideDelta) {
        update.Write(ApRotationDeltaName, "float", pct::FloatBytes({test.deltaTime}));
    }

    update.Then(function.Call(ApRotationCall, PlumeEngineScriptSpriteRotationRateId,
                              {{"Source", "parameterMap"}}, {{"Dest", "parameterMap"}}));
    BenchFunctionCompile compiled(function, false);
    REQUIRE(compiled.Clean());

    // 프레임마다 앞 프레임 값에 더한다(누적).
    float rotations[BenchRows] = {};
    for (usize row = 0; row < BenchRows; ++row) {
        rotations[row] = ApRotations[row];
    }

    const float deltaTime = test.overrideDelta ? test.deltaTime : BenchDeltaTime;
    usize visited = 0;
    bool rowsMatch = true;
    const auto prepare = [](usize, pct::VmRun&) noexcept {};
    const auto visit = [&](usize frame, pct::VmRun& run, usize alive) noexcept {
        visited = frame + 1;
        rowsMatch = rowsMatch && alive == BenchRows;
        for (usize row = 0; row < alive; ++row) {
            rotations[row] = SpriteRotationOf(rotations[row], test.rate, deltaTime);
            rowsMatch = ApRowIs(run, ApRotationName, row, &rotations[row], 1, frame) && rowsMatch;
        }
    };

    BenchFrames(compiled.compiled.data, BenchValues, ApFrames, prepare, visit);
    CHECK(rowsMatch);
    CHECK(visited == ApFrames);
}

// ---- 커브 모드 ----

// 모드 핀에 저장 값을 두지 않는다는 표지다.
constexpr int32 ApModeUnset = -1;

struct ApCurveCase {
    AssetId script;
    StringView call;
    // 모드 static 핀과 저장 값이다(ApModeUnset이면 핀만 두고 저장 값이 없다 — 피호출 static
    // 기본값, 6.12.7절 PUD65).
    StringView modePin;
    StringView modeType;
    int32 mode;
    // 포트 근원의 타입(포트 class) 이름이다.
    StringView portClass;
};

} // namespace

TEST(PlumeCook_ScaleColorModes) {
    // 모드 0: ScaleRGB·ScaleA 네 조합.
    for (const bool scaleRgb : {true, false}) {
        for (const bool scaleA : {true, false}) {
            ApColorCase test;
            test.calls[0].scaleRgb = scaleRgb;
            test.calls[0].scaleA = scaleA;
            test.calls[0].rgb = VmVec3{{0.7f, 1.3f, 0.45f}};
            test.calls[0].alpha = 0.6f;
            ApColorCheck(test);
        }
    }

    // 모드 1: ScaleRGBA 참·거짓(거짓은 k를 그대로 넘기고 색은 초기 색).
    for (const bool scaleRgba : {true, false}) {
        ApColorCase test;
        test.calls[0].mode = ScaleColorTogether;
        test.calls[0].scaleRgba = scaleRgba;
        test.calls[0].rgba = VmVec4{{0.9f, 0.3f, 1.1f, 0.55f}};
        ApColorCheck(test);
    }

    // 모드 3: Color Scale.
    ApColorCase linear;
    linear.calls[0].mode = ScaleColorLinear;
    linear.calls[0].colorScale = VmVec4{{1.15f, 0.4f, 0.7f, 0.85f}};
    ApColorCheck(linear);
    // static 핀에 저장 값이 없는 호출: 변환기가 옮긴 static 기본값(모드 0·토글 셋 참)과 입력
    // 기본값.
    ApColorCase unset;
    unset.declareStatics = false;
    ApColorCheck(unset);
    // static 핀 저장 값 없이 입력만 덮는다.
    ApColorCase unsetInputs = unset;
    unsetInputs.calls[0].rgb = VmVec3{{0.7f, 1.3f, 0.45f}};
    unsetInputs.calls[0].alpha = 0.6f;
    ApColorCheck(unsetInputs);
}

TEST(PlumeCook_ScaleColorChain) {
    // 모드 0 → 모드 3: 둘째 k' = (k × s) × Color Scale, 색은 둘째 값(Transient 누적).
    ApColorCase separateLinear;
    separateLinear.count = 2;
    separateLinear.calls[0].rgb = VmVec3{{0.7f, 1.3f, 0.45f}};
    separateLinear.calls[0].alpha = 0.6f;
    separateLinear.calls[1].mode = ScaleColorLinear;
    separateLinear.calls[1].colorScale = VmVec4{{1.15f, 0.4f, 0.7f, 0.85f}};
    ApColorCheck(separateLinear);
    // 모드 1 ScaleRGBA 거짓 → 모드 3: 거짓 갈래가 k를 그대로 넘겨 둘째 k' = k × Color Scale.
    ApColorCase togetherOffLinear = separateLinear;
    togetherOffLinear.calls[0] = ScaleColorCall{};
    togetherOffLinear.calls[0].mode = ScaleColorTogether;
    togetherOffLinear.calls[0].scaleRgba = false;
    togetherOffLinear.calls[0].rgba = VmVec4{{0.9f, 0.3f, 1.1f, 0.55f}};
    ApColorCheck(togetherOffLinear);
}

TEST(PlumeCook_ScaleColorValueOverride) {
    // Color Value To Scale을 상수로 덮으면 초기 색 대신 그 값을 곱한다(모드 0·3).
    ApColorCase separate;
    separate.overrideValue = true;
    separate.calls[0].rgb = VmVec3{{0.7f, 1.3f, 0.45f}};
    separate.calls[0].alpha = 0.6f;
    ApColorCheck(separate);
    ApColorCase linear;
    linear.overrideValue = true;
    linear.calls[0].mode = ScaleColorLinear;
    linear.calls[0].colorScale = VmVec4{{1.15f, 0.4f, 0.7f, 0.85f}};
    ApColorCheck(linear);
}

TEST(PlumeCook_ScaleSpriteSizeModes) {
    // Uniform·Non-Uniform(초기 크기 = 생성이 쓴 값, 프레임마다 다시 초기 크기에서).
    ApSizeCase uniform;
    uniform.calls[0].mode = SpriteSizeUniform;
    uniform.calls[0].uniform = 1.37f;
    ApSizeCheck(uniform);
    ApSizeCase nonUniform;
    nonUniform.calls[0].mode = SpriteSizeNonUniform;
    nonUniform.calls[0].factor = VmVec2{{0.65f, 2.3f}};
    ApSizeCheck(nonUniform);
    // 입력 기본값(배율 1).
    ApSizeCase defaults;
    defaults.calls[0].mode = SpriteSizeNonUniform;
    ApSizeCheck(defaults);
    // Uniform → Non-Uniform: Transient 누적(둘째 k' = Scale Factor × (u × k)).
    ApSizeCase chain;
    chain.count = 2;
    chain.calls[0] = uniform.calls[0];
    chain.calls[1] = nonUniform.calls[0];
    ApSizeCheck(chain);
}

// 생성이 SpriteSize를 쓰지 않으면 입력 "Initial Sprite Size"의
// Binding(Particles.Initial.SpriteSize)을 읽을 수 없다. 읽기 오류(AttributeNotWritten)와
// CannotFindBinding이 둘 다 나온다(6.12.16절 Binding 실패 — Rocks 단독 bench 결과다. UE 에미터
// 컴파일에서는 갱신 단계 Particles 읽기가 데이터셋 속성으로 잡혀 생기지 않는다).
TEST(PlumeCook_ScaleSpriteSizeNeedsSpawnSize) {
    ApSizeCase unspawned;
    unspawned.calls[0].mode = SpriteSizeNonUniform;
    unspawned.spawnSize = false;
    ModuleBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.ImportAll());
    BenchFunctionEmitter function(bench);
    ApSizeBuild(function, unspawned);
    BenchFunctionCompile compiled(function, false);
    CHECK(!compiled.compiled.succeeded);
    if (compiled.compiled.messages.Size() != 2) {
        compiled.compiled.PrintMessages();
    }

    REQUIRE(compiled.compiled.messages.Size() == 2);
    CHECK(compiled.compiled.messages[0] == PlumeCompileMessageCode::AttributeNotWritten);
    CHECK(compiled.compiled.messages[1] == PlumeCompileMessageCode::CannotFindBinding);
    for (usize index = 0; index < 2; ++index) {
        CHECK(compiled.compiled.subjects[index].View() == ApInitialSizeName);
    }
}

TEST(PlumeCook_SpriteRotationRate) {
    // 기본 입력(초당 1도, Engine.DeltaTime), 회전 속도 덮기, Delta Time 덮기.
    ApRotationCheck(ApRotationCase{});
    ApRotationCase rate;
    rate.rate = 37.3f;
    ApRotationCheck(rate);
    ApRotationCase delta = rate;
    delta.overrideDelta = true;
    ApRotationCheck(delta);
    ApRotationCase negative;
    negative.rate = -123.7f;
    negative.overrideDelta = true;
    ApRotationCheck(negative);
}

// 커브 모드는 PU8e3부터 컴파일된다(09.11.12절 — 엔진 원본 portType이 등록된 포트 class다): 메시지가
// 없고, 포트 근원은 모드마다 하나(Scale Color 포트 호출 하나가 두 MapSet에 이어져도 하나)이며 그
// 타입은 원본 portDefaults 원소의 class다. Scale Sprite Size는 기본 모드가 Uniform Curve라 모드
// 핀에 저장 값이 없는 호출도 커브 포트를 쓴다. 생성은 색·크기를 써 둔다(갱신의 Initial 읽기
// — 6.12.9절).
TEST(PlumeCook_AppearanceCurveCompiles) {
    const ApCurveCase cases[] = {
        {PlumeEngineScriptScaleColorId, ApColorCalls[0], ApColorModePin, "int", ScaleColorCurve,
         "ColorCurvePort"},
        {PlumeEngineScriptScaleSpriteSizeId, ApSizeCalls[0], ApSizeModePin,
         PlumeScaleSpriteSizeTypeName, ApModeUnset, "CurvePort"},
        {PlumeEngineScriptScaleSpriteSizeId, ApSizeCalls[0], ApSizeModePin,
         PlumeScaleSpriteSizeTypeName, SpriteSizeUniformCurve, "CurvePort"},
        {PlumeEngineScriptScaleSpriteSizeId, ApSizeCalls[0], ApSizeModePin,
         PlumeScaleSpriteSizeTypeName, SpriteSizeNonUniformCurve, "Vector2CurvePort"},
    };
    ModuleBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.ImportAll());
    for (const ApCurveCase& test : cases) {
        BenchFunctionEmitter function(bench);
        BenchWriteRows(function, ApColorName, "color", ApColors, VmVector4);
        BenchWriteRows(function, ApSizeName, "vec2", ApSizes, VmVector2);
        const Guid call =
            function.Call(test.call, test.script,
                          {{"Source", "parameterMap"}, {test.modePin, test.modeType, true}},
                          {{"Dest", "parameterMap"}});
        if (test.mode != ApModeUnset) {
            function.SetInt(call, test.modePin, test.mode);
        }

        function.update.Then(call);
        BenchFunctionCompile compiled(function, false);
        REQUIRE(compiled.Clean());
        const PlumeCompiledSystemData& data = compiled.compiled.data;
        REQUIRE(data.portSources.Size() == 1);
        CHECK(data.portSources[0].kind == PlumePortSourceKind::Object);
        CHECK(PlumeTypeRegistry::Name(data.portSources[0].type) == test.portClass);
    }
}

// PU8e3b Scale Color 모드 2(RGBA Linear Color Curve — 06.12.21절): k' = SampleColorCurve(Linear
// Color Curve, Particles.NormalizedAge) × k(흰색), 색 = 초기 색 × k'. 호스트 실행(사본 LUT = 모듈
// 기본값을 다시 구운 참조)이고 프레임 0에 생긴 입자가 갱신을 한 번 지난 값이다. 모듈 기본 커브는
// RGB가 모두 1이고 alpha만 변해 성분 차례가 바뀌어도 여기서는 드러나지 않는다. 성분 차례는 성분마다
// 다른 무작위 커브로 PlumeCurvePort_Functions가 본다(이 시험은 VM 연결과 모듈 식을 본다).
TEST(PlumeCurveModule_ScaleColorCurve) {
    ModuleBench bench;
    REQUIRE(bench.ready && bench.ImportAll());
    BenchFunctionEmitter function(bench);
    CurveRigSpawn(function);
    BenchWriteRows(function, ApColorName, "color", ApColors, VmVector4);
    BenchWriteRows(function, ApAgeName, "float", ApCurveAges, 1);
    const Guid call = function.Call(ApColorCalls[0], PlumeEngineScriptScaleColorId,
                                    {{"Source", "parameterMap"}, {ApColorModePin, "int", true}},
                                    {{"Dest", "parameterMap"}});
    function.SetInt(call, ApColorModePin, ScaleColorCurve);
    function.update.Then(call);
    BenchFunctionCompile compiled(function, false);
    CurveRig rig(bench, compiled.compiled.data);
    PlumeCurveLut reference(bench.env.allocator);
    REQUIRE(CurveRigPrepare<ColorCurvePort>(
        bench, compiled.compiled, rig, PlumeEngineScriptScaleColorId, "ColorCurvePort", reference));
    REQUIRE(rig.Run());
    for (usize row = 0; row < BenchRows; ++row) {
        const int32 particle = rig.FirstBatchRow(row);
        REQUIRE(particle >= 0);
        VmVec4 sample;
        for (uint32 component = 0; component < VmVector4; ++component) {
            sample.v[component] =
                PlumeSampleCurveLut(reference, VmVector4, component, ApCurveAges[row]);
        }

        const VmVec4 factor = AppearanceMul(sample, AppearanceWhite);
        const VmVec4 color = AppearanceMul(ApSpawnColor(row), factor);
        CHECK(CurveRigSame(rig, ApColorName, particle, color.v, VmVector4));
    }
}

// PU8e3b Scale Sprite Size Uniform Curve(모듈 기본 모드)·Non-Uniform Curve(06.12.21절): k' = k ×
// (커브 표본 × 배율), 크기 = 초기 크기 × k'. 표본 색인은 Particles.NormalizedAge(Binding)다.
// Non-Uniform 기본 커브는 x·y 성분이 같아 성분 차례는 PlumeCurvePort_Functions가 본다(위와 같음).
TEST(PlumeCurveModule_ScaleSpriteSizeCurves) {
    ModuleBench bench;
    REQUIRE(bench.ready && bench.ImportAll());
    for (const bool uniform : {true, false}) {
        BenchFunctionEmitter function(bench);
        CurveRigSpawn(function);
        BenchWriteRows(function, ApSizeName, "vec2", ApSizes, VmVector2);
        BenchWriteRows(function, ApAgeName, "float", ApCurveAges, 1);
        if (uniform) {
            function.update.Write(ApUniformCurveScaleName, "float",
                                  pct::FloatBytes({ApUniformCurveScale}));
        } else {
            function.update.Write(
                ApNonUniformCurveScaleName, "vec2",
                pct::FloatBytes({ApNonUniformCurveScale[0], ApNonUniformCurveScale[1]}));
        }

        const Guid call = function.Call(
            ApSizeCalls[0], PlumeEngineScriptScaleSpriteSizeId,
            {{"Source", "parameterMap"}, {ApSizeModePin, PlumeScaleSpriteSizeTypeName, true}},
            {{"Dest", "parameterMap"}});
        function.SetInt(call, ApSizeModePin,
                        uniform ? SpriteSizeUniformCurve : SpriteSizeNonUniformCurve);
        function.update.Then(call);
        BenchFunctionCompile compiled(function, false);
        CurveRig rig(bench, compiled.compiled.data);
        PlumeCurveLut reference(bench.env.allocator);
        const bool prepared =
            uniform ? CurveRigPrepare<CurvePort>(bench, compiled.compiled, rig,
                                                 PlumeEngineScriptScaleSpriteSizeId, "CurvePort",
                                                 reference)
                    : CurveRigPrepare<Vector2CurvePort>(bench, compiled.compiled, rig,
                                                        PlumeEngineScriptScaleSpriteSizeId,
                                                        "Vector2CurvePort", reference);
        REQUIRE(prepared);
        REQUIRE(rig.Run());
        for (usize row = 0; row < BenchRows; ++row) {
            const int32 particle = rig.FirstBatchRow(row);
            REQUIRE(particle >= 0);
            VmVec2 scaled;
            for (uint32 component = 0; component < VmVector2; ++component) {
                const float sample =
                    uniform
                        ? PlumeSampleCurveLut(reference, CurveRigScalarComponents,
                                              CurveRigFirstComponent, ApCurveAges[row])
                        : PlumeSampleCurveLut(reference, VmVector2, component, ApCurveAges[row]);
                scaled.v[component] =
                    sample * (uniform ? ApUniformCurveScale : ApNonUniformCurveScale[component]);
            }

            const VmVec2 factor = AppearanceMul(SpriteSizeUnit, scaled);
            const VmVec2 size = AppearanceMul(ApSpawnSize(row), factor);
            CHECK(CurveRigSame(rig, ApSizeName, particle, size.v, VmVector2));
        }
    }
}

// 자산: 라이브러리 메타데이터(UE 버전 데이터 그대로 — Scale Color changeNote의 "Suport"도 원문),
// 모듈 의존(Scale Sprite Size·Sprite Rotation Rate는 Update Age 앞 — SameScript).
TEST(PlumeCook_AppearanceAssets) {
    ModuleBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.ImportAll());
    const PlumeScriptVersion& color = bench.VersionOf(PlumeEngineScriptScaleColorId);
    CHECK(color.version.major == 1);
    CHECK(color.version.minor == 1);
    CHECK(color.libraryVisibility == PlumeLibraryVisibility::Library);
    CHECK(color.suggested);
    CHECK(BenchTextIs(color.category, "Color"));
    CHECK(color.keywords.IsEmpty());
    CHECK(color.moduleUsageMask == 224);
    CHECK(BenchTextIs(color.description,
                      "By Default, accepts the initial color as determined in the particle spawn "
                      "script (Cached off as Particles.Initial.Color), and scales the RGB and "
                      "Alpha components separately."));
    CHECK(BenchTextIs(color.changeNote, "Suport scale as linear color"));
    CHECK(color.moduleDependencies.IsEmpty());
    CHECK(color.providedDependencies.IsEmpty());

    const PlumeScriptVersion& size = bench.VersionOf(PlumeEngineScriptScaleSpriteSizeId);
    CHECK(size.version.major == 1);
    CHECK(size.version.minor == 1);
    CHECK(size.libraryVisibility == PlumeLibraryVisibility::Library);
    CHECK(!size.suggested);
    CHECK(BenchTextIs(size.category, "Size"));
    CHECK(size.keywords.IsEmpty());
    CHECK(size.moduleUsageMask == 160);
    CHECK(BenchTextIs(size.description, "Takes the initial particle scale as set in the spawn "
                                        "script, and scales it by a scale factor."));
    CHECK(BenchTextIs(size.changeNote,
                      "\r\nAdded quick-use dropdowns for scaling by curve and uniform vs "
                      "non-uniform scaling.\r\n\r\nDefaults to a uniform curve which is common. "
                      "To get back to the old default behavior, set the dropdown to "
                      "Non-Uniform."));

    const PlumeScriptVersion& rotation = bench.VersionOf(PlumeEngineScriptSpriteRotationRateId);
    CHECK(rotation.version.major == 1);
    CHECK(rotation.version.minor == 0);
    CHECK(rotation.libraryVisibility == PlumeLibraryVisibility::Library);
    CHECK(!rotation.suggested);
    CHECK(BenchTextIs(rotation.category, "Orientation"));
    CHECK(BenchTextIs(rotation.keywords, "Rotation Mesh Orient Orientation Turn Rotate"));
    CHECK(rotation.moduleUsageMask == 224);
    CHECK(BenchTextIs(rotation.description,
                      "Rotate a sprite over time. Input is in Degrees, use the "
                      "NormalizedAngleToDegrees dynamic input to remap the input range to 0-1 if "
                      "desired."));

    for (const PlumeScriptVersion* version : {&size, &rotation}) {
        CHECK(version->providedDependencies.IsEmpty());
        REQUIRE(version->moduleDependencies.Size() == 1);
        const PlumeModuleDependency& age = version->moduleDependencies[0];
        CHECK(age.id == bench.env.Intern("UpdateAge"));
        CHECK(age.type == PlumeModuleDependencyType::PreDependency);
        CHECK(age.scriptConstraint == PlumeModuleDependencyConstraint::SameScript);
        CHECK(age.requiredVersion.IsEmpty());
        CHECK(age.evaluateUsageMask == PlumeModuleDependencyAllUsages);
    }
}

} // namespace rocks::plume_cook_test
