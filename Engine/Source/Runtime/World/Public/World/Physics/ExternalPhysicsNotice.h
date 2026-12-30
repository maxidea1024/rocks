#pragma once

#include <Object/ObjectHandle.h>
#include <World/Physics/HitResult.h>

namespace rocks {

// 외부 물리 통지의 종류다(ScriptRuntime 15장 19.9절 f3-D4). 같은 이름의 컴포넌트 이벤트
// (componentOverlapBegan·componentOverlapEnded·componentHit·componentContactBegan·
// componentContactEnded — PhysicsModule 5.4.1절) 바로 뒤에 같은 조건으로 난다.
enum class ExternalPhysicsNoticeKind : uint8 {
    OverlapBegin,
    OverlapEnd,
    Hit,
    ContactBegin,
    ContactEnd
};

// World 외부 물리 관찰자(World::SetExternalPhysicsObserver)가 받는 통지 값이다. 컴포넌트 쌍의 한쪽
// 시점이다(쌍의 양쪽이 각자 한 번 받는다): actor·myComponent는 이 쪽, otherActor·otherComponent는
// 상대다. hit는 Hit·ContactBegin 종류만 채운다(값 복사 — 나머지는 기본값).
//
// 관찰자는 값을 복사만 한다. 발행 자리는 이동·물리 결과 적용 중이므로 그 자리에서 스크립트를
// 부르거나 World를 바꾸지 않는다(스크립트 전달은 ScriptWorld가 다음 스크립트 단계에 묶어 한다).
//
// 사용 예(관찰자):
//   static void OnNotice(void* context, const ExternalPhysicsNotice& notice) noexcept {
//       static_cast<Queue*>(context)->TryPushBack(notice);
//   }
struct ExternalPhysicsNotice {
    ExternalPhysicsNoticeKind kind = ExternalPhysicsNoticeKind::OverlapBegin;
    ObjectHandle actor;
    ObjectHandle myComponent;
    ObjectHandle otherActor;
    ObjectHandle otherComponent;
    HitResult hit;
};

// 외부 물리 관찰자 함수다(context는 등록할 때 넘긴 값).
using ExternalPhysicsObserver = void (*)(void* context,
                                         const ExternalPhysicsNotice& notice) noexcept;

} // namespace rocks
