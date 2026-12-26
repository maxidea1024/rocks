#pragma once

#include <Abilities/IAbilityCueSink.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/TypeKey.h>
#include <Object/ObjectHandle.h>
#include <World/Subsystem.h>
#include <World/World.h>

namespace rocks {

class AssetManager;

namespace tags {
class TagDictionary;
} // namespace tags

namespace detail {
class AbilityCueLibrary;
class AbilityCuePlayer;
} // namespace detail

// 능력 체계가 보낸 신호를 받아 AbilityCue 에셋대로 보이고 들려준다(UE UGameplayCueManager —
// Docs/Design/Abilities 8.5–8.6절). World마다 하나다. 시작할 때 모든 AbilityCue 에셋을 읽고, 받은
// 신호를 모아 LateUpdate에 낸다. AbilityCues 모듈이 엔진의 World Subsystem 목록에 스스로 올리므로
// 게임이 할 일은 없다. 엔진 없이 만든 World에는 목록에 넣고 BindManager를 부른다. 에디터에서 연출
// 에셋이나 그것이 쓰는 이펙트와 소리를 다시 저장하면 다음 신호부터 새것을 낸다(3.7절).
//
// 사용 예(엔진 밖의 World):
//   const WorldSubsystemType types[] = {AbilityWorldSubsystem::Type(),
//   AbilityCueSubsystem::Type()}; desc.subsystems = types;
//   ...
//   (void)world.GetSubsystem<AbilityCueSubsystem>()->BindManager(assets);
//
// 스레드: World의 게임 스레드 전용이다.
class ROCKS_ABILITYCUES_API AbilityCueSubsystem final : public WorldSubsystem,
                                                        private IAbilityCueSink {
public:
    // 이름 "AbilityCueSubsystem"이다. AbilityWorldSubsystem이 있는 World에만 만든다.
    static WorldSubsystemType Type() noexcept;

    explicit AbilityCueSubsystem(Allocator& allocator) noexcept;
    ~AbilityCueSubsystem() override;

    Result<void> Initialize(World& world) noexcept override;
    void OnWorldEndPlay(World& world) noexcept override;
    void Deinitialize(World& world) noexcept override;

    bool IsTickable() const noexcept override {
        return true;
    }

    // 멈춘 동안에는 내지 않는다. 받은 신호는 다시 움직일 때 낸다. 다시 저장한 에셋은 멈춘 동안에도
    // 읽는다.
    bool TickWhenPaused() const noexcept override {
        return true;
    }

    void OnTick(World& world, const TickContext& context) noexcept override;

    // 에셋을 읽을 곳을 정하고 연출 에셋을 읽기 시작한다. 엔진의 World에서는 부르지 않아도 엔진의
    // 것을 쓴다. manager는 World보다 오래 산다. 오류: 태그 사전이 없는 World면 Unsupported, World가
    // 끝나는 중이면 ShuttingDown, 이미 다른 것이면 AlreadyExists, AssetManager::ListPrimaryAssets의
    // 오류, 할당 실패.
    Result<void> BindManager(AssetManager& manager) noexcept;

    // 연출 에셋이나 그것이 쓰는 이펙트와 소리를 읽는 중인지다. 그동안 온 신호는 기다렸다가 낸다.
    // 불러오는 화면을 이것이 거짓이 될 때 걷으면 첫 연출이 늦지 않는다. 처음 쓰는 연출을 그때 읽는
    // 동안에도 참이다. 읽을 곳을 BindManager로 정하는 World에서는 정한 뒤에만 뜻이 있다.
    bool IsLoadingCues() const noexcept;

    // tags의 신호로 낼 이펙트와 소리를 읽기 시작하고 World가 끝날 때까지 쥔다(8.5절). 능력과 효과가
    // 보내는 신호는 World가 그것을 읽을 때 저절로 부른다. 능력 밖의 코드가 보내는 신호와, 코드가
    // Build*TemplateSet으로 만든 사본의 CueTags에 부른다. tags는 World의 태그 사전을 쓴다. 다른
    // 사전이면 Error를 남기고 읽지 않는다. 다시 불러도 된다.
    //
    // 사용 예:
    //   tags::TagIdSet cues(*world.Tags(), allocator);
    //   ... cues.TryAdd(world.Tags()->Find("AbilityCue.Door.Open")) ...
    //   world.GetSubsystem<AbilityCueSubsystem>()->PreloadCues(cues);
    void PreloadCues(const tags::TagIdSet& tags) noexcept override;

private:
    friend class AbilityCueActor;

    void HandleCue(World& world, const AbilityCueNotice& notice) noexcept override;

    // AbilityCueActor::FinishCue다.
    void FinishActor(ObjectHandle actor) noexcept;

    void Close(World& world) noexcept;

    Allocator* allocator_;
    const tags::TagDictionary* dictionary_ = nullptr;
    UniquePtr<detail::AbilityCueLibrary> library_;
    UniquePtr<detail::AbilityCuePlayer> player_;
    bool closed_ = false;
};

} // namespace rocks

ROCKS_DECLARE_NATIVE_TYPE_KEY(rocks::AbilityCueSubsystem, ROCKS_ABILITYCUES_API)
