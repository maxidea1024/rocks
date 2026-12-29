#include <EnginePlume/EffectComponent.h>

#include <Core/Containers/Span.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Text/Name.h>
#include <Core/Text/StringView.h>
#include <EnginePlume/SkeletalMeshPort.generated.h>
#include <EnginePlume/SkeletalMeshPort.h>
#include <World/World.h>
#include <WorldIntegration/Components/SkinnedMeshComponent.generated.h>
#include <WorldIntegration/Components/SkinnedMeshComponent.h>

#include "EffectComponentPortEdit.h"
#include "EnginePlumeLog.h"

// 효과 컴포넌트의 SkeletalMesh User 포트 setter다(Docs/Design/Plume/09-DataPorts/
// 09.21.9-Pu8g4EditorTestsDecisions.ko.md 9.21.10절 — UE
// OverrideSystemUserVariableSkeletalMeshComponent·SetSkeletalMeshDataInterfaceSamplingRegions·
// …FilteredBones·…FilteredSockets).
namespace rocks {

namespace {

// 이름 목록 칸 list를 values로 바꾼다(같으면 바꾸지 않음 — 다시 만들지 않는다). 오류: 할당 실패
// (칸은 그대로).
Result<bool> ReplaceNames(Array<Name>& list, Span<const Name> values) noexcept {
    if (list.Size() == values.Size()) {
        bool same = true;
        for (usize index = 0; index < values.Size(); ++index) {
            same = same && list[index] == values[index];
        }

        if (same) {
            return Result<bool>::Success(false);
        }
    }

    Array<Name> copy(list.GetAllocator());
    if (auto appended = copy.TryAppend(values); !appended) {
        return Result<bool>::Failure(appended.Error());
    }

    list = Move(copy);
    return Result<bool>::Success(true);
}

Result<void> SetNames(EffectComponent& effect, StringView name, Span<const Name> values,
                      Array<Name> SkeletalMeshPort::* field) noexcept {
    if (!effect.HasWorld()) {
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    return effect_port_edit::EditUserPort<SkeletalMeshPort>(
        effect, name,
        [&](SkeletalMeshPort& port) noexcept { return ReplaceNames(port.*field, values); });
}

} // namespace

Result<void> EffectComponent::SetSkeletalMeshPortComponent(StringView name,
                                                           ObjectHandle component) noexcept {
    if (!HasWorld()) {
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    if (component.IsNull()) {
        Log::Warning(LogEnginePlume,
                     "SkeletalMeshComponent in \"Set Skeletal Mesh Port Component\" is NULL, "
                     "OverrideName \"{Name}\", skipping.",
                     name);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (!GetWorld().With<SkinnedMeshComponent>(component, [](SkinnedMeshComponent&) noexcept {})) {
        Log::Warning(LogEnginePlume,
                     "Component in \"Set Skeletal Mesh Port Component\" is not a skinned mesh "
                     "component, OverrideName \"{Name}\", skipping.",
                     name);
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    return effect_port_edit::EditUserPort<SkeletalMeshPort>(
        *this, name, [&](SkeletalMeshPort& port) noexcept {
            port.SetSourceComponent(component);
            effect_port_edit::ClearSourceActor(port.sourceActor);
            return Result<bool>::Success(true);
        });
}

Result<void>
EffectComponent::SetSkeletalMeshPortSamplingRegions(StringView name,
                                                    Span<const Name> regions) noexcept {
    return SetNames(*this, name, regions, &SkeletalMeshPort::samplingRegions);
}

Result<void> EffectComponent::SetSkeletalMeshPortFilteredBones(StringView name,
                                                               Span<const Name> bones) noexcept {
    return SetNames(*this, name, bones, &SkeletalMeshPort::filteredBones);
}

Result<void>
EffectComponent::SetSkeletalMeshPortFilteredSockets(StringView name,
                                                    Span<const Name> sockets) noexcept {
    return SetNames(*this, name, sockets, &SkeletalMeshPort::filteredSockets);
}

} // namespace rocks
