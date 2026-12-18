#include "PlumeSpawnExpected.h"

#include <Base/InitializerList.h>
#include <Core/Text/StringBuilder.h>
#include <Localization/Text.h>
#include <Meta/GeneratedType.h>
#include <ObjectSerialization/StructRecord.h>
#include <Plume/PlumeLibraryEnums.h>
#include <Plume/PlumeLibraryVisibility.h>
#include <Plume/PlumeScriptVariable.h>
#include <Plume/PlumeScriptVersion.h>
#include <PlumeSchema/PlumeCallNodeProperties.generated.h>
#include <PlumeSchema/PlumeInputNodeProperties.generated.h>
#include <PlumeSchema/PlumeNodeKind.h>
#include <TestSupport/Test.h>

// PU4f2d3 Initialize Particle 1.0 시험이다(Docs/Design/Plume/06-ScriptGraphAndCompile/
// 06.12.17-InitializeParticle.ko.md "PU4f2d3 Initialize Particle 1.0" 시험): 엔진 모듈을 입자 생성
// 사슬에 부르고 모듈이 쓰는 속성을 행마다 bit로 비교한다. 호출 앞에서 모든 비교 속성(Ribbon 거리
// 빼고)에 앞 값을 써 두므로 Unset 단계는 앞 값이 남는다. 모듈 입력은 호출 앞 맵 쓰기(별칭 이름
// InitializeParticle.<입력>)로 바꾸고 static은 호출 핀 저장 값이다(storeStatics가 거짓이면 핀을
// 저장하지 않아 UE StaticSwitchDefaultValue다). 무작위 값은 seed 기준 구현(6.12.5절)이고 호출
// 번호는 입구 평가(Material Random 기본값 그래프) → 맵 사슬 차례 → 호출 안 핀 차례다(PUD107 규칙
// 5). 색 돌리기의 sin·cos는 같은 시스템 probe bit다(PUD104).
namespace rocks::plume_cook_test {

namespace {

namespace pct = plume_compiler_test;

constexpr StringView IpCallName = "InitializeParticle";
constexpr StringView IpSecondCallName = "InitializeParticle001";
constexpr usize IpStaticCount = 27;
constexpr usize IpVariableCount = 22;
constexpr usize IpCallCount = 23;
// 무작위 묶음 static Input → 호출 `Randomness Mode` 간선 수다(UE PropagatedStaticSwitchParameters).
constexpr usize IpModeEdgeCount = 16;

constexpr StringView IpLifetimeName = "Particles.Lifetime";
constexpr StringView IpColorName = "Particles.Color";
constexpr StringView IpMassName = "Particles.Mass";
constexpr StringView IpSizeName = "Particles.SpriteSize";
constexpr StringView IpUvName = "Particles.UVScale";
constexpr StringView IpRotationName = "Particles.SpriteRotation";
constexpr StringView IpScaleName = "Particles.Scale";
constexpr StringView IpPositionName = "Particles.Position";
constexpr StringView IpMeshIndexName = "Particles.MeshIndex";
constexpr StringView IpRibbonDistanceName = "Particles.RibbonUVDistance";
constexpr StringView IpWidthName = "Particles.RibbonWidth";
constexpr StringView IpTwistName = "Particles.RibbonTwist";
constexpr StringView IpFacingName = "Particles.RibbonFacing";
constexpr StringView IpMaterialRandomName = "Particles.MaterialRandom";

bool IpSameBytes(const Array<uint8>& left, const Array<uint8>& right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        if (left[index] != right[index]) {
            return false;
        }
    }

    return true;
}

bool IpSameBits(const float* left, const float* right, usize count) noexcept {
    for (usize index = 0; index < count; ++index) {
        if (pct::FloatBits(left[index]) != pct::FloatBits(right[index])) {
            return false;
        }
    }

    return true;
}

Array<uint8> IpBytes(const float* values, usize count) noexcept {
    Array<uint8> bytes = pct::FloatBytes({values[0]});
    for (usize index = 1; index < count; ++index) {
        const Array<uint8> next = pct::FloatBytes({values[index]});
        pct::Need(bytes.TryAppend(next.View()).IsOk(), "initialize particle bytes failed");
    }

    return bytes;
}

// alias.input에 value를 쓴다(기본값과 bit가 같으면 쓰지 않는다).
void IpWrite(BenchChain& chain, StringView alias, StringView input, StringView type,
             const float* value, const float* base, usize count) noexcept {
    if (IpSameBits(value, base, count)) {
        return;
    }

    StringBuilder<> name(chain.doc.env.allocator);
    pct::Need(name.TryAppend(alias).IsOk() && name.TryAppend(".").IsOk() &&
                  name.TryAppend(input).IsOk(),
              "initialize particle name failed");
    chain.Write(name.View(), type, IpBytes(value, count));
}

void IpWriteInt(BenchChain& chain, StringView alias, StringView input, StringView type, int32 value,
                int32 base) noexcept {
    if (value == base) {
        return;
    }

    StringBuilder<> name(chain.doc.env.allocator);
    pct::Need(name.TryAppend(alias).IsOk() && name.TryAppend(".").IsOk() &&
                  name.TryAppend(input).IsOk(),
              "initialize particle name failed");
    chain.Write(name.View(), type, pct::IntBytes({value}));
}

// 비교하는 속성(Ribbon 거리 빼고)의 앞 값이다.
void IpPriors(BenchChain& chain, const IpCase& test) noexcept {
    chain.Write(IpLifetimeName, "float", pct::FloatBytes({IpPriorLifetime}));
    chain.Write(IpColorName, "color", IpBytes(IpPriorColor.v, ColorChannels));
    chain.Write(IpMassName, "float", pct::FloatBytes({IpPriorMass}));
    chain.Write(IpSizeName, "vec2", IpBytes(IpPriorSize, IpPair));
    chain.Write(IpUvName, "vec2", IpBytes(IpPriorUv, IpPair));
    chain.Write(IpRotationName, "float", pct::FloatBytes({IpPriorRotation}));
    chain.Write(IpScaleName, "vec3", IpBytes(IpPriorScale.v, VmVector3));
    chain.Write(IpPositionName, "position", IpBytes(IpPriorPosition.v, VmVector3));
    chain.Write(IpMeshIndexName, "int", pct::IntBytes({IpPriorMeshIndex}));
    chain.Write(IpWidthName, "float", pct::FloatBytes({IpPriorWidth}));
    chain.Write(IpTwistName, "float", pct::FloatBytes({IpPriorTwist}));
    chain.Write(IpFacingName, "vec3", IpBytes(IpPriorFacing.v, VmVector3));
    chain.Write(IpMaterialRandomName, "float", pct::FloatBytes({IpPriorMaterialRandom}));
    if (test.writeRibbonDistance) {
        chain.Write(IpRibbonDistanceName, "float", pct::FloatBytes({test.ribbonDistance}));
    }
}

// 모듈 입력 override(별칭 이름 alias.<입력>)다.
void IpInputs(BenchChain& chain, StringView alias, const IpCase& test) noexcept {
    const IpCase base;
    IpWrite(chain, alias, "Lifetime", "float", &test.lifetime, &base.lifetime, 1);
    IpWrite(chain, alias, "Lifetime Min", "float", &test.lifetimeRange[0], &base.lifetimeRange[0],
            1);
    IpWrite(chain, alias, "Lifetime Max", "float", &test.lifetimeRange[1], &base.lifetimeRange[1],
            1);
    IpWrite(chain, alias, "Color", "color", test.color.v, base.color.v, ColorChannels);
    IpWrite(chain, alias, "Color Minimum", "color", test.colorMin.v, base.colorMin.v,
            ColorChannels);
    IpWrite(chain, alias, "Color Maximum", "color", test.colorMax.v, base.colorMax.v,
            ColorChannels);
    IpWrite(chain, alias, "Hue Shift Range", "vec2", test.hueRange, base.hueRange, IpPair);
    IpWrite(chain, alias, "Saturation Range", "vec2", test.saturationRange, base.saturationRange,
            IpPair);
    IpWrite(chain, alias, "Value Range", "vec2", test.valueRange, base.valueRange, IpPair);
    IpWrite(chain, alias, "Alpha Scale Range", "vec2", test.alphaRange, base.alphaRange, IpPair);
    IpWrite(chain, alias, "Mass", "float", &test.mass, &base.mass, 1);
    IpWrite(chain, alias, "Mass Min", "float", &test.massRange[0], &base.massRange[0], 1);
    IpWrite(chain, alias, "Mass Max", "float", &test.massRange[1], &base.massRange[1], 1);
    IpWrite(chain, alias, "Sprite Size", "vec2", test.spriteSize, base.spriteSize, IpPair);
    IpWrite(chain, alias, "Sprite Size Min", "vec2", test.spriteSizeMin, base.spriteSizeMin,
            IpPair);
    IpWrite(chain, alias, "Sprite Size Max", "vec2", test.spriteSizeMax, base.spriteSizeMax,
            IpPair);
    IpWrite(chain, alias, "Uniform Sprite Size", "float", &test.uniformSize, &base.uniformSize, 1);
    IpWrite(chain, alias, "Uniform Sprite Size Min", "float", &test.uniformSizeRange[0],
            &base.uniformSizeRange[0], 1);
    IpWrite(chain, alias, "Uniform Sprite Size Max", "float", &test.uniformSizeRange[1],
            &base.uniformSizeRange[1], 1);
    IpWrite(chain, alias, "Sprite UV Scale", "vec2", test.uvScale, base.uvScale, IpPair);
    IpWrite(chain, alias, "Sprite Rotation Angle", "float", &test.rotation, &base.rotation, 1);
    IpWrite(chain, alias, "Sprite Rotation Angle Min", "float", &test.rotationRange[0],
            &base.rotationRange[0], 1);
    IpWrite(chain, alias, "Sprite Rotation Angle Max", "float", &test.rotationRange[1],
            &base.rotationRange[1], 1);
    IpWrite(chain, alias, "Mesh Scale", "vec3", test.meshScale.v, base.meshScale.v, VmVector3);
    IpWrite(chain, alias, "Mesh Scale Min", "vec3", test.meshScaleMin.v, base.meshScaleMin.v,
            VmVector3);
    IpWrite(chain, alias, "Mesh Scale Max", "vec3", test.meshScaleMax.v, base.meshScaleMax.v,
            VmVector3);
    IpWrite(chain, alias, "Mesh Uniform Scale", "float", &test.meshUniform, &base.meshUniform, 1);
    IpWrite(chain, alias, "Mesh Uniform Scale Min", "float", &test.meshUniformRange[0],
            &base.meshUniformRange[0], 1);
    IpWrite(chain, alias, "Mesh Uniform Scale Max", "float", &test.meshUniformRange[1],
            &base.meshUniformRange[1], 1);
    IpWrite(chain, alias, "Position", "position", test.position.v, base.position.v, VmVector3);
    IpWrite(chain, alias, "Position Offset", "vec3", test.offset.v, base.offset.v, VmVector3);
    IpWriteInt(chain, alias, "Position Offset Coordinate Space", PlumeCoordinateSpaceTypeName,
               test.offsetSpace, base.offsetSpace);
    IpWriteInt(chain, alias, "Mesh Renderer Mesh Index", "int", test.meshIndex, base.meshIndex);
    IpWrite(chain, alias, "Ribbon Width", "float", &test.width, &base.width, 1);
    // 이름 끝 빈칸은 UE 그대로다.
    IpWrite(chain, alias, "Ribbon Twist ", "float", &test.twist, &base.twist, 1);
    IpWrite(chain, alias, "Ribbon Facing Vector", "vec3", test.facing.v, base.facing.v, VmVector3);
    if (test.overrideMaterialRandom) {
        IpWrite(chain, alias, "Material Random", "float", &test.materialRandom,
                &base.materialRandom, 1);
    }
}

// Initialize Particle 호출 노드다(static 핀 스물일곱 — storeStatics면 값을 저장한다).
Guid IpCall(BenchFunctionEmitter& function, StringView name, const IpCase& test) noexcept {
    const Guid call = function.Call(
        name, PlumeEngineScriptInitializeParticleId,
        {{"Source", "parameterMap"},
         {"Write Material Random", "bool", true},
         {"Lifetime Mode", PlumeLifetimeModeTypeName, true},
         {"Color Mode", PlumeColorInitializationModeTypeName, true},
         {"Color Channel Mode", PlumeChannelCorrelationTypeName, true},
         {"AdjustHue", "bool", true},
         {"AdjustSaturation", "bool", true},
         {"AdjustValue", "bool", true},
         {"AdjustAlpha", "bool", true},
         {"Mass Mode", PlumeMassInitializationModeTypeName, true},
         {"Sprite Size Mode", PlumeSizeScaleModeTypeName, true},
         {"Sprite UV Mode", PlumeUvFlippingModeTypeName, true},
         {"Sprite Rotation Mode", PlumeSpriteRotationModeTypeName, true},
         {"Mesh Scale Mode", PlumeSizeScaleModeTypeName, true},
         {"Position Mode", PlumePositionInitializationModeTypeName, true},
         {"UsePositionOffset", "bool", true},
         {"Mesh Renderer Array Visibility Mode", PlumeUnsetDirectSetRandomTypeName, true},
         {"Wrap Index By Mesh Count", "bool", true},
         {"Ribbon Width Mode", PlumeUnsetDirectSetTypeName, true},
         {"Ribbon Twist Mode", PlumeUnsetDirectSetTypeName, true},
         {"Ribbon Facing Mode", PlumeUnsetDirectSetTypeName, true},
         {"Lifetime Randomness Mode", PlumeRandomnessModeTypeName, true},
         {"Color Randomness Mode", PlumeRandomnessModeTypeName, true},
         {"Mass Randomness Mode", PlumeRandomnessModeTypeName, true},
         {"Sprite Size Randomness Mode", PlumeRandomnessModeTypeName, true},
         {"Sprite UV Randomness Mode", PlumeRandomnessModeTypeName, true},
         {"Sprite Rotation Randomness Mode", PlumeRandomnessModeTypeName, true},
         {"Mesh Scale Randomness Mode", PlumeRandomnessModeTypeName, true}},
        {{"Dest", "parameterMap"}});
    if (!test.storeStatics) {
        return call;
    }

    function.SetBool(call, "Write Material Random", test.writeMaterialRandom);
    function.SetInt(call, "Lifetime Mode", test.lifetimeMode);
    function.SetInt(call, "Color Mode", test.colorMode);
    function.SetInt(call, "Color Channel Mode", test.channelMode);
    function.SetBool(call, "AdjustHue", test.adjustHue);
    function.SetBool(call, "AdjustSaturation", test.adjustSaturation);
    function.SetBool(call, "AdjustValue", test.adjustValue);
    function.SetBool(call, "AdjustAlpha", test.adjustAlpha);
    function.SetInt(call, "Mass Mode", test.massMode);
    function.SetInt(call, "Sprite Size Mode", test.sizeMode);
    function.SetInt(call, "Sprite UV Mode", test.uvMode);
    function.SetInt(call, "Sprite Rotation Mode", test.rotationMode);
    function.SetInt(call, "Mesh Scale Mode", test.meshScaleMode);
    function.SetInt(call, "Position Mode", test.positionMode);
    function.SetBool(call, "UsePositionOffset", test.usePositionOffset);
    function.SetInt(call, "Mesh Renderer Array Visibility Mode", test.meshVisibilityMode);
    function.SetBool(call, "Wrap Index By Mesh Count", test.wrapIndex);
    function.SetInt(call, "Ribbon Width Mode", test.widthMode);
    function.SetInt(call, "Ribbon Twist Mode", test.twistMode);
    function.SetInt(call, "Ribbon Facing Mode", test.facingMode);
    constexpr StringView groups[IpRandomGroups] = {
        "Lifetime Randomness Mode",  "Color Randomness Mode",
        "Mass Randomness Mode",      "Sprite Size Randomness Mode",
        "Sprite UV Randomness Mode", "Sprite Rotation Randomness Mode",
        "Mesh Scale Randomness Mode"};
    for (usize group = 0; group < IpRandomGroups; ++group) {
        function.SetInt(call, groups[group], test.randomness[group]);
    }

    return call;
}

// 앞 값 쓰기 → 호출들(같은 단계 — 둘째부터 이름 InitializeParticle001) → 끝. 이미터 생성이
// Emitter.DistanceTraveled를 쓴다.
void IpBuild(BenchFunctionEmitter& function, Span<const IpCase> calls) noexcept {
    function.emitterSpawnName = IpDistanceName;
    function.emitterSpawnValue = IpDistanceTraveled;
    IpPriors(function.spawn, calls[0]);
    for (usize index = 0; index < calls.Size(); ++index) {
        const StringView name = index == 0 ? IpCallName : IpSecondCallName;
        IpInputs(function.spawn, name, calls[index]);
        function.spawn.Then(IpCall(function, name, calls[index]));
    }
}

bool IpFloatsAre(BenchExecution& run, StringView name, usize row, const float* values,
                 usize count) noexcept {
    return BenchFloatsAt(run, name, row, values, count);
}

void IpCheckRow(BenchExecution& run, usize row, const IpExpected& wanted) noexcept {
    CHECK(IpFloatsAre(run, IpLifetimeName, row, &wanted.lifetime, 1));
    CHECK(IpFloatsAre(run, IpColorName, row, wanted.color.v, ColorChannels));
    CHECK(IpFloatsAre(run, IpMassName, row, &wanted.mass, 1));
    CHECK(IpFloatsAre(run, IpSizeName, row, wanted.size, IpPair));
    CHECK(IpFloatsAre(run, IpUvName, row, wanted.uv, IpPair));
    CHECK(IpFloatsAre(run, IpRotationName, row, &wanted.rotation, 1));
    CHECK(IpFloatsAre(run, IpScaleName, row, wanted.scale.v, VmVector3));
    CHECK(IpFloatsAre(run, IpPositionName, row, wanted.position.v, VmVector3));
    CHECK(run.particleSpawn.OutInt(IpMeshIndexName, 0, row) == wanted.meshIndex);
    CHECK(IpFloatsAre(run, IpRibbonDistanceName, row, &wanted.ribbonDistance, 1));
    CHECK(IpFloatsAre(run, IpWidthName, row, &wanted.width, 1));
    CHECK(IpFloatsAre(run, IpTwistName, row, &wanted.twist, 1));
    CHECK(IpFloatsAre(run, IpFacingName, row, wanted.facing.v, VmVector3));
    CHECK(IpFloatsAre(run, IpMaterialRandomName, row, &wanted.materialRandom, 1));
}

// 호출들(한 단계)의 기대값을 행마다 계산해 비교한다. 이미터 마커는 첫 호출 경우의 것이다.
void IpCheckCalls(Span<const IpCase> calls) noexcept {
    IpExpected expected[BenchRows];
    BenchProbeSetup setup;
    setup.determinism = calls[0].determinism;
    setup.localSpace = calls[0].localSpace;
    setup.values = IpValues;
    BenchWithProbes(
        setup, [&](BenchFunctionEmitter& function) { IpBuild(function, calls); },
        [&](FunctionProbes& probes) {
            for (usize row = 0; row < BenchRows; ++row) {
                IpRandom random(row);
                IpExpected value;
                for (const IpCase& test : calls) {
                    value = IpExpectedOf(test, value, random, probes);
                }

                expected[row] = value;
            }
        },
        [&](BenchExecution& run) {
            for (usize row = 0; row < BenchRows; ++row) {
                IpCheckRow(run, row, expected[row]);
            }
        });
}

void IpCheck(const IpCase& test) noexcept {
    IpCheckCalls(Span<const IpCase>(&test, 1));
}

// 텍스트 원문이 source인가.
bool IpTextIs(const Text& text, StringView source) noexcept {
    TextPersistentView view;
    return text.TryGetPersistentForm(view) && view.source == source;
}

// 테이블의 Initialize Particle 줄 번호다(ModuleBench는 테이블 차례로 가져온다).
usize IpIndex() noexcept {
    usize index = 0;
    while (index < sizeof(PlumeEngineScripts) / sizeof(PlumeEngineScripts[0]) &&
           !(PlumeEngineScripts[index].id == PlumeEngineScriptInitializeParticleId)) {
        ++index;
    }

    pct::Need(index < sizeof(PlumeEngineScripts) / sizeof(PlumeEngineScripts[0]),
              "initialize particle id missing");
    return index;
}

} // namespace

// 기본: static을 하나도 저장하지 않은 호출(UE static 기본값 — 수명·색 Direct Set, 질량 1, 위치
// Simulation Position, 재질 난수 쓰기, Mesh 번호 Unset이라 막히지 않음). 월드·로컬 이미터.
TEST(PlumeCook_InitializeParticleDefaults) {
    for (const bool localSpace : {false, true}) {
        IpCase test;
        test.storeStatics = false;
        test.localSpace = localSpace;
        IpCheck(test);
    }
}

// 모든 static 0: 수명은 Direct Set(Unset 없음), 질량은 1, 나머지 단계는 앞 값이 남고 재질 난수는
// 쓰지 않는다(번호는 쓴다 — 결과에 남지 않음).
TEST(PlumeCook_InitializeParticleAllUnset) {
    IpCase test;
    test.writeMaterialRandom = false;
    test.colorMode = IpUnset;
    test.channelMode = IpChannelRgba;
    test.adjustHue = false;
    test.positionMode = IpUnset;
    test.wrapIndex = false;
    test.lifetime = 2.5f;
    IpCheck(test);
}

TEST(PlumeCook_InitializeParticleLifetime) {
    IpCase direct;
    direct.lifetime = 3.5f;
    IpCheck(direct);

    IpCase random;
    random.lifetimeMode = IpLifetimeRandom;
    random.lifetimeRange[0] = 2.0f;
    random.lifetimeRange[1] = 6.0f;
    IpCheck(random);
}

// Color: Direct Set, Random Range 셋(Link RGBA·Link RGB / Link A·성분마다 — 호출 번호: RGB 공통 r
// 다음 A), Random Hue/Saturation/Value의 조정 켜고 끔.
TEST(PlumeCook_InitializeParticleColor) {
    IpCase direct;
    direct.color = ColorValue{{0.25f, 0.5f, 0.75f, 0.6f}};
    IpCheck(direct);

    for (const int32 channel : {IpChannelRgba, IpChannelRgbA, IpChannelIndividual}) {
        IpCase range;
        range.colorMode = IpColorRange;
        range.channelMode = channel;
        range.colorMin = ColorValue{{0.1f, 0.6f, 0.2f, 0.3f}};
        range.colorMax = ColorValue{{0.9f, 0.2f, 0.7f, 1.0f}};
        IpCheck(range);
    }

    struct Adjust {
        bool hue;
        bool saturation;
        bool value;
        bool alpha;
    };

    for (const Adjust adjust :
         {Adjust{true, false, false, false}, Adjust{false, false, false, false},
          Adjust{true, true, true, true}, Adjust{false, true, false, true}}) {
        IpCase hsv;
        hsv.colorMode = IpColorHsv;
        hsv.adjustHue = adjust.hue;
        hsv.adjustSaturation = adjust.saturation;
        hsv.adjustValue = adjust.value;
        hsv.adjustAlpha = adjust.alpha;
        hsv.color = ColorValue{{0.8f, 0.3f, 0.1f, 0.9f}};
        hsv.hueRange[0] = -0.25f;
        hsv.hueRange[1] = 0.4f;
        hsv.saturationRange[0] = 0.5f;
        hsv.valueRange[1] = 1.5f;
        hsv.alphaRange[0] = 0.2f;
        IpCheck(hsv);
    }
}

TEST(PlumeCook_InitializeParticleMass) {
    for (const int32 mode : {IpUnset, IpDirect, IpMassRandom}) {
        IpCase test;
        test.massMode = mode;
        test.mass = 2.25f;
        test.massRange[0] = 0.5f;
        test.massRange[1] = 4.0f;
        IpCheck(test);
    }
}

TEST(PlumeCook_InitializeParticleSpriteSize) {
    for (const int32 mode :
         {IpSizeUniform, IpSizeRandomUniform, IpSizeNonUniform, IpSizeRandomNonUniform}) {
        IpCase test;
        test.sizeMode = mode;
        test.uniformSize = 12.0f;
        test.uniformSizeRange[0] = 3.0f;
        test.uniformSizeRange[1] = 8.0f;
        test.spriteSize[0] = 6.0f;
        test.spriteSize[1] = 9.0f;
        test.spriteSizeMin[0] = 1.0f;
        test.spriteSizeMax[1] = 20.0f;
        IpCheck(test);
    }
}

// UV: Random X·Random Y(Seed 핀 645645 — Override가 거짓이라 값에 쓰이지 않음)·Random X / Y(X 다음
// Y)·Custom.
TEST(PlumeCook_InitializeParticleSpriteUv) {
    for (const int32 mode : {IpUvRandomX, IpUvRandomY, IpUvRandomXY, IpUvCustom}) {
        IpCase test;
        test.uvMode = mode;
        test.uvScale[0] = -2.0f;
        test.uvScale[1] = 0.5f;
        IpCheck(test);
    }
}

TEST(PlumeCook_InitializeParticleSpriteRotation) {
    for (const int32 mode : {IpRotationRandom, IpRotationDirect, IpRotationNormalized}) {
        IpCase test;
        test.rotationMode = mode;
        test.rotation = 0.125f;
        test.rotationRange[0] = -90.0f;
        test.rotationRange[1] = 45.0f;
        IpCheck(test);
    }
}

TEST(PlumeCook_InitializeParticleMeshScale) {
    for (const int32 mode :
         {IpSizeUniform, IpSizeRandomUniform, IpSizeNonUniform, IpSizeRandomNonUniform}) {
        IpCase test;
        test.meshScaleMode = mode;
        test.meshUniform = 1.5f;
        test.meshUniformRange[0] = 0.5f;
        test.meshUniformRange[1] = 3.0f;
        test.meshScale = VmVec3{{2.0f, 3.0f, 4.0f}};
        test.meshScaleMin = VmVec3{{0.5f, 1.0f, 1.5f}};
        test.meshScaleMax = VmVec3{{2.5f, 1.25f, 6.0f}};
        IpCheck(test);
    }
}

// Position: Direct Set·Simulation Position × 오프셋 끔·켬 × 오프셋 공간 셋(월드 이미터)과 로컬
// 이미터(Simulation Position 0, Local 공간이 그대로).
TEST(PlumeCook_InitializeParticlePosition) {
    for (const int32 mode : {IpDirect, IpPositionSimulation}) {
        IpCase plain;
        plain.positionMode = mode;
        plain.position = VmVec3{{10.0f, -20.0f, 30.0f}};
        plain.offset = VmVec3{{-5.0f, 2.0f, 7.5f}};
        IpCheck(plain);

        for (const bool localSpace : {false, true}) {
            for (const int32 space : {RotSimulation, RotWorld, RotLocal}) {
                IpCase offset = plain;
                offset.usePositionOffset = true;
                offset.offsetSpace = space;
                offset.localSpace = localSpace;
                IpCheck(offset);
            }
        }
    }
}

// Mesh 번호 Direct Set(Wrap 거짓 — 포트 함수 없음, 메시지 없음)과 음수 번호(그대로).
TEST(PlumeCook_InitializeParticleMeshIndex) {
    for (const int32 index : {3, -2}) {
        IpCase test;
        test.meshVisibilityMode = IpDirect;
        test.wrapIndex = false;
        test.meshIndex = index;
        IpCheck(test);
    }
}

// Mesh Renderer Info를 쓰는 두 분기(Direct Set + Wrap 참, Random)는 PU8 전에 막힌다: 메시지는 포트
// 함수 GetNumMeshes 하나다. 입구 평가는 데이터 포트 변수를 건너뛰고, MapGet 출력은 메시지 없는 막힌
// 포트 마커이며 포트 호출만 그것을 받는다(06.12.19절 PUD112 — Random의 MapGet_22는 Random Seed와
// 함께 낮아져도 메시지를 더하지 않는다). 고르지 않은 분기 메시지는 없다.
TEST(PlumeCook_InitializeParticleMeshBlocked) {
    ModuleBench scripts;
    REQUIRE(scripts.ready);
    REQUIRE(scripts.ImportAll());
    for (const int32 mode : {IpDirect, IpMeshRandom}) {
        IpCase test;
        test.meshVisibilityMode = mode;
        BenchFunctionEmitter function(scripts);
        IpBuild(function, Span<const IpCase>(&test, 1));
        BenchFunctionCompile compiled(function, true);
        CHECK(!compiled.compiled.succeeded);
        REQUIRE(compiled.compiled.messages.Size() == 1);
        CHECK(compiled.compiled.messages[0] == PlumeCompileMessageCode::UnsupportedFeature);
        CHECK(compiled.compiled.subjects[0].View() == "GetNumMeshes");
    }
}

TEST(PlumeCook_InitializeParticleRibbon) {
    IpCase test;
    test.widthMode = IpDirect;
    test.twistMode = IpDirect;
    test.facingMode = IpDirect;
    test.width = 8.0f;
    test.twist = 30.0f;
    test.facing = VmVec3{{1.0f, 0.0f, 0.0f}};
    IpCheck(test);

    IpCase defaults;
    defaults.widthMode = IpDirect;
    defaults.twistMode = IpDirect;
    defaults.facingMode = IpDirect;
    IpCheck(defaults);
}

// Material Random: 쓰기 참·거짓(거짓이어도 번호를 써서 뒤 무작위 호출 번호가 같다), 모듈 입력
// override(기본값 그래프를 컴파일하지 않아 뒤 호출 번호가 하나 당겨진다).
TEST(PlumeCook_InitializeParticleMaterialRandom) {
    for (const bool write : {true, false}) {
        IpCase test;
        test.writeMaterialRandom = write;
        test.lifetimeMode = IpLifetimeRandom;
        IpCheck(test);
    }

    IpCase overridden;
    overridden.overrideMaterialRandom = true;
    overridden.materialRandom = 0.3125f;
    overridden.lifetimeMode = IpLifetimeRandom;
    IpCheck(overridden);
}

// Particles.RibbonUVDistance는 Emitter.DistanceTraveled binding이다(모든 경우가 본다). 앞 모듈이
// 쓰면 그 값이다(PUD108).
TEST(PlumeCook_InitializeParticleRibbonDistance) {
    IpCase test;
    test.writeRibbonDistance = true;
    test.ribbonDistance = -6.5f;
    IpCheck(test);
}

// 무작위 묶음 static은 그 묶음 호출에만 전파된다: 비결정 이미터에서 Lifetime·Mass 묶음만
// Deterministic이면 두 값은 seed 번호 1·2(재질 난수는 Simulation Defaults라 번호를 쓰지 않음).
TEST(PlumeCook_InitializeParticleRandomness) {
    IpCase test;
    test.determinism = false;
    test.writeMaterialRandom = false;
    test.lifetimeMode = IpLifetimeRandom;
    test.massMode = IpMassRandom;
    test.randomness[IpLifetimeGroup] = IpDeterministic;
    test.randomness[IpMassGroup] = IpDeterministic;
    IpCheck(test);

    // 묶음마다 하나씩(나머지 묶음은 쓰지 않음): 그 묶음 static만 Deterministic이어도 값이 같다.
    struct Group {
        usize group;
        int32 colorMode;
        int32 sizeMode;
        int32 uvMode;
        int32 rotationMode;
        int32 meshScaleMode;
    };

    for (const Group group :
         {Group{IpColorGroup, IpColorRange, IpUnset, IpUnset, IpUnset, IpUnset},
          Group{IpSizeGroup, IpUnset, IpSizeRandomNonUniform, IpUnset, IpUnset, IpUnset},
          Group{IpUvGroup, IpUnset, IpUnset, IpUvRandomXY, IpUnset, IpUnset},
          Group{IpRotationGroup, IpUnset, IpUnset, IpUnset, IpRotationRandom, IpUnset},
          Group{IpMeshScaleGroup, IpUnset, IpUnset, IpUnset, IpUnset, IpSizeRandomUniform}}) {
        IpCase single;
        single.determinism = false;
        single.writeMaterialRandom = false;
        single.colorMode = group.colorMode;
        single.sizeMode = group.sizeMode;
        single.uvMode = group.uvMode;
        single.rotationMode = group.rotationMode;
        single.meshScaleMode = group.meshScaleMode;
        single.randomness[group.group] = IpDeterministic;
        IpCheck(single);
    }
}

// 한 단계에 호출 둘(InitializeParticle·InitializeParticle001): 입구 평가가 호출마다 따로라 둘째
// 호출의 Material Random 기본값 그래프 번호가 첫 호출 몸체 뒤이고, 같은 속성은 둘째가 덮는다.
TEST(PlumeCook_InitializeParticleTwoCalls) {
    IpCase first;
    first.lifetimeMode = IpLifetimeRandom;
    first.massMode = IpDirect;
    first.mass = 2.0f;
    IpCase second;
    second.lifetimeMode = IpLifetimeRandom;
    second.lifetimeRange[0] = 10.0f;
    second.lifetimeRange[1] = 20.0f;
    second.colorMode = IpUnset;
    const IpCase calls[] = {first, second};
    IpCheckCalls(Span<const IpCase>(calls, 2));
}

// 자산: 라이브러리 메타데이터(1.0, Initialization, 사용 mask 90, Largest, 제공 의존
// InitializeParticle), variables 스물두 줄, static 입력 스물일곱(타입·UE StaticSwitchDefaultValue),
// 호출 이름 스물셋(UE FunctionDisplayName — 포트 호출 둘은 스크립트 없이 GetNumMeshes).
TEST(PlumeCook_InitializeParticleAsset) {
    ModuleBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.ImportAll());
    const usize index = IpIndex();
    const PlumeScriptVersion& version = bench.Version(index);
    CHECK(version.version.major == 1);
    CHECK(version.version.minor == 0);
    CHECK(version.libraryVisibility == PlumeLibraryVisibility::Library);
    CHECK(IpTextIs(version.category, "Initialization"));
    CHECK(version.keywords.IsEmpty());
    CHECK(IpTextIs(version.description,
                   "Initialize common particle attributes using common settings and options."));
    CHECK(version.moduleUsageMask == 90);
    CHECK(version.numericOutputTypeSelection == PlumeNumericOutputTypeSelection::Largest);
    CHECK(!version.suggested);
    CHECK(version.moduleDependencies.IsEmpty());
    REQUIRE(version.providedDependencies.Size() == 1);
    CHECK(version.providedDependencies[0] == bench.env.Intern("InitializeParticle"));

    struct Variable {
        StringView name;
        StringView type;
        PlumeDefaultMode mode;
        StringView binding;
    };

    const Variable variables[IpVariableCount] = {
        {"Particles.RibbonUVDistance", "float", PlumeDefaultMode::Binding,
         "Emitter.DistanceTraveled"},
        {"Particles.Position", "position", PlumeDefaultMode::FailIfPreviouslyNotSet, ""},
        {"Module.Material Random", "float", PlumeDefaultMode::Custom, ""},
        {"Module.Sprite Rotation Angle Min", "float", PlumeDefaultMode::Custom, ""},
        {"Module.Sprite Size", "vec2", PlumeDefaultMode::Custom, ""},
        {"Module.Sprite Rotation Angle Max", "float", PlumeDefaultMode::Custom, ""},
        {"Module.Uniform Sprite Size", "float", PlumeDefaultMode::Custom, ""},
        {"Module.Uniform Sprite Size Min", "float", PlumeDefaultMode::Custom, ""},
        {"Module.Uniform Sprite Size Max", "float", PlumeDefaultMode::Custom, ""},
        {"Module.Hue Shift Range", "vec2", PlumeDefaultMode::Custom, ""},
        {"Module.Sprite Size Min", "vec2", PlumeDefaultMode::Custom, ""},
        {"Module.Sprite Size Max", "vec2", PlumeDefaultMode::Custom, ""},
        {"Module.Saturation Range", "vec2", PlumeDefaultMode::Custom, ""},
        {"Module.Mesh Uniform Scale", "float", PlumeDefaultMode::Custom, ""},
        {"Module.Mesh Scale Min", "vec3", PlumeDefaultMode::Custom, ""},
        {"Module.Value Range", "vec2", PlumeDefaultMode::Custom, ""},
        {"Module.Mesh Scale Max", "vec3", PlumeDefaultMode::Custom, ""},
        {"Module.Alpha Scale Range", "vec2", PlumeDefaultMode::Custom, ""},
        {"Module.Mesh Uniform Scale Min", "float", PlumeDefaultMode::Custom, ""},
        {"Module.Mesh Uniform Scale Max", "float", PlumeDefaultMode::Custom, ""},
        {"Module.Lifetime Max", "float", PlumeDefaultMode::Custom, ""},
        {"Module.Lifetime Min", "float", PlumeDefaultMode::Custom, ""},
    };
    REQUIRE(version.variables.Size() == IpVariableCount);
    for (usize item = 0; item < IpVariableCount; ++item) {
        const PlumeScriptVariable& variable = version.variables[item];
        const Variable& wanted = variables[item];
        CHECK(variable.name == bench.env.Intern(wanted.name));
        CHECK(variable.type == bench.env.Intern(wanted.type));
        CHECK(variable.defaultMode == wanted.mode);
        CHECK(wanted.binding.IsEmpty()
                  ? variable.defaultBinding == Name()
                  : variable.defaultBinding == bench.env.Intern(wanted.binding));
    }

    struct Static {
        StringView name;
        StringView type;
        int32 value;
    };

    // UE StaticSwitchDefaultValue(bool 참은 −1)다.
    const Static statics[IpStaticCount] = {
        {"Write Material Random", "bool", VmTrue},
        {"Lifetime Mode", PlumeLifetimeModeTypeName, 0},
        {"Color Mode", PlumeColorInitializationModeTypeName, 1},
        {"Color Channel Mode", PlumeChannelCorrelationTypeName, 1},
        {"AdjustHue", "bool", VmTrue},
        {"AdjustSaturation", "bool", 0},
        {"AdjustValue", "bool", 0},
        {"AdjustAlpha", "bool", 0},
        {"Mass Mode", PlumeMassInitializationModeTypeName, 0},
        {"Sprite Size Mode", PlumeSizeScaleModeTypeName, 0},
        {"Sprite UV Mode", PlumeUvFlippingModeTypeName, 0},
        {"Sprite Rotation Mode", PlumeSpriteRotationModeTypeName, 0},
        {"Mesh Scale Mode", PlumeSizeScaleModeTypeName, 0},
        {"Position Mode", PlumePositionInitializationModeTypeName, 2},
        {"UsePositionOffset", "bool", 0},
        {"Mesh Renderer Array Visibility Mode", PlumeUnsetDirectSetRandomTypeName, 0},
        {"Wrap Index By Mesh Count", "bool", VmTrue},
        {"Ribbon Width Mode", PlumeUnsetDirectSetTypeName, 0},
        {"Ribbon Twist Mode", PlumeUnsetDirectSetTypeName, 0},
        {"Ribbon Facing Mode", PlumeUnsetDirectSetTypeName, 0},
        {"Lifetime Randomness Mode", PlumeRandomnessModeTypeName, 0},
        {"Color Randomness Mode", PlumeRandomnessModeTypeName, 0},
        {"Mass Randomness Mode", PlumeRandomnessModeTypeName, 0},
        {"Sprite Size Randomness Mode", PlumeRandomnessModeTypeName, 0},
        {"Sprite UV Randomness Mode", PlumeRandomnessModeTypeName, 0},
        {"Sprite Rotation Randomness Mode", PlumeRandomnessModeTypeName, 0},
        {"Mesh Scale Randomness Mode", PlumeRandomnessModeTypeName, 0},
    };
    constexpr StringView calls[IpCallCount] = {"CalculateRandomRangeFloat",
                                               "CalculateRandomRangeFloat001",
                                               "CalculateRandomRangeFloat002",
                                               "CalculateRandomRangeFloat003",
                                               "CalculateRandomRangeFloat004",
                                               "CalculateRandomRangeFloat005",
                                               "CalculateRandomRangeFloat006",
                                               "CalculateRandomRangeFloat007",
                                               "CalculateRandomRangeFloat008",
                                               "CalculateRandomRangeFloat009",
                                               "CalculateRandomRangeFloat010",
                                               "CalculateRandomRangeFloat011",
                                               "CalculateRandomRange",
                                               "CalculateRandomRange001",
                                               "CalculateRandomRange003",
                                               "CalculateRandomBool",
                                               "CalculateRandomBool001",
                                               "CalculateRandomRangeInteger",
                                               "SimulationPosition",
                                               "TransformVector",
                                               "HueShiftLinearColor",
                                               "GetNumMeshes",
                                               "GetNumMeshes001"};
    struct ModeEdge {
        StringView group;
        StringView call;
    };

    // 묶음 static은 그 묶음 호출에만 이어진다(전파 오배선은 값 시험이 못 잡는 경우가 있다).
    constexpr ModeEdge modeEdges[IpModeEdgeCount] = {
        {"Lifetime Randomness Mode", "CalculateRandomRangeFloat004"},
        {"Color Randomness Mode", "CalculateRandomRange003"},
        {"Color Randomness Mode", "CalculateRandomRangeFloat005"},
        {"Color Randomness Mode", "CalculateRandomRangeFloat006"},
        {"Color Randomness Mode", "CalculateRandomRangeFloat007"},
        {"Color Randomness Mode", "CalculateRandomRangeFloat008"},
        {"Color Randomness Mode", "CalculateRandomRangeFloat009"},
        {"Color Randomness Mode", "CalculateRandomRangeFloat010"},
        {"Mass Randomness Mode", "CalculateRandomRangeFloat011"},
        {"Sprite Size Randomness Mode", "CalculateRandomRange"},
        {"Sprite Size Randomness Mode", "CalculateRandomRangeFloat002"},
        {"Sprite UV Randomness Mode", "CalculateRandomBool"},
        {"Sprite UV Randomness Mode", "CalculateRandomBool001"},
        {"Sprite Rotation Randomness Mode", "CalculateRandomRangeFloat"},
        {"Mesh Scale Randomness Mode", "CalculateRandomRange001"},
        {"Mesh Scale Randomness Mode", "CalculateRandomRangeFloat003"},
    };
    bool staticSeen[IpStaticCount] = {};
    bool callSeen[IpCallCount] = {};
    bool modeSeen[IpModeEdgeCount] = {};
    Guid staticIds[IpStaticCount] = {};
    Guid callIds[IpCallCount] = {};
    usize staticInputs = 0;
    usize callNodes = 0;
    auto inputLease = bench.env.types.AcquireValueType(
        GeneratedType<PlumeInputNodeProperties>::Id(), TypeKind::Struct);
    auto callLease = bench.env.types.AcquireValueType(GeneratedType<PlumeCallNodeProperties>::Id(),
                                                      TypeKind::Struct);
    REQUIRE(static_cast<bool>(inputLease));
    REQUIRE(static_cast<bool>(callLease));
    const Name inputKind = bench.env.Intern(PlumeNodeTypeName(PlumeNodeKind::Input));
    const Name callKind = bench.env.Intern(PlumeNodeTypeName(PlumeNodeKind::Call));
    for (const nodegraph::Graph& graph : bench.Graph(index).graphs) {
        for (const nodegraph::GraphNode& node : graph.nodes) {
            if (node.type == inputKind) {
                PlumeInputNodeProperties properties(bench.env.allocator);
                REQUIRE(static_cast<bool>(LoadStructRecord(
                    bench.env.allocator, bench.env.objects, bench.env.objects.OwnerAccess(),
                    node.properties.bytes.View(), inputLease.Value(), &properties)));
                if (!properties.isStatic) {
                    continue;
                }

                ++staticInputs;
                for (usize item = 0; item < IpStaticCount; ++item) {
                    if (properties.name != bench.env.Intern(statics[item].name)) {
                        continue;
                    }

                    CHECK(!staticSeen[item]);
                    staticSeen[item] = true;
                    staticIds[item] = node.id;
                    CHECK(properties.type == bench.env.Intern(statics[item].type));
                    const Array<uint8> wanted = pct::IntBytes({statics[item].value});
                    CHECK(IpSameBytes(properties.defaultValue, wanted));
                }
            } else if (node.type == callKind) {
                PlumeCallNodeProperties properties(bench.env.allocator);
                REQUIRE(static_cast<bool>(LoadStructRecord(
                    bench.env.allocator, bench.env.objects, bench.env.objects.OwnerAccess(),
                    node.properties.bytes.View(), callLease.Value(), &properties)));
                ++callNodes;
                for (usize item = 0; item < IpCallCount; ++item) {
                    if (properties.name == bench.env.Intern(calls[item])) {
                        CHECK(!callSeen[item]);
                        callSeen[item] = true;
                        callIds[item] = node.id;
                    }
                }
            }
        }
    }

    const Name modePin = bench.env.Intern("Randomness Mode");
    usize modeEdgeCount = 0;
    for (const nodegraph::Graph& graph : bench.Graph(index).graphs) {
        for (const nodegraph::GraphEdge& edge : graph.edges) {
            if (edge.toPin != modePin) {
                continue;
            }

            ++modeEdgeCount;
            StringView group;
            StringView call;
            for (usize item = 0; item < IpStaticCount; ++item) {
                if (staticSeen[item] && staticIds[item] == edge.fromNode) {
                    group = statics[item].name;
                }
            }

            for (usize item = 0; item < IpCallCount; ++item) {
                if (callSeen[item] && callIds[item] == edge.toNode) {
                    call = calls[item];
                }
            }

            bool listed = false;
            for (usize item = 0; item < IpModeEdgeCount; ++item) {
                if (modeEdges[item].group == group && modeEdges[item].call == call) {
                    CHECK(!modeSeen[item]);
                    modeSeen[item] = true;
                    listed = true;
                }
            }

            CHECK(listed);
        }
    }

    CHECK(modeEdgeCount == IpModeEdgeCount);
    for (usize item = 0; item < IpModeEdgeCount; ++item) {
        CHECK(modeSeen[item]);
    }

    CHECK(staticInputs == IpStaticCount);
    CHECK(callNodes == IpCallCount);
    for (usize item = 0; item < IpStaticCount; ++item) {
        CHECK(staticSeen[item]);
    }

    for (usize item = 0; item < IpCallCount; ++item) {
        CHECK(callSeen[item]);
    }
}

} // namespace rocks::plume_cook_test
