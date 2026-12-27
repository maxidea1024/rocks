#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Shapes.h>
#include <Core/Math/Vector3.h>
#include <ProceduralMesh/ProceduralMeshGeometry.h>
#include <ProceduralMesh/ProceduralMeshSection.h>

// 구간을 만들고 넓이와 부피를 재는 시험 도구다(Docs/Design/DynamicMesh 3.7절).
namespace rocks::procedural_mesh_test {

// geometry를 offset만큼 옮겨 section 뒤에 더한다. inverted면 삼각형과 법선을 뒤집는다(안쪽 벽).
bool AppendGeometry(const ProceduralMeshGeometry& geometry, const Vec3& offset, bool inverted,
                    ProceduralMeshSection& section) noexcept;

// 가운데가 center인 상자를 section 뒤에 더한다.
bool AppendBox(const Vec3& center, const Vec3& halfExtent, bool inverted,
               ProceduralMeshSection& section) noexcept;

// 닫힌 메시의 부피다. 앞면이 바깥이면 양수다.
double SignedVolume(const ProceduralMeshSection& section) noexcept;

// 앞면 벡터의 합의 길이(넓이, cm²)다. 닫힌 메시면 0이고, 면이 빠지면 그 넓이만큼 남는다.
double OpenArea(const ProceduralMeshSection& section) noexcept;

// firstIndex부터의 삼각형 넓이 합이다.
double TriangleArea(const ProceduralMeshSection& section, usize firstIndex) noexcept;

// firstIndex부터의 삼각형이 모두 자기 정점의 법선 쪽을 앞으로 두면 true다. 넓이가 없는 삼각형은
// 보지 않는다.
bool FrontsMatchNormals(const ProceduralMeshSection& section, usize firstIndex) noexcept;

// 삼각형 (a, b, c)의 앞면 쪽 벡터(길이는 넓이의 두 배)다.
Vec3d FrontVector(const Vec3& a, const Vec3& b, const Vec3& c) noexcept;

} // namespace rocks::procedural_mesh_test
