#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/Allocator.h>
#include <Core/Move.h>
#include <Curves/TangentCurve.h>

// UE 5.8 커브 DI LUT 식의 시험 참조다(Docs/Design/Plume/09-DataPorts/09.11-Pu8eCurvePorts.ko.md
// 9.11.12절). 구현(PlumeCurveLutBake.cpp)과 따로, UE 원문을 줄 단위로 옮긴다. 평가 FRichCurve::Eval
// (X, 0)은 TangentCurve::Evaluate(x, 0)이다(CurveData golden이 UE 비트를 확인한다).
//
// 참조 함수 ↔ UE(NI = Engine/Plugins/FX/Niagara/Source/Niagara, UC =
// Engine/Source/Runtime/Core/Public):
// - Frac·FloorToInt·Lerp·Clamp·Min·Max: UC Math/UnrealMathUtility.h 592–595(Clamp)·1125(Lerp),
//   GenericPlatformMath.h 944–970(Min·Max), Frac = Value − FloorToFloat(Value)
// - VectorLerp(FMA 없는 Win64): UC Math/UnrealMathVectorCommon.h.inl 532–536, UnrealMathSSE.h
//   1411–1417(UE_PLATFORM_MATH_USE_FMA3 0 — WindowsPlatform.h 76–77)
// - PassesErrorThreshold: NI Private/NiagaraDataInterfaceCurveBase.cpp 51–81
// - PassesErrorThresholdVectorized<4>: 같은 파일 83–120
// - OptimizeLUT: 같은 파일 322–368(GNiagaraLUTOptimizeThreshold = DefaultOptimizeThreshold 0.01)
// - UpdateLUT(LUT 부분)·SetDefaultLUT: 같은 파일 298–320·290–295
// - UpdateTimeRanges·BuildLUT·SampleCurveInternal<true>: NI Private/NiagaraDataInterfaceCurve.cpp
//   (float 커브), NiagaraDataInterfaceColorCurve.cpp 80–102·104–122(성분 커브 — Vector2D·Vector·
//   Vector4도 같은 꼴), NormalizeTime·UnnormalizeTime: NI Classes/NiagaraDataInterfaceCurveBase.h
//   40–49
namespace rocks::test::ue58plumecurve {

constexpr int32 CurveLUTDefaultWidth = 128;
constexpr float DefaultOptimizeThreshold = 0.01f;

inline float FloorToFloat(float value) noexcept {
    return math::Floor(value);
}

inline int32 FloorToInt(float value) noexcept {
    return static_cast<int32>(math::Floor(value));
}

inline float Frac(float value) noexcept {
    return value - FloorToFloat(value);
}

// GenericPlatformMath Min·Max.
inline float UeMin(float a, float b) noexcept {
    return (a < b) ? a : b;
}

inline float UeMax(float a, float b) noexcept {
    return (b < a) ? a : b;
}

inline int32 UeMinInt(int32 a, int32 b) noexcept {
    return (a < b) ? a : b;
}

inline float Clamp(float x, float minValue, float maxValue) noexcept {
    return UeMax(UeMin(x, maxValue), minValue);
}

inline float Lerp(float a, float b, float alpha) noexcept {
    return a + alpha * (b - a);
}

// VectorLerp: VectorMultiplyAdd(B, Alpha, VectorMultiply(A, 1 - Alpha)) — FMA 없음.
inline float VectorLerp(float a, float b, float alpha) noexcept {
    const float subVec = 1.0f - alpha;
    const float aTimes = a * subVec;
    const float bTimes = b * alpha;
    return bTimes + aTimes;
}

struct CurveDi {
    Span<const TangentCurve* const> curves;
    // UNiagaraDataInterfaceCurve(float)는 첫·마지막 키를 바로 쓴다(성분 커브와 다른
    // UpdateTimeRanges).
    bool floatCurve = false;
    bool bUseLUT = true;
    bool bOptimizeLUT = true;
    bool bOverrideOptimizeThreshold = false;
    float OptimizeThreshold = DefaultOptimizeThreshold;

    float LUTMinTime = 0.0f;
    float LUTMaxTime = 1.0f;
    float LUTInvTimeRange = 1.0f;
    float LUTNumSamplesMinusOne = 0.0f;

    int32 GetCurveNumElems() const noexcept {
        return static_cast<int32>(curves.Size());
    }

    float NormalizeTime(float T) const noexcept {
        return (T - LUTMinTime) * LUTInvTimeRange;
    }

    float UnnormalizeTime(float T) const noexcept {
        return (T / LUTInvTimeRange) + LUTMinTime;
    }

    void UpdateTimeRanges() noexcept {
        if (floatCurve) {
            const TangentCurve& Curve = *curves[0];
            if (Curve.KeyCount() > 0) {
                LUTMinTime = Curve.Keys()[0].time;
                LUTMaxTime = Curve.Keys()[Curve.KeyCount() - 1].time;
                LUTInvTimeRange = 1.0f / (LUTMaxTime - LUTMinTime);
            } else {
                LUTMinTime = 0.0f;
                LUTMaxTime = 1.0f;
                LUTInvTimeRange = 1.0f;
            }

            return;
        }

        bool anyKeys = false;
        for (const TangentCurve* curve : curves) {
            anyKeys = anyKeys || curve->KeyCount() > 0;
        }

        if (anyKeys) {
            LUTMinTime = NumericLimits<float>::Max();
            for (const TangentCurve* curve : curves) {
                LUTMinTime =
                    UeMin(curve->KeyCount() > 0 ? curve->Keys()[0].time : LUTMinTime, LUTMinTime);
            }

            LUTMaxTime = -NumericLimits<float>::Max();
            for (const TangentCurve* curve : curves) {
                LUTMaxTime = UeMax(curve->KeyCount() > 0 ? curve->Keys()[curve->KeyCount() - 1].time
                                                         : LUTMaxTime,
                                   LUTMaxTime);
            }

            LUTInvTimeRange = 1.0f / (LUTMaxTime - LUTMinTime);
        } else {
            LUTMinTime = 0.0f;
            LUTMaxTime = 1.0f;
            LUTInvTimeRange = 1.0f;
        }
    }

    Array<float> BuildLUT(Allocator& allocator, int32 NumEntries) const noexcept {
        Array<float> OutputLUT(allocator);
        const float InvEntryCountFactor =
            (NumEntries > 1) ? (1.0f / float(float(NumEntries) - 1.0f)) : 0.0f;
        (void)OutputLUT.TryReserve(static_cast<usize>(NumEntries) * curves.Size());
        for (int32 i = 0; i < NumEntries; i++) {
            const float X = UnnormalizeTime(float(i) * InvEntryCountFactor);
            for (const TangentCurve* curve : curves) {
                (void)OutputLUT.TryPushBack(curve->Evaluate(X, 0.0f));
            }
        }

        return OutputLUT;
    }
};

inline bool PassesErrorThreshold(const Array<float>& ShaderLUT, const Array<float>& ResampledLUT,
                                 int32 NumElements, float ErrorThreshold) noexcept {
    const int32 CurrNumSamples = static_cast<int32>(ShaderLUT.Size()) / NumElements;
    const int32 NewNumSamples = static_cast<int32>(ResampledLUT.Size()) / NumElements;

    for (int iSample = 0; iSample < CurrNumSamples; ++iSample) {
        const float NormalizedSampleTime = float(iSample) / float(CurrNumSamples - 1);

        const float LhsInterp = Frac(NormalizedSampleTime * CurrNumSamples);
        const int LhsSampleA =
            UeMinInt(FloorToInt(NormalizedSampleTime * CurrNumSamples), CurrNumSamples - 1);
        const int LhsSampleB = UeMinInt(LhsSampleA + 1, CurrNumSamples - 1);

        const float RhsInterp = Frac(NormalizedSampleTime * NewNumSamples);
        const int RhsSampleA =
            UeMinInt(FloorToInt(NormalizedSampleTime * NewNumSamples), NewNumSamples - 1);
        const int RhsSampleB = UeMinInt(RhsSampleA + 1, NewNumSamples - 1);

        for (int iElement = 0; iElement < NumElements; ++iElement) {
            const float LhsValue = Lerp(ShaderLUT[LhsSampleA * NumElements + iElement],
                                        ShaderLUT[LhsSampleB * NumElements + iElement], LhsInterp);
            const float RhsValue =
                Lerp(ResampledLUT[RhsSampleA * NumElements + iElement],
                     ResampledLUT[RhsSampleB * NumElements + iElement], RhsInterp);
            const float Error = math::Abs(LhsValue - RhsValue);
            if (Error > ErrorThreshold) {
                return false;
            }
        }
    }

    return true;
}

inline bool PassesErrorThresholdVectorized4(const Array<float>& ShaderLUT,
                                            const Array<float>& ResampledLUT,
                                            float ErrorThreshold) noexcept {
    constexpr int32 ElementStride = 4;
    const int32 CurrNumSamples = static_cast<int32>(ShaderLUT.Size()) / ElementStride;
    const int32 NewNumSamples = static_cast<int32>(ResampledLUT.Size()) / ElementStride;

    for (int iSample = 0; iSample < CurrNumSamples; ++iSample) {
        const float NormalizedSampleTime = float(iSample) / float(CurrNumSamples - 1);

        const int LhsSampleA =
            UeMinInt(FloorToInt(NormalizedSampleTime * CurrNumSamples), CurrNumSamples - 1);
        const int LhsSampleB = UeMinInt(LhsSampleA + 1, CurrNumSamples - 1);

        const int RhsSampleA =
            UeMinInt(FloorToInt(NormalizedSampleTime * NewNumSamples), NewNumSamples - 1);
        const int RhsSampleB = UeMinInt(RhsSampleA + 1, NewNumSamples - 1);

        float LhsInterp = NormalizedSampleTime * CurrNumSamples;
        LhsInterp = LhsInterp - math::Trunc(LhsInterp);

        float RhsInterp = NormalizedSampleTime * NewNumSamples;
        RhsInterp = RhsInterp - math::Trunc(RhsInterp);

        for (int lane = 0; lane < ElementStride; ++lane) {
            const float LhsValue =
                VectorLerp(ShaderLUT[LhsSampleA * ElementStride + lane],
                           ShaderLUT[LhsSampleB * ElementStride + lane], LhsInterp);
            const float RhsValue =
                VectorLerp(ResampledLUT[RhsSampleA * ElementStride + lane],
                           ResampledLUT[RhsSampleB * ElementStride + lane], RhsInterp);
            const float Error = math::Abs(LhsValue - RhsValue);
            if (Error > ErrorThreshold) {
                return false;
            }
        }
    }

    return true;
}

// UpdateLUT의 LUT 부분(SyncCurvesToAsset·노출 텍스처 뺌)이다. ShaderLUT를 돌려주고 di의 칸 넷을
// 채운다. vectorizedFour가 거짓이면 성분 4도 스칼라 판으로 검사한다(두 판이 갈리는 입력 찾기용).
inline Array<float> UpdateLUT(Allocator& allocator, CurveDi& di,
                              bool vectorizedFour = true) noexcept {
    di.UpdateTimeRanges();
    Array<float> ShaderLUT(allocator);
    if (di.bUseLUT) {
        ShaderLUT = di.BuildLUT(allocator, CurveLUTDefaultWidth);

        // OptimizeLUT
        const float ErrorThreshold =
            di.bOverrideOptimizeThreshold ? di.OptimizeThreshold : DefaultOptimizeThreshold;
        if (di.bOptimizeLUT && !(ErrorThreshold <= 0.0f)) {
            const int32 NumElements = di.GetCurveNumElems();
            const int CurrNumSamples = static_cast<int32>(ShaderLUT.Size()) / NumElements;
            for (int32 NewNumSamples = 1; NewNumSamples < CurrNumSamples; ++NewNumSamples) {
                Array<float> ResampledLUT = di.BuildLUT(allocator, NewNumSamples);
                const bool passes =
                    (NumElements == 4 && vectorizedFour)
                        ? PassesErrorThresholdVectorized4(ShaderLUT, ResampledLUT, ErrorThreshold)
                        : PassesErrorThreshold(ShaderLUT, ResampledLUT, NumElements,
                                               ErrorThreshold);
                if (passes) {
                    ShaderLUT = Move(ResampledLUT);
                    break;
                }
            }
        }

        di.LUTNumSamplesMinusOne =
            float((static_cast<int32>(ShaderLUT.Size()) / di.GetCurveNumElems()) - 1);
    }

    if (!di.bUseLUT || ShaderLUT.IsEmpty()) {
        // SetDefaultLUT
        ShaderLUT.Clear();
        for (int32 index = 0; index < di.GetCurveNumElems(); ++index) {
            (void)ShaderLUT.TryPushBack(0.0f);
        }

        di.LUTNumSamplesMinusOne = 0;
    }

    return ShaderLUT;
}

// SampleCurveInternal<true>(LUT 길) 성분 하나다.
inline float SampleCurveLut(const Array<float>& ShaderLUT, const CurveDi& di, int32 element,
                            float X) noexcept {
    const int32 CurveLUTNumElems = di.GetCurveNumElems();
    const float RemappedX =
        Clamp(di.NormalizeTime(X) * di.LUTNumSamplesMinusOne, 0.0f, di.LUTNumSamplesMinusOne);
    const float PrevEntry = math::Trunc(RemappedX);
    const float NextEntry = PrevEntry < di.LUTNumSamplesMinusOne ? PrevEntry + 1.0f : PrevEntry;
    const float Interp = RemappedX - PrevEntry;

    const int32 AIndex = (int32)(PrevEntry * (float)CurveLUTNumElems);
    const int32 BIndex = (int32)(NextEntry * (float)CurveLUTNumElems);
    const float A = ShaderLUT[AIndex + element];
    const float B = ShaderLUT[BIndex + element];
    return Lerp(A, B, Interp);
}

} // namespace rocks::test::ue58plumecurve
