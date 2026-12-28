#pragma once

#include <AssetCooker/CookProcessor.h>
#include <Collision/BodyCollisionDefaults.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Shapes.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <PhysicsAssets/SimpleCollision.h>
#include <World/Physics/ConvexHullPoints.h>
#include <World/Physics/TriangleMeshData.h>

// 에디터 정적 메시의 충돌 소스를 쿠킹 중에 만든다(Docs/Design/EngineRuntime 46.6절). 에디터 메시
// 패키지에는 렌더 데이터가 없어 상자와 충돌 삼각형을 읽을 수 없다. 정적 메시 쿠킹 처리기와 같은
// 입력 선택과 빌드를 쓰므로, 결과는 쿠킹한 메시를 실행 중에 읽은 값과 같다. 메시의 충돌을 고쳐 자기
// 행에 굽는 쿠커(휘는 메시)가 쓴다.
//
// 사용 예:
//   StaticMeshCollisionBuild built(allocator);
//   if (auto made = BuildStaticMeshCollision(context, mesh, built); !made) { return made; }
//   if (built.triangles) { ... }
namespace rocks {

class NuggetKeyWriter;

struct StaticMeshCollisionBuild {
    explicit StaticMeshCollisionBuild(Allocator& allocator) noexcept
        : simpleCollision(allocator), convexes(allocator), defaultCollision(allocator) {
    }

    // LOD 0의 상자와 반지름이다(쿠킹한 메시의 renderData.box와 sphereRadius).
    Box<double> box{};
    double sphereRadius = 0.0;
    // 단순 충돌의 사본이다. convex의 bulk 참조는 메시 패키지 것이므로 convexes를 쓴다.
    SimpleCollision simpleCollision;
    // convex마다 원소 transform을 구운 점이다(BakeConvexPoints). 수는 simpleCollision.convexes와
    // 같다.
    Array<SharedPtr<ConvexHullPoints>> convexes;
    // 충돌 LOD의 삼각형과 머티리얼 슬롯이다. 복잡 충돌 메시가 있으면 그 메시의 것이다. 복잡 충돌을
    // 쓰지 않거나 충돌을 켠 섹션이 없으면 null이다.
    SharedPtr<TriangleMeshData> triangles;
    BodyCollisionDefaults defaultCollision;
};

// mesh 패키지를 context.dependencies로 열어 충돌 소스를 out에 만든다. out은 새 객체여야 한다.
// 부르는 쪽은 다른 Registry의 접근 범위 안에 있어도 된다(안에서 context.access 범위를 연다).
// 오류(진단은 context.failure, related = 원인 메시): dependencies나 bulk 저장소가 없거나 열 수 없음
// MissingDependency, 정적 메시가 아님 TypeMismatch, 소스 LOD가 없거나 읽지 못함 InvalidSource, LOD
// 수 초과 InvalidSetting, 빌드 오류, 할당 실패.
ROCKS_MESHTOOLS_API Result<void> BuildStaticMeshCollision(CookContext& context, AssetId mesh,
                                                          StaticMeshCollisionBuild& out) noexcept;

// BuildStaticMeshCollision의 결과를 바꾸는 빌드 판을 모두 키에 쓴다. 결과를 구워 담는 쿠커의 키가
// 메시의 지문과 함께 담는다.
ROCKS_MESHTOOLS_API void WriteStaticMeshCollisionBuildKey(NuggetKeyWriter& writer) noexcept;

} // namespace rocks
