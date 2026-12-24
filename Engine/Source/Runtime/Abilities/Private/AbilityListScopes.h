#pragma once

#include "AbilityList.h"
#include "AbilitySystemState.h"

#include <Abilities/Ability.generated.h>
#include <Abilities/Ability.h>
#include <Abilities/AbilitySystemComponent.h>
#include <Core/Move.h>
#include <World/World.h>

// AbilityList를 구현하는 파일들이 함께 쓰는 것이다.
namespace rocks::detail {

class [[nodiscard]] AbilityList::Lock {
public:
    explicit Lock(AbilityList& list) noexcept : list_(list), hold_(list.owner_.SharedFromThis()) {
        ++list_.locks_;
    }

    ~Lock() {
        // 미룬 일을 하는 동안에도 잠겨 있다.
        if (list_.locks_ == 1) {
            list_.RunChanges();
        }

        --list_.locks_;
    }

    Lock(const Lock&) = delete;
    Lock& operator=(const Lock&) = delete;

private:
    AbilityList& list_;
    // 능력이 컴포넌트를 World에서 빼도 부르던 함수는 끝까지 돈다.
    SharedPtr<AbilitySystemState> hold_;
};

class [[nodiscard]] AbilityList::Using {
public:
    explicit Using(const SharedPtr<AbilityInstance>& instance) noexcept : instance_(instance) {
        ++instance_->calls;
    }

    ~Using() {
        --instance_->calls;
    }

    Using(const Using&) = delete;
    Using& operator=(const Using&) = delete;

private:
    SharedPtr<AbilityInstance> instance_;
};

class [[nodiscard]] AbilityList::Nesting {
public:
    explicit Nesting(AbilityWorldState& world) noexcept : world_(world) {
        ++world_.depth;
    }

    ~Nesting() {
        --world_.depth;
    }

    Nesting(const Nesting&) = delete;
    Nesting& operator=(const Nesting&) = delete;

    bool IsTooDeep() const noexcept {
        return world_.depth > AbilityWorldState::MaxDepth;
    }

    // 이 안에서 효과를 적용할 수 있는지다.
    bool CanApply() const noexcept {
        return world_.depth < AbilityWorldState::MaxDepth;
    }

private:
    // 부르는 쪽이 목록을 잠가 쥐고 있다.
    AbilityWorldState& world_;
};

// 객체의 함수를 부른다. 객체가 사라졌으면 부르지 않고 거짓이다.
template <class Function>
bool AbilityList::Call(AbilityInstance& instance, Function&& function) noexcept {
    // 놓은 객체면 컴포넌트가 이미 World를 떠났을 수 있다.
    return instance.grant != nullptr &&
           owner_.Component()
               .GetWorld()
               .With<Ability>(instance.object, Forward<Function>(function))
               .IsOk();
}

} // namespace rocks::detail
