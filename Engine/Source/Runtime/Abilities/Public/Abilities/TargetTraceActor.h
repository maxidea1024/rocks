#pragma once

#include <Abilities/AbilityTargetActor.h>
#include <Base/InitializerList.h>
#include <Collision/CollisionShape.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/StringView.h>
#include <Meta/Annotations.h>
#include <Object/ObjectHandle.h>
#include <ScriptWorld/TraceHit.h>
#include <World/Physics/HitResult.h>

namespace rocks {

struct TraceContact;

// 바라보는 곳에서 맞은 것 하나를 고른다(UE AGameplayAbilityTargetActor_SingleLineTrace —
// Docs/Design/Abilities 7.4절). 고른 것은 HitResult 하나다. 카메라에서 바라보는 점을 찾고,
// source에서 그 점을 지나 maxRange까지 쏜다. 그래서 3인칭에서 캐릭터 앞을 가로막은 것을 맞는다.
//
// 맞지 않았으면 actor가 null이고 location이 끝난 자리인 HitResult다. 막은 것이 거르기에 걸렸으면
// 막힌 자리, 아무것도 막지 않았으면 maxRange의 끝이다.
//
// 사용 예: WaitTargetsTask의 것을 본다. 그대로 두어도 벽과 캐릭터를 맞는다.
ROCKS_CLASS()
class ROCKS_ABILITIES_API TargetTraceActor : public AbilityTargetActor {
    ROCKS_GENERATED_BODY()

public:
    // UE의 기본 사거리다(cm).
    static constexpr double DefaultRange = 999999.0;

    explicit TargetTraceActor(Allocator& allocator) noexcept;
    ~TargetTraceActor() noexcept;

    // 지금 겨누는 것이다. 조준하지 않으면 마지막에 겨눈 것이다. 가늠쇠와 화면이 쓴다.
    const HitResult& Aim() const noexcept {
        return aim_;
    }

    // Aim이 거르기를 지난 것을 맞았는지다.
    ROCKS_FUNCTION(ScriptCallable, Pure) bool HasHit() const noexcept {
        return hasHit_;
    }

    // Sparks가 부르는 Aim이다(9.5절).
    ROCKS_FUNCTION(ScriptCallable, Pure, ScriptName = "Aim") TraceHit ScriptAim() const noexcept;
    // collisionProfile을 정한다. 빈 글이면 비운다. 없는 프로필이면 조준을 시작하지 못한다.
    ROCKS_FUNCTION(ScriptCallable, ScriptName = "SetCollisionProfile")
    void ScriptSetCollisionProfile(StringView name) noexcept;

    // 고를 수 있는 거리다(cm).
    ROCKS_PROPERTY(Edit, ScriptWritable, Category = "Trace") double maxRange = DefaultRange;
    // 0보다 크면 source에서 쏠 때 이 반지름의 구로 쓴다(cm). 작은 것을 겨누기 쉬워진다.
    ROCKS_PROPERTY(Edit, ScriptWritable, Category = "Trace") double radius = 0.0;
    // 추적이 쓸 충돌 프로필이다. 그 응답으로 겹치기만 해도 맞은 것이다. 비면 Visibility 채널을
    // 막는 것과 Pawn을 맞는다. 엔진의 Pawn 프로필은 Visibility를 무시하므로 따로 찾는다.
    ROCKS_PROPERTY(Edit, Category = "Trace") Name collisionProfile;
    // 끄면 카메라가 찾은 점이 위아래 각을 바꾸지 않는다. 좌우만 맞춘다.
    ROCKS_PROPERTY(Edit, ScriptWritable, Category = "Trace") bool traceAffectsAimPitch = true;
    // 맞은 것이 있어야 고를 수 있다.
    ROCKS_PROPERTY(Edit, ScriptWritable, Category = "Trace") bool needsHit = false;

protected:
    Result<void> CheckSettings() const noexcept override;
    // FindAim을 부르고 그 오류를 기억한다.
    void OnAim() noexcept override;
    bool CanConfirm() const noexcept override;
    Vec3d AimLocation() const noexcept override;
    ObjectHandle AimActor() const noexcept override;
    Result<void> CollectTargets(AbilityTargetData& targets) noexcept override;

    // 겨눈 것을 찾아 SetAim으로 정한다. 오류면 앞에 겨눈 것이 남고, 확인을 들었을 때
    // CollectTargets가 그 오류를 돌려준다.
    virtual Result<void> FindAim() noexcept;

    // 마지막 FindAim이 실패했는지다.
    bool AimFailed() const noexcept {
        return error_ != ErrorCode::None;
    }

    // start에서 end까지 쏘아 거르기를 지난 첫 것을 hit에 쓴다. 맞지 않았으면 위에 적은 HitResult를
    // 쓴다. sweepRadius가 0보다 크면 구로 쓴다. 시작할 때 이미 겹친 것은 앞에 있는 벽과 Pawn만
    // 맞는다. 반환: 맞았는지다. 오류: 할당 실패(hit는 그대로다).
    Result<bool> TraceLine(const Vec3d& start, const Vec3d& end, double sweepRadius,
                           HitResult& hit) const noexcept;

    // start에서 end까지 shape(Line이면 선)로 쓸어 닿은 것을 hits에 가까운 순서로 모은다. 거르기는
    // 보지 않는다. 몸과 source의 Actor, 이 Actor, ignored는 뺀다. collisionProfile이 비었을 때
    // blockingHit가 거짓인 것은 Pawn뿐이다. 오류: 할당 실패.
    Result<void> Gather(const Vec3d& start, const Vec3d& end, const CollisionShape& shape,
                        Array<HitResult>& hits,
                        Span<const ObjectHandle> ignored = {}) const noexcept;

    bool IsPawn(ObjectHandle actor) const noexcept;

    // from에서 바라보는 점을 지나 maxRange만큼 간 끝이다.
    Result<Vec3d> AimEnd(const Transform& from) const noexcept;

    // 겨눈 것을 바꾼다. 재정의한 OnAim이 자리를 고칠 때 쓴다.
    void SetAim(const HitResult& hit, bool hasHit) noexcept {
        aim_ = hit;
        hasHit_ = hasHit;
    }

private:
    // Gather의 추적 한 번이다. skipped를 빼고 hits를 새로 채운다.
    Result<void> TraceOnce(const Vec3d& start, const Vec3d& end, const CollisionShape& shape,
                           Span<const ObjectHandle> skipped, Array<HitResult>& hits) const noexcept;

    // 무엇에서 쏘는지다. 카메라면 시작할 때 이미 겹친 것을 모두 뺀다.
    enum class Origin : uint8 {
        Source,
        Camera
    };

    Result<bool> TraceFrom(Origin origin, const Vec3d& start, const Vec3d& end, double sweepRadius,
                           HitResult& hit) const noexcept;

    // 쏘는 길에서 만난 것을 만난 순서로 contacts에 넣는다. 오류: 할당 실패.
    Result<void> FindContacts(Origin origin, const Vec3d& start, const Vec3d& end,
                              double sweepRadius, Array<TraceContact>& contacts) const noexcept;

    ROCKS_NATIVE() HitResult aim_ {};
    ROCKS_NATIVE() bool hasHit_ = false;
    // 마지막 OnAim의 오류다.
    ROCKS_NATIVE() ErrorCode error_ = ErrorCode::None;
};

} // namespace rocks
