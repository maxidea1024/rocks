#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <World/Physics/BodyShapeElement.h>
#include <World/SceneComponent.h>

namespace rocks {

class Package;

// StaticMeshComponent의 로드 사본이다(Docs/Design/EngineRuntime 30.3·33.5절). 메시 에셋에서 값만
// 복사하고 에셋 객체를 쥐지 않는다(Registry 수명이 다르다 — ERD61). 시스템마다 자기 몫 필드를
// 더한다(물리 충돌 — PhysicsModule PH6c2, 렌더 메시 데이터·섹션 머티리얼 — RenderBase RS0b).
//
// 사용 예(로드 통지 — 에셋 범위 안에서 채우고, 범위를 나와 컴포넌트에 넣는다):
//   StaticMeshLoadInfo info(*ready.allocator);
//   if (ReadStaticMeshLoadInfo(mesh, &package, info)) { ... }  // 다음에 World::With 안에서
//   // ApplyLoadedMeshInfo로 넣는다.
struct StaticMeshLoadInfo {
    explicit StaticMeshLoadInfo(Allocator& allocator) noexcept
        : collisionElements(allocator), defaultCollision(allocator) {
    }

    // 값을 비운다(할당기는 그대로).
    void Reset() noexcept {
        bounds = ComponentBounds{};
        materialSlotCount = 0;
        collisionElements.Clear();
        complexity = CollisionComplexity::Default;
        deferredConvexes = 0;
        deferredCylinders = 0;
        defaultCollision.Reset();
    }

    // 메시 지역 공간의 확장 bounds다(UE GetBounds = ExtendedBounds — 원점·extent·반지름, cm).
    ComponentBounds bounds{};
    // 메시 머티리얼 슬롯 수다.
    usize materialSlotCount = 0;

    // ---- 물리 몫(PhysicsModule 7.1.26절) ----
    // 단순 충돌 원소다(scale 전 cm, 메시 공간). UE CreateGeometry 순서(구·상자·캡슐·테이퍼드
    // 캡슐·convex)이고 이 순서가 원소 번호다. convex 점은 원소 transform을 구운 메시 공간이다.
    Array<BodyShapeElement> collisionElements;
    // 메시의 단순·복잡 충돌 쓰임이다(삼각형 메시가 오는 PH6d가 읽는다).
    CollisionComplexity complexity = CollisionComplexity::Default;
    // 아직 원소로 만들지 않는 형상 수다(convex — Release 구성은 쿠킹 형상 PH6e 전까지, 실린더 —
    // CY2). 넣은 뒤 Warning을 남긴다.
    usize deferredConvexes = 0;
    usize deferredCylinders = 0;
    // 메시 기본 충돌 값이다(PhysicsModule 7.1.28절 — useDefaultCollision 컴포넌트가 쓴다).
    BodyCollisionDefaults defaultCollision;
};

// mesh에서 사본을 채운다(30.3절 — StaticMeshExtendedBounds와 슬롯 수, PhysicsModule 7.1.26·7.1.27절
// — 단순 충돌 원소). 에셋 Registry 접근 범위 안에서 부른다. package는 mesh의 outermost
// Package다(convex 점 bulk를 읽는다 — convex가 없으면 nullptr이어도 된다). 시스템별 채우기를 차례로
// 부르는 한 자리다(33.5절). 오류: convex가 있는데 package가 없음(InvalidArgument), convex bulk
// 손상(LoadConvexGeometry의 오류), 할당 실패(out은 채우던 중일 수 있다 — 버린다).
ROCKS_WORLDINTEGRATION_API Result<void> ReadStaticMeshLoadInfo(const StaticMesh& mesh,
                                                               const Package* package,
                                                               StaticMeshLoadInfo& out) noexcept;

} // namespace rocks
