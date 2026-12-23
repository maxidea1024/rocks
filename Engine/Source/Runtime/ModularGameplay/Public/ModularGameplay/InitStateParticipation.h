#pragma once

#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <ModularGameplay/InitStateWatchHandle.h>
#include <Object/ObjectHandle.h>
#include <Tags/TagId.h>

namespace rocks {

class Actor;
class Component;
class IInitStateParticipant;
class World;

// IInitStateParticipant를 구현한 Actor나 Component가 멤버로 두는 진행 도우미다(Docs/Design/
// ModularGameplay 4.5절). 확장을 받는 게임 World가 아니면(미리보기 등) 모든 함수가 아무것도 하지
// 않고 성공하며 상태는 비어 있다.
//
// 사용 예:
//   Result<void> HeroCameraComponent::OnAwake() noexcept {
//       return participation_.Register(*this);
//   }
//   void HeroCameraComponent::OnStart() noexcept {
//       // 다른 기능이 나아갈 때마다 OnActorInitStateChanged를 받는다.
//       auto watching = participation_.Watch(*this, Name(), {}, false);
//       // 첫 상태에 들어간 뒤 갈 수 있는 데까지 나아간다.
//       auto spawned = participation_.TryChangeState(*this, InitStateSpawned.Id());
//       CheckDefaultInitialization();
//   }
//   void HeroCameraComponent::OnDestroy(EndPlayReason) noexcept {
//       participation_.Unregister(*this);
//   }
//
// 스레드: World의 게임 스레드 전용이다. owner는 이 멤버를 가진 객체 자신이다.
class ROCKS_MODULARGAMEPLAY_API InitStateParticipation {
public:
    InitStateParticipation() noexcept = default;
    InitStateParticipation(const InitStateParticipation&) = delete;
    InitStateParticipation& operator=(const InitStateParticipation&) = delete;

    // owner를 그 기능의 구현 객체로 등록한다. 상태는 바꾸지 않는다. 오류: 기능 이름이 비었으면
    // InvalidArgument, Actor가 이 World에 없으면 StaleHandle, 파괴 대기면 Destroyed, 할당 실패.
    // 등록한 뒤 OnAwake가 실패를 돌려주면 OnDestroy가 오지 않으므로 그 전에 Unregister를 부른다.
    // 잊으면 빈 상태의 기능이 남아 그 Actor의 HaveAllFeaturesReachedInitState가 늘 거짓이다.
    template <class Owner>
    Result<void> Register(Owner& owner) noexcept {
        return RegisterAs(Describe(owner, owner));
    }

    // 같은 Actor의 feature(비면 모든 기능)가 required(비면 모든 상태)에 이를 때마다 owner의
    // OnActorInitStateChanged를 부른다. 감시는 하나다 — 다시 부르면 앞의 것을 바꾼다. 실패해도
    // 앞의 감시는 풀려 있다. 오류: ActorExtensionSubsystem::WatchActorInitState와 같다.
    template <class Owner>
    Result<void> Watch(Owner& owner, Name feature, tags::TagId required,
                       bool callIfReached) noexcept {
        return WatchAs(Describe(owner, owner), feature, required, callIfReached);
    }

    // owner의 기능을 desired로 옮긴다: CanChangeInitState → OnInitStateChanging → 상태 기록과
    // 알림 순서다. 옮겼으면 참이고, 이미 그 상태거나 아직 갈 수 없거나 owner나 Actor가 사라지기로
    // 했으면 거짓이다. 오류: ActorExtensionSubsystem::ChangeFeatureInitState와 같다. 할당 실패가
    // 아니면 CanChangeInitState를 부르기 전에 돌려준다.
    template <class Owner>
    Result<bool> TryChangeState(Owner& owner, tags::TagId desired) noexcept {
        return TryChangeStateAs(Describe(owner, owner), desired);
    }

    // states에서 지금 상태를 찾아, 갈 수 없는 상태를 만날 때까지 하나씩 옮긴다. 마지막 상태를
    // 돌려준다. 지금 상태가 states에 없으면 옮기지 않는다 — 첫 상태에는 TryChangeState로 들어간다.
    // 오류: TryChangeState와 같다.
    template <class Owner>
    Result<tags::TagId> ContinueChain(Owner& owner, Span<const tags::TagId> states) noexcept {
        return ContinueChainAs(Describe(owner, owner), states);
    }

    // 같은 Actor의 다른 참여자마다 CheckDefaultInitialization을 부른다. 자기가 나아간 뒤, 자기를
    // 기다리던 기능을 밀어 준다. 참여자가 서로를 부르면 안쪽 부름은 바로 돌아가고, 그 사이 나아간
    // 기능이 있으면 바깥 부름이 모두를 다시 돈다.
    template <class Owner>
    Result<void> CheckOthers(Owner& owner) noexcept {
        return CheckOthersAs(Describe(owner, owner));
    }

    // 감시와 등록을 푼다. owner가 Actor면 그 Actor의 기능과 감시를 모두 지운다.
    template <class Owner>
    void Unregister(Owner& owner) noexcept {
        UnregisterAs(Describe(owner, owner));
    }

private:
    struct Participant {
        World& world;
        IInitStateParticipant& participant;
        ObjectHandle actor;
        ObjectHandle self;
    };

    static Participant Describe(Actor& owner, IInitStateParticipant& participant) noexcept;
    static Participant Describe(Component& owner, IInitStateParticipant& participant) noexcept;

    Result<void> RegisterAs(const Participant& who) noexcept;
    Result<void> WatchAs(const Participant& who, Name feature, tags::TagId required,
                         bool callIfReached) noexcept;
    Result<bool> TryChangeStateAs(const Participant& who, tags::TagId desired) noexcept;
    Result<tags::TagId> ContinueChainAs(const Participant& who,
                                        Span<const tags::TagId> states) noexcept;
    Result<void> CheckOthersAs(const Participant& who) noexcept;
    void UnregisterAs(const Participant& who) noexcept;

    InitStateWatchHandle watch_;
    // Unregister마다 커진다. 옮기는 도중 스스로 빠졌는지를 안다.
    uint32 departures_ = 0;
    // Watch와 Unregister마다 커진다. 감시를 거는 도중 더 나중의 감시가 생겼는지를 안다.
    uint32 watchChanges_ = 0;
};

} // namespace rocks
