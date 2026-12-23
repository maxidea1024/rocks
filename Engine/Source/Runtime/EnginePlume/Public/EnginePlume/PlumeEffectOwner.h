#pragma once

#include <Base/Types.h>
#include <EnginePlume/PlumeEffectHandle.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class World;

// 효과 완료를 받는 함수다(Docs/Design/Plume/08-Simulation/08.22-Pu5hWorldAndComponent.ko.md
// 8.22.7·8.22.11절). activation은 완료가 생길 때의 활성 번호다(BeginEffectActivation — 받는
// 쪽이 지금 번호와 비교해 늦은 알림을 버린다). 무리 tick 밖에서 부르므로 효과 API(다시 활성,
// RemoveEffect 등)를 부를 수 있다.
using PlumeEffectCompleteFn = void (*)(World& world, ObjectHandle component,
                                       PlumeEffectHandle effect, uint64 activation) noexcept;

// 효과의 소유자다(PlumeWorldSubsystem::AddEffect 인자).
// - component: 소유 컴포넌트다. SceneComponent면 phase 항목마다 그 world 변환을 인스턴스에
//   넣는다. 비면 변환을 넣지 않는다(시험·도구).
// - onComplete: 완료 함수다. 비면 알리지 않는다.
//
// 사용 예:
//   PlumeEffectOwner owner;
//   owner.component = Handle();
//   owner.onComplete = &EffectComponent::OnEffectComplete;
struct PlumeEffectOwner {
    ObjectHandle component;
    PlumeEffectCompleteFn onComplete = nullptr;
};

} // namespace rocks
