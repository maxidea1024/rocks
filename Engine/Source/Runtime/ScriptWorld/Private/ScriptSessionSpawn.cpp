#include "ScriptSessionSpawn.h"

#include <Core/Error.h>
#include <Core/Math/Transform.h>
#include <Platform/Memory.h>
#include <ScriptRuntime/ScriptHost.h>
#include <ScriptRuntime/ScriptRuntime.h>
#include <ScriptWorld/ScriptSession.h>
#include <ScriptWorld/ScriptWorldContext.generated.h>
#include <SparksVm/Vm.h>
#include <SparksVm/VmHost.h>
#include <World/World.h>
#include "ScriptWorldLog.h"

// script session의 내장 Actor 생성 지원
// 구현이다(Docs/Design/ScriptRuntime/25-EI4-Plan.ko.md 29.23절 b4-D1–D3).
namespace rocks::detail {

namespace {

constexpr StringView SpawnActorName = "World.SpawnActor";
// `World.SpawnActor(type, at)`의 서술자다(수신자 World Ref, type `Class<Actor>` Scalar 1 — 번호,
// at Transform Scalar 10 — 결과 `Result<Actor>` Buf Result).
constexpr StringView SpawnActorDescriptor = "x,zs1,t>R<x>";
// 창 자리다: Scalar 0 클래스 번호, 1부터 Transform(Location 3·Rotation 4·Scale 3).
constexpr usize ClassSlot = 0;
constexpr uint32 ClassSlots = 1;
constexpr usize TransformSlot = 1;
constexpr usize TransformSlots = 10;
constexpr usize RotationOffset = 3;
constexpr usize ScaleOffset = 7;
constexpr uint8 SpawnRefBank = static_cast<uint8>(sparks::BytecodeBank::Ref);

double SpawnSlotReal(Span<const uint64> slots, usize at) noexcept {
    return platform::BitCast<double>(slots[TransformSlot + at]);
}

// VM Transform을 엔진 Transform으로 읽는다(정규화하지 않는다 — 무효면 World가 거부한다).
Transform SpawnTransformOf(Span<const uint64> slots) noexcept {
    Transform out;
    out.translation =
        Vec3d(SpawnSlotReal(slots, 0), SpawnSlotReal(slots, 1), SpawnSlotReal(slots, 2));
    out.rotation =
        Quatd(SpawnSlotReal(slots, RotationOffset), SpawnSlotReal(slots, RotationOffset + 1),
              SpawnSlotReal(slots, RotationOffset + 2), SpawnSlotReal(slots, RotationOffset + 3));
    out.scale = Vec3d(SpawnSlotReal(slots, ScaleOffset), SpawnSlotReal(slots, ScaleOffset + 1),
                      SpawnSlotReal(slots, ScaleOffset + 2));
    return out;
}

// 결과 창에 `Result<Actor>`를 쓴다(code 0이면 actor 값).
sparks::VmFaultKind WriteSpawnResult(sparks::VmHostCall& call, uint64 code, uint64 actor) noexcept {
    const uint64 slots[] = {actor};
    auto made = call.Execution().NewResult(
        code, SpawnRefBank, code == 0 ? Span<const uint64>(slots, 1) : Span<const uint64>());
    if (!made) {
        call.Fail(made.Error());
        return sparks::VmFaultKind::None;
    }

    return call.PutBuffer(0, made.Value()) ? sparks::VmFaultKind::None
                                           : sparks::VmFaultKind::ContractViolation;
}

sparks::VmFaultKind SpawnActorFailed(sparks::VmHostCall& call, TypeId type,
                                     ErrorCode error) noexcept {
    Log::Warning(LogScriptWorld,
                 "Sparks '{Function}' of class {Class} failed: {Error}; it returns "
                 "Error.SpawnFailed",
                 SpawnActorName, type, ErrorCodeName(error));
    return WriteSpawnResult(call, sparks::VmErrorResultCode(sparks::VmScriptError::SpawnFailed), 0);
}

Result<uint64> BindSpawnActor(void*, StringView, StringView descriptor, TypeId typeArgument,
                              StringBuilderBase& reason) noexcept {
    if (typeArgument != TypeId{}) {
        reason.AppendFormat("'{}' takes no type argument", SpawnActorName);
        return Result<uint64>::Failure(ErrorCode::InvalidArgument);
    }

    if (descriptor != SpawnActorDescriptor) {
        reason.AppendFormat("'{}' is declared as '{}', but the script session implements '{}' "
                            "(type: Class<Actor>, at: Transform -> Result<Actor>)",
                            SpawnActorName, descriptor, SpawnActorDescriptor);
        return Result<uint64>::Failure(ErrorCode::TypeMismatch);
    }

    return Result<uint64>::Success(0);
}

sparks::VmFaultKind CallSpawnActor(void* context, uint64, sparks::VmHostCall& call) noexcept {
    ScriptSession& session = *static_cast<ScriptSession*>(context);
    ScriptRuntime* runtime = session.Runtime();
    World* world = session.BoundWorld();
    if (runtime == nullptr || world == nullptr ||
        call.Scalars().Size() < TransformSlot + TransformSlots || call.Buffers().Size() < 1) {
        return sparks::VmFaultKind::ContractViolation; // 묶을 때 맞췄다·World 단계 안 — 계약 위반
    }

    // 결과 창이 인자 창과 겹치므로 인자를 먼저 읽는다(b4-D3 2).
    TypeId type;
    if (!runtime->Host().ClassOfSlots(&call.Scalars()[ClassSlot], ClassSlots, SpawnActorName,
                                      type) ||
        type == TypeId{}) {
        return sparks::VmFaultKind::ContractViolation; // 원인은 host 로그(null은 VM이 막는다)
    }

    const Transform at = SpawnTransformOf(call.Scalars());
    // spawn 범위 안이라 새 Actor의 Awake·Enable이 이 조각 안에서 중첩으로 돈다(29.20절).
    auto scope = runtime->BeginSpawnScope();
    if (!scope) {
        return scope.Error() == ErrorCode::CapacityExceeded
                   ? sparks::VmFaultKind::BudgetExceeded // 원인은 runtime Error 로그
                   : sparks::VmFaultKind::ContractViolation;
    }

    auto spawned = world->SpawnActor(type, SpawnParams::At(at));
    if (auto ended = runtime->EndSpawnScope(scope.Value()); !ended) {
        Log::Error(LogScriptWorld,
                   "Sparks '{Function}' could not close its spawn scope ({Error}); the call "
                   "faults",
                   SpawnActorName, ErrorCodeName(ended.Error()));
        return sparks::VmFaultKind::ContractViolation;
    }

    if (!spawned) {
        return SpawnActorFailed(call, type, spawned.Error());
    }

    // Awake에서 자기 파괴를 요청한 Actor도 그 handle이다 — 스크립트는 null로 읽는다(b4-D3 7).
    auto encoded = runtime->Host().ToVm(spawned.Value());
    if (!encoded) {
        return SpawnActorFailed(call, type, encoded.Error());
    }

    return WriteSpawnResult(call, 0, encoded.Value());
}

} // namespace

Result<void> InstallSpawnSupport(ScriptRuntime& runtime, ScriptSession& session) noexcept {
    ScriptHostFunctionDesc desc;
    desc.owner = TypeIdOf<ScriptWorldContext>();
    desc.id = ScriptWorldSpawnActorFunctionId;
    desc.name = SpawnActorName;
    desc.context = &session;
    desc.bind = &BindSpawnActor;
    desc.call = &CallSpawnActor;
    return runtime.DefineHostFunction(desc);
}

} // namespace rocks::detail
