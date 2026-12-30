#pragma once

#include <Base/Compiler.h>
#include <Core/Containers/Span.h>
#include <Core/Math/BoxSphereBounds.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Mesh/SkeletalMesh/Clothing/ClothingSimulationView.h>

#include <Cloth/ClothCollisionData.h>
#include <Cloth/ClothResultInput.h>
#include <Cloth/ClothRuntimeSettings.h>
#include <Cloth/ClothSimResult.h>
#include <Cloth/ClothSolverFrame.h>
#include <Cloth/ClothSolverIterations.h>

// 천 PBD solver다(Docs/Design/ClothSimulation 3장·9장 — UE 5.8 Chaos cloth legacy
// FPBDEvolution과 같은 식·순서). 컴포넌트마다 하나이고, 메시의 천 데이터마다 AddCloth로 천을
// 더한다. 천마다 모든 천 LOD의 입자를 만들어 두고, 활성 LOD 하나만 진행한다.
//
// 사용 예:
//   ClothSolver solver(allocator);
//   auto cloth = solver.AddCloth(mesh.clothing[0], frame);    // 모든 LOD를 지금 skin pose로
//   if (!cloth) { ... }
//   (void)solver.SetActiveLod(cloth.Value(), 0);
//   frame.deltaTime = 1.0f / 60.0f;
//   if (auto stepped = solver.Step(frame); !stepped) { ... }
//   Span<const Vec3> positions = solver.Positions(cloth.Value());  // solver 공간
//   ClothSimResult result(allocator);
//   auto written = solver.GetResult(cloth.Value(), resultInput, result);  // 출력 공간
//
// 수명: 더한 천 원본(ClothingData·ClothingSimulationData)은 그 천이 solver에 있는 동안 살아 있어야
// 하고 바뀌면 안 된다(view가 설정·sim 메시·map을 가리킨다).
// 스레드: 한 solver는 한 스레드에서 쓴다.
namespace rocks {

struct ClothSolverState;
struct ClothSolverTestAccess;

class ROCKS_CLOTH_API ClothSolver {
public:
    explicit ClothSolver(Allocator& allocator) noexcept;
    ~ClothSolver() noexcept;

    ClothSolver(const ClothSolver&) = delete;
    ClothSolver& operator=(const ClothSolver&) = delete;
    ClothSolver(ClothSolver&&) = delete;
    ClothSolver& operator=(ClothSolver&&) = delete;

    // 천 하나의 모든 천 LOD를 만든다(9.2.4절): sim 삼각형 목록, frame skin pose의 시작 상태,
    // 질량·고정 입자, 법선. 활성 LOD는 없음(ClothNoLod)으로 시작한다. 천 번호(더한 순서)를
    // 돌려준다. data는 쿠킹·로드 검증을 지난 값이어야 한다. 에셋 ClothingData와 로드 사본
    // ClothingSimulationData를 그대로 넘기면 view로 변환되고, solver는 그 view를 천마다 든다.
    //
    // 첫 천이면 frame의 solver 원점·배율이 solver 공간이 된다(9.8.2절).
    //
    // collision은 천 충돌 원천이다(null이면 충돌 형상 없음 — 11.2.3절). 이 호출 안에서 형상 목록을
    // 만들어 복사하므로 호출이 끝나면 버려도 된다. 형상 배율은 frame componentToWorld scale의 X다
    // (축이 다르면 LogCloth Warning). frame.externalCollisions는 읽지 않는다(첫 Step이 넣는다).
    // 이미 있는 천은 다음 Update 자리에서 외부 충돌 시작 pose를 둔다(UE AddCloth가 외부 범위를
    // 지운다 — 11.7.3절).
    //
    // 오류: 천 LOD가 없거나, frame.boneMatrices 길이 ≤ usedBoneIndices 최대 번호이거나,
    // componentToWorld·solverOrigin·solverScale이 잘못됐거나(IsValid 아님·비유한, 배율 ≤ 1e-8f),
    // boneTransforms 안의 기준 본이 IsValid가 아니거나, 천이 있는 solver와 원점·배율이 다르면
    // InvalidArgument, collision 연결이 범위 밖·같은 구·다른 body면 InvalidArgument, 할당 실패
    // OutOfMemory(실패하면 solver는 더하기 전 그대로다).
    Result<uint32> AddCloth(const ClothingSimulationView& data, const ClothSolverFrame& frame,
                            const ClothCollisionData* collision = nullptr) noexcept;

    // 다음 Step에서 진행할 천 LOD다. ClothNoLod면 그 천을 진행하지 않는다. 바뀐 LOD는 다음 Step이
    // 그 프레임 skin pose로 reset한다(9.2.5절 2).
    //
    // 오류: 천 번호가 범위 밖이거나 lod가 ClothNoLod도 천 LOD 범위도 아니면 InvalidArgument.
    Result<void> SetActiveLod(uint32 cloth, int32 lod) noexcept;

    // 한 번 진행한다(9.2.5절). deltaTime 0이면 입자는 그대로다. delta 0이고 어느 천의 활성 LOD도
    // 바뀌지 않았으면 검사만 하고 상태를 바꾸지 않는다(UE 진행하지 않는 프레임 — 9.8.3절). 활성
    // LOD를 바꾼 뒤 진행하지 않는 프레임에도 결과를 꺼내려면 delta 0 Step을 부른다(UE Update(0)).
    //
    // delta 0 Step은 frame의 solver 원점·배율을 읽지 않는다.
    //
    // 오류: deltaTime이 음수·비유한이거나, boneMatrices가 어느 천의 usedBoneIndices 최대 번호보다
    // 길지 않거나, componentToWorld나 boneTransforms 안의 기준 본이 IsValid가 아니거나, delta >
    // 0인데 solverOrigin·solverScale이 잘못됐거나 천이 있는 solver와 배율이 다르거나(배율은 solver
    // 수명 동안 상수), teleportMode가 범위 밖이거나 velocityScale·maxRelativeVelocity가 음수·
    // 비유한이거나, externalCollisions가 잘못됐으면(연결 번호 범위 밖·같은 구, 비유한 값, 단위가
    // 아닌 상자 회전 — 11.7.1절) InvalidArgument. 외부 형상 목록을 만들 때의 할당 실패는
    // OutOfMemory다. 위 오류면 아무것도 바꾸지 않는다.
    //
    // 예외: 자기 충돌 구의 겹친 쌍 목록을 진행 중에 늘리지 못하면 그 substep은 구 반발 없이
    // 진행하고, Step을 끝까지 마친 뒤 OutOfMemory를 돌려준다. 이때 상태와 결과는 이번 Step만큼
    // 진행한 값이다(12.3.6절 — CXD26). 다음 Step은 다시 늘리기를 시도한다.
    //
    // 외부 충돌(frame.externalCollisions)은 Update 자리마다 다시 넣는다. 형상 수가 바뀌었거나 앞
    // Step 뒤에 AddCloth가 있었으면 그 천의 외부 충돌 시작 pose를 둔다(UE와 같다 — 수가 같고
    // 형상만 다르면 두지 않는다).
    Result<void> Step(const ClothSolverFrame& frame) noexcept;

    // 천 하나의 출력 공간 결과를 out에 쓴다(9.8.4절 — UE AppendSimulationData). 위치는 시뮬레이션
    // 때의 기준 본 공간이고 법선은 뒤집혀 있다(mirrored면 한 번 더). 진행한 LOD가 없으면 out을
    // 비우고 거짓이다.
    //
    // 오류: 활성 LOD를 바꾸고 아직 Step하지 않았으면 NotReady(delta 0 Step을 먼저 부른다). 천
    // 번호가 범위 밖이거나, 기준 본·leader map 번호가 input 범위 밖이거나(CXD25),
    // input.componentToWorld· 기준 본 transform이 IsValid가 아니면 InvalidArgument, 할당 실패
    // OutOfMemory. 오류면 out은 비어 있다.
    Result<bool> GetResult(uint32 cloth, const ClothResultInput& input,
                           ClothSimResult& out) const noexcept;

    // 천 수다.
    uint32 ClothCount() const noexcept;

    // 지난 Step이 진행한 LOD 입자(모든 천, 고정 입자 포함)의 월드 bounds다(UE
    // FClothingSimulationSolver::CalculateBounds legacy 갈래 — 13.3.10절). solver 공간 위치 x로
    // float 상자를 키우고 중심 c = (max − min) × 0.5 + min, 반지름² = max |x − c|²다. 결과 origin =
    // L + s·c, extent = s·(크기 × 0.5), 반지름 = s·√반지름²다(L·s는 solver 원점·배율). 진행한
    // 입자가 없으면 (L, 0, 0)이다(천이 없으면 L = 0).
    BoxSphereBounds<double> CalculateBounds() const noexcept;

    // 천의 활성 LOD다(없으면 ClothNoLod). 범위 밖 천도 ClothNoLod다.
    int32 ActiveLod(uint32 cloth) const noexcept;

    // 활성 LOD의 solver 공간 입자 위치·법선이다. 활성 LOD가 없거나 범위 밖 천이면 빈 span이다.
    // 다음 Step·AddCloth까지 유효하다.
    Span<const Vec3> Positions(uint32 cloth) const noexcept;
    Span<const Vec3> Normals(uint32 cloth) const noexcept;

    // 활성 LOD의 입자 질량(kg)·역질량(고정이면 0)이다(UE 디버그 그리기 DebugDrawInverseMasses가
    // 읽는 값). 활성 LOD가 없거나 범위 밖 천이면 빈 span이다. 다음 AddCloth까지 유효하다.
    Span<const float> Masses(uint32 cloth) const noexcept;
    Span<const float> InverseMasses(uint32 cloth) const noexcept;

    // 천 LOD lod의 고정(역질량 0)·동적 입자 수다(UE GetNumActiveKinematicParticles·
    // GetNumActiveDynamicParticles — interactor 통계, 13.6.7절). 범위 밖 천·LOD나 ClothNoLod면
    // 0이다. 쿠킹 fixedVertexCount와는 문턱이 달라 다를 수 있다.
    uint32 KinematicParticleCount(uint32 cloth, int32 lod) const noexcept;
    uint32 DynamicParticleCount(uint32 cloth, int32 lod) const noexcept;

    // 천의 실행 중 설정이다(13.6.1절 — AddCloth 때 데이터 설정에서 만든다). 범위 밖 천이면
    // InvalidArgument다.
    Result<ClothRuntimeSettings> RuntimeSettings(uint32 cloth) const noexcept;

    // 천의 실행 중 설정을 통째로 바꾼다(UE interactor가 쓰는 설정 속성). Step 자리 값은 다음
    // Step부터, selfCollisionThickness는 다음 RebuildCloths부터 쓴다. 구속·힘의 있음은 바꾸지
    // 않는다(데이터 설정). 오류: 범위 밖 천이거나 비유한 값이면 InvalidArgument이고 아무것도 바꾸지
    // 않는다.
    Result<void> SetRuntimeSettings(uint32 cloth, const ClothRuntimeSettings& settings) noexcept;

    // 반복 설정이다(13.6.2절). 천이 없으면 기본값(1·10·1)이다. 쓰기는 다음 진행 Step부터이고, 천이
    // 없는 solver에서는 아무것도 안 한다(첫 AddCloth가 데이터 공유 설정으로 정한다).
    ClothSolverIterations Iterations() const noexcept;
    void SetIterations(const ClothSolverIterations& iterations) noexcept;

    // 다음 Step에서 천 하나를 시작 pose로 놓거나(reset) 기준 공간 변화를 모두 옮긴다(teleport — UE
    // FClothingSimulationCloth::Reset·Teleport, 10.2.2절 5). 활성 LOD가 없는 천은 표지가 남는다.
    // 오류: 범위 밖 천이면 InvalidArgument다.
    Result<void> ResetCloth(uint32 cloth) noexcept;
    Result<void> TeleportCloth(uint32 cloth) noexcept;

    // 모든 천을 지우고 같은 데이터로 같은 차례에 다시 더한다(UE RefreshCloths — 13.6.3절).
    // collisions[i]는 천 i의 충돌 원천이다(AddCloth와 같은 뜻, null이면 없음). 시작 pose는
    // frame이고 frame의 solver 원점·배율은 읽지 않는다(지금 값). 실행 중 설정은 잇고 backstop
    // 켜기만 참으로 돌아간다. 다시 더한 천은 활성 LOD가 없다. solver 단위 상태(공간·delta
    // smoothing·시간·반복 설정·마지막 반복 수)는 그대로다.
    //
    // 오류: collisions 길이가 천 수와 다르면 InvalidArgument, 그 밖에는 AddCloth와 같다. 새 상태에
    // 만든 뒤 바꿔 끼우므로 실패하면 solver는 그대로다.
    Result<void> RebuildCloths(const ClothSolverFrame& frame,
                               Span<const ClothCollisionData* const> collisions) noexcept;

    // 마지막으로 진행한 Step의 반복 수·substep 수다(진행하지 않았으면 0 — interactor 통계).
    uint32 LastIterationCount() const noexcept;
    uint32 LastSubstepCount() const noexcept;

    // solver가 마지막 Update 자리에서 쓴 delta(smoothing 뒤, 초)다(UE GetDeltaTime — 10.2.2절).
    // 처음은 1/30이고, LOD가 바뀐 delta 0 Step 뒤에는 0이다. 천이 없으면 1/30이다.
    float LastDeltaTime() const noexcept;

private:
    // 시험이 내부 상태(지난 skin·충돌 변환)를 읽는 통로다(Private/ClothSolverTestAccess.h).
    friend struct ClothSolverTestAccess;

    Allocator* allocator_;
    UniquePtr<ClothSolverState> state_;
};

} // namespace rocks
