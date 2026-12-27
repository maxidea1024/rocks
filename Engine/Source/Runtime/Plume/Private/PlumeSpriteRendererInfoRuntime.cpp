#include "PlumeRendererInfoPortNames.h"
#include "PlumeSpriteRendererInfoRuntime.h"

#include <PlumeVm/PlumeVmExternal.h>

// sprite 렌더러 정보 포트 실행 객체와 VM 함수다(Docs/Design/Plume/09-DataPorts/
// 09.14-Pu8f3RendererInfoPorts.ko.md 9.14.2절 — UE UNiagaraDataInterfaceSpriteRendererInfo).
namespace rocks {

namespace {

namespace names = plume_renderer_info_port;

// VM bool 표현이다(5장 — 참 = 모든 비트, 거짓 = 0).
constexpr int32 VmTrue = -1;
constexpr int32 VmFalse = 0;
// GetSubUVDetails 출력 차례: BlendEnabled, SubImageSize xy.
constexpr uint32 BlendOutput = 0;
constexpr uint32 SizeOutput = 1;
// 값 하나를 내는 함수(IsValid·GetSourceMode·GetAlignment·GetFacingMode)의 출력 자리다.
constexpr uint32 ValueOutput = 0;

const PlumeSpriteRendererInfoValues& ValuesOf(const PlumeVmExternalContext& context) noexcept {
    return static_cast<const PlumeSpriteRendererInfoRuntime*>(context.UserData())->Values();
}

void WriteIntRows(const PlumeVmExternalContext& context, int32 value) noexcept {
    for (int32 row = 0; row < context.RowCount(); ++row) {
        context.SetOutputInt(ValueOutput, row, value);
    }
}

ErrorCode IsValidRows(const PlumeVmExternalContext& context) noexcept {
    WriteIntRows(context, ValuesOf(context).valid ? VmTrue : VmFalse);
    return ErrorCode::None;
}

ErrorCode SourceModeRows(const PlumeVmExternalContext& context) noexcept {
    WriteIntRows(context, ValuesOf(context).sourceMode);
    return ErrorCode::None;
}

ErrorCode AlignmentRows(const PlumeVmExternalContext& context) noexcept {
    WriteIntRows(context, ValuesOf(context).alignment);
    return ErrorCode::None;
}

ErrorCode FacingRows(const PlumeVmExternalContext& context) noexcept {
    WriteIntRows(context, ValuesOf(context).facing);
    return ErrorCode::None;
}

ErrorCode SubUvRows(const PlumeVmExternalContext& context) noexcept {
    const PlumeSpriteRendererInfoValues& values = ValuesOf(context);
    for (int32 row = 0; row < context.RowCount(); ++row) {
        context.SetOutputInt(BlendOutput, row, values.subImageBlend ? VmTrue : VmFalse);
        context.SetOutputFloat(SizeOutput, row, values.subImageSize[0]);
        context.SetOutputFloat(SizeOutput + 1, row, values.subImageSize[1]);
    }

    return ErrorCode::None;
}

struct FunctionShape {
    StringView name;
    uint32 outputs;
    PlumeVmExternalFunction function;
};

constexpr FunctionShape Functions[] = {
    {names::IsValid, names::ScalarOutputs, &IsValidRows},
    {names::GetSourceMode, names::ScalarOutputs, &SourceModeRows},
    {names::GetAlignment, names::ScalarOutputs, &AlignmentRows},
    {names::GetFacingMode, names::ScalarOutputs, &FacingRows},
    {names::GetSubUVDetails, names::SubUvOutputs, &SubUvRows},
};

} // namespace

PlumeSpriteRendererInfoRuntime::PlumeSpriteRendererInfoRuntime(
    const PlumeSpriteRendererInfoValues& values) noexcept
    : values_(values) {
}

Result<PlumeVmBoundExternal> PlumeSpriteRendererInfoRuntime::Bind(const PlumePortBindInfo& info,
                                                                  void* data) const noexcept {
    (void)data;
    if (info.functionVersion != names::SpriteFunctionVersion || !info.specifiers.IsEmpty() ||
        info.inputCount != 0) {
        return Result<PlumeVmBoundExternal>::Failure(ErrorCode::NotFound);
    }

    for (const FunctionShape& shape : Functions) {
        if (info.function == shape.name && info.outputCount == shape.outputs) {
            return Result<PlumeVmBoundExternal>::Success(PlumeVmBoundExternal{
                shape.function, const_cast<PlumeSpriteRendererInfoRuntime*>(this)});
        }
    }

    return Result<PlumeVmBoundExternal>::Failure(ErrorCode::NotFound);
}

} // namespace rocks
