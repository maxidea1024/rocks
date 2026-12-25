#pragma once

#include <Core/Math/Transform.h>
#include <Core/Optional.h>
#include <Meta/Annotations.h>

namespace rocks {

// 애니메이션이 움직인 root의 이동을 주는 컴포넌트다(Docs/Design/AnimationComposition 8.3.1절).
// 스켈레탈 메시가 구현하고, 캐릭터 이동처럼 Actor를 옮기는 쪽이 쓴다. 이동하는 쪽은 스켈레탈 메시를
// 몰라도 된다.
//
// 사용 예(이동 한 번 — World/Movement/RootMotionMove.h):
//   const ObjectHandle provider = FindRootMotionProvider(world, actor);
//   if (const auto motion = AdvanceRootMotion(world, provider, deltaSeconds); motion) { ... }
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_INTERFACE(NativeOnly)
class ROCKS_WORLD_API IRootMotionProvider {
    ROCKS_GENERATED_BODY()

public:
    // 지금 root motion을 재생하는지다(UE IsPlayingRootMotion). 일시정지했거나 끝에 머문 재생도
    // 재생 중이다.
    virtual bool IsPlayingRootMotion() const noexcept = 0;

    // 애니메이션 시간을 deltaSeconds만큼 진행하고 그동안의 움직임(component 공간)을 준다. 위치가
    // 움직인 재생이 없으면 비어 있다. 안에서 이벤트 처리기를 부르므로, 돌아온 뒤에 컴포넌트와
    // Actor가 남아 있는지 다시 본다. 이 함수로 진행한 프레임에는 컴포넌트의 Tick이 시간을 다시
    // 진행하지 않는다. 한 프레임에 여러 번 불러도 된다. World의 Tick 안에서만 부른다. 컴포넌트가
    // 먼저 Tick한 프레임에는 시간을 진행하지 않고, 첫 호출만 그 Tick의 움직임을 받는다.
    //
    // 재생 중이 아니거나 이 컴포넌트의 이벤트 처리기 안이면 진행하지 않고 비어 있다.
    //
    // 계약(ROCKS_ASSERT): deltaSeconds는 0 이상이고 유한하다.
    virtual Optional<Transform3f> AdvanceRootMotion(double deltaSeconds) noexcept = 0;

protected:
    ~IRootMotionProvider() = default;
};

} // namespace rocks
