#include "AbilityObjectKeeper.h"
#include "AbilityRestoreBoard.h"
#include "AbilityScriptLog.h"
#include "AbilityScriptValues.h"
#include "AbilitySystemScript.h"
#include "AbilityWaitBoard.h"
#include "AbilityWaitRecord.h"

#include <Abilities/AbilitySystemComponent.generated.h>
#include <Abilities/AttributeSet.generated.h>
#include <Abilities/FindAbilitySystem.h>
#include <Abilities/Script/AbilityWorldSystem.h>
#include <Abilities/SendAbilityEvent.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <World/World.h>

namespace rocks {

AbilityWorldSystem::AbilityWorldSystem(Allocator& allocator) noexcept
    : ScriptWorldSystem(allocator), allocator_(&allocator) {
}

AbilityWorldSystem::~AbilityWorldSystem() noexcept = default;

Result<void> AbilityWorldSystem::OnBound() noexcept {
    auto keeper = UniquePtr<detail::AbilityObjectKeeper>::TryMake(*allocator_, *allocator_);
    if (!keeper) {
        return Result<void>::Failure(keeper.Error());
    }

    auto waits = SharedPtr<detail::AbilityWaitBoard>::TryMake(*allocator_, *allocator_);
    if (!waits) {
        return Result<void>::Failure(waits.Error());
    }

    auto restores = SharedPtr<detail::AbilityRestoreBoard>::TryMake(*allocator_, *allocator_);
    if (!restores) {
        return Result<void>::Failure(restores.Error());
    }

    keeper_ = Move(keeper.Value());
    waits_ = Move(waits.Value());
    restores_ = Move(restores.Value());
    return Result<void>::Success();
}

void AbilityWorldSystem::OnReleased() noexcept {
    if (restores_) {
        restores_->Close();
        restores_.Reset();
    }

    // 끝나지 않은 기다리기도 쥐고 있다.
    if (waits_) {
        waits_->Close();
        waits_.Reset();
    }

    keeper_.Reset();
}

void AbilityWorldSystem::OnFrame() const noexcept {
    World& world = *BoundWorld();
    // 멈춘 동안에는 스크립트의 단계도 나아가지 않는다. 디버그 단일 스텝은 멈추지 않은 프레임이다.
    if (!keeper_ || world.IsFramePaused()) {
        return;
    }

    keeper_->Step(world);
    // 듣는 C++와 복구가 부른 게임 코드가 무엇을 하든 도는 동안에는 쥐고 있는다.
    const SharedPtr<detail::AbilityWaitBoard> waits = waits_;
    const SharedPtr<detail::AbilityRestoreBoard> restores = restores_;
    // 복구가 취소한 능력의 기다리기도 이번에 알린다.
    restores->Step(world);
    waits->Send();
}

Result<void> AbilityWorldSystem::Keep(const SharedPtr<detail::AbilityObjectRecord>& record,
                                      ObjectHandle owner) const noexcept {
    return keeper_ ? keeper_->Keep(record, owner) : Result<void>::Failure(ErrorCode::NotReady);
}

void AbilityWorldSystem::Warn(StringView function, ErrorCode error) const noexcept {
    detail::WarnAbilityScript("AbilityWorldSystem", function, error);
}

WeakObjectRef<AbilitySystemComponent>
AbilityWorldSystem::Find(WeakObjectRef<Object> target) const noexcept {
    World* const world = BoundWorld();
    return WeakObjectRef<AbilitySystemComponent>(
        world != nullptr ? FindAbilitySystem(*world, target.Handle()) : ObjectHandle{});
}

int32 AbilityWorldSystem::SendEvent(WeakObjectRef<Object> target,
                                    const AbilityScriptEvent& eventData) const noexcept {
    constexpr StringView Function("SendEvent");
    World* const world = BoundWorld();
    if (world == nullptr) {
        Warn(Function, ErrorCode::NotReady);
        return 0;
    }

    const auto data = detail::AbilityScriptValues::ToEvent(*world, eventData);
    const auto started = data ? SendAbilityEvent(*world, target.Handle(), data.Value())
                              : Result<uint32>::Failure(data.Error());
    if (!started) {
        if (!data || started.Error() != ErrorCode::NotFound) {
            Warn(Function, started.Error());
        }

        return 0;
    }

    return static_cast<int32>(started.Value());
}

AttributeRef AbilityWorldSystem::MakeAttribute(ClassRef<AttributeSet> set,
                                               StringView name) const noexcept {
    constexpr StringView Function("MakeAttribute");
    World* const world = BoundWorld();
    NamePool* const names = world != nullptr ? world->Objects().Names() : nullptr;
    if (names == nullptr) {
        Warn(Function, world != nullptr ? ErrorCode::Unsupported : ErrorCode::NotReady);
        return {};
    }

    // 없는 이름을 pool에 남기지 않도록 먼저 찾고, 적는 이름은 필드의 것을 쓴다.
    const auto type = set.Resolve(world->Objects().Types());
    if (!type) {
        Warn(Function, type.Error());
        return {};
    }

    const TypeSchema& schema = type.Value().Schema();
    const AttributeKey key = AttributeKey::Find(schema, name);
    for (const FieldSchema& field : schema.fields) {
        if (!key.IsValid() || field.id != key.field) {
            continue;
        }

        const auto interned = names->TryIntern(AttributeKey::NameOf(field));
        if (!interned) {
            Warn(Function, interned.Error());
            return {};
        }

        AttributeRef made;
        made.set = set;
        made.attribute = interned.Value();
        return made;
    }

    Warn(Function, ErrorCode::NotFound);
    return {};
}

bool AbilityWorldSystem::IsSameAttribute(const AttributeRef& left,
                                         const AttributeRef& right) const noexcept {
    World* const world = BoundWorld();
    if (world == nullptr) {
        return false;
    }

    const auto first = detail::AbilitySystemScript::Key(*world, left);
    const auto second = detail::AbilitySystemScript::Key(*world, right);
    return first && second && first.Value() == second.Value();
}

String AbilityWorldSystem::AttributeName(const AttributeRef& attribute) const noexcept {
    String made(*allocator_);
    World* const world = BoundWorld();
    NamePool* const names = world != nullptr ? world->Objects().Names() : nullptr;
    if (names == nullptr || attribute.IsNull()) {
        return made;
    }

    const auto text = names->Acquire(attribute.attribute);
    const auto copied =
        text ? made.TryAssign(text.Value().View()) : Result<void>::Failure(text.Error());
    if (!copied) {
        Warn("AttributeName", copied.Error());
    }

    return made;
}

WeakObjectRef<AbilityTargets> AbilityWorldSystem::MakeTargets() const noexcept {
    World* const world = BoundWorld();
    auto made = world != nullptr
                    ? detail::AbilityScriptValues::Make(*world, AbilityTargetData(*world), {})
                    : Result<WeakObjectRef<AbilityTargets>>::Failure(ErrorCode::NotReady);
    if (!made) {
        Warn("MakeTargets", made.Error());
        return {};
    }

    return made.Value();
}

} // namespace rocks
