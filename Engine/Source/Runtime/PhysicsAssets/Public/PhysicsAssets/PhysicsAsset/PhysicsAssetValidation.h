#pragma once

#include <AssetRuntime/Package.h>
#include <Base/NumericLimits.h>
#include <Core/Result.h>
#include <PhysicsAssets/PhysicsAsset/PhysicsAsset.h>
#include <PhysicsAssets/SimpleCollision.h>

// physics asset 검증이다(Docs/Design/PhysicsModule 9.3절). 로드한 에셋을 소비자(컴포넌트 로드 사본
// — 9.3절)가 쓰기 전에, 임포트·도구가 저장하기 전에 부른다. 위반은 손상이라 그 에셋을 쓰지 않는다.
// 실패가 아닌 것(UE와 같다 — 만들 때 그 body·constraint만 건너뛴다): 형상이 0개인 body, 메시에
// 없는 뼈 이름, body가 없는 뼈를 잇는 constraint.
namespace rocks {

// 진단이 가리키는 규칙이다. 값은 저장 형식이 아니다.
enum class PhysicsAssetIssue : uint8 {
    None,
    TooManyBodies,        // body 수 > PhysicsAssetMaxBodies
    EmptyBoneName,        // body boneName이 비었음
    DuplicateBone,        // 같은 boneName의 body 둘(related = 앞 body)
    BodyEnumValue,        // physicsType·collisionResponse가 알 수 없는 값
    BodyGeometry,         // 형상 검증 실패(collision에 세부)
    AnimationValue,       // physical animation 값이 비유한·음수(related = 프로필)
    DuplicateBodyProfile, // body 안 같은 프로필 이름 둘(related = 뒤 프로필)
    TooManyConstraints,   // constraint 수 > PhysicsAssetMaxConstraints
    EmptyJointName,       // constraint jointName이 비었음
    EmptyConstraintBone,  // childBone·parentBone이 비었음
    DuplicateJoint,       // 같은 jointName의 constraint 둘(related = 앞 constraint)
    ConstraintFrame,      // frame이 비유한·비정규 회전·scale ≠ 1
    ConstraintValue,      // 한계·drive·끊김 값이 장면 범위 밖(related = 프로필, 기본 값은 NoIndex)
    DuplicateConstraintProfile, // constraint 안 같은 프로필 이름 둘(related = 뒤 프로필)
    PairRange,                  // 쌍 번호가 body 범위 밖이거나 first ≥ second
    PairOrder,                  // 쌍이 사전 순이 아니거나 중복(related = 앞 쌍)
    CookedCollision // 쿠킹 hull 수가 형식과 맞지 않음(형식 없이 ref, 형식 있고 convex 수와 다름)
};

// 이름이다(정적 수명, 모르는 값은 "Unknown").
ROCKS_PHYSICSASSETS_API const char* PhysicsAssetIssueName(PhysicsAssetIssue issue) noexcept;

// 진단이 위치를 가리키지 않을 때의 번호다.
inline constexpr uint32 PhysicsAssetNoIndex = NumericLimits<uint32>::Max();

// body 수 상한이다(body 번호가 int32이고, 충돌 끔 쌍 표가 body 수 제곱에 비례한다 — UE 래그돌은
// 수십~수백 개).
inline constexpr uint32 PhysicsAssetMaxBodies = 4096;
// constraint 수 상한이다(constraint 번호가 int32 — 보통 body 수 - 1).
inline constexpr uint32 PhysicsAssetMaxConstraints = 4096;

// 검증 진단 하나다. 실패한 호출이 채운다(성공하면 건드리지 않는다).
struct PhysicsAssetDiagnostic {
    ErrorCode error = ErrorCode::None;
    PhysicsAssetIssue issue = PhysicsAssetIssue::None;
    // body·constraint·쌍 번호다. 없으면 PhysicsAssetNoIndex다.
    uint32 index = PhysicsAssetNoIndex;
    // 관련 번호다(issue 주석 — 앞선 같은 이름 body·constraint, 위반·중복 프로필, 앞 쌍). 없으면
    // PhysicsAssetNoIndex다.
    uint32 related = PhysicsAssetNoIndex;
    // BodyGeometry의 형상 진단이다.
    CollisionDiagnostic collision;
};

// asset 값이 9.3절 규칙을 지키는지 본다(body 순 — 이름·값·형상·형상 bulk, 그다음 constraint 순,
// 그다음 쌍 순, 첫 위반에서 멈춘다). package는 asset의 outermost Package다(볼록 형상 bulk를
// 읽는다). scratch는 볼록 형상 임시 배열의 할당기다.
//
// 사용 예(로드 사본을 만들기 전):
//   PhysicsAssetDiagnostic failure;
//   if (auto valid = ValidatePhysicsAsset(asset, package, scratch, &failure); !valid) {
//       Log::Warning(..., PhysicsAssetIssueName(failure.issue), failure.index);
//   }
//
// 오류: 위반은 CorruptData(failure에 issue·번호 — 형상 위반은 BodyGeometry와 형상 진단)다. 형상
// 검증의 할당 실패만 OutOfMemory 그대로다. 스레드: package를 읽으므로 그 Registry 소유 스레드에서
// 부른다.
ROCKS_PHYSICSASSETS_API Result<void>
ValidatePhysicsAsset(const PhysicsAsset& asset, const Package& package, Allocator& scratch,
                     PhysicsAssetDiagnostic* failure = nullptr) noexcept;

} // namespace rocks
