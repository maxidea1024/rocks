#include "PlumeCurvePortRuntime.h"

#include <Core/Move.h>
#include <Plume/PlumeCurveLutBake.h>
#include <PlumeVm/PlumeVmExternal.h>

// 커브 포트 실행 객체와 VM 함수다(Docs/Design/Plume/09-DataPorts/09.11-Pu8eCurvePorts.ko.md
// 9.11.5절 — UE SampleCurve·TCurveUseLUTBinder).
namespace rocks {

namespace {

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

} // namespace rocks
