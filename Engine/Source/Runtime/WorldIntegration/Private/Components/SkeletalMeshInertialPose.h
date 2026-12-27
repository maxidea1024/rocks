#pragma once

#include <AnimationGraph/AnimationInertialRequest.h>
#include <AnimationRuntime/PoseInertializer.h>
#include <AnimationRuntime/PoseInertializerFrame.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Transform.h>
#include <Core/Result.h>

namespace rocks {

class CurveSet;
class RequiredBones;
class SkeletalMeshComponent;
struct SkinnedMeshShared;

// 컴포넌트의 마지막 pose에 적용하는 관성 블렌드다(Docs/Design/AnimationComposition 7.4절,
// Docs/Design/AnimationGraph 15.8절). 컴포지션과 그래프가 함께 쓴다. 계산은 PoseInertializer가
// 한다. 있는 동안 pose를 기억하므로 관성 블렌드를 쓸 컴포넌트만 만든다. WorldIntegration 비공개
// 타입이다.
//
// 사용 예(평가 한 번):
//   inertialPose.Seed(component, mesh, required, shown, curves);     // pose를 새로 계산하기 전
//   ... // local과 curves를 새로 계산한다
//   if (auto applied = inertialPose.Apply(component, mesh, required, seconds, local, curves);
//       !applied) { ... }
//
// 스레드: World의 게임 스레드 전용이다.
class SkeletalMeshInertialPose {
public:
    explicit SkeletalMeshInertialPose(Allocator& allocator) noexcept;

    // 다음 Apply에서 시작할 관성 블렌드다. 오류: PoseInertializer::Request와 같다.
    Result<void> Request(const AnimationInertialRequest& request) noexcept;

    // 기다리는 요청이 있는데 기억한 pose가 없으면 지금 보이는 pose를 넣는다. local은 required를
    // 평가한 값이고 길이는 mesh의 본 수다. 오류: 할당 실패. 그때는 섞지 않고 바로 바뀐다.
    Result<void> Seed(const SkeletalMeshComponent& owner, const SkinnedMeshShared& mesh,
                      const RequiredBones& required, Span<const Transform3f> local,
                      const CurveSet& curves) noexcept;

    // 새로 계산한 pose에 남은 자세 차이를 더하고 기억한다. seconds는 앞의 Apply 뒤로 흐른
    // 시간이다. 오류: 할당 실패. 그때 local과 curves는 그대로이고 진행 중이던 관성 블렌드는
    // 끝난다.
    Result<void> Apply(const SkeletalMeshComponent& owner, const SkinnedMeshShared& mesh,
                       const RequiredBones& required, double seconds, Span<Transform3f> local,
                       CurveSet& curves) noexcept;

    // 진행 중이거나 기다리는 것이 있는지다. 참인 동안은 재생이 없어도 pose를 평가한다.
    bool IsActive() const noexcept {
        return inertializer_.IsActive();
    }

    // 그 가운데 컴포지션이 부탁한 것이 있는지다. 참인 동안은 보이지 않아도 재생 중으로 본다.
    bool IsActiveForComposition() const noexcept {
        return fromComposition_ && inertializer_.IsActive();
    }

    // 모두 버린다.
    void Forget() noexcept;
    // 기억한 pose와 진행 중인 것만 버린다. 기다리던 요청은 다음에 보이는 pose에서 시작한다.
    void ForgetHistory() noexcept;

    // owner의 지금 위치로 채운 프레임이다. mesh와 required는 프레임을 쓰는 동안 살아 있어야 한다.
    static PoseInertializerFrame MakeFrame(const SkeletalMeshComponent& owner,
                                           const SkinnedMeshShared& mesh,
                                           const RequiredBones& required) noexcept;

private:
    PoseInertializer inertializer_;
    // 진행 중이거나 기다리는 것 가운데 컴포지션이 부탁한 것이 있다. 모두 끝나면 거짓으로 돌아간다.
    bool fromComposition_ = false;
};

} // namespace rocks
