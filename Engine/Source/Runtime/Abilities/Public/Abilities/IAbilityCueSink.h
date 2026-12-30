#pragma once

namespace rocks {

namespace tags {
class TagIdSet;
} // namespace tags

class World;
struct AbilityCueNotice;

// 능력 체계가 보내는 연출 신호를 받는 곳이다(Docs/Design/Abilities 8.3절). World마다 하나다.
// 능력 체계는 신호가 무엇으로 보이는지 모른다.
//
// 사용 예:
//   (void)world.GetSubsystem<AbilityWorldSubsystem>()->SetCueSink(player);
//   ...
//   world.GetSubsystem<AbilityWorldSubsystem>()->ClearCueSink(player);
class IAbilityCueSink {
public:
    // 신호 하나를 받는다. 계약: 효과를 적용하고 지우는 가운데에 부르므로 게임 상태를 바꾸지 않는다.
    // 수치는 아직 다시 세지 않았을 수 있다. 받은 것을 모아 두고 LateUpdate에서 재생한다.
    virtual void HandleCue(World& world, const AbilityCueNotice& notice) noexcept = 0;

    // 곧 올 수 있는 신호의 태그다. 보여 줄 것을 미리 읽어 둔다(8.5절). 능력이나 효과를 읽을 때마다
    // 부르고, SetCueSink로 정할 때는 이미 읽은 것의 몫을 부른다. 같은 태그가 다시 올 수 있다.
    // 계약: 게임 상태를 바꾸지 않고 AbilityWorldSubsystem을 다시 부르지 않는다. tags는 World의 태그
    // 사전을 쓰고 부르는 동안만 유효하다.
    virtual void PreloadCues(const tags::TagIdSet& tags) noexcept = 0;

protected:
    ~IAbilityCueSink() = default;
};

} // namespace rocks
