#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Mesh/SkeletalMesh/Clothing/ClothingSimulationView.h>

#include <Cloth/ClothRuntimeSettings.h>

#include "ClothCollisionParticles.h"
#include "ClothCollisionShape.h"
#include "ClothConvexBuilder.h"
#include "ClothSolverLod.h"

// solver 안 천 하나다(Docs/Design/ClothSimulation 9.2.1절 — UE FClothingSimulationCloth). 천
// LOD마다 입자 구간을 두고, 활성 LOD 하나만 진행한다.
namespace rocks {

struct ClothSolverCloth {
    explicit ClothSolverCloth(Allocator& allocator) noexcept
        : lods(allocator), collisionShapes(allocator), collisionConvexes(allocator),
          collisionParticles(allocator), externalParticles(allocator) {
    }

    // 천 데이터다(solver보다 오래 산다 — sim 메시·map을 복사하지 않는다).
    ClothingSimulationView data;
    // 실행 중 설정이다(13.6.1절 — 데이터 설정 사본에 interactor 값을 쓴다). Step 자리는 모든 칸을
    // 여기서 읽는다(interactor가 쓰지 않는 칸은 데이터 값 그대로다). 만들기 자리는 데이터 설정을
    // 읽고 자기 충돌 두께만 여기 값이다(구속·힘의 있음은 데이터 설정).
    ClothConfig config;
    // 천 LOD 순서의 LOD들이다.
    Array<ClothSolverLod> lods;
    // 천을 더할 때 만든 충돌 형상 목록이다(11.2.3절 — 모든 천 LOD에 같다).
    Array<ClothCollisionShape> collisionShapes;
    // convex 형상의 평면·면 정점 번호·점이다(11.5.9절 — 형상의 convex 번호로 찾는다).
    Array<cloth_convex::ClothConvexFaces> collisionConvexes;
    // 형상마다 충돌 입자 상태다(11.3절 — 형상 목록과 길이가 같다).
    ClothCollisionParticles collisionParticles;
    // 외부 형상마다 충돌 입자 상태다(11.7.3절 — 외부 형상 목록과 길이가 같아지는 것은 활성 천의
    // Update 자리에서다).
    ClothCollisionParticles externalParticles;
    // 이 천 뒤에 AddCloth가 있어 다음 Update 자리에서 외부 입자 시작 pose를 둘지다(11.7.3절 — UE
    // AddCloth가 외부 범위를 지워 범위 번호가 바뀐다).
    bool externalRangeReset = false;
    // SetActiveLod가 정한 LOD와 지난 Step이 진행한 LOD다. 둘이 다르면 다음 Step이 reset한다.
    int32 activeLod = ClothNoLod;
    int32 steppedLod = ClothNoLod;
    // 이번 Step의 천 중력이다(9.2.6절 끝).
    Vec3 gravity{0.0f, 0.0f, 0.0f};
    // 이번 Step의 frame 메시 배율과 최대 거리 배율이다(9.6.2절).
    float meshScale = 1.0f;
    float maxDistanceScale = 1.0f;
    // tether 배율 표에 쓰는 메시 배율과 마지막으로 확정한 천 설정 tetherScale이다. dirty(아직 확정
    // 안 함 ∨ 확정 값과 다름)인 Update 자리에서 frame 값으로 바꾸고, 확정은 delta > 0 Step에서만
    // 한다(9.6.3절·9.8.3절 — UE dirty 규칙, Update(0)은 dirty를 지우지 않는다).
    float tetherMeshScale = 1.0f;
    ClothWeightedValue confirmedTetherScale{};
    bool tetherScaleConfirmed = false;
    // 시뮬레이션 기준 공간(기준 본 → 월드, scale 1 — UE ReferenceSpaceTransform)이다. Update
    // 자리마다 다시 잡고, 처음 잡기 전에는 항등이다(9.8.3절).
    Transform3d referenceSpace = Transform3d::Identity();
    // 다음 Update 자리에서 시작 pose로 놓을지·기준 공간 변화를 모두 옮길지다(UE bNeedsReset·
    // bNeedsTeleport — 10.2.2절 5). 활성 LOD가 없는 천은 지우지 않는다(10.2.3절 2의 3).
    bool needsReset = false;
    bool needsTeleport = false;
    // 지난 적용 기준 공간 선속도(월드)·각속도(지난 기준 공간)다(UE AppliedReferenceSpaceVelocity·
    // AppliedReferenceSpaceAngularVelocity — 10.2.4절 7, 10.3절).
    Vec3d appliedLinearVelocity{0.0, 0.0, 0.0};
    Vec3d appliedAngularVelocity{0.0, 0.0, 0.0};
    // 이번 Update 자리의 그룹 변환이다(float로 좁힌 값 — UE PreSimulationTransforms, 10.2.4절 10).
    Quat groupRotation = Quat::Identity();
    Vec3 groupTranslation{0.0f, 0.0f, 0.0f};
    // 이번 Update 자리의 가상 각속도와 회전 중심(solver 공간)이다(float — UE
    // FictitiousAngularVelocities·ReferenceSpaceLocations, 10.4.1절). 그 Step의 모든 substep이
    // 쓴다.
    Vec3 fictitiousAngularVelocity{0.0f, 0.0f, 0.0f};
    Vec3 referenceLocation{0.0f, 0.0f, 0.0f};
    // 천 공기 밀도(kg/m³)와 천 바람(m/s, 월드 축 — solver 공간은 회전하지 않는다)이다(UE property
    // FluidDensity·WindVelocity — 12.2.2절). AddCloth 때 UE 설정 변환 값이고 interactor가
    // 바꾼다(13.6.1절).
    float fluidDensity = ClothDefaultFluidDensity;
    Vec3 windVelocity{0.0f, 0.0f, 0.0f};
    // backstop을 거는가다(UE BackstopRadius의 Enabled — 13.6.3절). 더할 때 참이다.
    bool backstopEnabled = true;
};

} // namespace rocks
