#include <ScriptRuntime/ScriptHost.h>

#include <Base/NumericLimits.h>
#include <Object/ObjectRegistry.h>
#include <SparksVm/Vm.h>

// Sparks VM의 엔진 host다(Docs/Design/ScriptRuntime.ko.md SR-D2·SR-D4). EI2b는 handle 변환과 생존
// 판정만 하고, 엔진 묶기·호출은 EI2c가 채운다.
namespace rocks {

namespace {

// VM Ref 값의 slot 칸 위치다(상위 32비트 — SR-D2).
constexpr uint32 SlotShift = 32;
constexpr uint64 GenerationMask = NumericLimits<uint32>::Max();

} // namespace

ScriptHost::ScriptHost(ObjectRegistry& registry, const ObjectAccessContext& access) noexcept
    : registry_(&registry), access_(access) {
}

Result<uint64> ScriptHost::ToVm(ObjectHandle handle) const noexcept {
    if (handle.IsNull()) {
        return Result<uint64>::Success(0);
    }

    if (!registry_->OwnsHandle(handle)) {
        return Result<uint64>::Failure(ErrorCode::WrongContext);
    }

    return Result<uint64>::Success((uint64(handle.slot) << SlotShift) | handle.generation);
}

ObjectHandle ScriptHost::FromVm(uint64 value) const noexcept {
    if (value == 0) {
        return ObjectHandle{};
    }

    return ObjectHandle{registry_->HandleDomain(), static_cast<uint32>(value >> SlotShift),
                        static_cast<uint32>(value & GenerationMask)};
}

Result<void> ScriptHost::SetContext(ObjectHandle context) noexcept {
    if (!context.IsNull() && !registry_->OwnsHandle(context)) {
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    context_ = context;
    return Result<void>::Success();
}

Result<sparks::VmHostBinding> ScriptHost::Bind(const sparks::VmBindRequest& request,
                                               StringBuilderBase& reason) noexcept {
    // 엔진 묶기는 EI2c다 — 그 전에는 명시적으로 거부한다(조용히 0을 묶지 않는다).
    reason.AppendFormat("Engine binding of '{}' is not available yet (ScriptRuntime EI2c).",
                        request.name);
    return Result<sparks::VmHostBinding>::Failure(ErrorCode::Unsupported);
}

bool ScriptHost::IsAlive(uint64 handle) noexcept {
    if (handle == 0) {
        return false;
    }

    // 살아 있거나 파괴 요청된 객체는 살아 있다(SparksBinding B12·B33 — 파괴 요청 대상도 같은
    // 프레임의 스크립트에는 null이 아니고 const 읽기만 된다, 구분은 호출이 생명 주기로 한다).
    // cutoff(Unreachable)·회수·재사용·다른 Registry는 죽었다. lease를 쥐지 않는 조회다(필드 접근·
    // ISSOME마다 불린다).
    auto lifecycle = registry_->InspectLifecycle(access_, FromVm(handle));
    return lifecycle && (lifecycle.Value() == ObjectLifecycle::Alive ||
                         lifecycle.Value() == ObjectLifecycle::DestroyRequested);
}

void ScriptHost::ReleaseHeld(uint64) noexcept {
    // 유지 자원 타입은 EI4 전에는 묶이지 않으므로 멈출 것이 없다.
}

uint64 ScriptHost::StartLoad(uint64, uint64) noexcept {
    // 로드 요청은 EI4다 — 0은 계약 위반으로 VM이 알린다.
    return 0;
}

sparks::VmHost::LoadState ScriptHost::WatchLoad(uint64, bool, uint64&, uint64&) noexcept {
    return LoadState::NotRequest;
}

sparks::VmFaultKind ScriptHost::GetContext(sparks::VmHostCall& call) noexcept {
    auto encoded = ToVm(context_);
    if (context_.IsNull() || !encoded || call.Refs().Size() == 0) {
        return sparks::VmFaultKind::ContractViolation;
    }

    call.Refs()[0] = encoded.Value();
    return sparks::VmFaultKind::None;
}

sparks::VmFaultKind ScriptHost::GetField(sparks::VmHostCall&, uint64) noexcept {
    return sparks::VmFaultKind::ContractViolation;
}

sparks::VmFaultKind ScriptHost::SetField(sparks::VmHostCall&, uint64) noexcept {
    return sparks::VmFaultKind::ContractViolation;
}

sparks::VmFaultKind ScriptHost::CallNative(sparks::VmHostCall&) noexcept {
    return sparks::VmFaultKind::ContractViolation;
}

sparks::VmFaultKind ScriptHost::MakeLiteral(sparks::VmHostCall&) noexcept {
    return sparks::VmFaultKind::ContractViolation;
}

} // namespace rocks
