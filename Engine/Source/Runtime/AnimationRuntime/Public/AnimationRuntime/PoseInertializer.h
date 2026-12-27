#pragma once

#include <AnimationRuntime/CurveSet.h>
#include <AnimationRuntime/PoseInertializerFrame.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector3.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Object/ObjectHandle.h>

namespace rocks {

// 관성 블렌드다(Docs/Design/AnimationComposition 7.4절, UE FAnimNode_Inertialization). 새 동작으로
// 바로 바꾸고, 바꾼 순간의 자세 차이와 그 변하던 속도를 짧은 시간에 0으로 줄인다. 앞의 두 프레임에
// 보인 pose를 스스로 기억한다.
//
// 사용 예(프레임마다):
//   inertializer.AddTime(deltaSeconds);
//   if (switched) {
//       if (auto asked = inertializer.Request(0.2f, Name{}); !asked) { return asked; }
//   }
//   // local과 curves는 새 동작의 pose다.
//   if (auto applied = inertializer.Apply(frame, local, curves); !applied) { return applied; }
//
// 수명: 할당기는 이 객체보다 오래 살아야 한다. 스레드: 한 스레드에서만 쓴다.
class ROCKS_ANIMATIONRUNTIME_API PoseInertializer {
public:
    explicit PoseInertializer(Allocator& allocator) noexcept;

    // 다음 Apply에서 시작할 관성 블렌드를 요청한다. 한 프레임에 여럿이면 본마다 가장 짧은 시간을
    // 쓴다. 그래서 프로필마다 가장 짧은 요청 하나만 남긴다. Apply 없이 오래 불러도 쌓이지 않는다.
    //
    // 인자: duration은 초이고 유한하며 0 이상이다. boneProfile은 PoseSkeleton의 본별 블렌드
    // 프로필이고 비어 있거나 없으면 모든 본이 duration이다. TimeFactor는 시간에 scale을 곱하고
    // WeightFactor는 나눈다(0은 건너뛴다).
    //
    // 오류: 범위를 벗어난 duration(InvalidArgument), 할당 실패. 실패하면 앞의 요청은 그대로다.
    Result<void> Request(float duration, Name boneProfile) noexcept;

    // 앞 Apply 뒤로 흐른 시간(초, 0 이상)을 더한다. 평가를 건너뛴 프레임에도 부른다.
    void AddTime(float seconds) noexcept;

    // 기록이 없을 때 지금 보이는 pose를 첫 기록으로 넣는다. 속도는 0으로 본다. 기록이 있으면
    // 아무것도 하지 않는다. local의 길이는 본 수다. 오류: 할당 실패(기록은 없는 그대로다).
    Result<void> Seed(const PoseInertializerFrame& frame, Span<const Transform3f> local,
                      const CurveSet& curves) noexcept;

    // 새 동작의 pose에 남은 차이를 더하고, 그 결과를 기록한다. 기록이 없으면 요청을 버린다. 흐른
    // 시간이 0이면 가장 최근 기록만 바꾼다. 그때 자세가 달라졌으면(클립을 바꿨을 때 등) 다음에
    // 시작하는 블렌드의 속도는 0이다.
    //
    // 인자: local은 본 번호 순서이고 길이는 본 수다(ROCKS_ASSERT). frame.required의 평가 본만
    // 읽고 쓴다.
    //
    // 오류: 할당 실패. 그때 local과 curves는 그대로이고 Reset과 같은 상태가 된다.
    Result<void> Apply(const PoseInertializerFrame& frame, Span<Transform3f> local,
                       CurveSet& curves) noexcept;

    // 진행 중이거나 요청이 있으면 참이다. 참인 동안은 재생이 없어도 pose를 평가한다.
    bool IsActive() const noexcept {
        return active_ || !requests_.IsEmpty();
    }

    // 기억한 pose가 있으면 참이다.
    bool HasHistory() const noexcept {
        return newest_.isFilled;
    }

    // 요청, 진행 중인 블렌드, 기억한 pose를 모두 지운다(메시가 바뀔 때 등). 버퍼는 남긴다.
    void Reset() noexcept;

    // 진행 중인 블렌드와 기억한 pose만 지운다. 요청은 남아서, 다음 Apply 전에 Seed로 넣은 pose에서
    // 시작한다.
    void ForgetHistory() noexcept;

private:
    struct PendingRequest {
        float duration = 0.0f;
        Name boneProfile;
    };

    struct Snapshot {
        explicit Snapshot(Allocator& allocator) noexcept
            : local(allocator), hasBone(allocator), curves(allocator) {
        }

        Array<Transform3f> local;
        // 본마다 local에 값이 있는지다(0 또는 1).
        Array<uint8> hasBone;
        CurveSet curves;
        Transform componentToWorld = Transform::Identity();
        ObjectHandle attachParent;
        // 앞 기록과의 시간 차이다. 0이면 속도를 모른다.
        float deltaSeconds = 0.0f;
        bool isFilled = false;
    };

    // 방향과 크기로 나눈 벡터 하나의 차이다.
    struct VectorOffset {
        Vec3 direction = Vec3::Zero();
        float size = 0.0f;
        float speed = 0.0f;
    };

    struct BoneOffset {
        VectorOffset translation;
        // direction은 회전축, size는 각(라디안)이다.
        VectorOffset rotation;
        VectorOffset scale;
        bool isValid = false;
    };

    struct CurveOffset {
        Name name;
        float size = 0.0f;
        float speed = 0.0f;
    };

    static VectorOffset MeasureVector(const Vec3& previous, const Vec3& older, const Vec3& target,
                                      float deltaSeconds) noexcept;
    static VectorOffset MeasureRotation(const Quat& previous, const Quat& older, const Quat& target,
                                        float deltaSeconds) noexcept;

    // Apply가 쓸 용량을 모두 잡는다. 성공하면 그 뒤로는 할당하지 않는다.
    Result<void> Prepare(const PoseInertializerFrame& frame, CurveSet& curves) noexcept;
    Result<void> PrepareSnapshot(Snapshot& snapshot, usize boneCount, uint32 curveCount) noexcept;
    // 요청을 합쳐 본마다의 시간을 정한다. 진행 중이던 것은 끊는다.
    void BeginRequests(const PoseInertializerFrame& frame) noexcept;
    bool IsTeleport(const PoseInertializerFrame& frame,
                    Span<const Transform3f> local) const noexcept;
    // 가장 최근 기록과 다른 자세인지다.
    bool HasJumped(const PoseInertializerFrame& frame, Span<const Transform3f> local,
                   const CurveSet& curves) const noexcept;
    void MeasureOffsets(const PoseInertializerFrame& frame, Span<const Transform3f> local,
                        const CurveSet& curves) noexcept;
    void MeasureCurves(const Snapshot& older, const CurveSet& curves) noexcept;
    void AddOffsets(const PoseInertializerFrame& frame, Span<Transform3f> local,
                    CurveSet& curves) const noexcept;
    static void Record(const PoseInertializerFrame& frame, Span<const Transform3f> local,
                       const CurveSet& curves, float deltaSeconds, Snapshot& out) noexcept;
    void Deactivate() noexcept;

    // 가장 최근과 그 앞의 기록이다.
    Snapshot newest_;
    Snapshot older_;
    Array<PendingRequest> requests_;
    // 본 번호 순서다.
    Array<BoneOffset> bones_;
    Array<float> boneDurations_;
    Array<CurveOffset> curves_;
    float deltaSeconds_ = 0.0f;
    float elapsed_ = 0.0f;
    // 요청한 시간 가운데 가장 짧은 것이다. 커브가 쓴다.
    float duration_ = 0.0f;
    // 가장 늦게 끝나는 본의 시간이다.
    float maxDuration_ = 0.0f;
    // 진행 중에 끊어 잃은 시간이다.
    float deficit_ = 0.0f;
    bool active_ = false;
};

} // namespace rocks
