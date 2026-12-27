#include "PlumeEmitterPropertiesInstance.h"
#include "PlumeEmitterPropertiesPortNames.h"
#include "PlumeEmitterPropertiesPortRuntime.h"
#include "PlumeLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/Vector3.h>
#include <Core/Move.h>
#include <Platform/Fatal.h>
#include <Platform/Memory.h>
#include <Plume/PlumeBounds.h>
#include <Plume/PlumeEmitterBindingResolve.h>
#include <Plume/PlumeEmitterInstance.h>
#include <Plume/PlumeEngineEmitterFrame.h>
#include <Plume/PlumeSystemInstance.h>
#include <PlumeVm/PlumeVmExternal.h>

// 이미터 속성 포트 실행 객체와 VM 함수다(Docs/Design/Plume/09-DataPorts/09.12-Pu8fDataPorts.ko.md
// 9.12.3절 — UE UNiagaraDataInterfaceEmitterProperties).
namespace rocks {

namespace {

namespace emitter_properties_names = plume_emitter_properties_port;

// VM bool 표현이다(5장 — 참 = 모든 비트, 거짓 = 0).
constexpr int32 VmTrue = -1;
constexpr int32 VmFalse = 0;
constexpr uint32 BoundsAxes = 3;
// GetBounds·GetFixedBounds 출력 차례: Valid, Local Min xyz, Local Max xyz.
constexpr uint32 BoundsValidOutput = 0;
constexpr uint32 BoundsMinOutput = 1;
constexpr uint32 BoundsMaxOutput = 4;
// SetFixedBounds 입력 차례: Execute, Valid, Local Min xyz, Local Max xyz.
constexpr uint32 ExecuteInput = 0;
constexpr uint32 ValidInput = 1;
constexpr uint32 MinInput = 2;
constexpr uint32 MaxInput = 5;

PlumeEmitterPropertiesInstance& StateOf(const PlumeVmExternalContext& context) noexcept {
    return *static_cast<PlumeEmitterPropertiesInstance*>(context.UserData());
}

StringView ModeName(PlumeEmitterBindingMode mode) noexcept {
    return mode == PlumeEmitterBindingMode::Self ? StringView("Self") : StringView("Other");
}

ErrorCode GetLocalSpaceRows(const PlumeVmExternalContext& context) noexcept {
    const PlumeEmitterPropertiesInstance& state = StateOf(context);
    const int32 value = state.localSpace ? VmTrue : VmFalse;
    for (int32 row = 0; row < context.RowCount(); ++row) {
        context.SetOutputInt(0, row, value);
    }

    return ErrorCode::None;
}

// bounds를 행마다 쓴다(무효면 (거짓, 0, 0) — UE FBox 무효의 Min·Max 0).
void WriteBoundsRows(const PlumeVmExternalContext& context, const PlumeBounds& bounds) noexcept {
    const bool valid = bounds.valid;
    // UE FVector3f(FVector): double 성분을 float로 반올림한다.
    const float minimum[BoundsAxes] = {valid ? static_cast<float>(bounds.min.x) : 0.0f,
                                       valid ? static_cast<float>(bounds.min.y) : 0.0f,
                                       valid ? static_cast<float>(bounds.min.z) : 0.0f};
    const float maximum[BoundsAxes] = {valid ? static_cast<float>(bounds.max.x) : 0.0f,
                                       valid ? static_cast<float>(bounds.max.y) : 0.0f,
                                       valid ? static_cast<float>(bounds.max.z) : 0.0f};
    for (int32 row = 0; row < context.RowCount(); ++row) {
        context.SetOutputInt(BoundsValidOutput, row, valid ? VmTrue : VmFalse);
        for (uint32 axis = 0; axis < BoundsAxes; ++axis) {
            context.SetOutputFloat(BoundsMinOutput + axis, row, minimum[axis]);
            context.SetOutputFloat(BoundsMaxOutput + axis, row, maximum[axis]);
        }
    }
}

ErrorCode GetBoundsRows(const PlumeVmExternalContext& context) noexcept {
    const PlumeEmitterPropertiesInstance& state = StateOf(context);
    WriteBoundsRows(context, state.emitter != nullptr ? state.emitter->Bounds() : PlumeBounds());
    return ErrorCode::None;
}

ErrorCode GetFixedBoundsRows(const PlumeVmExternalContext& context) noexcept {
    const PlumeEmitterPropertiesInstance& state = StateOf(context);
    WriteBoundsRows(context, state.fixedBounds != nullptr ? *state.fixedBounds : PlumeBounds());
    return ErrorCode::None;
}

// 행 차례대로 Execute 행을 쓴다(마지막 행이 남는다 — UE 루프). Valid 거짓은 PlumeBounds()다.
ErrorCode SetFixedBoundsRows(const PlumeVmExternalContext& context) noexcept {
    PlumeEmitterPropertiesInstance& state = StateOf(context);
    if (state.fixedBounds == nullptr) {
        return ErrorCode::None;
    }

    for (int32 row = 0; row < context.RowCount(); ++row) {
        if (context.InputInt(ExecuteInput, row) == VmFalse) {
            continue;
        }

        if (context.InputInt(ValidInput, row) == VmFalse) {
            *state.fixedBounds = PlumeBounds();
            continue;
        }

        const Vec3d minimum(context.InputFloat(MinInput, row),
                            context.InputFloat(MinInput + 1, row),
                            context.InputFloat(MinInput + 2, row));
        const Vec3d maximum(context.InputFloat(MaxInput, row),
                            context.InputFloat(MaxInput + 1, row),
                            context.InputFloat(MaxInput + 2, row));
        const PlumeBounds bounds = PlumeBounds::FromMinMax(minimum, maximum);
        if (!bounds.IsWellFormed()) {
            // API SetEmitterFixedBounds와 같은 조건이다(PUD281 — UE는 그대로 대입).
            if (!state.reportedIllFormed) {
                state.reportedIllFormed = true;
                Log::Warning(LogPlume,
                             "Plume port SetFixedBounds of system {System} got ill-formed bounds; "
                             "the call is ignored",
                             state.instance->SystemName());
            }

            continue;
        }

        *state.fixedBounds = bounds;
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
    {emitter_properties_names::GetLocalSpace, 0, emitter_properties_names::LocalSpaceOutputs,
     &GetLocalSpaceRows},
    {emitter_properties_names::GetBounds, 0, emitter_properties_names::BoundsOutputs,
     &GetBoundsRows},
    {emitter_properties_names::GetFixedBounds, 0, emitter_properties_names::BoundsOutputs,
     &GetFixedBoundsRows},
    {emitter_properties_names::SetFixedBounds, emitter_properties_names::SetFixedBoundsInputs, 0,
     &SetFixedBoundsRows},
};

} // namespace

PlumeEmitterPropertiesPortRuntime::PlumeEmitterPropertiesPortRuntime(PlumeEmitterBindingMode mode,
                                                                     String emitterName) noexcept
    : mode_(mode), emitterName_(Move(emitterName)) {
}

Result<void> PlumeEmitterPropertiesPortRuntime::InitInstance(
    void* data, const PlumePortInstanceContext& context) const noexcept {
    PlumeEmitterPropertiesInstance state{};
    state.instance = context.instance;
    state.slot =
        PlumeResolveEmitterBinding(mode_, emitterName_.View(), *context.compiled, context.source);
    if (state.slot < 0) {
        Log::Warning(LogPlume,
                     "Plume port {Class} of system {System} could not resolve emitter binding "
                     "{Mode} {Name}; its functions return defaults",
                     emitter_properties_names::Type, context.instance->SystemName(),
                     ModeName(mode_), emitterName_.View());
    } else {
        const usize slot = static_cast<usize>(state.slot);
        // 풀이는 compiled 이미터 slot이고, 묶음은 인스턴스마다 같은 수의 이미터와 실행 칸을 만든다.
        // 다르면 묶음 내부 불변식이 깨진 것이다(사용자 결합 문제로 가리지 않는다).
        if (slot >= context.instance->EmitterCount() || slot >= context.emitterFixedBounds.Size()) {
            platform::Fatal("Plume emitter properties port resolved a slot outside the instance");
        }

        state.emitter = &context.instance->Emitter(slot);
        state.fixedBounds = &context.emitterFixedBounds[slot];
        state.localSpace = state.emitter->Frame().localSpace;
    }

    platform::MemoryCopy(data, &state, sizeof(state));
    return Result<void>::Success();
}

Result<PlumeVmBoundExternal> PlumeEmitterPropertiesPortRuntime::Bind(const PlumePortBindInfo& info,
                                                                     void* data) const noexcept {
    if (data == nullptr || info.functionVersion != 0 || !info.specifiers.IsEmpty()) {
        return Result<PlumeVmBoundExternal>::Failure(ErrorCode::NotFound);
    }

    for (const FunctionShape& shape : Functions) {
        if (info.function == shape.name && info.inputCount == shape.inputs &&
            info.outputCount == shape.outputs) {
            return Result<PlumeVmBoundExternal>::Success(
                PlumeVmBoundExternal{shape.function, data});
        }
    }

    return Result<PlumeVmBoundExternal>::Failure(ErrorCode::NotFound);
}

} // namespace rocks
