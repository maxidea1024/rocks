#include <ScriptPrefab/ScriptPrefabBridge.h>

#include <AssetRuntime/AssetDiagnostic.h>
#include <AssetRuntime/AssetManager.h>
#include <Core/Error.h>
#include <Core/Math/Transform.h>
#include <Object/TypeRegistry.h>
#include <Platform/Memory.h>
#include <Prefab/PrefabSpawn.h>
#include <Prefab/PrefabSubsystem.h>
#include <ScriptAssets/ScriptAssetBridge.h>
#include <ScriptRuntime/ScriptHost.h>
#include <ScriptRuntime/ScriptRuntime.h>
#include <ScriptWorld/ScriptWorldContext.generated.h>
#include <SparksVm/Vm.h>
#include <World/World.h>
#include "ScriptPrefabLog.h"

// Sparks prefab bridge 구현이다(Docs/Design/ScriptRuntime/25-EI4-Plan.ko.md 29.21절 b3-D1–D3).
namespace rocks {

namespace {

constexpr StringView SpawnName = "World.Spawn";
// `World.Spawn(prefab, at)`의 서술자다(수신자 World Ref, prefab 에셋 값 Ref, at Transform Scalar 10
// — 결과 `Result<Actor>` Buf Result, 29.21절 b3-D3).
constexpr StringView SpawnDescriptor = "x,x,t>R<x>";
// 창 자리다: Ref 0 수신자, 1 prefab. Scalar 0부터 Transform(Location 3·Rotation 4·Scale 3).
constexpr usize PrefabRef = 1;
constexpr usize SpawnRefs = 2;
constexpr usize TransformSlots = 10;
constexpr usize RotationSlot = 3;
constexpr usize ScaleSlot = 7;
constexpr uint8 RefBank = static_cast<uint8>(sparks::BytecodeBank::Ref);

double SlotReal(Span<const uint64> slots, usize at) noexcept {
    return platform::BitCast<double>(slots[at]);
}

// VM Transform(Location·Rotation·Scale)을 엔진 Transform으로 읽는다(정규화하지 않는다 — 무효면
// SpawnPrefab이 거부한다).
Transform TransformOfSlots(Span<const uint64> slots) noexcept {
    Transform out;
    out.translation = Vec3d(SlotReal(slots, 0), SlotReal(slots, 1), SlotReal(slots, 2));
    out.rotation = Quatd(SlotReal(slots, RotationSlot), SlotReal(slots, RotationSlot + 1),
                         SlotReal(slots, RotationSlot + 2), SlotReal(slots, RotationSlot + 3));
    out.scale = Vec3d(SlotReal(slots, ScaleSlot), SlotReal(slots, ScaleSlot + 1),
                      SlotReal(slots, ScaleSlot + 2));
    return out;
}

} // namespace

ScriptPrefabBridge::ScriptPrefabBridge(ScriptAssetBridge& assets) noexcept : assets_(&assets) {
}

ScriptSessionExtension ScriptPrefabBridge::Extension() noexcept {
    return ScriptSessionExtension{ExtensionName, this, &ScriptPrefabBridge::Install};
}

Result<void> ScriptPrefabBridge::Install(void* context, ScriptSession& session,
                                         ScriptRuntime& runtime,
                                         StringBuilderBase& reason) noexcept {
    ScriptPrefabBridge& bridge = *static_cast<ScriptPrefabBridge*>(context);
    if (bridge.session_ != nullptr && bridge.session_ != &session) {
        reason.Append("the script prefab bridge already belongs to another script session");
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 에셋 값의 lease는 에셋 bridge가 쥔다(b3-D1 — 같은 session에 먼저 install).
    if (bridge.assets_->Session() != &session) {
        reason.Append("the script prefab bridge needs the script asset bridge installed first "
                      "in the same session");
        return Result<void>::Failure(ErrorCode::DependencyFailed);
    }

    ScriptHostFunctionDesc desc;
    desc.owner = TypeIdOf<ScriptWorldContext>();
    desc.id = ScriptPrefabSpawnFunctionId;
    desc.name = SpawnName;
    desc.context = &bridge;
    desc.bind = &ScriptPrefabBridge::BindSpawn;
    desc.call = &ScriptPrefabBridge::CallSpawn;
    desc.access = ScriptAccess::World;
    if (auto defined = runtime.DefineHostFunction(desc); !defined) {
        reason.AppendFormat("the host function '{}' could not be defined ({})", SpawnName,
                            ErrorCodeName(defined.Error()));
        return defined;
    }

    bridge.session_ = &session;
    bridge.runtime_ = &runtime;
    return Result<void>::Success();
}

Result<uint64> ScriptPrefabBridge::BindSpawn(void*, StringView, StringView descriptor,
                                             TypeId typeArgument,
                                             StringBuilderBase& reason) noexcept {
    if (typeArgument != TypeId{}) {
        reason.AppendFormat("'{}' takes no type argument", SpawnName);
        return Result<uint64>::Failure(ErrorCode::InvalidArgument);
    }

    if (descriptor != SpawnDescriptor) {
        reason.AppendFormat("'{}' is declared as '{}', but the bridge implements '{}' "
                            "(prefab: PrefabAsset, at: Transform -> Result<Actor>)",
                            SpawnName, descriptor, SpawnDescriptor);
        return Result<uint64>::Failure(ErrorCode::TypeMismatch);
    }

    return Result<uint64>::Success(0);
}

sparks::VmFaultKind ScriptPrefabBridge::CallSpawn(void* context, uint64,
                                                  sparks::VmHostCall& call) noexcept {
    ScriptPrefabBridge& bridge = *static_cast<ScriptPrefabBridge*>(context);
    if (bridge.runtime_ == nullptr || bridge.session_ == nullptr ||
        call.Refs().Size() < SpawnRefs || call.Scalars().Size() < TransformSlots ||
        call.Buffers().Size() < 1) {
        return sparks::VmFaultKind::ContractViolation; // 묶을 때 맞췄다 — 계약 위반
    }

    // 결과 창이 인자 창과 겹치므로 인자를 먼저 읽는다(b3-D3 2).
    const uint64 prefab = call.Refs()[PrefabRef];
    const Transform at = TransformOfSlots(call.Scalars());
    ++bridge.spawnCalls_;
    const AssetLease* lease = bridge.assets_->LeaseOf(prefab);
    const Guid asset = bridge.assets_->AssetOf(prefab).value;
    if (lease == nullptr) {
        // 칸은 있는데 lease가 없으면 하드 리터럴의 해석 실패다(25장 29.32절 c4-D5 — 원인은 에셋
        // bridge의 Error 로그).
        if (asset != Guid{}) {
            return bridge.Fail(call, asset, "the hard prefab reference is not resident");
        }

        Log::Error(LogScriptPrefab,
                   "Sparks '{Function}' received a prefab value the script asset bridge does not "
                   "hold; the call faults",
                   SpawnName);
        return sparks::VmFaultKind::ContractViolation;
    }

    World* world = bridge.session_->BoundWorld();
    PrefabSubsystem* subsystem =
        world != nullptr ? world->GetSubsystem<PrefabSubsystem>() : nullptr;
    PrefabWorld* prefabs = subsystem != nullptr ? subsystem->Prefabs() : nullptr;
    if (prefabs == nullptr) {
        return bridge.Fail(call, asset,
                           "World.Spawn needs the Prefab subsystem bound to an AssetManager");
    }

    // spawn 범위 안이라 새 Actor의 Awake·Enable이 이 조각 안에서 중첩으로 돈다(29.20절).
    auto scope = bridge.runtime_->BeginSpawnScope();
    if (!scope) {
        return scope.Error() == ErrorCode::CapacityExceeded
                   ? sparks::VmFaultKind::BudgetExceeded // 원인은 runtime Error 로그
                   : sparks::VmFaultKind::ContractViolation;
    }

    SpawnPrefabParams params;
    params.level = world->PersistentLevel();
    params.transform = at;
    AssetDiagnostic failure;
    auto spawned = SpawnPrefab(*prefabs, *lease, params, &failure);
    if (auto ended = bridge.runtime_->EndSpawnScope(scope.Value()); !ended) {
        Log::Error(LogScriptPrefab,
                   "Sparks '{Function}' could not close its spawn scope ({Error}); the call "
                   "faults",
                   SpawnName, ErrorCodeName(ended.Error()));
        return sparks::VmFaultKind::ContractViolation;
    }

    if (!spawned) {
        Log::Warning(LogScriptPrefab,
                     "Sparks '{Function}' of prefab {Asset} failed: {Error} ({Diagnostic}); it "
                     "returns Error.SpawnFailed",
                     SpawnName, asset, ErrorCodeName(spawned.Error()),
                     AssetDiagnosticName(failure.code));
        ++bridge.spawnFailures_;
        return WriteResult(
            call,
            sparks::VmErrorResultCode(static_cast<uint64>(sparks::VmScriptError::SpawnFailed)), 0);
    }

    // 실효 루트 0번이다(성공 spawn은 실효 루트가 하나 이상이다). Awake에서 자기 파괴를 요청한
    // Actor도 그 handle을 돌려준다 — 파괴 대기 객체라 스크립트는 null로 읽는다(SL 4.3절·5장, b3-D3
    // 8).
    const PrefabSpawnResult& result = spawned.Value();
    auto encoded = result.actors.IsEmpty() ? Result<uint64>::Failure(ErrorCode::InvalidArgument)
                                           : bridge.runtime_->Host().ToVm(result.actors[0]);
    if (!encoded) {
        return bridge.Fail(call, asset, "the spawned prefab has no script-visible root actor");
    }

    return WriteResult(call, 0, encoded.Value());
}

sparks::VmFaultKind ScriptPrefabBridge::WriteResult(sparks::VmHostCall& call, uint64 code,
                                                    uint64 actor) noexcept {
    const uint64 slots[] = {actor};
    auto made = call.Execution().NewResult(
        code, RefBank, code == 0 ? Span<const uint64>(slots, 1) : Span<const uint64>());
    if (!made) {
        call.Fail(made.Error());
        return sparks::VmFaultKind::None;
    }

    return call.PutBuffer(0, made.Value()) ? sparks::VmFaultKind::None
                                           : sparks::VmFaultKind::ContractViolation;
}

sparks::VmFaultKind ScriptPrefabBridge::Fail(sparks::VmHostCall& call, const Guid& asset,
                                             StringView why) noexcept {
    Log::Warning(LogScriptPrefab,
                 "Sparks '{Function}' of prefab {Asset} failed: {Reason}; it returns "
                 "Error.SpawnFailed",
                 SpawnName, asset, why);
    ++spawnFailures_;
    return WriteResult(
        call, sparks::VmErrorResultCode(static_cast<uint64>(sparks::VmScriptError::SpawnFailed)),
        0);
}

} // namespace rocks
