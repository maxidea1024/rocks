// AbilitySystemComponent의 AbilityKit 함수다(Docs/Design/Abilities 11.2.1절).
#include "AbilitySystemState.h"

#include <Abilities/AbilityKit.generated.h>
#include <Abilities/AbilityKitTemplate.h>
#include <Abilities/AbilitySystemComponent.h>
#include <Abilities/AbilityWorldSubsystem.h>
#include <Core/Move.h>
#include <World/World.h>

namespace rocks {

Result<AbilityKitHandle>
AbilitySystemComponent::GiveKit(const SoftObjectRef<AbilityKit>& kit,
                                const AbilityKitOptions& options) noexcept {
    using Given = Result<AbilityKitHandle>;
    if (auto checked = CheckGive(); !checked) {
        return Given::Failure(checked.Error());
    }

    auto* const subsystem = GetWorld().GetSubsystem<AbilityWorldSubsystem>();
    if (subsystem == nullptr) {
        return Given::Failure(ErrorCode::NotReady);
    }

    auto lease = subsystem->Preload(kit);
    if (!lease) {
        return Given::Failure(lease.Error());
    }

    // 주는 동안 부른 게임 코드가 이 컴포넌트를 World에서 뺄 수 있다.
    const ObjectHandle component = Handle();
    const auto serial = state_->Kits().Give(kit.asset, Move(lease.Value()), {}, options);
    return serial ? Given::Success(AbilityKitHandle{component, serial.Value()})
                  : Given::Failure(serial.Error());
}

Result<AbilityKitHandle>
AbilitySystemComponent::GiveKit(const SharedPtr<const AbilityTemplateSet>& kit,
                                const AbilityKitOptions& options) noexcept {
    using Given = Result<AbilityKitHandle>;
    if (auto checked = CheckGive(); !checked) {
        return Given::Failure(checked.Error());
    }

    if (!kit || kit->Kit() == nullptr) {
        return Given::Failure(ErrorCode::InvalidArgument);
    }

    if (auto checked = CheckDictionary(kit->CueTags()); !checked) {
        return Given::Failure(checked.Error());
    }

    const ObjectHandle component = Handle();
    const auto serial = state_->Kits().Give(kit->Kit()->asset, {}, kit, options);
    return serial ? Given::Success(AbilityKitHandle{component, serial.Value()})
                  : Given::Failure(serial.Error());
}

Result<void> AbilitySystemComponent::RemoveKit(const AbilityKitHandle& kit,
                                               AbilityRemoval how) noexcept {
    if (!state_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    return kit.Component() == Handle() ? state_->Kits().Remove(kit.serial, how)
                                       : Result<void>::Failure(ErrorCode::NotFound);
}

const detail::GivenKit*
AbilitySystemComponent::FindGivenKit(const AbilityKitHandle& kit) const noexcept {
    return state_ && kit.Component() == Handle() ? state_->Kits().Find(kit.serial) : nullptr;
}

bool AbilitySystemComponent::HasKit(const AbilityKitHandle& kit) const noexcept {
    return FindGivenKit(kit) != nullptr;
}

bool AbilitySystemComponent::IsKitReady(const AbilityKitHandle& kit) const noexcept {
    const detail::GivenKit* const given = FindGivenKit(kit);
    return given != nullptr && given->state == detail::GivenKit::State::Given;
}

AssetId AbilitySystemComponent::KitAsset(const AbilityKitHandle& kit) const noexcept {
    const detail::GivenKit* const given = FindGivenKit(kit);
    return given != nullptr ? given->asset : AssetId{};
}

ObjectHandle AbilitySystemComponent::KitSourceObject(const AbilityKitHandle& kit) const noexcept {
    const detail::GivenKit* const given = FindGivenKit(kit);
    return given != nullptr ? given->sourceObject : ObjectHandle{};
}

Result<void> AbilitySystemComponent::GivenKits(Array<AbilityKitHandle>& out) const noexcept {
    if (!state_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    const Span<const SharedPtr<detail::GivenKit>> kits = state_->Kits().Kits();
    if (auto reserved = out.TryEnsureCapacity(out.Size() + kits.Size()); !reserved) {
        return reserved;
    }

    for (const SharedPtr<detail::GivenKit>& kit : kits) {
        (void)out.TryPushBack(AbilityKitHandle{Handle(), kit->serial});
    }

    return Result<void>::Success();
}

AbilityKitHandle
AbilitySystemComponent::FindKit(const SoftObjectRef<AbilityKit>& kit) const noexcept {
    uint64 unsaved = 0;
    if (state_ && !kit.asset.IsNull() && kit.objectPath.IsEmpty()) {
        for (const SharedPtr<detail::GivenKit>& given : state_->Kits().Kits()) {
            if (!(given->asset == kit.asset)) {
                continue;
            }

            if (given->savable) {
                return AbilityKitHandle{Handle(), given->serial};
            }

            unsaved = unsaved == 0 ? given->serial : unsaved;
        }
    }

    return unsaved != 0 ? AbilityKitHandle{Handle(), unsaved} : AbilityKitHandle{};
}

} // namespace rocks
