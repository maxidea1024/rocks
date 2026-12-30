#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Mesh/Common/VirtualGeometrySettings.h>
#include <MeshTools/StaticMeshBuilder.h>
#include <PolyteBuild/PolyteDag.h>

#include "MeshPolyteBuild.h"

// 계층을 쿠킹 데이터로 적는다(Docs/Design/Polyte 3장).
namespace rocks::mesh_cook {

// dag를 out.encoded에 적고 삼각형과 루트의 수를 채운다. 적을 수 없는 메시면 out.issue를 채우고
// 성공이다. 오류: 할당 실패.
Result<void> EncodeMeshPolyte(const PolyteDag& dag, const VirtualGeometrySettings& settings,
                              WorkerScheduler* scheduler, Allocator& scratch,
                              MeshPolyteBuild& out) noexcept;

// 섹션의 넓이와 UV 넓이의 비로 밀도를 구한다. UV 넓이가 없는 채널은 0이다. UE UpdateUVChannelData는
// 삼각형마다의 밀도에서 양 끝을 버리고 평균하지만, 여기서는 변위의 mip만 정하므로 넓이의 비로
// 충분하다. 오류: 할당 실패.
Result<void> MeasurePolyteUvDensities(const StaticMeshBuildResult& mesh,
                                      Array<float>& out) noexcept;

} // namespace rocks::mesh_cook
