#include "PlumeCurvePortRuntime.h"
#include "PlumeLog.h"

#include <Base/NumericLimits.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Platform/Memory.h>
#include <Plume/PlumeCurveLutBake.h>
#include <PlumeVm/PlumeVmExternal.h>

// 커브 포트 실행 객체와 VM 함수다(Docs/Design/Plume/09-DataPorts/09.11-Pu8eCurvePorts.ko.md
// 9.11.5절 — UE SampleCurve·TCurveUseLUTBinder).
namespace rocks {

namespace {

// GPU 포트 word 수다(PlumeEnginePorts.cpp 커브 GPU 서술과 같음).
constexpr usize CurveGpuWords = 4;

const PlumeCurvePortRuntime& RuntimeOf(const PlumeVmExternalContext& context) noexcept {
    return *static_cast<const PlumeCurvePortRuntime*>(context.UserData());
}

// LUT 길(UE SampleCurveInternal<true>): 행마다 X를 읽어 성분마다 LUT 표본을 쓴다.
ErrorCode SampleLutRows(const PlumeVmExternalContext& context) noexcept {
    const PlumeCurvePortRuntime& runtime = RuntimeOf(context);
    const uint32 components = runtime.Components();
    for (int32 row = 0; row < context.RowCount(); ++row) {
        const float x = context.InputFloat(0, row);
        for (uint32 component = 0; component < components; ++component) {
            context.SetOutputFloat(component, row,
                                   PlumeSampleCurveLut(runtime.Lut(), components, component, x));
        }
    }

    return ErrorCode::None;
}

// 키 길(UE SampleCurveInternal<false>): 성분 커브를 바로 평가한다.
ErrorCode SampleKeyRows(const PlumeVmExternalContext& context) noexcept {
    const PlumeCurvePortRuntime& runtime = RuntimeOf(context);
    const uint32 components = runtime.Components();
    for (int32 row = 0; row < context.RowCount(); ++row) {
        const float x = context.InputFloat(0, row);
        for (uint32 component = 0; component < components; ++component) {
            context.SetOutputFloat(component, row, runtime.Curve(component).Evaluate(x));
        }
    }

    return ErrorCode::None;
}

} // namespace

PlumeCurvePortRuntime::PlumeCurvePortRuntime(StringView function, uint32 components, bool useLut,
                                             PlumeCurveLut lut, Array<TangentCurve> curves) noexcept
    : function_(function), components_(components), useLut_(useLut), lut_(Move(lut)),
      curves_(Move(curves)) {
}

Result<PlumeVmBoundExternal> PlumeCurvePortRuntime::Bind(const PlumePortBindInfo& info,
                                                         void* data) const noexcept {
    (void)data;
    if (info.function != function_ || info.functionVersion != 0 || !info.specifiers.IsEmpty() ||
        info.inputCount != 1 || info.outputCount != Components()) {
        return Result<PlumeVmBoundExternal>::Failure(ErrorCode::NotFound);
    }

    // 결합 때 길을 고른다(UE TCurveUseLUTBinder).
    return Result<PlumeVmBoundExternal>::Success(PlumeVmBoundExternal{
        useLut_ ? &SampleLutRows : &SampleKeyRows, const_cast<PlumeCurvePortRuntime*>(this)});
}

Result<void> PlumeCurvePortRuntime::WriteGpuWords(const void* instanceData, Span<uint32> words,
                                                  Array<uint32>& data) const noexcept {
    (void)instanceData;
    if (words.Size() != CurveGpuWords) {
        Log::Error(LogPlume, "Plume curve port {Function} got {Count} GPU words instead of {Words}",
                   function_, words.Size(), CurveGpuWords);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (!useLut_) {
        Log::Error(LogPlume,
                   "Plume curve port {Function} needs useLut for GPU simulation (GPU curves "
                   "always sample the LUT)",
                   function_);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const usize start = data.Size();
    if (start > NumericLimits<uint32>::Max() ||
        lut_.values.Size() > NumericLimits<uint32>::Max() - start) {
        Log::Error(LogPlume, "Plume curve port {Function} GPU data is too large", function_);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (!data.TryReserve(start + lut_.values.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    // 여유를 잡았으므로 더하기는 실패하지 않는다.
    for (const float value : lut_.values) {
        if (!data.TryPushBack(platform::BitCast<uint32>(value))) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    words[0] = platform::BitCast<uint32>(lut_.minTime);
    words[1] = platform::BitCast<uint32>(lut_.invTimeRange);
    words[2] = platform::BitCast<uint32>(lut_.samplesMinusOne);
    words[3] = static_cast<uint32>(start);
    return Result<void>::Success();
}

} // namespace rocks
