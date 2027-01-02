#pragma once

#include <Collision/BodyMaterial.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Shapes.h>
#include <Core/Result.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <WorldIntegration/Physics/ClothEnvironmentGeometry.h>
#include <World/Physics/BodyShapeElement.h>
#include <World/Physics/TriangleMaterialMask.h>
#include <World/Physics/TriangleUvData.h>
#include <World/SceneComponent.h>
#include <WorldIntegration/Components/StaticMeshSocketInfo.h>
#include <WorldIntegration/Components/TriangleMeshDeferral.h>

namespace rocks {

class NamePool;
class Package;

// StaticMeshComponent의 로드 사본이다(Docs/Design/EngineRuntime 30.3·33.5절). 메시 에셋에서 값만
// 복사하고 에셋 객체를 쥐지 않는다(Registry 수명이 다르다 — ERD61). 시스템마다 자기 몫 필드를
// 더한다(물리 충돌 — PhysicsModule PH6c2, 렌더 메시 데이터·섹션 머티리얼 — RenderBase RS0b).
// 같은 메시 객체를 읽은 컴포넌트들은 읽은 사본 하나를 나누고(33.5절 공유 값, ERD81), 넣을 때
// 배열은 복사하지만 SharedPtr 원천(convex 점·삼각형)은 포인터를 나눈다 — 원천은 만든 뒤 바꾸지
// 않는다(PhysicsModule 7.1.30절 PH6e2).
//
// 공유 사본에는 메시 객체마다 정해지는 바꾸지 않는 값만 둔다. 컴포넌트별 몫(lease 복제본·바뀌는
// 렌더 상태)은 ApplyLoadedMeshInfo나 컴포넌트 쪽에서 만든다(33.5절 — 공유 사본은 loader가 쥐고
// 여러 컴포넌트가 읽는다).
//
// 사용 예(로드 통지 — 공유 사본을 찾고, 없으면 에셋 범위 안에서 읽어 넣고, 범위를 나와 컴포넌트에
// 넣는다):
//   auto shared = ready.loader->FindShared<SharedStaticMeshLoadInfo>(ready);
//   // 없으면: ReadStaticMeshLoadInfo(mesh, &package, made->info) 뒤 AddShared(ready, made)
//   // 다음에 World::With 안에서 ApplyLoadedMeshInfo(ready.asset, shared->info).
struct StaticMeshLoadInfo {
    explicit StaticMeshLoadInfo(Allocator& allocator) noexcept
        : collisionElements(allocator), defaultCollision(allocator), slotMaterials(allocator),
          slotMasks(allocator), renderSlotMaterials(allocator), lodScreenSizes(allocator) {
    }

    // 값을 비운다(할당기는 그대로).
    void Reset() noexcept {
        bounds = ComponentBounds{};
        sourceBounds = ComponentBounds{};
        materialSlotCount = 0;
        collisionElements.Clear();
        complexity = CollisionComplexity::Default;
        deferredConvexes = 0;
        triangles.Reset();
        cookedTriangles.Reset();
        triangleUvs.Reset();
        deferredTriangles = TriangleMeshDeferral::None;
        doubleSidedGeometry = false;
        defaultCollision.Reset();
        bodyMaterial = BodyMaterial{};
        slotMaterials.Clear();
        slotMasks.Clear();
        renderSlotMaterials.Clear();
        distanceFieldSelfShadowBias = 0.0f;
        renderLodCount = 0;
        lodScreenSizes.Clear();
        firstLodWithData = 0;
        minLod = 0;
        hasPolyte = false;
        clothEnvironment.Reset();
        sockets.Reset();
    }

    // 메시 지역 공간의 확장 bounds다(UE GetBounds = ExtendedBounds — 원점·extent·반지름, cm).
    ComponentBounds bounds{};
    // 에셋의 bounds 확장을 더하지 않은 LOD 0의 상자다(UE LODResources[0].SourceMeshBounds). 메시를
    // 길이에 맞춰 놓는 계산이 쓴다: 확장한 상자로 맞추면 이웃 메시와 틈이 벌어진다(Docs/Design/
    // EngineRuntime 46.3절).
    ComponentBounds sourceBounds{};
    // 메시 머티리얼 슬롯 수다.
    usize materialSlotCount = 0;

    // ---- 물리 몫(PhysicsModule 7.1.26절) ----
    // 단순 충돌 원소다(scale 전 cm, 메시 공간). UE CreateGeometry 순서(구·상자·캡슐·테이퍼드
    // 캡슐·원기둥(Rocks 추가 — CylinderShape 4.5절)·convex)이고 이 순서가 원소 번호다. convex 점은
    // 원소 transform을 구운 메시 공간이다.
    Array<BodyShapeElement> collisionElements;
    // 메시의 단순·복잡 충돌 쓰임이다(컴포넌트가 원소 질의 역할을 정한다 — 7.1.29절 PH6d1b).
    CollisionComplexity complexity = CollisionComplexity::Default;
    // complex 충돌 삼각형이다(메시 공간 cm, 기하 앞면 순서 — 7.1.29절 PH6d1b). 없으면 비어 있다.
    SharedPtr<TriangleMeshData> triangles;
    // complex 충돌 쿠킹 메시다(쿠킹 패키지 — 7.1.30절 PH6e3b). 있으면 삼각형이
    // 없어도(Release·스트리밍 LOD·stream 없는 LOD) 메시 원소를 만든다.
    SharedPtr<CookedShape> cookedTriangles;
    // complex 충돌 삼각형의 모서리 UV다(PhysicsModule 14.6절). 물리 재질 마스크를 쓰지 않는 메시나
    // UV가 없는 메시면 비어 있다.
    SharedPtr<const TriangleUvData> triangleUvs;
    // 삼각형을 미룬 이유다(None이면 미루지 않았다).
    TriangleMeshDeferral deferredTriangles = TriangleMeshDeferral::None;
    // 삼각형을 양면으로 다룬다(StaticMesh doubleSidedGeometry — 7.1.29절 PH6d2).
    bool doubleSidedGeometry = false;
    // 원소로 만들지 않은 convex 수다(Release 구성에서 쿠킹 형상이 없는 것 — 7.1.30절 PH6e3b). 넣은
    // 뒤 Warning을 남긴다.
    usize deferredConvexes = 0;
    // 메시 기본 충돌 값이다(PhysicsModule 7.1.28절 — useDefaultCollision 컴포넌트가 쓴다).
    BodyCollisionDefaults defaultCollision;
    // 메시 물리 재질 값이다(StaticMesh physicalMaterial — UE BodySetup PhysMaterial, PhysicsModule
    // 7.1.31절 PH7a2). 재질이 없거나 쓸 수 없으면 기본 재질(source null)이다.
    BodyMaterial bodyMaterial;
    // 메시 슬롯마다 슬롯 머티리얼 사슬의 물리 재질 값이다(PhysicsModule 7.1.32절 PH7b1b — 머티리얼·
    // 물리 재질이 없거나 쓸 수 없으면 기본 재질). 길이는 materialSlotCount다.
    Array<BodyMaterial> slotMaterials;
    // 메시 슬롯마다 슬롯 머티리얼의 물리 재질 마스크다(PhysicsModule 14.8절). 마스크가 없거나 이
    // 메시의 UV로 쓸 수 없는 슬롯은 null이고, 모두 null이면 비어 있다.
    Array<SharedPtr<const TriangleMaterialMask>> slotMasks;

    // ---- 렌더 몫(Docs/Design/Renderer 23.7절 RS0b4b) ----
    // 메시 슬롯마다 슬롯 머티리얼 에셋 id다(비면 null — 엔진 기본 머티리얼). 길이는
    // materialSlotCount다.
    Array<AssetId> renderSlotMaterials;
    // 메시의 거리장 자기 그림자 거리(cm — Docs/Design/Renderer 37.5i절)다. 0 이상이다.
    float distanceFieldSelfShadowBias = 0.0f;
    // 렌더 LOD 수다(StaticMeshComponent::RenderLod가 고정 LOD를 이 수로 자른다 — MeshEditor 13.3절
    // MXR17).
    uint32 renderLodCount = 0;
    // LOD마다의 화면 크기 문턱이다(StaticMeshRenderLod::screenSize — EngineRuntime 30.9절). 길이는
    // renderLodCount이거나 0이다. 비면 화면 크기로 LOD를 고르지 않는다.
    Array<float> lodScreenSizes;
    // 정점이 있는 첫 LOD다(없으면 마지막 LOD).
    uint32 firstLodWithData = 0;
    // 메시의 최소 LOD다(쿠킹 프로파일의 값).
    int32 minLod = 0;
    // Polyte 자료가 있다. LOD 0에만 있으므로 화면 크기로 LOD를 고르지 않는다. 휘는 메시는 culling
    // 값을 계산한다(Docs/Design/Renderer 56.10.1절).
    bool hasPolyte = false;

    // ---- 천 몫(Docs/Design/ClothSimulation 13.4.7절 CXD43) ----
    // 천 환경 충돌 입력이다(단순 충돌 사본·convex 캐시). 컴포넌트는 포인터를 나눈다(할당기가
    // 다르면 깊게 복사한다 — 삼각형 원천과 같은 규칙).
    SharedPtr<const ClothEnvironmentGeometry> clothEnvironment;

    // 메시 소켓이다(30.3.1절). 소켓이 없으면 null이다. 컴포넌트는 포인터를 나눈다(할당기가 다르면
    // 깊게 복사한다).
    SharedPtr<const StaticMeshSocketSet> sockets;
};

// 메시 상자를 컴포넌트가 쓰는 bounds로 바꾼다. 로드 사본과 쿠커가 같은 값을 얻는다(휘는 메시의
// 쿠킹한 충돌이 상자 값의 해시를 대조한다 — Docs/Design/EngineRuntime 46.6절).
ROCKS_WORLDINTEGRATION_API ComponentBounds StaticMeshComponentBounds(const Box<double>& box,
                                                                     double sphereRadius) noexcept;

// mesh에서 사본을 채운다(30.3절 — StaticMeshExtendedBounds와 슬롯 수, PhysicsModule 7.1.26·7.1.27절
// — 단순 충돌 원소, 7.1.29절 PH6d1b — 충돌 LOD 삼각형). 에셋 Registry 접근 범위 안에서 부른다.
// package는 mesh의 outermost Package다(convex 점·렌더 LOD bulk를 읽는다 — 읽을 bulk가 없으면
// nullptr이어도 된다). 시스템별 채우기를 차례로 부르는 한 자리다(33.5절). 오류: 읽을 bulk가 있는데
// package가 없음(InvalidArgument), convex bulk 손상(LoadConvexGeometry의 오류), 렌더 데이터·index
// 손상(ValidateStaticMeshRenderData·ValidateStaticMeshIndices의 오류), bulk를 못 읽음
// (Package::BulkBytes의 오류 — 스트리밍 bulk는 오류가 아니라 미룸), 할당 실패(out은 채우던 중일 수
// 있다 — 버린다).
ROCKS_WORLDINTEGRATION_API Result<void> ReadStaticMeshLoadInfo(const StaticMesh& mesh,
                                                               const Package* package,
                                                               StaticMeshLoadInfo& out) noexcept;

// mesh의 소켓을 out.sockets에 읽는다(30.3.1절). names는 mesh를 읽은 Registry의 이름 pool이다.
// ReadStaticMeshLoadInfo가 out을 비우므로 그 뒤에 부른다. 오류: 유한하지 않은
// 소켓 변환(CorruptData), pool에 없는 이름, 할당 실패. 실패하면 소켓이 없는 것으로 남는다.
ROCKS_WORLDINTEGRATION_API Result<void>
ReadStaticMeshSockets(const StaticMesh& mesh, NamePool& names, StaticMeshLoadInfo& out) noexcept;

// 소켓 사본을 target에 넣는다. source가 allocator 것이면 나누고, 아니면 깊게 복사한다. 오류: 할당
// 실패.
Result<void> ShareOrCopySockets(const SharedPtr<const StaticMeshSocketSet>& source,
                                Allocator& allocator,
                                SharedPtr<const StaticMeshSocketSet>& target) noexcept;

} // namespace rocks
