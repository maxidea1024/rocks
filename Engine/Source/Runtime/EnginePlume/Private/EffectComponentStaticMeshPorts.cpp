#include <EnginePlume/EffectComponent.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <Core/Text/StringView.h>
#include <EnginePlume/StaticMeshPort.generated.h>
#include <EnginePlume/StaticMeshPort.h>
#include <World/World.h>
#include <WorldIntegration/Components/StaticMeshComponent.generated.h>
#include <WorldIntegration/Components/StaticMeshComponent.h>

#include "EffectComponentPortEdit.h"
#include "EnginePlumeLog.h"

// 효과 컴포넌트의 StaticMesh User 포트 setter다(Docs/Design/Plume/09-DataPorts/
// 09.20.10-Pu8g3EditorTestsDecisions.ko.md 9.20.11절 — UE
// OverrideSystemUserVariableStaticMeshComponent·
// OverrideSystemUserVariableStaticMesh·SetNiagaraStaticMeshDIInstanceIndex).
namespace rocks {

namespace {

bool IsStaticMeshComponentHandle(World& world, ObjectHandle component) noexcept {
    if (component.IsNull()) {
        return false;
    }

    return static_cast<bool>(
        world.With<StaticMeshComponent>(component, [](StaticMeshComponent&) noexcept {}));
}

void ClearSourceActor(StaticMeshPort& port) noexcept {
    effect_port_edit::ClearSourceActor(port.sourceActor);
}

template <class Edit>
Result<void> EditStaticMeshPort(EffectComponent& effect, StringView name, Edit&& edit) noexcept {
    return effect_port_edit::EditUserPort<StaticMeshPort>(effect, name, Forward<Edit>(edit));
}

} // namespace

Result<void> EffectComponent::SetStaticMeshPortComponent(StringView name,
                                                         ObjectHandle component) noexcept {
    if (!HasWorld()) {
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    if (!IsStaticMeshComponentHandle(GetWorld(), component)) {
        Log::Warning(LogEnginePlume,
                     "StaticMeshComponent in \"Set Static Mesh Port Component\" is NULL, "
                     "OverrideName \"{Name}\", skipping.",
                     name);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return EditStaticMeshPort(*this, name, [&](StaticMeshPort& port) noexcept {
        port.SetSourceComponent(component);
        ClearSourceActor(port);
        return Result<bool>::Success(true);
    });
}

Result<void>
EffectComponent::SetStaticMeshPortMesh(StringView name,
                                       const SoftObjectRef<StaticMesh>& mesh) noexcept {
    if (!HasWorld()) {
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    if (mesh.IsNull()) {
        Log::Warning(
            LogEnginePlume,
            "StaticMesh in \"Set Static Mesh Port Mesh\" is NULL, OverrideName \"{Name}\", "
            "skipping.",
            name);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return EditStaticMeshPort(*this, name, [&](StaticMeshPort& port) noexcept {
        // 복사가 실패하면 칸은 그대로다(TryAssign 규칙) — 원천도 비우지 않는다.
        if (auto copied = port.defaultMesh.TryAssign(mesh); !copied) {
            return Result<bool>::Failure(copied.Error());
        }

        port.SetSourceComponent(ObjectHandle{});
        ClearSourceActor(port);
        return Result<bool>::Success(true);
    });
}

Result<void> EffectComponent::SetStaticMeshPortInstanceIndex(StringView name,
                                                             int32 index) noexcept {
    if (!HasWorld()) {
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    return EditStaticMeshPort(*this, name, [&](StaticMeshPort& port) noexcept {
        if (port.instanceIndex == index) {
            return Result<bool>::Success(false);
        }

        port.instanceIndex = index;
        return Result<bool>::Success(true);
    });
}

} // namespace rocks
