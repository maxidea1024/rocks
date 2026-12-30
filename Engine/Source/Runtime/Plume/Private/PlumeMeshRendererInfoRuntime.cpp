#include "PlumeMeshRendererInfoRuntime.h"
#include "PlumeRendererInfoPortNames.h"

#include <Core/Move.h>
#include <PlumeVm/PlumeVmExternal.h>

// mesh 렌더러 정보 포트 실행 객체와 VM 함수다(Docs/Design/Plume/09-DataPorts/
// 09.14-Pu8f3RendererInfoPorts.ko.md 9.14.2절 — UE UNiagaraDataInterfaceMeshRendererInfo).
namespace rocks {

namespace {

namespace mesh_info_names = plume_renderer_info_port;

// VM bool 표현이다(5장 — 참 = 모든 비트, 거짓 = 0).
constexpr int32 MeshInfoVmTrue = -1;
constexpr int32 MeshInfoVmFalse = 0;
constexpr uint32 MeshInfoAxes = 3;
// GetMeshLocalBounds 출력 차례: OutMinBounds xyz, OutMaxBounds xyz, OutSize xyz.
// GetNumMeshes 출력과 GetMeshLocalBounds 입력 자리다.
constexpr uint32 MeshInfoCountOutput = 0;
constexpr uint32 MeshInfoIndexInput = 0;
constexpr uint32 MeshInfoMinOutput = 0;
constexpr uint32 MeshInfoMaxOutput = 3;
constexpr uint32 MeshInfoSizeOutput = 6;
// GetSubUVDetails 출력 차례: BlendEnabled, SubImageSize xy.
constexpr uint32 MeshInfoBlendOutput = 0;
constexpr uint32 MeshInfoSubImageOutput = 1;

const PlumeMeshRendererInfoRuntime&
MeshInfoRuntimeOf(const PlumeVmExternalContext& context) noexcept {
    return *static_cast<const PlumeMeshRendererInfoRuntime*>(context.UserData());
}

ErrorCode MeshInfoNumMeshesRows(const PlumeVmExternalContext& context) noexcept {
    const int32 count = static_cast<int32>(MeshInfoRuntimeOf(context).Bounds().Size());
    for (int32 row = 0; row < context.RowCount(); ++row) {
        context.SetOutputInt(MeshInfoCountOutput, row, count);
    }

    return ErrorCode::None;
}

// MeshIndex를 [0, N − 1]로 clamp한 원소의 최소·최대·크기다. 원소가 없으면 모두 0이다(UE는 이때
// 입력을 넘기지 않는다 — 출력은 같다).
ErrorCode MeshInfoLocalBoundsRows(const PlumeVmExternalContext& context) noexcept {
    const Array<PlumeMeshRendererInfoBounds>& bounds = MeshInfoRuntimeOf(context).Bounds();
    const PlumeMeshRendererInfoBounds empty{};
    const int32 last = static_cast<int32>(bounds.Size()) - 1;
    for (int32 row = 0; row < context.RowCount(); ++row) {
        const PlumeMeshRendererInfoBounds* entry = &empty;
        if (last >= 0) {
            const int32 index = context.InputInt(MeshInfoIndexInput, row);
            const int32 clamped = index < 0 ? 0 : (index > last ? last : index);
            entry = &bounds[static_cast<usize>(clamped)];
        }

        for (uint32 axis = 0; axis < MeshInfoAxes; ++axis) {
            context.SetOutputFloat(MeshInfoMinOutput + axis, row, entry->min[axis]);
            context.SetOutputFloat(MeshInfoMaxOutput + axis, row, entry->max[axis]);
            context.SetOutputFloat(MeshInfoSizeOutput + axis, row,
                                   entry->max[axis] - entry->min[axis]);
        }
    }

    return ErrorCode::None;
}

ErrorCode MeshInfoSubUvRows(const PlumeVmExternalContext& context) noexcept {
    const PlumeMeshRendererInfoRuntime& runtime = MeshInfoRuntimeOf(context);
    const float* size = runtime.SubImageSize();
    for (int32 row = 0; row < context.RowCount(); ++row) {
        context.SetOutputInt(MeshInfoBlendOutput, row,
                             runtime.SubImageBlend() ? MeshInfoVmTrue : MeshInfoVmFalse);
        context.SetOutputFloat(MeshInfoSubImageOutput, row, size[0]);
        context.SetOutputFloat(MeshInfoSubImageOutput + 1, row, size[1]);
    }

    return ErrorCode::None;
}

struct MeshInfoFunctionShape {
    StringView name;
    uint32 inputs;
    uint32 outputs;
    PlumeVmExternalFunction function;
};

constexpr MeshInfoFunctionShape MeshInfoFunctions[] = {
    {mesh_info_names::GetNumMeshes, 0, mesh_info_names::ScalarOutputs, &MeshInfoNumMeshesRows},
    {mesh_info_names::GetMeshLocalBounds, mesh_info_names::BoundsInputs,
     mesh_info_names::BoundsOutputs, &MeshInfoLocalBoundsRows},
    {mesh_info_names::GetSubUVDetails, 0, mesh_info_names::SubUvOutputs, &MeshInfoSubUvRows},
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
    if (info.functionVersion != mesh_info_names::MeshFunctionVersion ||
        !info.specifiers.IsEmpty()) {
        return Result<PlumeVmBoundExternal>::Failure(ErrorCode::NotFound);
    }

    for (const MeshInfoFunctionShape& shape : MeshInfoFunctions) {
        if (info.function == shape.name && info.inputCount == shape.inputs &&
            info.outputCount == shape.outputs) {
            return Result<PlumeVmBoundExternal>::Success(PlumeVmBoundExternal{
                shape.function, const_cast<PlumeMeshRendererInfoRuntime*>(this)});
        }
    }

    return Result<PlumeVmBoundExternal>::Failure(ErrorCode::NotFound);
}

} // namespace rocks
