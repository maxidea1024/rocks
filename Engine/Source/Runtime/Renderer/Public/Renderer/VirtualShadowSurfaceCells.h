#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector3.h>
#include <Core/Result.h>
#include <Renderer/VirtualShadowPageRun.h>

// GBuffer에 없는 표면(반투명)이 읽을 받는 곳 mask의 칸을 CPU에서 켠다(Docs/Design/VirtualShadows
// 10.10절). 화면의 화소로는 알 수 없는 자리라, 표면이 있을 수 있는 상자마다 그 상자가 읽는 단계의
// 칸을 모두 켠다.
namespace rocks::render {

class RenderMaterialTable;
class RenderScene;
class VirtualShadowMapList;
struct RenderViewResult;
struct VirtualShadowScreen;

// 표면이 있을 수 있는 월드 상자(cm)다.
struct VirtualShadowSurfaceBox {
    Vec3d center;
    // 축마다의 반폭이다.
    Vec3d extent;
};

// 화면이 그리는 반투명 가운데 빛을 받는 것의 상자를 boxes의 끝에 더한다. 최대 변위가 없는 WPO가
// 켜진 물체는 상자 밖에도 있을 수 있어 끝없이 큰 상자가 된다. view는 가시성과 지형의 그리기
// 목록까지 만든 결과다. 오류: 할당 실패면 OutOfMemory다.
ROCKS_RENDERER_API Result<void>
AppendTranslucentShadowBoxes(const RenderScene& scene, const RenderMaterialTable& materials,
                             const RenderViewResult& view,
                             Array<VirtualShadowSurfaceBox>& boxes) noexcept;

// boxes 안의 표면이 화면 number의 방향광 맵에서 읽을 수 있는 칸을 cells의 끝에 더한다. 놓치는 칸은
// 없고, 더 켤 수는 있다. maps는 Finish한 목록, screen은 그 화면의 값이다. 상자가 많아도 맵마다
// 256개를 넘지 않는다. 오류: 할당 실패면 OutOfMemory다.
//
// 사용 예:
//   Array<VirtualShadowSurfaceBox> boxes(allocator);
//   (void)AppendTranslucentShadowBoxes(scene, materials, view, boxes);
//   (void)AppendVirtualShadowSurfaceCells(maps, number, VirtualShadowScreenOf(view.view, settings),
//                                         boxes.View(), cells);
//   auto finished = pages.FinishView(frame, marks.View(), cells.View());
ROCKS_RENDERER_API Result<void> AppendVirtualShadowSurfaceCells(
    const VirtualShadowMapList& maps, uint32 number, const VirtualShadowScreen& screen,
    Span<const VirtualShadowSurfaceBox> boxes, Array<VirtualShadowCellMark>& cells) noexcept;

} // namespace rocks::render
