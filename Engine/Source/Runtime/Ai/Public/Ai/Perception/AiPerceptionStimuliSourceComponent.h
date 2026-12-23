#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Meta/Annotations.h>
#include <World/Component.h>

namespace rocks {

// owner Actor를 perception 감각의 자극 원천으로 등록하는 컴포넌트다(UE
// UAIPerceptionStimuliSourceComponent — Docs/Design/AiRuntime 9.12절). autoRegisterAsSource면
// 깨어날 때 registerAsSourceForSenses의 감각마다 등록한다. 원천 해제는 Actor가 끝날 때 perception
// 시스템이 한다(component 제거만으로는 풀리지 않는다 — UE와 같다).
//
// 사용 예:
//   source.registerAsSourceForSenses = {sightName};
//   (void)source.RegisterWithPerceptionSystem();
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS(WorldOnly, DisplayName = "AI Perception Stimuli Source", Category = "AI")
class ROCKS_AI_API AiPerceptionStimuliSourceComponent : public Component {
    ROCKS_GENERATED_BODY()

public:
    explicit AiPerceptionStimuliSourceComponent(Allocator& allocator) noexcept;

    // 목록의 감각마다 owner를 원천으로 등록한다(UE RegisterWithPerceptionSystem): 이미 했으면 성공,
    // 목록이 비면 등록됨으로 성공. 모르는 이름은 Warning 뒤 건너뛴다. 오류: 시스템이 없으면
    // NotReady, 할당 실패.
    Result<void> RegisterWithPerceptionSystem() noexcept;
    // sense 하나에 등록하고 목록에 없으면 더한다(UE RegisterForSense). 오류: None InvalidArgument,
    // 모르는 이름 NotFound, 시스템 없음 NotReady, 할당 실패.
    Result<void> RegisterForSense(Name sense) noexcept;
    // 목록의 감각에서 owner를 뺀다(UE UnregisterFromPerceptionSystem).
    void UnregisterFromPerceptionSystem() noexcept;
    // sense에서 빼고 목록에서도 뺀다(UE UnregisterFromSense).
    void UnregisterFromSense(Name sense) noexcept;

    bool IsRegistered() const noexcept {
        return successfullyRegistered_;
    }

    // 깨어날 때 등록한다(UE bAutoRegisterAsSource).
    ROCKS_PROPERTY(Edit, Category = "AI Perception",
                   Help = "Register the owner as a stimuli source when the component wakes up.")
    bool autoRegisterAsSource = false;
    // 등록할 감각 이름이다(UE RegisterAsSourceForSenses).
    ROCKS_PROPERTY(Edit, Category = "AI Perception",
                   Help = "Senses the owner is a stimuli source for.")
    Array<Name> registerAsSourceForSenses;

protected:
    Result<void> OnAwake() noexcept override;

private:
    ROCKS_NATIVE() bool successfullyRegistered_ = false;
};

} // namespace rocks
