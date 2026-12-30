#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <RenderData/RenderMeshDesc.h>

// 광선 추적 장면 self-test의 메시와 CPU 추적이다(Docs/Design/RayScene 6장). GPU 쪽 코드를 쓰지 않고
// 식으로 다시 계산한다.
namespace sandbox {

// 시험 메시 하나다. 삼각형의 앞면은 바깥을 본다(cross(p2 - p0, p1 - p0)이 바깥 법선).
//
// 사용 예:
//   RayTestMesh mesh(allocator);
//   ok = mesh.BuildBox(Vec3d(50.0, 30.0, 10.0));
struct RayTestMesh {
    explicit RayTestMesh(rocks::Allocator& allocator) noexcept
        : positions(allocator), indices(allocator), sections(allocator) {
    }

    // 상자다. 구획 넷에 삼각형 4·0·4·4개를 담는다(둘째는 빈 구획).
    bool BuildBox(const rocks::Vec3d& halfExtent) noexcept;
    // 구획 하나인 구다(위도 rings칸, 경도 rings × 2칸).
    bool BuildSphere(double radius, rocks::uint32 rings) noexcept;
    // +Z를 보는 사각형이다.
    bool BuildPlane(double halfSide) noexcept;

    rocks::uint32 TriangleCount() const noexcept {
        return static_cast<rocks::uint32>(indices.Size() / 3);
    }

    rocks::Array<rocks::Vec3> positions;
    rocks::Array<rocks::uint32> indices;
    rocks::Array<rocks::render::RenderMeshSection> sections;
    rocks::Vec3d half;

private:
    bool AddTriangle(rocks::uint32 a, rocks::uint32 b, rocks::uint32 c,
                     const rocks::Vec3d& outward) noexcept;
};

inline constexpr rocks::uint32 RayTestMaxSections = 4;

// 장면에 놓은 메시다.
struct RayTestInstance {
    const RayTestMesh* mesh = nullptr;
    rocks::Mat4d localToWorld;
    // 구획마다의 RayGeometry* flag다.
    rocks::uint32 sectionFlags[RayTestMaxSections] = {};
    bool castsShadow = true;
    // 거짓이면 광선 추적 장면에 없어야 한다.
    bool traced = true;
    // GPU가 돌려줄 GPU Scene 행과, 삼각형 테이블에서 메시의 첫 삼각형이다.
    rocks::uint32 gpuRow = 0;
    rocks::uint32 firstTriangle = 0;
};

struct RayTestRay {
    rocks::Vec3d start;
    rocks::Vec3d direction;
    double minimum = 0.0;
    double maximum = 0.0;
    // RayMask*의 조합과, 뒷면을 버리는가(RAY_FLAG_CULL_BACK_FACING_TRIANGLES)다.
    rocks::uint32 mask = 0;
    bool cullsBackFaces = false;
};

struct RayTestHit {
    bool found = false;
    bool frontFace = false;
    // 삼각형의 모서리, 광선의 끝, 다른 면과의 겹침에 가까워 장치마다 답이 다를 수 있다.
    bool ambiguous = false;
    double distance = 0.0;
    rocks::uint32 gpuRow = 0;
    rocks::uint32 triangle = 0;
    rocks::uint32 section = 0;
    rocks::uint32 flags = 0;
    rocks::Vec3d normal;
    double weight1 = 0.0;
    double weight2 = 0.0;
};

// 광선이 처음 맞는 삼각형을 모두 훑어 찾는다.
RayTestHit TraceRayTestScene(rocks::Span<const RayTestInstance> instances,
                             const RayTestRay& ray) noexcept;

} // namespace sandbox
