#pragma once

#include <Core/Text/Name.h>
#include <Meta/Annotations.h>
#include <ModularGameplay/InitStateTypes.h>
#include <Tags/TagId.h>

namespace rocks {

class ActorExtensionSubsystem;

// 한 Actor의 초기화에 참여하는 Actor나 Component다(UE IGameFrameworkInitStateInterface —
// Docs/Design/ModularGameplay 4.5절). 기능 하나를 대표하고, 남의 기능이 어디까지 왔는지 보고 다음
// 상태로 나아간다. 구현 클래스는 InitStateParticipation 멤버를 두어 등록과 진행을 맡긴다.
//
// 사용 예(카메라는 Pawn 데이터가 준비된 뒤에 초기화한다):
//   bool CanChangeInitState(const ActorExtensionSubsystem& extensions, tags::TagId,
//                           tags::TagId desired) const noexcept override {
//       return desired != InitStateDataInitialized.Id() ||
//              extensions.HasFeatureReachedInitState(GetOwner(), Name("PawnData"), desired);
//   }
//   void CheckDefaultInitialization() noexcept override {
//       const tags::TagId chain[] = {InitStateSpawned.Id(), InitStateDataAvailable.Id(),
//                                    InitStateDataInitialized.Id(), InitStateGameplayReady.Id()};
//       (void)participation_.ContinueChain(*this, chain);
//   }
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_INTERFACE(NativeOnly)
class ROCKS_MODULARGAMEPLAY_API IInitStateParticipant {
    ROCKS_GENERATED_BODY()

public:
    // 이 객체가 대표하는 기능 이름이다. 비어 있으면 등록이 거절된다.
    virtual Name InitFeatureName() const noexcept = 0;

    // current에서 desired로 넘어가도 되는지다. 처음이면 current가 비어 있다. 남의 상태는
    // extensions에 묻는다.
    virtual bool CanChangeInitState(const ActorExtensionSubsystem& extensions, tags::TagId current,
                                    tags::TagId desired) const noexcept {
        (void)extensions;
        (void)current;
        (void)desired;
        return true;
    }

    // 넘어가면서 할 일이다. 이 함수가 돌아온 뒤 상태가 바뀌고 감시자에게 알린다.
    virtual void OnInitStateChanging(ActorExtensionSubsystem& extensions, tags::TagId current,
                                     tags::TagId desired) noexcept {
        (void)extensions;
        (void)current;
        (void)desired;
    }

    // InitStateParticipation::Watch로 감시한 기능의 상태가 바뀌었다. 보통 여기서
    // CheckDefaultInitialization을 부른다.
    virtual void OnActorInitStateChanged(const InitStateChange& change) noexcept {
        (void)change;
    }

    // 갈 수 있는 데까지 나아간다. 보통 InitStateParticipation::ContinueChain을 부른다.
    virtual void CheckDefaultInitialization() noexcept {
    }

protected:
    ~IInitStateParticipant() = default;
};

} // namespace rocks
