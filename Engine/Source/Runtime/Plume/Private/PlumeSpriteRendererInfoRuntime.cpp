#include "PlumeRendererInfoPortNames.h"
#include "PlumeSpriteRendererInfoRuntime.h"

#include <PlumeVm/PlumeVmExternal.h>

// sprite 렌더러 정보 포트 실행 객체와 VM 함수다(Docs/Design/Plume/09-DataPorts/
// 09.14-Pu8f3RendererInfoPorts.ko.md 9.14.2절 — UE UNiagaraDataInterfaceSpriteRendererInfo).
namespace rocks {

namespace {

namespace sprite_info_names = plume_renderer_info_port;

// VM bool 표현이다(5장 — 참 = 모든 비트, 거짓 = 0).
constexpr int32 SpriteInfoVmTrue = -1;
constexpr int32 SpriteInfoVmFalse = 0;
// GetSubUVDetails 출력 차례: BlendEnabled, SubImageSize xy.
constexpr uint32 SpriteInfoBlendOutput = 0;
constexpr uint32 SpriteInfoSizeOutput = 1;
// 값 하나를 내는 함수(IsValid·GetSourceMode·GetAlignment·GetFacingMode)의 출력 자리다.
constexpr uint32 SpriteInfoValueOutput = 0;

const PlumeSpriteRendererInfoValues&
SpriteInfoValuesOf(const PlumeVmExternalContext& context) noexcept {
    return static_cast<const PlumeSpriteRendererInfoRuntime*>(context.UserData())->Values();
}

void SpriteInfoWriteIntRows(const PlumeVmExternalContext& context, int32 value) noexcept {
    for (int32 row = 0; row < context.RowCount(); ++row) {
        context.SetOutputInt(SpriteInfoValueOutput, row, value);
    }
}

ErrorCode SpriteInfoIsValidRows(const PlumeVmExternalContext& context) noexcept {
    SpriteInfoWriteIntRows(context, SpriteInfoValuesOf(context).valid ? SpriteInfoVmTrue
                                                                      : SpriteInfoVmFalse);
    return ErrorCode::None;
}

ErrorCode SpriteInfoSourceModeRows(const PlumeVmExternalContext& context) noexcept {
    SpriteInfoWriteIntRows(context, SpriteInfoValuesOf(context).sourceMode);
    return ErrorCode::None;
}

ErrorCode SpriteInfoAlignmentRows(const PlumeVmExternalContext& context) noexcept {
    SpriteInfoWriteIntRows(context, SpriteInfoValuesOf(context).alignment);
    return ErrorCode::None;
}

ErrorCode SpriteInfoFacingRows(const PlumeVmExternalContext& context) noexcept {
    SpriteInfoWriteIntRows(context, SpriteInfoValuesOf(context).facing);
    return ErrorCode::None;
}

ErrorCode SpriteInfoSubUvRows(const PlumeVmExternalContext& context) noexcept {
    const PlumeSpriteRendererInfoValues& values = SpriteInfoValuesOf(context);
    for (int32 row = 0; row < context.RowCount(); ++row) {
        context.SetOutputInt(SpriteInfoBlendOutput, row,
                             values.subImageBlend ? SpriteInfoVmTrue : SpriteInfoVmFalse);
        context.SetOutputFloat(SpriteInfoSizeOutput, row, values.subImageSize[0]);
        context.SetOutputFloat(SpriteInfoSizeOutput + 1, row, values.subImageSize[1]);
    }

    return ErrorCode::None;
}

struct SpriteInfoFunctionShape {
    StringView name;
    uint32 outputs;
    PlumeVmExternalFunction function;
};

constexpr SpriteInfoFunctionShape SpriteInfoFunctions[] = {
    {sprite_info_names::IsValid, sprite_info_names::ScalarOutputs, &SpriteInfoIsValidRows},
    {sprite_info_names::GetSourceMode, sprite_info_names::ScalarOutputs, &SpriteInfoSourceModeRows},
    {sprite_info_names::GetAlignment, sprite_info_names::ScalarOutputs, &SpriteInfoAlignmentRows},
    {sprite_info_names::GetFacingMode, sprite_info_names::ScalarOutputs, &SpriteInfoFacingRows},
    {sprite_info_names::GetSubUVDetails, sprite_info_names::SubUvOutputs, &SpriteInfoSubUvRows},
};

} // namespace

PlumeSpriteRendererInfoRuntime::PlumeSpriteRendererInfoRuntime(
    const PlumeSpriteRendererInfoValues& values) noexcept
    : values_(values) {
}

Result<PlumeVmBoundExternal> PlumeSpriteRendererInfoRuntime::Bind(const PlumePortBindInfo& info,
                                                                  void* data) const noexcept {
    (void)data;
    if (info.functionVersion != sprite_info_names::SpriteFunctionVersion ||
        !info.specifiers.IsEmpty() || info.inputCount != 0) {
        return Result<PlumeVmBoundExternal>::Failure(ErrorCode::NotFound);
    }

    for (const SpriteInfoFunctionShape& shape : SpriteInfoFunctions) {
        if (info.function == shape.name && info.outputCount == shape.outputs) {
            return Result<PlumeVmBoundExternal>::Success(PlumeVmBoundExternal{
                shape.function, const_cast<PlumeSpriteRendererInfoRuntime*>(this)});
        }
    }

    return Result<PlumeVmBoundExternal>::Failure(ErrorCode::NotFound);
}

} // namespace rocks
