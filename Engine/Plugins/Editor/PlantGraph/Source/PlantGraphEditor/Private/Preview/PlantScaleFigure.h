#pragma once

#include <Core/Math/Shapes.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <ProceduralMesh/ProceduralMeshSection.h>

// 크기를 견줄 사람 모형이다(Docs/Design/Foliage 21.5절).
namespace rocks::plant {

// 키 180 cm의 선 사람이다. 발바닥이 원점이고 +X를 본다. 몸의 부분마다 캡슐 하나다.
//
// 사용 예:
//   ProceduralMeshSection figure(allocator);
//   if (auto built = BuildPlantScaleFigure(figure); !built) { return built; }
//
// 오류: 할당 실패. 그때 out에 일부가 남을 수 있다.
Result<void> BuildPlantScaleFigure(ProceduralMeshSection& out) noexcept;

// 식물의 경계 밖, -Y 쪽 바닥의 설 자리다. 식물이 클수록 조금 더 떨어진다.
Vec3d PlantScaleFigurePlace(const Box<double>& plant) noexcept;

inline constexpr float PlantScaleFigureHeight = 180.0f;

} // namespace rocks::plant
