#include "PlumeMeshRendererInfoRuntime.h"
#include "PlumeRendererInfoPortNames.h"

#include <Core/Move.h>
#include <PlumeVm/PlumeVmExternal.h>

// mesh 렌더러 정보 포트 실행 객체와 VM 함수다(Docs/Design/Plume/09-DataPorts/
// 09.14-Pu8f3RendererInfoPorts.ko.md 9.14.2절 — UE UNiagaraDataInterfaceMeshRendererInfo).
namespace rocks {

namespace {

namespace names = plume_renderer_info_port;

// VM bool 표현이다(5장 — 참 = 모든 비트, 거짓 = 0).
constexpr int32 VmTrue = -1;
constexpr int32 VmFalse = 0;
constexpr uint32 Axes = 3;
// GetMeshLocalBounds 출력 차례: OutMinBounds xyz, OutMaxBounds xyz, OutSize xyz.
// GetNumMeshes 출력과 GetMeshLocalBounds 입력 자리다.
constexpr uint32 CountOutput = 0;
constexpr uint32 IndexInput = 0;
constexpr uint32 MinOutput = 0;
constexpr uint32 MaxOutput = 3;
constexpr uint32 SizeOutput = 6;
// GetSubUVDetails 출력 차례: BlendEnabled, SubImageSize xy.
constexpr uint32 BlendOutput = 0;
constexpr uint32 SubImageOutput = 1;

const PlumeMeshRendererInfoRuntime& RuntimeOf(const PlumeVmExternalContext& context) noexcept {
    return *static_cast<const PlumeMeshRendererInfoRuntime*>(context.UserData());
}

ErrorCode NumMeshesRows(const PlumeVmExternalContext& context) noexcept {
    const int32 count = static_cast<int32>(RuntimeOf(context).Bounds().Size());
    for (int32 row = 0; row < context.RowCount(); ++row) {
        context.SetOutputInt(CountOutput, row, count);
    }

    return ErrorCode::None;
}

// MeshIndex를 [0, N − 1]로 clamp한 원소의 최소·최대·크기다. 원소가 없으면 모두 0이다(UE는 이때
// 입력을 넘기지 않는다 — 출력은 같다).
ErrorCode LocalBoundsRows(const PlumeVmExternalContext& context) noexcept {
    const Array<PlumeMeshRendererInfoBounds>& bounds = RuntimeOf(context).Bounds();
    const PlumeMeshRendererInfoBounds empty{};
    const int32 last = static_cast<int32>(bounds.Size()) - 1;
    for (int32 row = 0; row < context.RowCount(); ++row) {
        const PlumeMeshRendererInfoBounds* entry = &empty;
        if (last >= 0) {
            const int32 index = context.InputInt(IndexInput, row);
            const int32 clamped = index < 0 ? 0 : (index > last ? last : index);
            entry = &bounds[static_cast<usize>(clamped)];
        }

        for (uint32 axis = 0; axis < Axes; ++axis) {
            context.SetOutputFloat(MinOutput + axis, row, entry->min[axis]);
            context.SetOutputFloat(MaxOutput + axis, row, entry->max[axis]);
            context.SetOutputFloat(SizeOutput + axis, row, entry->max[axis] - entry->min[axis]);
        }
    }

    return ErrorCode::None;
}

ErrorCode SubUvRows(const PlumeVmExternalContext& context) noexcept {
    const PlumeMeshRendererInfoRuntime& runtime = RuntimeOf(context);
    const float* size = runtime.SubImageSize();
    for (int32 row = 0; row < context.RowCount(); ++row) {
        context.SetOutputInt(BlendOutput, row, runtime.SubImageBlend() ? VmTrue : VmFalse);
        context.SetOutputFloat(SubImageOutput, row, size[0]);
        context.SetOutputFloat(SubImageOutput + 1, row, size[1]);
    }

    return ErrorCode::None;
}

struct FunctionShape {
    StringView name;
    uint32 inputs;
    uint32 outputs;
    PlumeVmExternalFunction function;
};

constexpr FunctionShape Functions[] = {
    {names::GetNumMeshes, 0, names::ScalarOutputs, &NumMeshesRows},
    {names::GetMeshLocalBounds, names::BoundsInputs, names::BoundsOutputs, &LocalBoundsRows},
    {names::GetSubUVDetails, 0, names::SubUvOutputs, &SubUvRows},
};

} // namespace

PlumeMeshRendererInfoRuntime::PlumeMeshRendererInfoRuntime(
    Array<PlumeMeshRendererInfoBounds>&& bounds, bool subImageBlend,
    const float (&subImageSize)[2]) noexcept
    : bounds_(Move(bounds)), subImageBlend_(subImageBlend),
      subImageSize_{subImageSize[0], subImageSize[1]} {
}

Result<PlumeVmBoundExternal> PlumeMeshRendererInfoRuntime::Bind(const PlumePortBindInfo& info,
                                                                void* data) const noexcept {
    (void)data;
    if (info.functionVersion != names::MeshFunctionVersion || !info.specifiers.IsEmpty()) {
        return Result<PlumeVmBoundExternal>::Failure(ErrorCode::NotFound);
    }

    for (const FunctionShape& shape : Functions) {
        if (info.function == shape.name && info.inputCount == shape.inputs &&
            info.outputCount == shape.outputs) {
            return Result<PlumeVmBoundExternal>::Success(PlumeVmBoundExternal{
                shape.function, const_cast<PlumeMeshRendererInfoRuntime*>(this)});
        }
    }

    return Result<PlumeVmBoundExternal>::Failure(ErrorCode::NotFound);
}

} // namespace rocks
