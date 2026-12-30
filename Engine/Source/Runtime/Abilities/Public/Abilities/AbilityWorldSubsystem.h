#pragma once

#include <Abilities/AbilityEffect.h>
#include <Abilities/AbilityTemplateLease.h>
#include <Abilities/AttributeDefaultsHandle.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/TypeKey.h>
#include <Object/AssetId.h>
#include <Object/SoftObjectRef.h>
#include <World/Subsystem.h>
#include <World/World.h>

namespace rocks {

class AbilityDefinition;
class AbilityInputMap;
class AbilityKit;
class AbilityTemplateSet;
class AssetManager;
class IAbilityCueSink;
class TagEffectTable;
struct AttributeSetEntry;

namespace detail {
class AbilityTemplateStore;
struct AbilityWorldState;
} // namespace detail

// World 하나의 능력 체계다. 효과의 주기와 끝을 시각 순서로 처리하고(Docs/Design/Abilities 4.4절),
// 누르고 있는 입력을 듣는 능력을 다시 시작해 보고(6.7절), 효과 에셋을 읽어 사본을 나눠 준다(3.4절).
// 자리는 LateUpdate의 TickableSubsystems다. Abilities 모듈이 엔진의 World Subsystem 목록에 스스로
// 올리므로 게임이 할 일은 없다. 엔진 없이 만든 World에는 목록에 넣는다. 없으면 효과를 적용하지
// 못한다(NotReady).
//
// 사용 예(엔진 밖의 World):
//   const WorldSubsystemType types[] = {AbilityWorldSubsystem::Type()};
//   desc.subsystems = types;
//
// 스레드: World의 게임 스레드 전용이다.
class ROCKS_ABILITIES_API AbilityWorldSubsystem final : public WorldSubsystem {
public:
    // 이름 "AbilityWorldSubsystem"이다. 편집 World에는 만들지 않는다.
    static WorldSubsystemType Type() noexcept;

    explicit AbilityWorldSubsystem(Allocator& allocator) noexcept;
    ~AbilityWorldSubsystem() override;

    Result<void> Initialize(World& world) noexcept override;
    void PreDeinitialize(World& world) noexcept override;
    void Deinitialize(World& world) noexcept override;

    bool IsTickable() const noexcept override {
        return true;
    }

    // 멈춘 동안에는 끊긴 입력만 뗀다(6.7절).
    bool TickWhenPaused() const noexcept override {
        return true;
    }

    void OnTick(World& world, const TickContext& context) noexcept override;

    // --- 효과 사본 ---

    // 효과 에셋을 읽어 사본을 만들기 시작한다. 같은 에셋을 쓰는 쪽은 사본을 나눠 쓴다. 보통은
    // AbilitySystemComponent::Preload로 부른다. 오류: 비었거나 패키지 안의 하위 객체를 가리키면
    // InvalidArgument, 에셋을 읽을 곳이나 태그 사전이 없는 World면 Unsupported, World가 끝나는
    // 중이면 ShuttingDown, 목록에 없는 에셋이면 NotFound, 다른 타입으로 읽고 있는 에셋이면
    // TypeMismatch, 할당 실패.
    //
    // 사용 예:
    //   auto lease = world.GetSubsystem<AbilityWorldSubsystem>()->Preload(burn);
    Result<AbilityTemplateLease> Preload(const SoftObjectRef<AbilityEffect>& effect) noexcept;

    // 태그 효과 테이블과 그것이 가리키는 효과의 사본을 만들기 시작한다(5.7절). 나머지는 위와 같다.
    // 컴포넌트가 고른 테이블은 컴포넌트가 스스로 읽는다.
    Result<AbilityTemplateLease> Preload(const SoftObjectRef<TagEffectTable>& table) noexcept;

    // 능력 정의의 사본을 만들기 시작한다(6.1절). 나머지는 위와 같다. 능력을 주기 전에 미리 읽어
    // 두면 받자마자 시작할 수 있다. lease를 쥔 동안 AbilitySystemComponent::GiveAbility가 그 사본을
    // 쓴다.
    Result<AbilityTemplateLease>
    Preload(const SoftObjectRef<AbilityDefinition>& definition) noexcept;

    // 능력 입력 표의 사본을 만들기 시작한다(6.7절). 나머지는 위와 같다. 미리 읽어 두면
    // AbilitySystemComponent::BindInput이 기다리지 않고 바로 잇는다.
    Result<AbilityTemplateLease> Preload(const SoftObjectRef<AbilityInputMap>& map) noexcept;

    // AbilityKit과 그것이 주는 효과와 능력의 사본을 만들기 시작한다(11.2.1절). 나머지는 위와 같다.
    // 미리 읽어 두면 AbilitySystemComponent::GiveKit이 그 자리에서 모두 준다.
    Result<AbilityTemplateLease> Preload(const SoftObjectRef<AbilityKit>& kit) noexcept;

    // 효과 에셋 effect의 살아 있는 사본이다. lease, 적용 값, 붙은 효과 가운데 하나라도 쥐고 있어야
    // 있다. 없으면 null이다.
    SharedPtr<const AbilityTemplateSet> FindTemplates(AssetId effect) const noexcept;

    // 에셋을 읽을 곳을 정한다. 엔진의 World에서는 부르지 않아도 엔진의 것을 쓴다. 시작할 때 거는
    // 효과가 있는 컴포넌트를 등록하기 전에 부른다. 늦으면 그 컴포넌트는 효과 없이 시작한다.
    // manager는 World보다 오래 살아야 한다. 오류: 이미 다른 것이면 AlreadyExists.
    Result<void> BindManager(AssetManager& manager) noexcept;

    // 에셋을 읽는 곳이다. 없으면 null이다. 그런 World에서는 Preload가 Unsupported다.
    AssetManager* Manager() const noexcept;

    // --- 수치의 처음 값 ---

    // handle이 사는 동안 이 World에서 새로 붙는 묶음이 entries의 값에서 시작한다(UE
    // UAbilitySystemGlobals::AddAttributeDefaultTables — Docs/Design/Abilities 11.2.2절). 항목의
    // 클래스에서 파생한 묶음도 받는다. 클래스에 적힌 값, 기반 클래스의 항목, 파생 클래스의 항목,
    // 컴포넌트나 AbilityKit에 적힌 initial의 순서로 뒤의 것이 이긴다. 같은 클래스면 나중에 등록한
    // 것이 이긴다. 이미 붙은 묶음은 바뀌지 않는다. 오류: 잘못된 항목이면
    // InvalidArgument(CheckAttributeDefaults — 까닭은 Error에 있다), 할당 실패.
    //
    // 사용 예:
    //   AttributeSetEntry entry(allocator);
    //   entry.set = ClassRef<AttributeSet>::Of<EnemyVitals>();
    //   entry.initial.TryPushBack({.attribute = maxHealth, .value = 200.0f});
    //   auto hard = subsystem->AddAttributeDefaults({&entry, 1});
    Result<AttributeDefaultsHandle>
    AddAttributeDefaults(Span<const AttributeSetEntry> entries) noexcept;

    // --- 연출 신호 ---

    // 연출 신호를 받을 곳을 정한다(Docs/Design/Abilities 8.3절). 이미 켜진 신호는 다시 보내지
    // 않으므로 컴포넌트가 효과를 받기 전에, 보통 World를 준비할 때 정한다. sink는 ClearCueSink를
    // 부를 때까지 산다. 이미 읽은 능력과 효과가 보낼 신호는 이때 IAbilityCueSink::PreloadCues로
    // 알린다. 오류: 이미 다른 것이 받으면 AlreadyExists.
    Result<void> SetCueSink(IAbilityCueSink& sink) noexcept;

    // sink가 더는 받지 않는다. 받던 것이 아니면 아무 일도 하지 않는다.
    void ClearCueSink(const IAbilityCueSink& sink) noexcept;

    // 이 모듈의 안쪽이다. 컴포넌트가 함께 쥔다.
    const SharedPtr<detail::AbilityWorldState>& State() const noexcept {
        return state_;
    }

private:
    // 다시 저장한 에셋의 새 사본이 있으면 컴포넌트마다 그것으로 바꾸게 한다(3.7절). 게임 코드를
    // 부른다.
    void FollowTemplates(World& world) noexcept;

    Allocator* allocator_;
    SharedPtr<detail::AbilityWorldState> state_;
    UniquePtr<detail::AbilityTemplateStore> templates_;
    // 컴포넌트가 이미 따라간 AbilityTemplateStore::Replacements다.
    uint64 followedReplacements_ = 0;
};

} // namespace rocks

ROCKS_DECLARE_NATIVE_TYPE_KEY(rocks::AbilityWorldSubsystem, ROCKS_ABILITIES_API)
