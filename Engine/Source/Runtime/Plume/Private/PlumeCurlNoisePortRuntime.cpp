#include "PlumeCurlNoisePortNames.h"
#include "PlumeCurlNoisePortRuntime.h"
#include "PlumeSimplexNoise.h"

#include <PlumeVm/PlumeVmExternal.h>

// curl noise 포트 실행 객체와 VM 함수다(Docs/Design/Plume/09-DataPorts/09.12-Pu8fDataPorts.ko.md
// 9.12.2절 — UE SampleNoiseField).
namespace rocks {

namespace {

constexpr uint32 Axes = static_cast<uint32>(detail::PlumeSimplexAxes);

// 행마다 XYZ(입력 0–2)에 offset을 더해 curl을 쓴다(출력 0–2).
ErrorCode SampleNoiseFieldRows(const PlumeVmExternalContext& context) noexcept {
    const auto& runtime = *static_cast<const PlumeCurlNoisePortRuntime*>(context.UserData());
    const float* offset = runtime.Offset();
    for (int32 row = 0; row < context.RowCount(); ++row) {
        const float point[Axes] = {context.InputFloat(0, row) + offset[0],
                                   context.InputFloat(1, row) + offset[1],
                                   context.InputFloat(2, row) + offset[2]};
        float value[Axes] = {};
        detail::PlumeCurlNoise(point, value);
        for (uint32 axis = 0; axis < Axes; ++axis) {
            context.SetOutputFloat(axis, row, value[axis]);
        }
    }

    return ErrorCode::None;
}

} // namespace

PlumeCurlNoisePortRuntime::PlumeCurlNoisePortRuntime(uint32 seed) noexcept {
    detail::PlumeSimplexNoiseOffset(seed, offset_);
}

Result<PlumeVmBoundExternal> PlumeCurlNoisePortRuntime::Bind(const PlumePortBindInfo& info,
                                                             void* data) const noexcept {
    (void)data;
    if (info.function != plume_curl_noise_port::SampleNoiseField || info.functionVersion != 0 ||
        !info.specifiers.IsEmpty() || info.inputCount != Axes || info.outputCount != Axes) {
        return Result<PlumeVmBoundExternal>::Failure(ErrorCode::NotFound);
    }

    return Result<PlumeVmBoundExternal>::Success(
        PlumeVmBoundExternal{&SampleNoiseFieldRows, const_cast<PlumeCurlNoisePortRuntime*>(this)});
}

} // namespace rocks
