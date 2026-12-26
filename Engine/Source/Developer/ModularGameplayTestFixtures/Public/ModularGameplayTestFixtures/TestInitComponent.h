#pragma once

#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>
#include <ModularGameplay/IInitStateParticipant.h>
#include <ModularGameplay/InitStateParticipation.h>
#include <ModularGameplayTestFixtures/InitWait.h>
#include <World/Component.h>

namespace rocks::modular_gameplay_fixture {

// TestInitComponent가 상태를 옮기는 도중(OnInitStateChanging)에 할 일이다.
enum class InitChangingAct : uint8 {
    None,
    // 참여를 그만둔다.
    Unregister,
    // 자기를 파괴한다.
    DestroySelf,
    // 자기 Actor를 파괴한다.
    DestroyOwner
};

// TestInitComponent가 처음 듣는 변화 안에서 한 번 할 일이다.
enum class InitHeardAct : uint8 {
    None,
    Unregister,
    // watchNext를 감시한다.
    Watch
};

// 초기화 상태 줄을 따라 나아가는 컴포넌트다(Docs/Design/ModularGameplay 4.5절). 시험이 깨어나기
// 전에 이름·줄·기다릴 것을 정한다. 가리키는 배열은 시험이 객체보다 오래 둔다.
ROCKS_CLASS()
class ROCKS_MODULARGAMEPLAYTESTFIXTURES_API TestInitComponent final : public Component,
                                                                      public IInitStateParticipant {
    ROCKS_GENERATED_BODY()

public:
    explicit TestInitComponent(Allocator& allocator) noexcept : Component(allocator) {
    }

    Result<void> OnAwake() noexcept override;
    void OnStart() noexcept override;
    void OnDestroy(EndPlayReason reason) noexcept override;

    Name InitFeatureName() const noexcept override {
        return feature;
    }

    bool CanChangeInitState(const ActorExtensionSubsystem& extensions, tags::TagId current,
                            tags::TagId desired) const noexcept override;
    void OnInitStateChanging(ActorExtensionSubsystem& extensions, tags::TagId current,
                             tags::TagId desired) noexcept override;
    void OnActorInitStateChanged(const InitStateChange& change) noexcept override;
    void CheckDefaultInitialization() noexcept override;

    ROCKS_NATIVE() Name feature;
    // 첫 상태로 들어가 이 순서로 나아간다. 비면 등록만 한다.
    ROCKS_NATIVE() Span<const tags::TagId> chain;
    ROCKS_NATIVE() Span<const InitWait> waits;
    // 참이면 시작할 때 다른 기능을 감시한다. 거짓이면 남이 밀어 주어야 나아간다.
    ROCKS_NATIVE() bool watches = true;
    // 참이면 나아간 뒤 같은 Actor의 다른 참여자를 민다.
    ROCKS_NATIVE() bool pushesOthers = false;
    // 참이면 OnDestroy에서 참여를 풀지 않는다.
    ROCKS_NATIVE() bool forgetsToUnregister = false;
    ROCKS_NATIVE() InitChangingAct act = InitChangingAct::None;
    // act를 하는 상태다.
    ROCKS_NATIVE() tags::TagId actAt;
    ROCKS_NATIVE() InitHeardAct heardAct = InitHeardAct::None;
    ROCKS_NATIVE() Name watchNext;

    // 넘어간 횟수, 들은 변화, 밀린 횟수다.
    ROCKS_NATIVE() uint32 changes = 0;
    ROCKS_NATIVE() uint32 heard = 0;
    ROCKS_NATIVE() uint32 checks = 0;

    ROCKS_NATIVE() InitStateParticipation participation;
};

} // namespace rocks::modular_gameplay_fixture
