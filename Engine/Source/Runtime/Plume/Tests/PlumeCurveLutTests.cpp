#include "PlumeCurveTestCurves.h"
#include "PlumeCurveUeReference.h"

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/RandomStream.h>
#include <Core/Memory/SystemAllocator.h>
#include <Curves/TangentCurve.h>
#include <Platform/Memory.h>
#include <Plume/PlumeCurveLut.h>
#include <Plume/PlumeCurveLutBake.h>
#include <Plume/PlumeCurveLutSettings.h>
#include <TestSupport/Test.h>

// PU8e1 커브 LUT 시험이다(Docs/Design/Plume/09-DataPorts/09.11-Pu8eCurvePorts.ko.md 9.11.12절):
// UE 참조(PlumeCurveUeReference.h)와 비트 대조(UeGolden), 성분 4 벡터 판 오차
// 검사(VectorizedThreshold), 끝 경우·source hash·Usable(Edges), 표본(Sample).
namespace plume_curve_lut_tests_file {

using namespace rocks;
namespace ue = rocks::test::ue58plumecurve;

namespace {

constexpr uint64 GoldenSeed = 0x5EED'8E01;
constexpr uint32 GoldenCurveSets = 24;
constexpr uint32 SamplesPerLut = 24;
constexpr float SampleMargin = 1.5f;
constexpr float DefaultValue = 3.0f;
constexpr float NegativeThreshold = -1.0f;
constexpr float CoarseThreshold = 0.5f;
constexpr float FineThreshold = 1.0e-5f;
constexpr uint32 TooManyComponents = PlumeCurveMaxComponents + 1;
// 벡터 판과 스칼라 판이 갈리는 입력 찾기(9.11.12절): 반올림 한 칸 차이가 판정을 가르는 작은 임계값.
// 상수 성분 넷이면 스칼라 판 오차는 정확히 0이고 벡터 판만 c·f + c·(1−f) 반올림으로 1 ulp가 날 수
// 있다. 아주 작은 양의 임계값에서 그 차이가 판정을 가른다.
constexpr uint64 VectorizedSeed = 0x0EC7'0A11;
constexpr uint32 VectorizedSearchSets = 64;
constexpr float VectorizedTinyThreshold = 1.0e-20f;
constexpr float ConstantKeyTimeRange = 2.0f;
// 일반 커브에서도 벡터 판 참조와 같은지 보는 세트 수·임계값이다.
constexpr uint32 VectorizedGeneralSets = 16;
constexpr float VectorizedGeneralThreshold = 1.0e-6f;
constexpr float LinearEndValue = 10.0f;
constexpr float LinearHalfValue = 5.0f;
constexpr float HalfTime = 0.5f;
constexpr float BeforeRange = -3.0f;
constexpr float AfterRange = 7.0f;
constexpr float SingleKeyTime = 2.0f;
constexpr float SingleKeyValue = 4.0f;
constexpr float NotIntegerSamples = 1.5f;
constexpr uint64 WrongHash = 0x1234;
constexpr uint32 QuietNaNBits = 0x7FC00000u;
constexpr uint32 InfinityBits = 0x7F800000u;
const float QuietNaN = platform::BitCast<float>(QuietNaNBits);
const float Infinity = platform::BitCast<float>(InfinityBits);
// 최적화가 통과하지 못하는 직선의 끝 값이다(UE 오차 검사는 표본 수로 자리를 재므로 127 표본도
// 기울기 × (1/126 − 1/127) ≈ 0.06 오차라 0.01을 넘는다).
constexpr float SteepEndValue = 1000.0f;
// FMA로 갈리는 표본 입력 찾기다(a + f·(b − a)와 fma(f, b − a, a)의 반올림이 다른 입력).
constexpr uint64 FmaSeed = 0xF3A0'0001;
constexpr uint32 FmaSearchCount = 4096;
constexpr float FmaValueRange = 100.0f;

Allocator& TestAllocator() noexcept {
    static SystemAllocator allocator;
    return allocator;
}

uint32 Bits(float value) noexcept {
    return platform::BitCast<uint32>(value);
}

bool SameBits(float left, float right) noexcept {
    return Bits(left) == Bits(right);
}

bool SameValues(const Array<float>& left, const Array<float>& right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        if (!SameBits(left[index], right[index])) {
            return false;
        }
    }

    return true;
}

struct CurveSet {
    CurveSet() noexcept
        : storage{TangentCurve(TestAllocator()), TangentCurve(TestAllocator()),
                  TangentCurve(TestAllocator()), TangentCurve(TestAllocator())} {
    }

    bool Fill(RandomStream& random, uint32 componentCount) noexcept {
        components = componentCount;
        for (uint32 index = 0; index < components; ++index) {
            if (!plume_curve_test::FillRandomCurve(random, storage[index])) {
                return false;
            }

            pointers[index] = &storage[index];
        }

        return true;
    }

    // 키 하나·상수 외삽 커브로 채운다(모든 시간에서 상수 — 값은 무작위).
    bool FillConstant(RandomStream& random, uint32 componentCount) noexcept {
        components = componentCount;
        for (uint32 index = 0; index < components; ++index) {
            TangentCurve& curve = storage[index];
            curve.Reset();
            curve.defaultValue.Reset();
            curve.preExtrapolation = CurveExtrapolation::Constant;
            curve.postExtrapolation = CurveExtrapolation::Constant;
            const float time = random.NextFloatInRange(-ConstantKeyTimeRange, ConstantKeyTimeRange);
            const float value = random.NextFloatInRange(-plume_curve_test::KeyValueRange,
                                                        plume_curve_test::KeyValueRange);
            if (!curve.TryAddKey(time, value).IsOk()) {
                return false;
            }

            pointers[index] = &curve;
        }

        return true;
    }

    Span<const TangentCurve* const> Curves() const noexcept {
        return Span<const TangentCurve* const>(pointers, components);
    }

    TangentCurve storage[PlumeCurveMaxComponents];
    const TangentCurve* pointers[PlumeCurveMaxComponents] = {};
    uint32 components = 0;
};

ue::CurveDi MakeDi(Span<const TangentCurve* const> curves,
                   const PlumeCurveLutSettings& settings) noexcept {
    ue::CurveDi di;
    di.curves = curves;
    // CurvePort(float 커브)는 UNiagaraDataInterfaceCurve의 UpdateTimeRanges를 쓴다.
    di.floatCurve = curves.Size() == 1;
    di.bUseLUT = settings.useLut;
    di.bOptimizeLUT = settings.optimize;
    di.bOverrideOptimizeThreshold = true;
    di.OptimizeThreshold = settings.threshold;
    return di;
}

// 구운 LUT가 UE 참조와 비트까지 같은지 본다(값·시간 칸 넷·표본).
bool MatchesReference(Span<const TangentCurve* const> curves, const PlumeCurveLutSettings& settings,
                      RandomStream& random, bool vectorizedFour = true) noexcept {
    auto baked = PlumeBakeCurveLut(curves, settings);
    if (!baked) {
        return false;
    }

    const PlumeCurveLut& lut = baked.Value();
    ue::CurveDi di = MakeDi(curves, settings);
    const Array<float> reference = ue::UpdateLUT(TestAllocator(), di, vectorizedFour);
    if (!SameValues(lut.values, reference) || !SameBits(lut.minTime, di.LUTMinTime) ||
        !SameBits(lut.maxTime, di.LUTMaxTime) || !SameBits(lut.invTimeRange, di.LUTInvTimeRange) ||
        !SameBits(lut.samplesMinusOne, di.LUTNumSamplesMinusOne)) {
        return false;
    }

    const uint32 components = static_cast<uint32>(curves.Size());
    const float low = di.LUTMinTime - SampleMargin;
    const float high = di.LUTMaxTime + SampleMargin;
    for (uint32 sample = 0; sample < SamplesPerLut; ++sample) {
        const float x = random.NextFloatInRange(low, high);
        for (uint32 component = 0; component < components; ++component) {
            const float actual = PlumeSampleCurveLut(lut, components, component, x);
            const float expected =
                ue::SampleCurveLut(reference, di, static_cast<int32>(component), x);
            if (!SameBits(actual, expected)) {
                return false;
            }
        }
    }

    return true;
}

TangentCurve LinearCurve(float endValue) noexcept {
    TangentCurve curve(TestAllocator());
    (void)curve.TryAddKey(0.0f, 0.0f);
    (void)curve.TryAddKey(1.0f, endValue);
    return curve;
}

PlumeCurveLutSettings NoOptimize() noexcept {
    return PlumeCurveLutSettings{
        .useLut = true, .optimize = false, .threshold = PlumeCurveLutDefaultOptimizeThreshold};
}

// 성분 하나 커브에서 처음 LUT(128)와 samples 표본 LUT 사이의 UE 오차 검사 최대 오차다(이 값 이상의
// 임계값에서 samples가 통과한다 — 검사는 Error > Threshold로 떨어뜨린다).
float MaxResampleError(const TangentCurve& curve, int32 samples) noexcept {
    const TangentCurve* curves[1] = {&curve};
    ue::CurveDi di = MakeDi(Span<const TangentCurve* const>(curves), PlumeCurveLutSettings{});
    di.UpdateTimeRanges();
    const Array<float> full = di.BuildLUT(TestAllocator(), ue::CurveLUTDefaultWidth);
    const Array<float> resampled = di.BuildLUT(TestAllocator(), samples);
    const int32 currentSamples = static_cast<int32>(full.Size());
    const int32 newSamples = static_cast<int32>(resampled.Size());
    float worst = 0.0f;
    for (int32 sample = 0; sample < currentSamples; ++sample) {
        const float normalized = float(sample) / float(currentSamples - 1);
        const float leftAlpha = ue::Frac(normalized * currentSamples);
        const int32 leftA =
            ue::UeMinInt(ue::FloorToInt(normalized * currentSamples), currentSamples - 1);
        const int32 leftB = ue::UeMinInt(leftA + 1, currentSamples - 1);
        const float rightAlpha = ue::Frac(normalized * newSamples);
        const int32 rightA = ue::UeMinInt(ue::FloorToInt(normalized * newSamples), newSamples - 1);
        const int32 rightB = ue::UeMinInt(rightA + 1, newSamples - 1);
        const float left = ue::Lerp(full[leftA], full[leftB], leftAlpha);
        const float right = ue::Lerp(resampled[rightA], resampled[rightB], rightAlpha);
        worst = ue::UeMax(worst, math::Abs(left - right));
    }

    return worst;
}

// 양수 float 바로 아래 값이다.
float NextBelow(float positive) noexcept {
    return platform::BitCast<float>(platform::BitCast<uint32>(positive) - 1u);
}

// 키 길 없는 표본 비교: LUT 하나를 구워 x마다 참조 SampleCurveInternal<true>와 비트를 본다.
bool SampleMatchesReference(Span<const TangentCurve* const> curves,
                            const PlumeCurveLutSettings& settings,
                            Span<const float> inputs) noexcept {
    auto baked = PlumeBakeCurveLut(curves, settings);
    if (!baked) {
        return false;
    }

    ue::CurveDi di = MakeDi(curves, settings);
    const Array<float> reference = ue::UpdateLUT(TestAllocator(), di);
    const uint32 components = static_cast<uint32>(curves.Size());
    for (const float x : inputs) {
        for (uint32 component = 0; component < components; ++component) {
            if (!SameBits(PlumeSampleCurveLut(baked.Value(), components, component, x),
                          ue::SampleCurveLut(reference, di, static_cast<int32>(component), x))) {
                return false;
            }
        }
    }

    return true;
}

} // namespace

TEST(PlumeCurveLut_UeGolden) {
    const PlumeCurveLutSettings settingsList[] = {
        PlumeCurveLutSettings{},
        NoOptimize(),
        PlumeCurveLutSettings{
            .useLut = false, .optimize = true, .threshold = PlumeCurveLutDefaultOptimizeThreshold},
        PlumeCurveLutSettings{.useLut = true, .optimize = true, .threshold = CoarseThreshold},
        PlumeCurveLutSettings{.useLut = true, .optimize = true, .threshold = FineThreshold},
        PlumeCurveLutSettings{.useLut = true, .optimize = true, .threshold = 0.0f},
        PlumeCurveLutSettings{.useLut = true, .optimize = true, .threshold = NegativeThreshold},
        PlumeCurveLutSettings{.useLut = true, .optimize = true, .threshold = QuietNaN},
    };

    RandomStream random(GoldenSeed);
    CurveSet set;
    uint32 checked = 0;
    for (uint32 round = 0; round < GoldenCurveSets; ++round) {
        for (uint32 components = 1; components <= PlumeCurveMaxComponents; ++components) {
            REQUIRE(set.Fill(random, components));
            for (const PlumeCurveLutSettings& settings : settingsList) {
                CHECK(MatchesReference(set.Curves(), settings, random));
                ++checked;
            }
        }
    }

    CHECK(checked == GoldenCurveSets * PlumeCurveMaxComponents *
                         static_cast<uint32>(sizeof(settingsList) / sizeof(settingsList[0])));
}

TEST(PlumeCurveLut_VectorizedThreshold) {
    // 성분 4는 UE PassesErrorThresholdVectorized<4>(x − trunc, B·α + A·(1−α))로 검사한다. 상수 성분
    // 넷(고정 seed)과 아주 작은 임계값에서 스칼라 판과 결과가 갈리는 입력을 찾아, Rocks가 벡터 판을
    // 따르고 스칼라 판과는 다름을 확인한다.
    RandomStream random(VectorizedSeed);
    CurveSet set;
    const PlumeCurveLutSettings tiny{
        .useLut = true, .optimize = true, .threshold = VectorizedTinyThreshold};
    bool found = false;
    for (uint32 round = 0; round < VectorizedSearchSets && !found; ++round) {
        REQUIRE(set.FillConstant(random, PlumeCurveMaxComponents));
        ue::CurveDi vectorDi = MakeDi(set.Curves(), tiny);
        ue::CurveDi scalarDi = MakeDi(set.Curves(), tiny);
        const Array<float> vectorLut = ue::UpdateLUT(TestAllocator(), vectorDi, true);
        const Array<float> scalarLut = ue::UpdateLUT(TestAllocator(), scalarDi, false);
        CHECK(MatchesReference(set.Curves(), tiny, random));
        if (!SameValues(vectorLut, scalarLut)) {
            found = true;
            CHECK(!MatchesReference(set.Curves(), tiny, random, false));
        }
    }

    CHECK(found);

    // 일반 커브도 벡터 판 참조와 같다.
    const PlumeCurveLutSettings general{
        .useLut = true, .optimize = true, .threshold = VectorizedGeneralThreshold};
    for (uint32 round = 0; round < VectorizedGeneralSets; ++round) {
        REQUIRE(set.Fill(random, PlumeCurveMaxComponents));
        CHECK(MatchesReference(set.Curves(), general, random));
    }
}

TEST(PlumeCurveLut_Edges) {
    const PlumeCurveLutSettings defaults{};

    // 커브 수 0·5·null은 InvalidArgument다(굽기·hash 모두).
    TangentCurve linear = LinearCurve(LinearEndValue);
    const TangentCurve* none[1] = {nullptr};
    const TangentCurve* tooMany[TooManyComponents] = {&linear, &linear, &linear, &linear, &linear};
    CHECK(PlumeBakeCurveLut(Span<const TangentCurve* const>(), defaults).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(PlumeBakeCurveLut(Span<const TangentCurve* const>(tooMany), defaults).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(PlumeBakeCurveLut(Span<const TangentCurve* const>(none), defaults).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(PlumeCurveLutSourceHash(Span<const TangentCurve* const>(none), defaults).Error() ==
          ErrorCode::InvalidArgument);

    // 키 없는 커브: 시간 범위 0..1, 기본값으로 채운 LUT는 표본 하나로 줄어든다.
    TangentCurve empty(TestAllocator());
    empty.defaultValue = DefaultValue;
    const TangentCurve* emptyCurves[1] = {&empty};
    auto emptyLut = PlumeBakeCurveLut(Span<const TangentCurve* const>(emptyCurves), defaults);
    REQUIRE(emptyLut.IsOk());
    CHECK(emptyLut.Value().minTime == 0.0f);
    CHECK(emptyLut.Value().maxTime == 1.0f);
    CHECK(emptyLut.Value().invTimeRange == 1.0f);
    CHECK(emptyLut.Value().samplesMinusOne == 0.0f);
    REQUIRE(emptyLut.Value().values.Size() == 1);
    CHECK(emptyLut.Value().values[0] == DefaultValue);

    // 키 하나: 시간 폭 0이라 invTimeRange는 +Inf, 모든 표본이 키 값이다.
    TangentCurve single(TestAllocator());
    REQUIRE(single.TryAddKey(SingleKeyTime, SingleKeyValue).IsOk());
    const TangentCurve* singleCurves[1] = {&single};
    auto singleLut = PlumeBakeCurveLut(Span<const TangentCurve* const>(singleCurves), NoOptimize());
    REQUIRE(singleLut.IsOk());
    CHECK(singleLut.Value().minTime == SingleKeyTime);
    CHECK(singleLut.Value().invTimeRange == Infinity);
    CHECK(singleLut.Value().values.Size() == static_cast<usize>(PlumeCurveLutDefaultWidth));
    CHECK(singleLut.Value().samplesMinusOne == static_cast<float>(PlumeCurveLutDefaultWidth - 1));
    bool allKeyValue = true;
    for (const float value : singleLut.Value().values) {
        allKeyValue = allKeyValue && value == SingleKeyValue;
    }

    CHECK(allKeyValue);
    // UE: (x − min)·Inf는 NaN·±Inf라 Clamp가 마지막·처음 표본으로 보낸다 — 값은 어디든 키 값이다.
    CHECK(PlumeSampleCurveLut(singleLut.Value(), 1, 0, SingleKeyTime) == SingleKeyValue);
    CHECK(PlumeSampleCurveLut(singleLut.Value(), 1, 0, BeforeRange) == SingleKeyValue);

    // useLut 거짓: UE SetDefaultLUT — 성분 수만큼 0, samplesMinusOne 0, hash는 채운다.
    const TangentCurve* pair[2] = {&linear, &single};
    const PlumeCurveLutSettings noLut{
        .useLut = false, .optimize = true, .threshold = PlumeCurveLutDefaultOptimizeThreshold};
    auto noLutBaked = PlumeBakeCurveLut(Span<const TangentCurve* const>(pair), noLut);
    REQUIRE(noLutBaked.IsOk());
    REQUIRE(noLutBaked.Value().values.Size() == 2);
    CHECK(noLutBaked.Value().values[0] == 0.0f);
    CHECK(noLutBaked.Value().values[1] == 0.0f);
    CHECK(noLutBaked.Value().samplesMinusOne == 0.0f);
    CHECK(noLutBaked.Value().sourceHash != 0);

    // source hash: 같은 입력은 같고, 설정·성분 차례·키가 바뀌면 다르다.
    const TangentCurve* swapped[2] = {&single, &linear};
    auto hashA = PlumeCurveLutSourceHash(Span<const TangentCurve* const>(pair), defaults);
    auto hashB = PlumeCurveLutSourceHash(Span<const TangentCurve* const>(pair), defaults);
    auto hashNoLut = PlumeCurveLutSourceHash(Span<const TangentCurve* const>(pair), noLut);
    auto hashNoOptimize =
        PlumeCurveLutSourceHash(Span<const TangentCurve* const>(pair), NoOptimize());
    auto hashThreshold = PlumeCurveLutSourceHash(
        Span<const TangentCurve* const>(pair),
        PlumeCurveLutSettings{.useLut = true, .optimize = true, .threshold = CoarseThreshold});
    auto hashSwapped = PlumeCurveLutSourceHash(Span<const TangentCurve* const>(swapped), defaults);
    REQUIRE(hashA.IsOk() && hashB.IsOk() && hashNoLut.IsOk() && hashNoOptimize.IsOk() &&
            hashThreshold.IsOk() && hashSwapped.IsOk());
    CHECK(hashA.Value() == hashB.Value());
    CHECK(hashA.Value() != hashNoLut.Value());
    CHECK(hashA.Value() != hashNoOptimize.Value());
    CHECK(hashA.Value() != hashThreshold.Value());
    CHECK(hashA.Value() != hashSwapped.Value());
    REQUIRE(single.TrySetKeyValue(0, LinearEndValue).IsOk());
    auto hashChangedKey = PlumeCurveLutSourceHash(Span<const TangentCurve* const>(pair), defaults);
    REQUIRE(hashChangedKey.IsOk());
    CHECK(hashA.Value() != hashChangedKey.Value());

    // 키 없고 기본값도 없는 커브는 0 표본 하나다.
    TangentCurve bare(TestAllocator());
    const TangentCurve* bareCurves[1] = {&bare};
    auto bareLut = PlumeBakeCurveLut(Span<const TangentCurve* const>(bareCurves), defaults);
    REQUIRE(bareLut.IsOk());
    REQUIRE(bareLut.Value().values.Size() == 1);
    CHECK(bareLut.Value().values[0] == 0.0f);
    CHECK(bareLut.Value().samplesMinusOne == 0.0f);

    // 시간 같은 두 키: 범위 폭 0(Inf), 최적화 켬이면 표본 하나, 끔이면 같은 값 128개.
    TangentCurve twin(TestAllocator());
    TangentCurveKey twinKeys[2];
    twinKeys[0].time = SingleKeyTime;
    twinKeys[0].value = SingleKeyValue;
    twinKeys[1].time = SingleKeyTime;
    twinKeys[1].value = SingleKeyValue;
    REQUIRE(twin.TrySetKeys(Span<const TangentCurveKey>(twinKeys)).IsOk());
    const TangentCurve* twinCurves[1] = {&twin};
    auto twinOptimized = PlumeBakeCurveLut(Span<const TangentCurve* const>(twinCurves), defaults);
    auto twinFull = PlumeBakeCurveLut(Span<const TangentCurve* const>(twinCurves), NoOptimize());
    REQUIRE(twinOptimized.IsOk() && twinFull.IsOk());
    CHECK(twinOptimized.Value().invTimeRange == Infinity);
    CHECK(twinOptimized.Value().samplesMinusOne == 0.0f);
    CHECK(twinFull.Value().values.Size() == static_cast<usize>(PlumeCurveLutDefaultWidth));
    RandomStream edgeRandom(GoldenSeed);
    CHECK(MatchesReference(Span<const TangentCurve* const>(twinCurves), defaults, edgeRandom));
    CHECK(MatchesReference(Span<const TangentCurve* const>(twinCurves), NoOptimize(), edgeRandom));

    // 최적화가 통과하지 못하는 커브는 128 그대로다.
    TangentCurve steep = LinearCurve(SteepEndValue);
    const TangentCurve* steepCurves[1] = {&steep};
    auto steepLut = PlumeBakeCurveLut(Span<const TangentCurve* const>(steepCurves), defaults);
    REQUIRE(steepLut.IsOk());
    CHECK(steepLut.Value().samplesMinusOne == static_cast<float>(PlumeCurveLutDefaultWidth - 1));
    CHECK(MatchesReference(Span<const TangentCurve* const>(steepCurves), defaults, edgeRandom));

    // 정확히 n번째에서 통과: 기본 임계값이 고른 n의 최대 오차를 임계값으로 주면 같은 n(같음은
    // 통과), 바로 아래 값이면 n보다 많은 표본이다.
    const TangentCurve* linearOnly[1] = {&linear};
    auto chosen = PlumeBakeCurveLut(Span<const TangentCurve* const>(linearOnly), defaults);
    REQUIRE(chosen.IsOk());
    const int32 chosenSamples = static_cast<int32>(chosen.Value().samplesMinusOne) + 1;
    REQUIRE(chosenSamples > 1 && chosenSamples < static_cast<int32>(PlumeCurveLutDefaultWidth));
    const float exact = MaxResampleError(linear, chosenSamples);
    REQUIRE(exact > 0.0f);
    const PlumeCurveLutSettings atExact{.useLut = true, .optimize = true, .threshold = exact};
    const PlumeCurveLutSettings belowExact{
        .useLut = true, .optimize = true, .threshold = NextBelow(exact)};
    auto atLut = PlumeBakeCurveLut(Span<const TangentCurve* const>(linearOnly), atExact);
    auto belowLut = PlumeBakeCurveLut(Span<const TangentCurve* const>(linearOnly), belowExact);
    REQUIRE(atLut.IsOk() && belowLut.IsOk());
    CHECK(static_cast<int32>(atLut.Value().samplesMinusOne) + 1 == chosenSamples);
    CHECK(static_cast<int32>(belowLut.Value().samplesMinusOne) + 1 > chosenSamples);
    CHECK(MatchesReference(Span<const TangentCurve* const>(linearOnly), atExact, edgeRandom));
    CHECK(MatchesReference(Span<const TangentCurve* const>(linearOnly), belowExact, edgeRandom));

    // Usable: 막 구운 LUT는 쓸 수 있고, hash·성분 수·표본 수·크기가 어긋나면 못 쓴다.
    const TangentCurve* linearCurves[1] = {&linear};
    auto fresh = PlumeBakeCurveLut(Span<const TangentCurve* const>(linearCurves), NoOptimize());
    REQUIRE(fresh.IsOk());
    const PlumeCurveLut& lut = fresh.Value();
    CHECK(PlumeCurveLutUsable(lut, 1, lut.sourceHash));
    CHECK(!PlumeCurveLutUsable(lut, 1, WrongHash));
    CHECK(!PlumeCurveLutUsable(lut, 0, lut.sourceHash));
    CHECK(!PlumeCurveLutUsable(lut, 2, lut.sourceHash));
    CHECK(!PlumeCurveLutUsable(lut, TooManyComponents, lut.sourceHash));
    const float badSamples[] = {NotIntegerSamples, QuietNaN, Infinity, -1.0f,
                                static_cast<float>(PlumeCurveLutDefaultWidth)};
    for (const float samples : badSamples) {
        PlumeCurveLut planted(TestAllocator());
        REQUIRE(planted.values.TryAppend(lut.values).IsOk());
        planted.sourceHash = lut.sourceHash;
        planted.samplesMinusOne = samples;
        CHECK(!PlumeCurveLutUsable(planted, 1, lut.sourceHash));
    }

    PlumeCurveLut shortLut(TestAllocator());
    REQUIRE(shortLut.values.TryAppend(lut.values).IsOk());
    REQUIRE(shortLut.values.TryPopBack().IsOk());
    shortLut.sourceHash = lut.sourceHash;
    shortLut.samplesMinusOne = lut.samplesMinusOne;
    CHECK(!PlumeCurveLutUsable(shortLut, 1, lut.sourceHash));
}

TEST(PlumeCurveLut_Sample) {
    // 0→0, 1→10 직선(최적화 없음): 가운데는 5, 범위 밖은 처음·마지막 표본, NaN x는 마지막 표본(UE
    // Clamp = Max(Min(NaN, Max), Min) = Max).
    TangentCurve linear = LinearCurve(LinearEndValue);
    const TangentCurve* curves[1] = {&linear};
    auto baked = PlumeBakeCurveLut(Span<const TangentCurve* const>(curves), NoOptimize());
    REQUIRE(baked.IsOk());
    const PlumeCurveLut& lut = baked.Value();
    CHECK(PlumeSampleCurveLut(lut, 1, 0, 0.0f) == 0.0f);
    CHECK(PlumeSampleCurveLut(lut, 1, 0, 1.0f) == LinearEndValue);
    CHECK(math::Abs(PlumeSampleCurveLut(lut, 1, 0, HalfTime) - LinearHalfValue) <= FineThreshold);
    CHECK(PlumeSampleCurveLut(lut, 1, 0, BeforeRange) == 0.0f);
    CHECK(PlumeSampleCurveLut(lut, 1, 0, AfterRange) == LinearEndValue);
    CHECK(PlumeSampleCurveLut(lut, 1, 0, QuietNaN) == LinearEndValue);

    // 최적화하면 표본이 줄고(UE 오차 검사는 표본 수로 자리를 재므로 직선도 둘까지는 줄지 않는다)
    // 양 끝 값은 그대로다.
    auto optimized =
        PlumeBakeCurveLut(Span<const TangentCurve* const>(curves), PlumeCurveLutSettings{});
    REQUIRE(optimized.IsOk());
    CHECK(optimized.Value().samplesMinusOne < static_cast<float>(PlumeCurveLutDefaultWidth - 1));
    CHECK(PlumeSampleCurveLut(optimized.Value(), 1, 0, 0.0f) == 0.0f);
    CHECK(PlumeSampleCurveLut(optimized.Value(), 1, 0, 1.0f) == LinearEndValue);

    // 성분 4는 성분마다 자기 칸을 읽는다(LUT는 표본마다 성분 차례로 섞여 있다).
    TangentCurve scaled[PlumeCurveMaxComponents] = {LinearCurve(1.0f), LinearCurve(2.0f),
                                                    LinearCurve(3.0f), LinearCurve(4.0f)};
    const TangentCurve* four[PlumeCurveMaxComponents] = {&scaled[0], &scaled[1], &scaled[2],
                                                         &scaled[3]};
    auto fourLut = PlumeBakeCurveLut(Span<const TangentCurve* const>(four), NoOptimize());
    REQUIRE(fourLut.IsOk());
    for (uint32 component = 0; component < PlumeCurveMaxComponents; ++component) {
        CHECK(PlumeSampleCurveLut(fourLut.Value(), PlumeCurveMaxComponents, component, 1.0f) ==
              static_cast<float>(component + 1));
    }

    // 특수 입력(NaN·±Inf·끝·범위 밖)이 참조 SampleCurveInternal<true>와 비트가 같다.
    const float specials[] = {QuietNaN, Infinity,    -Infinity,  0.0f, 1.0f,
                              HalfTime, BeforeRange, AfterRange, -0.0f};
    CHECK(SampleMatchesReference(Span<const TangentCurve* const>(curves), NoOptimize(),
                                 Span<const float>(specials)));
    CHECK(SampleMatchesReference(Span<const TangentCurve* const>(four), PlumeCurveLutSettings{},
                                 Span<const float>(specials)));

    // invTimeRange Inf(키 하나)에서 x == minTime은 0 × Inf = NaN이라 마지막 표본이다(참조와 같다).
    TangentCurve single(TestAllocator());
    REQUIRE(single.TryAddKey(SingleKeyTime, SingleKeyValue).IsOk());
    const TangentCurve* singleCurves[1] = {&single};
    const float singleInputs[] = {SingleKeyTime, BeforeRange, AfterRange, QuietNaN};
    CHECK(SampleMatchesReference(Span<const TangentCurve* const>(singleCurves), NoOptimize(),
                                 Span<const float>(singleInputs)));

    // FMA가 아님: a + f·(b − a)와 fma(f, b − a, a)가 갈리는 (a, b, f)를 찾아 LUT {a, b}(범위 0–1,
    // 표본 둘)를 심고 x = f에서 표본이 분리 반올림 값임을 본다. fma는 double로 곱하고 더한 뒤
    // float로 줄여 흉내 낸다(곱은 double에서 정확하다 — 드문 이중 반올림 후보는 갈리지 않아
    // 건너뛴다).
    RandomStream fmaRandom(FmaSeed);
    bool fmaFound = false;
    for (uint32 attempt = 0; attempt < FmaSearchCount && !fmaFound; ++attempt) {
        const float a = fmaRandom.NextFloatInRange(-FmaValueRange, FmaValueRange);
        const float b = fmaRandom.NextFloatInRange(-FmaValueRange, FmaValueRange);
        const float f = fmaRandom.NextFloat01();
        const float separate = a + f * (b - a);
        const float fused = static_cast<float>(static_cast<double>(f) * static_cast<double>(b - a) +
                                               static_cast<double>(a));
        if (SameBits(separate, fused)) {
            continue;
        }

        fmaFound = true;
        PlumeCurveLut planted(TestAllocator());
        REQUIRE(planted.values.TryPushBack(a).IsOk());
        REQUIRE(planted.values.TryPushBack(b).IsOk());
        planted.minTime = 0.0f;
        planted.maxTime = 1.0f;
        planted.invTimeRange = 1.0f;
        planted.samplesMinusOne = 1.0f;
        CHECK(SameBits(PlumeSampleCurveLut(planted, 1, 0, f), separate));
    }

    CHECK(fmaFound);
}

} // namespace plume_curve_lut_tests_file
