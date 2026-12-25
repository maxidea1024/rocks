#pragma once

#include <Core/Containers/Span.h>
#include <Core/Result.h>

#include "PolyteWorkMesh.h"

// 줄이면서 잃은 넓이를 되찾는다(Docs/Design/Polyte 2.4절, UE FMeshSimplifier::PreserveSurfaceArea).
namespace rocks::polyte_build {

// 섹션마다의 넓이를 areas에 더한다. areas는 섹션 번호로 찾는다.
void AddSectionAreas(const WorkMesh& work, Span<const Vec3> positions, Span<const uint32> indices,
                     Span<double> areas) noexcept;

// 넓이를 가장 많이 잃은 섹션의 열린 경계를 바깥으로 민다. work는 줄이기 전 메시이고 positions와
// indices는 줄인 결과다(정점 번호는 같다). areasBefore는 줄이기 전 섹션 넓이다. 잠근 정점은 밀지
// 않는다. 오류: 할당 실패.
Result<void> WidenOpenBorders(const WorkMesh& work, Span<const double> areasBefore,
                              Span<Vec3> positions, Span<const uint32> indices) noexcept;

} // namespace rocks::polyte_build
