#pragma once

#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector3.h>
#include <Core/Result.h>
#include <Mesh/SkeletalMesh/Clothing/ClothSimulationSpace.h>
#include <Mesh/SkeletalMesh/Clothing/ClothWeightTarget.h>
#include <Mesh/SkeletalMesh/Clothing/ClothingSimulationView.h>

#include <Cloth/ClothCollisionData.h>
#include <Cloth/ClothSolverFrame.h>

#include "ClothConvexBuilder.h"
#include "ClothSolverCloth.h"
#include "ClothSolverLod.h"
#include "ClothSolverState.h"

// ClothSolver 안에서 쓰는 단계 함수다(Docs/Design/ClothSimulation 9.2절). 더하기 쪽은
// ClothSolverSetup.cpp, 진행 쪽은 ClothSolverIntegration.cpp다.
namespace rocks::cloth_solver {

// UE FMath::Clamp(v, low, high)다(v < low ? low : (v < high ? v : high) — NaN은 high).
inline float ClothClamp(float value, float low, float high) noexcept {
    return value < low ? low : (value < high ? value : high);
}

// UE ClothingSimulationSolverConstant::WorldScale(1 m = 100 cm)다(밀도 kg/m² → kg/cm², 설정의 m
// 기준 값 → solver cm — 9.2.4절·9.7.1절·12.2.1절).
inline constexpr float ClothWorldScale = 100.0f;

// 켜진 제한 값, 아니면 FLT_MAX다(UE 제한 속성 — 10.3.1절·13.6.1절).
inline float ClothLimitValue(bool enabled, float value) noexcept {
    return enabled ? value : NumericLimits<float>::Max();
}

// legacy 설정 변환의 켜짐 규칙이다: low > 0 또는 high > 0.
inline bool ClothWeightedEnabled(const ClothWeightedValue& value) noexcept {
    return value.low > 0.0f || value.high > 0.0f;
}

// 9.2.2절: sim 메시 indices를 복사하고 같은 정점을 둘 이상 가진 삼각형을 뒤에서부터
// RemoveAtSwap으로 지운다. out은 비어 있어야 한다. 실패는 할당 오류다(out은 비어 있다).
ROCKS_CLOTH_API Result<void> BuildSimTriangles(const ClothSimMesh& mesh,
                                               Array<uint32>& out) noexcept;

// 9.2.3절: LOD 정점마다 skin 위치·법선(solver 공간)을 positions·normals에 쓴다. 두 span 길이는
// 정점 수다. frame.boneMatrices 길이는 호출자가 이미 보았다. componentToSolver는
// ComponentToSolver 값이다.
ROCKS_CLOTH_API void SkinLod(const ClothingSimulationView& data, const ClothSimMesh& mesh,
                             const ClothSolverFrame& frame, const Transform3f& componentToSolver,
                             Span<Vec3> positions, Span<Vec3> normals) noexcept;

// 9.8.1절: 컴포넌트 → solver 변환이다(UE ComponentToLocalSpace — double로 이동 −L, 이동·scale
// × (1 / s) 뒤 float로 좁힘).
ROCKS_CLOTH_API Transform3f ComponentToSolver(const Transform& componentToWorld,
                                              const Vec3d& solverOrigin,
                                              double solverScale) noexcept;

// 9.8.2절: frame의 컴포넌트 → 월드가 IsValid(성분 유한 ∧ 회전 정규화)인가다.
bool ValidComponentToWorld(const ClothSolverFrame& frame) noexcept;

// 9.8.2절: 천의 기준 본이 frame.boneTransforms 안이면 그 본이 IsValid인가다(밖이면 참 — 기준 공간은
// componentToWorld다).
bool ValidReferenceBone(const ClothingSimulationView& data, const ClothSolverFrame& frame) noexcept;

// 9.8.2절: frame의 solver 원점이 유한하고 배율이 유한하며 (double)1e-8f보다 큰가다.
bool ValidSolverSpace(const ClothSolverFrame& frame) noexcept;

// 9.8.3절: 천의 기준 공간을 frame으로 다시 잡는다(Update 자리마다).
void CaptureReferenceSpace(ClothSolverCloth& cloth, const ClothSolverFrame& frame) noexcept;

// 9.2.4절 1의 4: LOD 구간을 지금 skin 값(animPositions·animNormals)의 시작 pose로 놓는다.
void ResetStartPose(ClothSolverState& state, const ClothSolverLod& lod) noexcept;

// 10.5절: 진행한 LOD previous의 입자(p·법선·v)와 지난 skin(old 위치·법선)을 전환 자료로 활성 LOD
// current에 얹는다(x = p, v, oldAnimPositions·oldAnimNormals). 배열 맞바꾸기와 current skin 뒤에
// 부른다. 조건(10.5.1절 — 둘 다 LOD, 한 단계 차이, 자료 길이 = current 정점 수)을 만족하지 않으면
// 아무것도 바꾸지 않고 거짓이다.
ROCKS_CLOTH_API bool WrapClothLod(ClothSolverState& state, const ClothSolverCloth& cloth,
                                  int32 previous, int32 current) noexcept;

// 9.2.4절 1의 6·7: LOD 구간의 질량·역질량과 고정 입자 수를 정한다. x는 시작 pose여야 한다.
void SetLodMass(ClothSolverState& state, ClothSolverLod& lod, const ClothConfig& config,
                const ClothSimMesh& mesh) noexcept;

// 9.2.7절: LOD 구간의 출력 법선을 x로 다시 계산한다.
void ComputeLodNormals(ClothSolverState& state, const ClothSolverLod& lod) noexcept;

// 9.2.6절 끝: 천 중력이다.
ROCKS_CLOTH_API Vec3 ClothGravity(const ClothConfig& config,
                                  const ClothSolverFrame& frame) noexcept;

// 9.2.5절 4: substep 수와 반복 수다. delta는 0보다 크다.
uint32 SubstepCount(const ClothSharedConfig& config) noexcept;
ROCKS_CLOTH_API uint32 IterationCount(const ClothSharedConfig& config, float delta,
                                      bool timeDependentIterations) noexcept;

// 10.2.4절 입력의 천 쪽 값이다(UE SetReferenceVelocityScale 인자 — 공간, 선·각 비율, 최대 비율).
struct ClothReferenceMotion {
    ClothSimulationSpace space = ClothSimulationSpace::ReferenceBoneSpace;
    Vec3 linearScale{0.0f, 0.0f, 0.0f};
    float angularScale = 0.0f;
    float maxVelocityScale = 1.0f;
    // 자르기 값이다(10.3.1절). FLT_MAX인 성분·값과 음수는 자르지 않는다.
    Vec3 maxLinearVelocity{NumericLimits<float>::Max(), NumericLimits<float>::Max(),
                           NumericLimits<float>::Max()};
    Vec3 maxLinearAcceleration{NumericLimits<float>::Max(), NumericLimits<float>::Max(),
                               NumericLimits<float>::Max()};
    float maxAngularVelocity = NumericLimits<float>::Max();
    float maxAngularAcceleration = NumericLimits<float>::Max();
    // 가상 힘 모델과 각 배율이다(10.4.1절 — reset·teleport 갈래는 None).
    ClothFictitiousForces fictitiousModel = ClothFictitiousForces::None;
    float fictitiousAngularScale = 1.0f;
};

// 10.4.2절: 원심력 입력이다. angularVelocity는 천의 가상 각속도를 double로 넓힌 값, center는 회전
// 중심(solver 공간)이다. enabled가 거짓이면 외력은 0이다.
struct ClothFictitiousForce {
    bool enabled = false;
    Vec3d angularVelocity{0.0, 0.0, 0.0};
    Vec3 center{0.0f, 0.0f, 0.0f};
};

// UE UE_KINDA_SMALL_NUMBER(IsNearlyZero 기본 허용 오차)다.
inline constexpr float ClothFictitiousTolerance = 1.0e-4f;

// 10.4.2절: 천의 원심력 입력을 만든다. 켜짐은 가상 각속도의 어느 성분이든 |ω| > (double)1e-4f다
// (UE !IsNearlyZero — NaN이면 켜짐).
ROCKS_CLOTH_API ClothFictitiousForce
MakeClothFictitiousForce(const ClothSolverCloth& cloth) noexcept;

// UE AddExternalForces의 LegacyWindMultiplier(25)와 TVector::Normalize 기본 문턱 UE_SMALL_NUMBER
// (float 1e-8f — double 비교에서는 (double)1e-8f)다(12.2.5절).
inline constexpr float ClothLegacyWindMultiplier = 25.0f;
inline constexpr float ClothPointWindNormalizeTolerance = 1.0e-8f;

// 12.2.5절: 점 기반 바람 입력이다. velocity는 W_L = double(float(solver 바람 × 25f)), adaptation은
// 이번 Step의 적응 값 α다. enabled가 거짓이면 바람 쪽 외력이 없다.
struct ClothPointWind {
    bool enabled = false;
    Vec3d velocity{0.0, 0.0, 0.0};
    float adaptation = 0.0f;
};

// 12.2.5절: 천 설정 usePointBasedWindModel과 solver 바람·적응 값으로 점 기반 바람 입력을 만든다.
ROCKS_CLOTH_API ClothPointWind MakeClothPointWind(const ClothSolverState& state,
                                                  bool usePointBasedWindModel) noexcept;

// 9.7.4절·10.4.2절·12.2.5절: 입자 particle의 속도장 전 가속도 = gravity + float3(E) × invM이다.
// 외력 E는 0에서 원심력 0 − (ω × (ω × X)) × m(double, X = double(x − center) — 빼기는 float)을
// 빼고, 점 기반 바람(Δ = W_L − v, 정규화 방향과 법선의 |내적| × α를 1로 자른 k로 (Δ × k) × m)을
// 더한다. 둘 다 꺼져 있으면 E = 0이라 +0을 더한다.
ROCKS_CLOTH_API Vec3 ClothBaseAcceleration(const ClothSolverState& state, uint32 particle,
                                           const Vec3& gravity,
                                           const ClothFictitiousForce& fictitious,
                                           const ClothPointWind& wind = {}) noexcept;

// 10.3.1절: 천 설정의 자르기 값에 frame 전역 상한을 건다(reset·teleport가 아닌 갈래만).
ROCKS_CLOTH_API void SetReferenceClamps(const ClothConfig& config, const ClothSolverFrame& frame,
                                        ClothReferenceMotion& motion) noexcept;

// 10.2.4절: 지난 기준 공간 oldReference에서 천의 지금 기준 공간(cloth.referenceSpace)으로의 변화를
// 비율로 나눠 천의 그룹 변환(groupRotation·groupTranslation)을 만든다. 상태 deltaTime > 0이면 적용
// 속도를 motion의 자르기 값으로 자르고(10.3.2절) appliedLinearVelocity·appliedAngularVelocity에
// 보관한다. 컴포넌트 공간은 상태
// componentRotation을 쓴다. reset이어도 같은 식으로 계산한다(항등으로 특수 처리하지 않는다).
ROCKS_CLOTH_API void SetReferenceVelocityScale(const ClothSolverState& state,
                                               ClothSolverCloth& cloth,
                                               const Transform3d& oldReference,
                                               const ClothReferenceMotion& motion) noexcept;

// 10.2.5절: 활성 LOD가 있는 천마다 그룹 변환과 원점 이동(oldSolverOrigin → solverOrigin)을 x·p·v·
// oldAnimPositions에 걸고, 상태 deltaTime > 0이면 animVelocities와 상대 속도 자르기를 한다.
// maxRelativeVelocity는 frame 값(0 = 끔)이다.
ROCKS_CLOTH_API void ApplyPreSimulationTransforms(ClothSolverState& state,
                                                  float maxRelativeVelocity) noexcept;

// 11.3.1절: 천 형상 목록 길이로 충돌 입자 상태를 만든다(변환 항등, X 0, R 항등, V·W 0). 실패는
// 할당 오류다.
Result<void> InitClothCollisionParticles(ClothSolverCloth& cloth) noexcept;

// 11.7.4절: 외부 충돌 입자 일곱 배열의 용량을 count 이상으로 잡는다(값은 그대로). Step이 상태를
// 바꾸기 전에 불러 UpdateExternalCollisions의 다시 채우기가 실패하지 않게 한다.
Result<void> ReserveClothExternalParticles(ClothSolverCloth& cloth, usize count) noexcept;

// 11.3.3절 검사: 형상이 읽는 frame boneTransforms 칸이 모두 IsValid인가다(범위 밖은 읽지 않는다).
bool ValidCollisionBones(const ClothSolverCloth& cloth, const ClothSolverFrame& frame) noexcept;

// 11.3.2절 1·2: 지난·이번 충돌 변환을 맞바꾸고 이번 변환을 (기준 × 본) × 컴포넌트 → solver로
// 만든다(본이 범위 밖이면 기준 × 컴포넌트 → solver).
void UpdateCollisionTransforms(ClothSolverCloth& cloth, const ClothSolverFrame& frame,
                               const Transform3f& componentToSolver) noexcept;

// 11.7.3절·11.7.4절 1–3: 외부 충돌 입자다. 바뀜(이 천 뒤 AddCloth ∨ 외부 형상 수 ≠ 입자 수)이면
// 입자를 외부 형상 수로 다시 채우고, 지난·이번 변환을 맞바꿔 이번 변환(기준 × C)을 만든 뒤 바뀜이면
// 시작 pose를 둔다. 용량은 ReserveClothExternalParticles로 잡아 두어야 한다.
void UpdateExternalCollisions(ClothSolverCloth& cloth,
                              const Array<ClothCollisionShape>& externalShapes,
                              const ClothSolverFrame& frame,
                              const Transform3f& componentToSolver) noexcept;

// 11.3.4절: physics asset·외부 충돌 시작 pose다(지난 = 보간 앞 = 이번, X·R = 이번).
void ResetCollisionStartPose(ClothSolverCloth& cloth) noexcept;

// 11.3.5절: physics asset·외부 지난 충돌 변환에 천 그룹 변환을 걸고 ΔL을 뺀 뒤 X·R을 그 값으로
// 둔다.
void ApplyCollisionPreSimulationTransforms(ClothSolverCloth& cloth,
                                           const Vec3& deltaLocation) noexcept;

// 11.3.6절: substep 하나의 physics asset·외부 충돌 입자 보간이다. alpha = (evolutionTime − time) /
// solver delta, deltaTime은 substep delta다.
void UpdateCollisionKinematics(ClothSolverCloth& cloth, float alpha, float deltaTime) noexcept;

// 11.4.2절: 형상 생성 인자에서 거리 식이 읽는 float 저장 값을 채운다.
void StoreClothCollisionShape(ClothCollisionShape& shape) noexcept;

// 11.4.3절·11.5.10절: 형상 공간 점 point의 거리와 법선이다(UE PhiWithNormal). convex는 convex
// 형상의 자료(천 convex 목록의 shape.convex번)이고 다른 형상은 null이다.
ROCKS_CLOTH_API double
ClothCollisionPhi(const ClothCollisionShape& shape, const Vec3d& point, Vec3d& normal,
                  const cloth_convex::ClothConvexFaces* convex = nullptr) noexcept;

// 11.4.4절: 천 하나의 활성 LOD 입자에 그 천의 충돌 형상, 그다음 외부 형상(11.7.5절)을 차례로
// 건다(반복 한 번 몫). dt는
// substep delta, thickness는 collisionThickness × meshScale, friction은 마찰 계수다.
ROCKS_CLOTH_API void ApplyClothCollisions(ClothSolverState& state, const ClothSolverCloth& cloth,
                                          const ClothSolverLod& lod, float dt, float thickness,
                                          float friction) noexcept;

// 11.3.7절: UE FQuat4f::Slerp(Slerp_NotNormalized 뒤 GetNormalized)다.
ROCKS_CLOTH_API Quat ClothCollisionSlerp(const Quat& from, const Quat& to, float alpha) noexcept;

// 9.2.5절 4: substep 보간 위치·법선이다.
ROCKS_CLOTH_API void InterpolateAnimation(ClothSolverState& state, const ClothSolverLod& lod,
                                          float alpha) noexcept;

// 9.2.6절: 천 하나의 활성 LOD를 dt만큼 진행한다. 구속 init(강성 표)과 iterationCount번의 구속
// 반복(9.3절 순서)이 적분과 속도 갱신 사이에 낀다. 자기 충돌 구 쌍 목록을 늘리지 못하면 그
// substep은 구 규칙 없이 끝까지 진행한 뒤 OutOfMemory다(CXD26 — 진행은 되돌리지 않는다).
ROCKS_CLOTH_API Result<void> AdvanceOneTimeStep(ClothSolverState& state,
                                                const ClothSolverCloth& cloth, ClothSolverLod& lod,
                                                float dt, uint32 iterationCount) noexcept;

// UE FMath::Loge·Exp(float) 자리다. DeterministicMath double 계산을 float로 돌린다(9.2.6절 2).
float ClothLoge(float value) noexcept;
float ClothExp(float value) noexcept;

// LOD sim 메시에서 대상이 target인 첫 weight map이다. 길이가 vertexCount와 다르면 없음(nullptr)이다
// (UE FPBDWeightMap·FPBDFlatWeightMapView 규칙).
const Array<float>* FindWeightMap(const ClothSimMesh& mesh, ClothWeightTarget target,
                                  usize vertexCount) noexcept;

// 9.4.3절 목록 만들기다. 모두 solver 입자 번호이고 lod 구간의 x·invM(시작 pose)을 읽는다. 결과
// 배열은 비어 있어야 한다. 실패는 할당 오류다. 가장자리 spring 후보 쌍(삼각형마다 (0, 1)·(0, 2)·(1,
// 2), 정리 뒤 — 색칠 전)이다.
ROCKS_CLOTH_API Result<void> CollectEdgePairs(const ClothSolverState& state,
                                              const ClothSolverLod& lod, Allocator& allocator,
                                              Array<uint32>& outPairs) noexcept;
// 9.5.2절 인접 요소다: 가장자리를 공유하는 두 삼각형마다 (e0, e1, p, q) 넷(UE
// GetUniqueAdjacentElements 순서, 고정 정리 전)이다.
ROCKS_CLOTH_API Result<void> CollectAdjacentElements(const ClothSolverLod& lod,
                                                     Allocator& allocator,
                                                     Array<uint32>& outElements) noexcept;
// 굽힘 spring 후보 쌍(건너 가장자리, 정리 뒤 — 색칠 전)이다.
ROCKS_CLOTH_API Result<void> CollectCrossEdgePairs(const ClothSolverState& state,
                                                   const ClothSolverLod& lod, Allocator& allocator,
                                                   Array<uint32>& outPairs) noexcept;
// 면적 구속(정리·bary 선택·결합 역질량 제거 뒤 — 색칠 전)이다.
ROCKS_CLOTH_API Result<void> CollectAreaConstraints(const ClothSolverState& state,
                                                    const ClothSolverLod& lod, Allocator& allocator,
                                                    ClothAreaConstraints& out) noexcept;
// 구속마다 valence개 입자 번호를 가진 목록을 UE 탐욕 색칠 순서로 다시 늘어놓는다(같은 목록을 다시
// 칠하면 순서가 그대로다). 같은 자리의 기준 길이·rest angle·bary(없으면 nullptr)도 같이 옮긴다.
ROCKS_CLOTH_API Result<void> ColorConstraints(const ClothSolverState& state,
                                              const ClothSolverLod& lod, uint32 valence,
                                              Allocator& allocator, Array<uint32>& particles,
                                              Array<float>* restLengths,
                                              Array<float>* barys) noexcept;

// 9.4.2절: 구속마다 강성 표 번호를 만든다(weightMap이 있고 구속이 있으면 표 16칸). stiffness는 처음
// 값으로 되돌린다. 실패는 할당 오류다.
Result<void> BuildStiffnessIndices(const ClothSolverLod& lod, const Array<float>* weightMap,
                                   const Array<uint32>& particles, uint32 valence,
                                   ClothStiffness& stiffness, Array<uint8>& outIndices) noexcept;

// AddCloth 검사다(LOD 없음·본 행렬 길이·컴포넌트·solver 공간·기준 본 — InvalidArgument).
Result<void> ValidateClothAdd(const ClothingSimulationView& data,
                              const ClothSolverFrame& frame) noexcept;

// AddCloth 몸통이다(검사 뒤 — 13.6.3절). previous가 있으면(RebuildCloths) 그 천의 실행 중 설정을
// 잇고 backstop 켜기는 참이다. 첫 천이면 반복 설정을 그 천의 공유 설정으로 정한다. 실패하면
// state는 그대로다. 천이 이미 있으면 frame의 solverOrigin·solverScale은 state 값과 같아야 한다
// (호출자 보장 — AddCloth는 검사하고 RebuildCloths는 지금 값을 넣는다).
Result<uint32> AddClothToState(ClothSolverState& state, Allocator& allocator,
                               const ClothingSimulationView& data, const ClothSolverFrame& frame,
                               const ClothCollisionData* collision,
                               const ClothSolverCloth* previous) noexcept;

// 9.4절–9.7절: LOD 하나의 가장자리·굽힘 spring·굽힘 요소·면적·tether·최대 거리·backstop·anim drive
// 구속과 압력 속도장을 만든다(켜짐·weight map 번호 포함). 실패는 할당 오류다.
ROCKS_CLOTH_API Result<void> BuildLodConstraints(const ClothSolverState& state, ClothSolverLod& lod,
                                                 const ClothConfig& config,
                                                 const ClothSimMesh& mesh,
                                                 Allocator& allocator) noexcept;

// 9.4.2절: 강성 표를 (low, high)·dt·반복 수로 준비한다(값이 바뀌었을 때만 다시 계산).
ROCKS_CLOTH_API void PrepareStiffness(ClothStiffness& stiffness, const ClothWeightedValue& value,
                                      float dt, uint32 iterationCount) noexcept;

// 9.4.2절 HasWeightMap: 표가 1칸보다 크고 |low − high| > 1e-4다(준비한 값 기준).
ROCKS_CLOTH_API bool UsesWeightMap(const ClothStiffness& stiffness) noexcept;

// 9.4.4절: 구속 묶음 하나를 색칠 순서대로 p에 한 번 적용한다.
ROCKS_CLOTH_API void ApplySprings(ClothSolverState& state,
                                  const ClothSpringConstraints& springs) noexcept;
ROCKS_CLOTH_API void ApplyAreas(ClothSolverState& state,
                                const ClothAreaConstraints& areas) noexcept;

// 9.5.3절: 두 삼각형 (p1, p2, p3)·(p2, p1, p4) 사이 각도(공유 가장자리 p1–p2, [−π, π])와 네 입자의
// 기울기다(UE CalcAngle·CalcGradients).
ROCKS_CLOTH_API float BendingAngle(const Vec3& p1, const Vec3& p2, const Vec3& p3,
                                   const Vec3& p4) noexcept;
ROCKS_CLOTH_API void BendingGradients(const Vec3& p1, const Vec3& p2, const Vec3& p3,
                                      const Vec3& p4, Vec3 (&gradients)[4]) noexcept;

// 9.5.2절: 굽힘 요소를 만든다(정리·평평함 rest angle·색칠·강성 번호). x·invM은 시작 pose다. 실패는
// 할당 오류다.
Result<void> BuildBendingElements(const ClothSolverState& state, ClothSolverLod& lod,
                                  const ClothConfig& config, const ClothSimMesh& mesh,
                                  Allocator& allocator) noexcept;

// 9.5.4절: substep init — 요소마다 x로 buckled를 정한다(bucklingRatio는 미리 넣는다).
ROCKS_CLOTH_API void InitBendingElements(const ClothSolverState& state,
                                         ClothBendingElements& elements) noexcept;

// 9.5.4절: 굽힘 요소를 색칠 순서대로 p에 한 번 적용한다.
ROCKS_CLOTH_API void ApplyBendingElements(ClothSolverState& state,
                                          const ClothBendingElements& elements) noexcept;

// 9.6.1절: LOD 하나의 tether·최대 거리·backstop·anim drive를 켜고 입자 표 번호를 만든다(map은 천
// 데이터를 가리킨다). 실패는 할당 오류다.
ROCKS_CLOTH_API Result<void> BuildLodAttachments(ClothSolverLod& lod, const ClothConfig& config,
                                                 const ClothSimMesh& mesh) noexcept;

// 9.6.2절·9.6.3절: Update 자리(9.8.3절)에서 이번 Step의 frame 배율을 천에 넣고, tether 배율이
// dirty(아직 확정 안 함 ∨ 천 설정 tetherScale이 확정 값과 다름)면 배율 표에 쓸 메시 배율도 바꾼다.
// advancing(delta > 0 Step)이면 지금 tetherScale을 확정하고(UE ClearDirtyFlags), 아니면서 dirty라
// 적용했으면 확정을 푼다(UE dirty가 남는다).
ROCKS_CLOTH_API void UpdateClothScales(ClothSolverCloth& cloth, const ClothSolverFrame& frame,
                                       bool advancing) noexcept;

// 9.6.3절: tether 배율 표를 clamp(low·high, 0.01, 10) × meshScale로 준비한다(값이 바뀌었을 때만).
ROCKS_CLOTH_API void PrepareTetherScale(ClothWeightTable& scale, const ClothWeightedValue& value,
                                        float meshScale) noexcept;

// 9.6.3절 HasWeightMap: 표가 1칸보다 크고 |low′ − high′| > 1e-4다.
ROCKS_CLOTH_API bool UsesWeightTable(const ClothWeightTable& table) noexcept;

// 9.6.4절: tether를 목록 순서대로 p에 한 번 적용한다(init 마지막).
ROCKS_CLOTH_API void ApplyTethers(ClothSolverState& state, const ClothSolverLod& lod) noexcept;

// 9.6.5절: 최대 거리다. scale = meshScale × maxDistanceScale이다.
ROCKS_CLOTH_API void ApplyMaxDistance(ClothSolverState& state, const ClothSolverLod& lod,
                                      float scale) noexcept;

// 9.6.6절: backstop이다.
ROCKS_CLOTH_API void ApplyBackstop(ClothSolverState& state, const ClothSolverLod& lod,
                                   float meshScale) noexcept;

// 9.6.7절: anim drive다. dt는 substep dt다.
ROCKS_CLOTH_API void ApplyAnimDrive(ClothSolverState& state, const ClothSolverLod& lod,
                                    float dt) noexcept;

// 9.7.2절·12.2.3절 6: LOD 하나의 속도장 배열(요소 힘·입자 가속도)을 잡고, Pressure·Drag·
// OuterDrag·Lift·OuterLift map이 있으면 대상마다 요소 평균 w_t를 만든다. 실패는 할당 오류다.
ROCKS_CLOTH_API Result<void> BuildLodVelocityField(ClothSolverLod& lod,
                                                   const ClothSimMesh& mesh) noexcept;

// 9.7.1절·12.2.3절: 속도장 계수 하나다. low·range는 값을 바꾼 뒤(압력 /100, 공기 [0, 10] 자르기)
// 값이고, weights는 map 쓰기(map 있음 ∧ |range| > 1e-4)일 때만 요소 평균을 가리킨다.
struct ClothFieldCoefficient {
    float low = 0.0f;
    float range = 0.0f;
    const Array<float>* weights = nullptr;
};

// 12.2.1절·12.2.2절: 속도장 값을 만드는 천·solver 공기 입력이다. clothWind는 천 바람(m/s),
// solverWind는 solver 바람(cm/s — frame 바람 × 100f)이다.
struct ClothAirInput {
    float fluidDensity = ClothDefaultFluidDensity;
    Vec3 clothWind{0.0f, 0.0f, 0.0f};
    Vec3 solverWind{0.0f, 0.0f, 0.0f};
    bool pointBasedWindDisablesAerodynamics = true;
};

// 12.2.3절: substep 속도장 값이다. enabled는 UE IsActive(압력 쪽 ∨ (qρ > 0 ∧ 공기 계수 조건))다.
struct ClothVelocityFieldValues {
    ClothFieldCoefficient pressure;
    ClothFieldCoefficient drag;
    ClothFieldCoefficient outerDrag;
    ClothFieldCoefficient lift;
    ClothFieldCoefficient outerLift;
    float quarterRho = 0.0f;
    Vec3 wind{0.0f, 0.0f, 0.0f};
    bool enabled = false;
};

// 9.7.1절·12.2.3절: 천 설정과 공기 입력으로 속도장 값을 만든다. 계수의 weights는 field 배열을
// 가리키므로 field가 살아 있는 동안만 쓴다.
ROCKS_CLOTH_API ClothVelocityFieldValues MakeClothVelocityFieldValues(
    const ClothVelocityField& field, const ClothConfig& config, const ClothAirInput& air) noexcept;

// 9.7.3절·9.7.4절·12.2.4절: 속도장이 켜져 있으면 substep 시작 x·v로 요소 힘을 계산하고 LOD 입자마다
// 가속도(ClothBaseAcceleration(gravity, fictitious, wind) + 요소 번호 순 invM × 힘)를
// lod.velocityField.accelerations에 쓴 뒤 참을 돌려준다. 꺼져 있으면 아무것도 쓰지 않고 거짓이다.
ROCKS_CLOTH_API bool UpdateVelocityFieldAccelerations(const ClothSolverState& state,
                                                      ClothSolverLod& lod,
                                                      const ClothVelocityFieldValues& values,
                                                      const Vec3& gravity,
                                                      const ClothFictitiousForce& fictitious = {},
                                                      const ClothPointWind& wind = {}) noexcept;

// 11.2.3절: 충돌 원천으로 천 형상 목록을 만든다(UE FLODData::Add). scale3D는 AddCloth frame
// componentToWorld의 scale, solverScale은 solver 공간 배율이다. 비균등 scale이면 Warning 한 번.
// convex 형상의 자료는 convexes에 둔다(11.5.9절 — 형상의 convex 번호). 연결 번호가 범위 밖이거나
// 같은 구이거나 두 구의 body가 다르면 InvalidArgument다.
ROCKS_CLOTH_API Result<void>
BuildClothCollisionShapes(const ClothCollisionData& collision, const Vec3d& scale3D,
                          double solverScale, Array<ClothCollisionShape>& out,
                          Array<cloth_convex::ClothConvexFaces>& convexes) noexcept;

// 11.7.1절 검사: 외부 목록의 연결 번호가 범위 안이고 서로 다르며(body는 보지 않는다),
// 구·상자·convex 값이 유한하고 상자 회전이 단위인가다.
ROCKS_CLOTH_API bool ValidExternalCollisions(const ClothCollisionData& external) noexcept;

// 11.7.2절: 외부 목록으로 외부 형상 목록을 만든다(배율 1 × (1 / solverScale), 모든 본 번호 −1,
// 비균등 scale Warning 없음). 연결 번호가 범위 밖이거나 같은 구면 InvalidArgument다.
ROCKS_CLOTH_API Result<void>
BuildClothExternalShapes(const ClothCollisionData& external, double solverScale,
                         Array<ClothCollisionShape>& out,
                         Array<cloth_convex::ClothConvexFaces>& convexes) noexcept;

// x86 cvtss2si·cvtps2dq 규칙의 float → int32다(짝수 반올림, 범위 밖·NaN은 INT32_MIN —
// 12.3.3절 4).
int32 ClothSseRoundToInt32(float value) noexcept;

// 12.3.3절 4: UE CellIdxForPoint(float) 성분 하나의 칸 번호다. t = position / cellSize,
// u = t + (t − 0.5f)를 x86 cvtps2dq 규칙(짝수 반올림, 범위 밖·NaN은 INT32_MIN)으로 바꾼 뒤 >>
// 1이다.
ROCKS_CLOTH_API int32 ClothSelfCollisionCell(float position, float cellSize) noexcept;

// 12.3.3절 5: UE FHashIndex::GetTypeHash(x, y, z, LOD −1)다(int32 wrap 곱의 xor — 버킷은
// & (크기 − 1)).
ROCKS_CLOTH_API uint32 ClothSelfCollisionHash(int32 x, int32 y, int32 z) noexcept;

// 12.3.1절·12.3.6절: 켜진 LOD(useSelfCollisionSpheres ∧ ¬useSelfCollisions ∧ 집합이 비지 않음)의
// 구 자료(항목 입자 번호, 칸·사슬·버킷, 쌍 목록 처음 용량 3 × 항목)를 잡고 반경을 정한다. 실패는
// 할당 오류다.
ROCKS_CLOTH_API Result<void> BuildLodSelfCollisionSpheres(ClothSolverLod& lod,
                                                          const ClothConfig& config,
                                                          const ClothSimMesh& mesh) noexcept;

// 12.3.3절: substep init — 쌍 목록을 비우고 x로 점 공간 해시를 만들어 쌍을 찾는다(단일 스레드
// 차례 — CXD10). stiffness는 Clamp(설정, 0, 1)다. 쌍 목록을 늘리지 못하면 OutOfMemory이고 목록은
// 찾은 앞부분이 남는다(부르는 쪽이 비운다 — CXD26).
ROCKS_CLOTH_API Result<void> InitSelfCollisionSpheres(const ClothSolverState& state,
                                                      ClothSelfCollisionSpheres& spheres,
                                                      float stiffness) noexcept;

// 12.3.4절: 충돌 뒤 규칙 — 쌍 차례로 겹친 두 입자의 p를 밀어낸다(Gauss-Seidel).
ROCKS_CLOTH_API void ApplySelfCollisionSpheres(ClothSolverState& state,
                                               const ClothSelfCollisionSpheres& spheres,
                                               float stiffness) noexcept;

// 12.4.4절 2: UE Windows SSE FMath::FloorToInt32(F) = cvtss2si(F + F − 0.5f) >> 1,
// CeilToInt32(F) = −(cvtss2si(−0.5f − (F + F)) >> 1)다.
ROCKS_CLOTH_API int32 ClothSseFloorToInt32(float value) noexcept;
ROCKS_CLOTH_API int32 ClothSseCeilToInt32(float value) noexcept;

// 12.4.4절 2: UE THierarchicalSpatialHash::LodForCellSize(float)·CellSizeForLod다.
ROCKS_CLOTH_API int32 ClothCollisionSpringLod(float cellSize) noexcept;
ROCKS_CLOTH_API float ClothCollisionSpringCellSize(int32 lod) noexcept;

// 12.4.4절 4: UE FHashIndex::GetTypeHash(x, y, z, lod)다(int32 wrap 곱의 xor).
ROCKS_CLOTH_API uint32 ClothCollisionSpringHash(int32 x, int32 y, int32 z, int32 lod) noexcept;

// 12.4.5절 3: UE FindClosestPointAndBaryOnTriangle(float)다. 삼각형 (p0, p1, p2)에서 point의
// 최근접 점을 돌려주고 무게를 bary에 쓴다(퇴화 삼각형은 가장 긴 변·점으로).
ROCKS_CLOTH_API Vec3 ClothClosestPointOnTriangle(const Vec3& p0, const Vec3& p1, const Vec3& p2,
                                                 const Vec3& point, Vec3& bary) noexcept;

// 12.4.1절·12.4.3절·12.4.8절: useSelfCollisions LOD의 collision spring 자료(동적 부분 메시·동적
// 정점·이웃 끔 목록·해시·질의·제약 버퍼)를 잡고 두께·마찰을 정한다. lod 구간의 invM(시작 pose)을
// 읽는다. 실패는 할당 오류다.
ROCKS_CLOTH_API Result<void> BuildLodCollisionSprings(const ClothSolverState& state,
                                                      ClothSolverLod& lod,
                                                      const ClothConfig& config,
                                                      Allocator& allocator) noexcept;

// 12.4.4절·12.4.5절·12.5.2절: substep init — x로 동적 삼각형 계층 공간 해시를 만들고, 엉킴 풀기가
// 켜졌으면 교차를 분석한 뒤(12.5.4절–12.5.7절), 동적 정점마다 제약을 찾는다(GIA 갈래 포함 —
// 12.5.8절, 단일 스레드 차례 — CXD10). lodOffset·lodCount는 LOD 입자 구간이다. 교차 수 버퍼
// 늘리기가 실패하면 그 substep은 엉킴 풀기 없이 제약을 찾고 OutOfMemory를 돌려준다(CXD29).
ROCKS_CLOTH_API Result<void> InitCollisionSprings(const ClothSolverState& state,
                                                  ClothCollisionSprings& springs,
                                                  ClothSelfIntersections& intersections,
                                                  uint32 lodOffset, uint32 lodCount) noexcept;

// 12.5.4절 3: 질의 상자와 겹치고 가장자리 (v0, v1)과 꼭짓점을 나누지 않는 동적 삼각형을
// springs.candidates에 붙인다(첫 자리 유지 — UE FindAllIntersections). 붙인 수를 돌려준다.
usize FindCollisionSpringEdgeCandidates(ClothCollisionSprings& springs, uint32 v0, uint32 v1,
                                        const Vec3& queryMin, const Vec3& queryMax) noexcept;

// 12.5.6절: UE FGIAColor 판정이다(윤곽 번호 bit·색 bit).
inline bool ClothGiaIsLoop(uint32 contours, uint32 colors) noexcept {
    return (contours & 1u) != 0 && (colors & 1u) != 0;
}

inline bool ClothGiaIsBoundary(uint32 contours, uint32 colors) noexcept {
    return (contours & 1u) != 0 && (colors & 1u) == 0;
}

// 같은 윤곽 번호(번호 0 제외)에서 색이 갈리면 참이다(UE ShouldFlipNormal).
inline bool ClothGiaShouldFlip(uint32 contours0, uint32 colors0, uint32 contours1,
                               uint32 colors1) noexcept {
    return ((colors0 ^ colors1) & (contours0 & contours1 & ~1u)) != 0;
}

// 12.5.4절: UE TTriangle::LineIntersection(float — 평행 허용치 1e-8, 무게 허용치 0)이다. 선분
// (start, end)가 삼각형 (a, b, c)를 지나면 참이고 coordinates에 (선분 비율 s, 면 무게 u, v)를
// 쓴다. 외적 하나는 UE처럼 double로 계산해 float로 줄인다.
ROCKS_CLOTH_API bool ClothLineIntersection(const Vec3& start, const Vec3& end, const Vec3& a,
                                           const Vec3& b, const Vec3& c,
                                           Vec3& coordinates) noexcept;

// 12.5.1절·12.5.3절·12.5.12절: useSelfCollisions ∧ useSelfIntersections LOD(동적 삼각형 있음)의
// 위상 표·색·채우기 버퍼와 교차 수 버퍼(용량 3 × 가장자리)를 잡는다. BuildLodCollisionSprings
// 뒤에 부른다. 비다양체 가장자리는 Warning 한 번이다(CXD30). 실패는 할당 오류다.
ROCKS_CLOTH_API Result<void> BuildLodSelfIntersections(ClothSolverLod& lod,
                                                       const ClothConfig& config,
                                                       Allocator& allocator) noexcept;

// 12.5.4절–12.5.7절: 색을 0으로 하고 x로 교차를 찾아 윤곽을 만들고 채운 뒤 윤곽 최소화 목록을
// 만든다. springs 해시가 이번 x로 만들어져 있어야 한다. 교차가 용량을 넘으면 늘리고, 늘리기가
// 실패하면 교차·목록을 비우고 OutOfMemory다(CXD29).
Result<void> AnalyzeSelfIntersections(const ClothSolverState& state, ClothCollisionSprings& springs,
                                      ClothSelfIntersections& intersections, uint32 lodOffset,
                                      uint32 lodCount) noexcept;

// 12.5.9절: init 적용 — 윤곽 최소화 목록 차례로 가장자리 꼭짓점에 Δ를 더하고 면 꼭짓점에서 뺀다
// (invM > 0만). maxDelta는 frame triangleIntersectionMaxDelta다.
ROCKS_CLOTH_API void ApplySelfIntersections(ClothSolverState& state,
                                            const ClothSelfIntersections& intersections,
                                            float maxDelta) noexcept;

// 12.4.6절: 충돌 뒤 규칙 — 제약 차례로 입자를 삼각형 면에서 두께만큼 밀어낸다(마찰 포함,
// Gauss-Seidel).
ROCKS_CLOTH_API void ApplyCollisionSprings(ClothSolverState& state,
                                           const ClothCollisionSprings& springs) noexcept;

} // namespace rocks::cloth_solver
