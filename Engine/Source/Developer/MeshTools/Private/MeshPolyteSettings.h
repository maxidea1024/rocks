#pragma once

#include <Core/Result.h>
#include <Mesh/Common/VirtualGeometrySettings.h>
#include <PolyteBuild/PolyteDag.h>
#include <PolyteBuild/PolyteFallback.h>

// 메시의 virtualGeometry 설정을 Polyte 빌드의 값으로 바꾼다(Docs/Design/Polyte 3.5절).
namespace rocks::mesh_cook {

// 계층의 설정만 채운 입력이다. 정점과 삼각형은 부르는 쪽이 채운다.
ROCKS_MESHTOOLS_API PolyteDagInput MeshPolyteDagInput(const VirtualGeometrySettings& settings,
                                                      WorkerScheduler* scheduler,
                                                      Allocator* scratch) noexcept;

// 설정이 원본에서 버릴 만큼을 버린다(UE bTrimmed). 오류: 할당 실패.
Result<void> TrimMeshPolyte(const VirtualGeometrySettings& settings, PolyteDag& dag) noexcept;

// 대체 메시의 목표를 out에 채운다. 줄이지 않으면 거짓이다(UE bFallbackIsReduced). 계층을 잘랐으면
// 대체 메시도 자른 계층에서 얻는다. 원본을 쓰면 Polyte보다 자세한 메시가 LOD 0에 남는다.
bool ChooseMeshFallback(const VirtualGeometrySettings& settings, const PolyteDag& dag,
                        PolyteFallbackSettings& out) noexcept;

} // namespace rocks::mesh_cook
