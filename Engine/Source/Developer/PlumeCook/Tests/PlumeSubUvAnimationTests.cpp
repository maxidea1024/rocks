#include "PlumeCurveModuleRig.h"
#include "PlumeRendererInfoModuleRig.h"
#include "PlumeSubUvExpected.h"

#include <Base/InitializerList.h>
#include <Plume/MeshRendererInfoPort.generated.h>
#include <Plume/PlumeLibraryEnums.h>
#include <Plume/PlumeLibraryVisibility.h>
#include <Plume/PlumePortSourceKind.h>
#include <Plume/PlumeMeshRendererProperties.generated.h>
#include <Plume/PlumeScriptVersion.h>
#include <Plume/PlumeSpriteRendererProperties.generated.h>
#include <Plume/SpriteRendererInfoPort.generated.h>
#include <Plume/PlumeTypeRegistry.h>
#include <TestSupport/Test.h>

#include <stdio.h>

// PU4f4b SubUV Animation golden이다(Docs/Design/Plume/06-ScriptGraphAndCompile/
// 06.12.22-SubUvAnimation.ko.md "시험"): 엔진 원본 Modules/Update/SubUV/V2/SubUVAnimation을 Manual
// 설정으로 입자 갱신에 부르고 여러 프레임(BenchFrames) 돌려, 프레임마다 행의
// Particles.SubImageIndex와 상태(Particles.SubUVAnimation.*)를 판독 식 차례로 계산한 값과 bit로
// 비교한다. 행마다 다른 입력은 입자 생성이 쓴 속성(NormalizedAge·상태·좌표 probe)이다.
// 커브 분기(PU8e3b PlumeCurveModule_SubUvCurves)와 Automatic 분기(PU8f3 PlumeCook_SubUvAutomatic —
// 렌더러 정보 포트)의 값 golden은 포트 실행 객체가 필요해 호스트로 돈다(PlumeCurveModuleRig.h·
// PlumeRendererInfoModuleRig.h).
namespace rocks::plume_cook_test {

namespace {

namespace pct = plume_compiler_test;

// 프레임 수다(Engine.DeltaTime 0.25 — Infinite Loop 누적이 여러 번 접히고, Random Every Frame
// 0.3 간격이 새 값·유지를 두 번 번갈아 낸다).
constexpr usize SuFrames = 4;
constexpr StringView SuCall = "SubUVAnimation";
constexpr StringView SuIndexName = "Particles.SubImageIndex";
constexpr StringView SuAlternateName = "Particles.SubUVAnimation.SubImageIndex";
constexpr StringView SuAccumulatedName = "Particles.SubUVAnimation.AccumulatedLoopTime";
constexpr StringView SuOnceName = "Particles.SubUVAnimation.DoOnce";
constexpr StringView SuTimerName = "Particles.SubUVAnimation.RandomSubUVTimer";
constexpr StringView SuAgeName = "Particles.NormalizedAge";
constexpr StringView SuXProbe = "Particles.XProbe";
constexpr StringView SuYProbe = "Particles.YProbe";

// static 핀 이름이다.
constexpr StringView SuModePin = "SubUV Animation Mode";
constexpr StringView SuSetupPin = "Define SubUV Setup Manually";
constexpr StringView SuPlaybackPin = "Playback Mode";
constexpr StringView SuBoundaryPin = "Loop Range Boundary";
constexpr StringView SuStartPin = "UseStartFrame";
constexpr StringView SuEndPin = "UseEndFrame";
constexpr StringView SuXYPin = "Index By X/Y Coordinate";
constexpr StringView SuTruncatePin = "Truncate Y Coordinate";
constexpr StringView SuAlternatePin = "Output Alternate Renderer Binding";
constexpr StringView SuRandomStartPin = "Random Start Frame";
constexpr StringView SuEvaluationPin = "Evaluation Type";
constexpr StringView SuOverridePin = "Override Seed";
constexpr StringView SuFixedPin = "Fixed Random Seed";
constexpr StringView SuPlayRateScalePin = "UsePlayRateScale";
constexpr StringView SuRendererPin = "Renderer Type";
constexpr StringView SuRandomnessPin = "Randomness Mode";
// Define SubUV Setup Manually의 Automatic·Manual 값, Renderer Type의 Sprite·Mesh 값이다.
constexpr int32 SuAutomatic = 0;
constexpr int32 SuManual = 1;
constexpr int32 SuSprite = 0;
constexpr int32 SuMesh = 1;
// Automatic 설정의 렌더러 정보 override다(모듈 매개변수 — Value 모드, 09.14.8절). Sprite 입력
// 이름 끝 빈칸은 UE 그대로다.
constexpr StringView SuSpriteInfoAlias = "SubUVAnimation.Sprite Renderer ";
constexpr StringView SuMeshInfoAlias = "SubUVAnimation.Mesh Renderer";
constexpr StringView SuSpriteInfoType = "SpriteRendererInfoPort";
constexpr StringView SuMeshInfoType = "MeshRendererInfoPort";
constexpr StringView SuInfoInput = "RendererInfo";
constexpr StringView SuRendererName = "Renderer";
// 렌더러 SubImageSize와 무시되는 Manual 크기다(Automatic은 렌더러 값 — Manual 입력을 써도 안
// 읽는다).
constexpr VmVec2 SuRendererSize{{4.0f, 4.0f}};
constexpr VmVec2 SuIgnoredManualSize{{5.0f, 3.0f}};
// 프레임 0에 생긴 입자가 프레임 1 갱신을 지난다.
constexpr usize SuInfoFrames = 2;

// 입력 이름이다(호출 이름공간).
constexpr StringView SuStartOverrideName = "SubUVAnimation.Start Frame Range Override";
constexpr StringView SuEndOverrideName = "SubUVAnimation.End Frame Range Override";
constexpr StringView SuSizeName = "SubUVAnimation.Manual SubImage Size";
constexpr StringView SuBlendName = "SubUVAnimation.Is SubUV Blending Enabled On Renderer";
constexpr StringView SuLookupScaleName = "SubUVAnimation.SubUV Lookup Index Scale";
constexpr StringView SuStartOffsetName = "SubUVAnimation.Start Frame Offset";
constexpr StringView SuPlayRateName = "SubUVAnimation.Play Rate";
constexpr StringView SuFpsName = "SubUVAnimation.Frames Per Second";
constexpr StringView SuStartTimeName = "SubUVAnimation.Start Time Offset";
constexpr StringView SuLoopBoundaryName = "SubUVAnimation.Loop Boundary Min/Max";
constexpr StringView SuDirectName = "SubUVAnimation.Direct Frame Index";
constexpr StringView SuXName = "SubUVAnimation.X Coordinate";
constexpr StringView SuYName = "SubUVAnimation.Y Coordinate";
constexpr StringView SuRandomSeedName = "SubUVAnimation.Random Seed";
constexpr StringView SuIntervalName = "SubUVAnimation.Random Change Interval";

// 입자 생성이 행마다 쓰는 값이다. 나이는 판 둘(행이 셋이라 음수·0·정수·소수를 나눈다 — 0 행은
// 섞지 않는 Linear의 음수 색인).
constexpr float SuAges[BenchRows] = {-0.35f, 2.0f, 0.4375f};
// 커브 경우의 NormalizedAge다: 세 행 모두 커브 시간 범위([0, 1]) 안이라 LUT 끝 clamp가 아닌 안쪽
// 표본을 본다(PU8e3b).
constexpr float SuCurveAges[BenchRows] = {0.18f, 0.62f, 0.91f};
constexpr float SuOtherAges[BenchRows] = {0.0f, -1.0f, 0.75f};
constexpr float SuAccumulated[BenchRows] = {0.0f, 1.3f, -0.6f};
constexpr float SuXs[BenchRows] = {-3.0f, 5.5f, 11.0f};
constexpr float SuYs[BenchRows] = {2.7f, -1.0f, 9.25f};
// Random Every Frame 생성 쓰기다(규칙 7 — 다른 이름공간 출력이면 유지 프레임이 읽는다).
constexpr float SuSpawnIndices[BenchRows] = {7.5f, -2.0f, 30.25f};

// Random 시험 값 함수의 Engine.System.TickCount 기준(프레임 번호를 더함)과 묶음 seed G다(0이 아니고
// 서로 다르다).
constexpr int32 SuTickBase = 0x1D3;
constexpr int32 SuEmitterSeed = 0x2B9;

// Set Bool By Timer 함수 bench 값이다(Attribute가 Delta보다 큼·같음·작음).
constexpr StringView SuTimerProbe = "Particles.TimerProbe";
constexpr StringView SuTimerActiveName = "Particles.TimerActive";
constexpr StringView SuTimerAttributeName = "Particles.TimerAttribute";
constexpr float SuTimerAttributes[BenchRows] = {0.5f, 0.25f, 0.1f};
constexpr float SuTimerAmount = 0.3f;
constexpr float SuTimerDelta = 0.25f;

// 경우다: 호출 하나와 생성 쓰기.
struct SuCase {
    SubUvCall call;
    bool alternate = false;
    // 생성이 쓰는 NormalizedAge 판(BenchRows개)이다.
    const float* ages = SuAges;
    // 참이면 생성이 상태 AccumulatedLoopTime을 행마다 쓴다(Infinite Loop 행 구별).
    bool spawnAccumulated = false;
    // 참이면 생성이 Particles.SubImageIndex를 행마다 쓴다(Random Every Frame — 규칙 7).
    bool spawnIndex = false;
};

// 행 하나의 프레임 사이 상태다.
struct SuRowState {
    SubUvLoopState loop;
    SubUvRandomState random;
};

bool SuRandom(const SubUvCall& call) noexcept {
    return call.mode == SubUvRandom || call.randomStartFrame;
}

void SuWriteVec2IfDifferent(BenchChain& update, StringView name, const VmVec2& value,
                            const VmVec2& base) noexcept {
    if (pct::FloatBits(value.v[0]) != pct::FloatBits(base.v[0]) ||
        pct::FloatBits(value.v[1]) != pct::FloatBits(base.v[1])) {
        update.Write(name, "vec2", pct::FloatBytes({value.v[0], value.v[1]}));
    }
}

// 입력 override다(모듈 기본값과 다른 값만 쓴다). X/Y 좌표는 행마다 다른 probe 속성에서 옮긴다.
void SuInputs(BenchChain& update, const SubUvCall& call) noexcept {
    const SubUvCall base;
    BenchWriteIntIfChanged(update, SuStartOverrideName, "int", call.startOverride,
                           base.startOverride);
    BenchWriteIntIfChanged(update, SuEndOverrideName, "int", call.endOverride, base.endOverride);
    SuWriteVec2IfDifferent(update, SuSizeName, call.size, base.size);
    if (call.blend) {
        update.Write(SuBlendName, "bool", pct::IntBytes({VmTrue}));
    }

    BenchWriteFloatIfChanged(update, SuLookupScaleName, call.lookupScale, base.lookupScale);
    BenchWriteIntIfChanged(update, SuStartOffsetName, "int", call.startFrameOffset,
                           base.startFrameOffset);
    BenchWriteFloatIfChanged(update, SuPlayRateName, call.playRate, base.playRate);
    BenchWriteIntIfChanged(update, SuFpsName, "int", call.framesPerSecond, base.framesPerSecond);
    BenchWriteFloatIfChanged(update, SuStartTimeName, call.startTimeOffset, base.startTimeOffset);
    SuWriteVec2IfDifferent(update, SuLoopBoundaryName, call.loopBoundary, base.loopBoundary);
    BenchWriteFloatIfChanged(update, SuDirectName, call.directIndex, base.directIndex);
    BenchWriteIntIfChanged(update, SuRandomSeedName, "int", call.randomSeed, base.randomSeed);
    BenchWriteFloatIfChanged(update, SuIntervalName, call.randomInterval, base.randomInterval);
    if (call.indexByXY) {
        update.Copy(SuXProbe, SuXName, "float");
        update.Copy(SuYProbe, SuYName, "float");
    }
}

// Manual 설정 SubUV 호출 노드다(static 열셋을 저장하고, Randomness Mode·Renderer Type·
// UsePlayRateScale은 핀만 둔다 — 저장 값이 없으면 피호출 static 기본값, 6.12.7절 PUD65. Random
// 모드 Float 호출에 이어지는 모듈 static Input은 호출 핀이 없으면 낡은 호출이다).
Guid SuModuleCall(BenchFunctionEmitter& function, const SubUvCall& call, bool alternate) noexcept {
    const Guid node = function.Call(SuCall, PlumeEngineScriptSubUVAnimationId,
                                    {{"Source", "parameterMap"},
                                     {SuModePin, PlumeSubUvLookupModeV2TypeName, true},
                                     {SuSetupPin, PlumeAutomaticManualTypeName, true},
                                     {SuPlaybackPin, PlumeFpsPlayrateTypeName, true},
                                     {SuBoundaryPin, PlumeWrapClampTypeName, true},
                                     {SuStartPin, "bool", true},
                                     {SuEndPin, "bool", true},
                                     {SuXYPin, "bool", true},
                                     {SuTruncatePin, "bool", true},
                                     {SuAlternatePin, "bool", true},
                                     {SuRandomStartPin, "bool", true},
                                     {SuEvaluationPin, PlumeRandomnessEvaluationTypeName, true},
                                     {SuOverridePin, "bool", true},
                                     {SuFixedPin, "bool", true},
                                     {SuRandomnessPin, PlumeRandomnessModeTypeName, true},
                                     {SuRendererPin, PlumeMeshOrSpriteTypeName, true},
                                     {SuPlayRateScalePin, "bool", true}},
                                    {{"Dest", "parameterMap"}});
    function.SetInt(node, SuModePin, call.mode);
    function.SetInt(node, SuSetupPin, SuManual);
    function.SetInt(node, SuPlaybackPin, call.playbackMode);
    function.SetInt(node, SuBoundaryPin, call.boundary);
    function.SetBool(node, SuStartPin, call.useStartFrame);
    function.SetBool(node, SuEndPin, call.useEndFrame);
    function.SetBool(node, SuXYPin, call.indexByXY);
    function.SetBool(node, SuTruncatePin, call.truncateY);
    function.SetBool(node, SuAlternatePin, alternate);
    function.SetBool(node, SuRandomStartPin, call.randomStartFrame);
    function.SetInt(node, SuEvaluationPin, call.evaluationType);
    function.SetBool(node, SuOverridePin, call.overrideSeed);
    function.SetBool(node, SuFixedPin, call.fixedSeed);
    return node;
}

Guid SuBuild(BenchFunctionEmitter& function, const SuCase& test) noexcept {
    BenchWriteRows(function, SuAgeName, "float", test.ages, 1);
    if (test.spawnAccumulated) {
        BenchWriteRows(function, SuAccumulatedName, "float", SuAccumulated, 1);
    }

    if (test.spawnIndex) {
        BenchWriteRows(function, SuIndexName, "float", SuSpawnIndices, 1);
    }

    if (test.call.indexByXY) {
        BenchWriteRows(function, SuXProbe, "float", SuXs, 1);
        BenchWriteRows(function, SuYProbe, "float", SuYs, 1);
    }

    SuInputs(function.update, test.call);
    const Guid call = SuModuleCall(function, test.call, test.alternate);
    function.update.Then(call);
    return call;
}

// 행 row의 프레임 frame 기대 색인이다(Infinite Loop·Random은 상태를 넘긴다).
float SuExpected(const SuCase& test, const SubUvFrames& frames, usize frame, usize row,
                 SuRowState& state) noexcept {
    const SubUvCall& call = test.call;
    const int32 unique = static_cast<int32>(row);
    const int32 tickCount = SuTickBase + static_cast<int32>(frame);
    if (call.mode == SubUvRandom) {
        const RandomSeeds seeds = SubUvRandomSeeds(call, unique, tickCount, SuEmitterSeed);
        return SubUvRandomStep(call, frames, seeds, BenchDeltaTime, test.alternate, state.random);
    }

    const float start = call.randomStartFrame && call.mode != SubUvDirectIndex
                            ? SubUvNormalizedStartOf(frames, unique, tickCount, SuEmitterSeed)
                            : 0.0f;
    if (call.mode == SubUvLinear) {
        const float local = test.ages[row] * call.lookupScale;
        return SubUvLinearOf(call, frames, SubUvIndexOf(call, frames, local, start));
    }

    if (call.mode == SubUvInfiniteLoop) {
        const float local = SubUvLoopLocalOf(call, frames, BenchDeltaTime, state.loop);
        return SubUvLoopIndexOf(call, frames, SubUvIndexOf(call, frames, local, start));
    }

    pct::Need(call.mode == SubUvDirectIndex, "sub uv golden mode has no expected function");
    SubUvCall rowCall = call;
    rowCall.x = SuXs[row];
    rowCall.y = SuYs[row];
    return SubUvDirectOf(rowCall);
}

// 행 row의 이 프레임 출력·상태가 기대값인가.
bool SuRowIs(const SuCase& test, pct::VmRun& run, usize row, float expected,
             const SuRowState& state) noexcept {
    const StringView output = test.alternate ? SuAlternateName : SuIndexName;
    bool same = pct::FloatBits(run.OutFloat(output, 0, row)) == pct::FloatBits(expected);
    if (test.call.mode == SubUvInfiniteLoop) {
        same = same && pct::FloatBits(run.OutFloat(SuAccumulatedName, 0, row)) ==
                           pct::FloatBits(state.loop.accumulated);
    }

    if (test.call.mode == SubUvRandom && test.call.evaluationType == SubUvEveryFrame) {
        same = same && pct::FloatBits(run.OutFloat(SuTimerName, 0, row)) ==
                           pct::FloatBits(state.random.timer);
    }

    return same && run.OutInt(SuOnceName, 0, row) == VmTrue;
}

// 경우 하나를 여러 프레임 돌려 행마다 bit로 비교한다. Random은 결정성을 켜고, 값 함수가 프레임마다
// TickCount를 바꾼다(prepare가 프레임 번호를 고친다 — 06.12.22절 시험).
void SuCheck(ModuleBench& bench, const SuCase& test) noexcept {
    BenchFunctionEmitter function(bench);
    SuBuild(function, test);
    BenchFunctionCompile compiled(function, SuRandom(test.call));
    REQUIRE(compiled.Clean());

    const SubUvFrames frames = SubUvFramesOf(test.call);
    SuRowState states[BenchRows];
    for (usize row = 0; row < BenchRows; ++row) {
        states[row].loop.accumulated = test.spawnAccumulated ? SuAccumulated[row] : 0.0f;
        states[row].random.common = test.spawnIndex ? SuSpawnIndices[row] : 0.0f;
    }

    usize current = 0;
    const auto values = [&current](PlumeUniformSourceKind kind, StringView name,
                                   uint32 component) noexcept -> uint32 {
        if (kind == PlumeUniformSourceKind::Engine && component == 0) {
            if (name == "Engine.System.TickCount") {
                return static_cast<uint32>(SuTickBase + static_cast<int32>(current));
            }

            if (name == "Emitter.RandomSeed") {
                return static_cast<uint32>(SuEmitterSeed);
            }
        }

        return BenchValues(kind, name, component);
    };
    const auto prepare = [&current](usize frame, pct::VmRun&) noexcept { current = frame; };
    usize visited = 0;
    bool rowsMatch = true;
    const auto visit = [&](usize frame, pct::VmRun& run, usize alive) noexcept {
        visited = frame + 1;
        rowsMatch = rowsMatch && alive == BenchRows;
        // 출력 이름공간은 하나만 쓴다(다른 쪽은 layout에 없다 — 생성이 공용 이름을 쓴 경우 빼고).
        if (!(test.alternate && test.spawnIndex)) {
            const StringView other = test.alternate ? SuIndexName : SuAlternateName;
            rowsMatch = rowsMatch && !static_cast<bool>(run.layout.FindVariable(other));
        }

        for (usize row = 0; row < alive; ++row) {
            const float expected = SuExpected(test, frames, frame, row, states[row]);
            const bool same = SuRowIs(test, run, row, expected, states[row]);
            if (!same) {
                const StringView output = test.alternate ? SuAlternateName : SuIndexName;
                fprintf(stderr, "sub uv frame %u row %u: %.9g (expected %.9g)\n",
                        static_cast<uint32>(frame), static_cast<uint32>(row),
                        run.OutFloat(output, 0, row), expected);
            }

            rowsMatch = rowsMatch && same;
        }
    };

    BenchFrames(compiled.compiled.data, values, SuFrames, prepare, visit);
    CHECK(rowsMatch);
    CHECK(visited == SuFrames);
}

// 커브 포트 분기 경우다: 저장할 static 몇 개와 컴파일된 포트 근원 하나의 class다.
struct SuPortCase {
    int32 setup;
    int32 mode;
    int32 renderer;
    bool playRateScale;
    StringView portClass;
};

} // namespace

TEST(PlumeCook_SubUvLinear) {
    ModuleBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.ImportAll());
    // UseStartFrame × UseEndFrame × 섞기(여덟) — 범위 덮기·정사각 아닌 크기·배율·시작 offset.
    for (const bool useStart : {false, true}) {
        for (const bool useEnd : {false, true}) {
            for (const bool blend : {false, true}) {
                SuCase test;
                test.call.useStartFrame = useStart;
                test.call.useEndFrame = useEnd;
                test.call.blend = blend;
                test.call.startOverride = 3;
                test.call.endOverride = 17;
                test.call.size = VmVec2{{5.0f, 3.0f}};
                test.call.lookupScale = 1.7f;
                test.call.startFrameOffset = 2;
                SuCheck(bench, test);
            }
        }
    }

    // 모듈 기본 입력(8 × 8, 배율 1, offset 0) × 나이 판 둘 × 섞기.
    for (const float* ages : {SuAges, SuOtherAges}) {
        for (const bool blend : {false, true}) {
            SuCase defaults;
            defaults.ages = ages;
            defaults.call.blend = blend;
            SuCheck(bench, defaults);
        }
    }

    // 시작 > 끝(범위가 뒤집힘 — max·min으로 프레임 수).
    SuCase reversed;
    reversed.call.useStartFrame = true;
    reversed.call.useEndFrame = true;
    reversed.call.startOverride = 20;
    reversed.call.endOverride = 4;
    SuCheck(bench, reversed);
}

TEST(PlumeCook_SubUvInfiniteLoop) {
    ModuleBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.ImportAll());
    // Loops Per Second·Frames Per Second × Wrap·Clamp × 섞기 × UseEndFrame, Start Time Offset(첫
    // 프레임만 더함), Loop Boundary X 음수, 상태 누적(생성이 행마다 다른 누적 시간을 씀).
    for (const int32 playback : {SubUvLoopsPerSecond, SubUvFramesPerSecond}) {
        for (const int32 boundary : {SubUvWrap, SubUvClamp}) {
            for (const bool blend : {false, true}) {
                for (const bool useEnd : {false, true}) {
                    SuCase test;
                    test.spawnAccumulated = true;
                    test.call.mode = SubUvInfiniteLoop;
                    test.call.playbackMode = playback;
                    test.call.boundary = boundary;
                    test.call.blend = blend;
                    test.call.useEndFrame = useEnd;
                    test.call.endOverride = 11;
                    test.call.playRate = 1.35f;
                    test.call.framesPerSecond = 24;
                    test.call.startTimeOffset = 0.37f;
                    test.call.loopBoundary = VmVec2{{-0.2f, 0.85f}};
                    SuCheck(bench, test);
                }
            }
        }
    }

    // UseStartFrame(lerp 갈래)와 생성이 상태를 쓰지 않는 경우(누적 0에서).
    SuCase start;
    start.call.mode = SubUvInfiniteLoop;
    start.call.useStartFrame = true;
    start.call.startOverride = 5;
    start.call.playRate = 0.9f;
    SuCheck(bench, start);
}

TEST(PlumeCook_SubUvDirectIndex) {
    ModuleBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.ImportAll());
    // 직접 색인.
    SuCase direct;
    direct.call.mode = SubUvDirectIndex;
    direct.call.directIndex = 13.6f;
    SuCheck(bench, direct);
    // X/Y 좌표(x 음수·소수·넘침, y 소수·음수) × Truncate Y 참·거짓, 정사각 아닌 크기(행 × Z.Y가
    // Z.X와 갈림).
    for (const bool truncate : {true, false}) {
        SuCase coordinates;
        coordinates.call.mode = SubUvDirectIndex;
        coordinates.call.indexByXY = true;
        coordinates.call.truncateY = truncate;
        coordinates.call.size = VmVec2{{4.0f, 6.0f}};
        SuCheck(bench, coordinates);
    }
}

TEST(PlumeCook_SubUvRandom) {
    ModuleBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.ImportAll());
    // Every Frame(0.3 간격 — 새 값·유지 번갈아) × 섞기 × 출력 이름공간. 생성이 공용 색인을 쓴다.
    for (const bool blend : {false, true}) {
        for (const bool alternate : {false, true}) {
            SuCase test;
            test.spawnIndex = true;
            test.alternate = alternate;
            test.call.mode = SubUvRandom;
            test.call.blend = blend;
            test.call.randomInterval = 0.3f;
            // 시작만 켠다(끝 override 13은 쓰여도 UseEndFrame이 거짓이라 값에 닿지 않는다 —
            // E = Z.X × Z.Y − 1).
            test.call.useStartFrame = true;
            test.call.startOverride = 2;
            test.call.endOverride = 13;
            SuCheck(bench, test);
        }
    }

    // Spawn Only(전파 — 입자마다 프레임 사이 같은 값), Override Seed + Random Seed, Fixed Random
    // Seed(모든 행 같은 값 — 기본 간격 0.1 < Delta 0.25라 Every Frame이어도 늘 새 값이다. 유지
    // 갈래는 위 0.3 간격 경우가 본다).
    SuCase spawnOnly;
    spawnOnly.call.mode = SubUvRandom;
    spawnOnly.call.evaluationType = SubUvSpawnOnly;
    SuCheck(bench, spawnOnly);
    SuCase overridden;
    overridden.call.mode = SubUvRandom;
    overridden.call.evaluationType = SubUvSpawnOnly;
    overridden.call.overrideSeed = true;
    overridden.call.randomSeed = 0x5E1;
    SuCheck(bench, overridden);
    for (const bool overrideSeed : {false, true}) {
        SuCase fixed;
        fixed.spawnIndex = true;
        fixed.call.mode = SubUvRandom;
        fixed.call.fixedSeed = true;
        fixed.call.overrideSeed = overrideSeed;
        fixed.call.randomSeed = 0x5E1;
        SuCheck(bench, fixed);
    }

    // Random Start Frame(Integer 호출 — 저장 값 Spawn Only): Linear·Infinite Loop.
    for (const int32 mode : {SubUvLinear, SubUvInfiniteLoop}) {
        SuCase start;
        start.call.mode = mode;
        start.call.randomStartFrame = true;
        start.call.size = VmVec2{{4.0f, 3.0f}};
        SuCheck(bench, start);
    }
}

// Random Every Frame인데 생성이 Particles.SubImageIndex를 쓰지 않으면 Active 갈래의
// FailIfPreviouslyNotSet 읽기가 UnsupportedFeature 하나다(06.12.20절 규칙 7 — PU17이 바꿀 자리).
TEST(PlumeCook_SubUvRandomNeedsSpawnWrite) {
    ModuleBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.ImportAll());
    BenchFunctionEmitter function(bench);
    SuCase test;
    test.call.mode = SubUvRandom;
    const Guid call = SuBuild(function, test);
    BenchFunctionCompile compiled(function, true);
    CHECK(!compiled.compiled.succeeded);
    if (compiled.compiled.messages.Size() != 1) {
        compiled.compiled.PrintMessages();
    }

    REQUIRE(compiled.compiled.messages.Size() == 1);
    CHECK(compiled.compiled.messages[0] == PlumeCompileMessageCode::UnsupportedFeature);
    CHECK(compiled.compiled.subjects[0].View() == "StackContext.SubImageIndex");
    CHECK(compiled.compiled.callHeads[0] == call);
}

TEST(PlumeCook_SubUvOutputBinding) {
    ModuleBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.ImportAll());
    // Output Alternate Renderer Binding이면 Particles.SubUVAnimation.SubImageIndex만 쓴다.
    for (const int32 mode : {SubUvLinear, SubUvInfiniteLoop, SubUvDirectIndex}) {
        SuCase test;
        test.alternate = true;
        test.call.mode = mode;
        test.call.blend = true;
        test.call.directIndex = 5.25f;
        SuCheck(bench, test);
    }
}

// 커브 포트 분기(09.11.12절): Curve 모드 DefaultCurve, 재생 배율 커브 DefaultScaleCurve는
// PU8e3부터 컴파일되고 포트 근원은 그 CurvePort 하나다(값 golden은 PU8e3b PlumeCurveModule_*).
// Automatic 설정(렌더러 정보 포트)은 PU8f3부터 golden이다(PlumeCook_SubUvAutomatic).
TEST(PlumeCook_SubUvPortBranches) {
    const SuPortCase cases[] = {
        {SuManual, SubUvCurve, 0, false, "CurvePort"},
        {SuManual, SubUvInfiniteLoop, 0, true, "CurvePort"},
    };
    ModuleBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.ImportAll());
    for (const SuPortCase& test : cases) {
        BenchFunctionEmitter function(bench);
        BenchWriteRows(function, SuAgeName, "float", SuAges, 1);
        const Guid call = function.Call(SuCall, PlumeEngineScriptSubUVAnimationId,
                                        {{"Source", "parameterMap"},
                                         {SuModePin, PlumeSubUvLookupModeV2TypeName, true},
                                         {SuSetupPin, PlumeAutomaticManualTypeName, true},
                                         {SuRendererPin, PlumeMeshOrSpriteTypeName, true},
                                         {SuPlayRateScalePin, "bool", true}},
                                        {{"Dest", "parameterMap"}});
        function.SetInt(call, SuModePin, test.mode);
        function.SetInt(call, SuSetupPin, test.setup);
        function.SetInt(call, SuRendererPin, test.renderer);
        function.SetBool(call, SuPlayRateScalePin, test.playRateScale);
        function.update.Then(call);
        BenchFunctionCompile compiled(function, false);
        REQUIRE(compiled.Clean());
        const PlumeCompiledSystemData& data = compiled.compiled.data;
        REQUIRE(data.portSources.Size() == 1);
        CHECK(data.portSources[0].kind == PlumePortSourceKind::Object);
        CHECK(PlumeTypeRegistry::Name(data.portSources[0].type) == test.portClass);
    }
}

// Automatic 설정 한 경우(06.12.22절 M18·M19, 09.14.8절): 갱신 사슬이 호출 앞에서 포트 Input →
// override(Sprite 또는 Mesh 렌더러 입력)를 쓰고, 이미터 판에 SubImageSize SuRendererSize·blend
// rendererBlend 렌더러와 그 렌더러를 가리키는 기본값 원소를 둔다. Manual 입력에는 다른 크기
// (SuIgnoredManualSize)를 써 Automatic이 렌더러 값을 읽는지 본다. 기대는 Manual 식에 렌더러 Z·B를
// 넣은 값이다(프레임 0에 생긴 입자가 갱신을 한 번 지난 값).
void SuAutomaticCheck(ModuleBench& bench, const SuCase& test, bool mesh,
                      bool rendererBlend) noexcept {
    BenchFunctionEmitter function(bench);
    CurveRigSpawn(function);
    BenchWriteRows(function, SuAgeName, "float", test.ages, 1);
    if (test.call.indexByXY) {
        BenchWriteRows(function, SuXProbe, "float", SuXs, 1);
        BenchWriteRows(function, SuYProbe, "float", SuYs, 1);
    }

    SubUvCall inputs = test.call;
    inputs.size = SuIgnoredManualSize;
    inputs.blend = false;
    SuInputs(function.update, inputs);
    const Guid input = InfoRigOverride(function, function.update, SuInfoInput,
                                       mesh ? SuMeshInfoAlias : SuSpriteInfoAlias,
                                       mesh ? SuMeshInfoType : SuSpriteInfoType);
    const Guid call = SuModuleCall(function, inputs, test.alternate);
    function.SetInt(call, SuSetupPin, SuAutomatic);
    function.SetInt(call, SuRendererPin, mesh ? SuMesh : SuSprite);
    function.update.Then(call);
    BenchFunctionCompile compiled(function, false);
    REQUIRE(compiled.Clean());
    REQUIRE(compiled.compiled.data.portSources.Size() == 1);
    CHECK(PlumeTypeRegistry::Name(compiled.compiled.data.portSources[0].type) ==
          (mesh ? SuMeshInfoType : SuSpriteInfoType));
    InfoRig rig(bench, compiled, function, false, SuEmitterSeed);
    REQUIRE(rig.ready);
    const Vec2d size(SuRendererSize.v[0], SuRendererSize.v[1]);
    ObjectHandle renderer;
    bool pointed = false;
    if (mesh) {
        renderer = rig.AddRenderer<PlumeMeshRendererProperties>(
            SuRendererName, [&](ObjectHandle, PlumeMeshRendererProperties& value) noexcept {
                value.subImageSize = size;
                value.subImageBlend = rendererBlend;
                return true;
            });
        pointed = !renderer.IsNull() && rig.PortDefault<MeshRendererInfoPort>(
                                            input, &MeshRendererInfoPort::meshRenderer, renderer);
    } else {
        renderer = rig.AddRenderer<PlumeSpriteRendererProperties>(
            SuRendererName, [&](ObjectHandle, PlumeSpriteRendererProperties& value) noexcept {
                value.subImageSize = size;
                value.subImageBlend = rendererBlend;
                return true;
            });
        pointed =
            !renderer.IsNull() && rig.PortDefault<SpriteRendererInfoPort>(
                                      input, &SpriteRendererInfoPort::spriteRenderer, renderer);
    }

    REQUIRE(pointed);
    REQUIRE(rig.Start(SuInfoFrames));
    SuCase expectedCase = test;
    expectedCase.call.size = SuRendererSize;
    expectedCase.call.blend = rendererBlend;
    const SubUvFrames frames = SubUvFramesOf(expectedCase.call);
    for (usize row = 0; row < BenchRows; ++row) {
        const int32 particle = rig.FirstBatchRow(row);
        REQUIRE(particle >= 0);
        SuRowState state;
        const float expected = SuExpected(expectedCase, frames, 0, row, state);
        const float actual = rig.Float(SuIndexName, particle, 0);
        if (pct::FloatBits(actual) != pct::FloatBits(expected)) {
            fprintf(stderr, "sub uv automatic row %u: %.9g, expected %.9g\n",
                    static_cast<uint32>(row), actual, expected);
        }

        CHECK(pct::FloatBits(actual) == pct::FloatBits(expected));
    }
}

// Automatic 설정 golden(06.12.22절 M18·M19 — PU8f3 전 막힘 시험을 golden으로): M18 Linear·Sprite
// (렌더러 (4, 4), blend 참·거짓), M19 Direct Index(X/Y 좌표 — 렌더러 크기를 쓴다, S = 0·E = 15),
// Mesh 렌더러 판(M18 Linear, blend 참).
TEST(PlumeCook_SubUvAutomatic) {
    ModuleBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.ImportAll());
    for (const bool blend : {true, false}) {
        SuCase linear;
        SuAutomaticCheck(bench, linear, false, blend);
    }

    SuCase direct;
    direct.call.mode = SubUvDirectIndex;
    direct.call.indexByXY = true;
    SuAutomaticCheck(bench, direct, false, false);
    SuCase mesh;
    SuAutomaticCheck(bench, mesh, true, true);
}

// PU8e3b SubUV 커브(06.12.22절): Curve 모드 M13 L = SampleCurve(SubUV Curve,
// Particles.NormalizedAge) → T → M1, Infinite Loop·UsePlayRateScale M15 P = SampleCurve(Playback
// Scale Curve, Particles.NormalizedAge), L = ((R × P) × Playback Time) + A → T → M17(상태
// AccumulatedLoopTime 도). 호스트 실행이고 프레임 0에 생긴 입자가 갱신을 한 번 지난 값이다(A는 처음
// 0 — DoOnce 거짓). 나이는 SuCurveAges(커브 안쪽 셋)다.
TEST(PlumeCurveModule_SubUvCurves) {
    ModuleBench bench;
    REQUIRE(bench.ready && bench.ImportAll());
    for (const bool loop : {false, true}) {
        SuCase test;
        test.ages = SuCurveAges;
        test.call.mode = loop ? SubUvInfiniteLoop : SubUvCurve;
        BenchFunctionEmitter function(bench);
        CurveRigSpawn(function);
        const Guid call = SuBuild(function, test);
        if (loop) {
            function.SetBool(call, SuPlayRateScalePin, true);
        }

        BenchFunctionCompile compiled(function, false);
        CurveRig rig(bench, compiled.compiled.data);
        PlumeCurveLut reference(bench.env.allocator);
        REQUIRE(CurveRigPrepare<CurvePort>(bench, compiled.compiled, rig,
                                           PlumeEngineScriptSubUVAnimationId, "CurvePort",
                                           reference));
        REQUIRE(rig.Run());
        const SubUvFrames frames = SubUvFramesOf(test.call);
        for (usize row = 0; row < BenchRows; ++row) {
            const int32 particle = rig.FirstBatchRow(row);
            REQUIRE(particle >= 0);
            const float sample = PlumeSampleCurveLut(reference, CurveRigScalarComponents,
                                                     CurveRigFirstComponent, test.ages[row]);
            float expected = 0.0f;
            if (loop) {
                SubUvLoopState state;
                const float local =
                    SubUvLoopLocalOf(test.call, frames, BenchDeltaTime, state, sample);
                expected = SubUvLoopIndexOf(test.call, frames,
                                            SubUvIndexOf(test.call, frames, local, 0.0f));
                CHECK(CurveRigSame(rig, SuAccumulatedName, particle, &state.accumulated, 1));
            } else {
                expected =
                    SubUvLinearOf(test.call, frames, SubUvIndexOf(test.call, frames, sample, 0.0f));
            }

            CHECK(CurveRigSame(rig, SuIndexName, particle, &expected, 1));
        }
    }
}

// Set Bool By Timer 함수 bench다: 행마다 Timer Attribute(Delta보다 큼·같음·작음) × Trigger 참·거짓.
TEST(PlumeCook_SetBoolByTimer) {
    ModuleBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.ImportAll());
    for (const bool trigger : {true, false}) {
        BenchFunctionEmitter function(bench);
        BenchWriteRows(function, SuTimerProbe, "float", SuTimerAttributes, 1);
        const Guid call = function.Call("Timer", PlumeEngineScriptSetBoolByTimerId,
                                        {{"Timer Amount", "float"},
                                         {"Timer Attribute", "float"},
                                         {"Delta Time", "float"},
                                         {"Timer Trigger", "bool"}},
                                        {{"Timer Active", "bool"}, {"Timer Attribute", "float"}});
        function.SetFloat(call, "Timer Amount", SuTimerAmount);
        function.SetFloat(call, "Delta Time", SuTimerDelta);
        function.SetBool(call, "Timer Trigger", trigger);
        pct::ScriptDoc& doc = function.emitter.doc;
        const Guid get = doc.MapGet({{SuTimerProbe, "float"}});
        doc.Connect(function.spawn.node, function.spawn.pin, get, "Source");
        doc.Connect(get, SuTimerProbe, call, "Timer Attribute");
        function.spawn.Store(call, "Timer Active", SuTimerActiveName, "bool");
        // 입력과 같은 이름 출력의 키는 "<이름>#Out"이다(PUD100).
        function.spawn.Store(call, "Timer Attribute#Out", SuTimerAttributeName, "float");
        BenchFunctionCompile compiled(function, false);
        REQUIRE(compiled.Clean());
        BenchExecution run(compiled.compiled.data);
        for (usize row = 0; row < BenchRows; ++row) {
            const SubUvTimer expected =
                SetBoolByTimerOf(SuTimerAmount, SuTimerAttributes[row], SuTimerDelta, trigger);
            CHECK(run.particleSpawn.OutInt(SuTimerActiveName, 0, row) ==
                  BenchBool(expected.active));
            CHECK(pct::FloatBits(run.particleSpawn.OutFloat(SuTimerAttributeName, 0, row)) ==
                  pct::FloatBits(expected.attribute));
        }
    }
}

// 자산: SubUV 1.2와 Set Bool By Timer 1.0 메타데이터(UE 버전 데이터 그대로).
TEST(PlumeCook_SubUvAssets) {
    ModuleBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.ImportAll());
    const PlumeScriptVersion& subUv = bench.VersionOf(PlumeEngineScriptSubUVAnimationId);
    CHECK(subUv.version.major == 1);
    CHECK(subUv.version.minor == 2);
    CHECK(subUv.libraryVisibility == PlumeLibraryVisibility::Library);
    CHECK(!subUv.suggested);
    CHECK(BenchTextIs(subUv.category, "SubUV"));
    CHECK(BenchTextIs(subUv.keywords, "Flipbook UV Movie Loop"));
    CHECK(subUv.moduleUsageMask == 1786);
    CHECK(subUv.moduleDependencies.IsEmpty());
    CHECK(BenchTextIs(subUv.changeNote,
                      "In Linear mode, the module assumed SubUV animation was blending and landed "
                      "on the final frame at the end of the index range exactly. When not "
                      "blending, this behavior is undesirable as you only see the final frame "
                      "when the index value is 1, instead of sharing equal playback time between "
                      "all non blended frames.\r\n\r\nNow, the behavior is different depending on "
                      "whether blending is enabled on the renderer or not, for a more intuitive "
                      "result."));

    const PlumeScriptVersion& timer = bench.VersionOf(PlumeEngineScriptSetBoolByTimerId);
    CHECK(timer.version.major == 1);
    CHECK(timer.version.minor == 0);
    CHECK(timer.libraryVisibility == PlumeLibraryVisibility::Library);
    CHECK(BenchTextIs(timer.category, "Helpers"));
    CHECK(BenchTextIs(timer.keywords, "Bool Timer"));
    CHECK(timer.moduleUsageMask == 1);
}

} // namespace rocks::plume_cook_test
