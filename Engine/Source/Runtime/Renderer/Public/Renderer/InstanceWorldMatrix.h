#pragma once

#include <Core/Math/Matrix4.h>
#include <RenderData/RenderInstanceMatrix.h>

namespace rocks::render {

// 묶음 인스턴스의 local 행렬을 double 행렬로 바꾼다(행 벡터 p·M).
ROCKS_RENDERER_API Mat4d InstanceLocalMatrix(const RenderInstanceMatrix& local) noexcept;

// 묶음 인스턴스를 그리는 world 행렬이다(Docs/Design/Renderer 55.3절). local × primitiveToWorld를
// 구한 뒤 3×3 행을 직교로 만든다(UE FRenderTransform::Orthogonalize): X는 그대로, Y는 X 성분을, Z는
// X와 Y 성분을 뺀다. X나 Y가 0이면 그대로 둔다. 이동은 바꾸지 않는다. 행렬식도 바뀌지 않는다.
//
// GPU Scene 항목, chunk 상자, path tracing이 모두 이 함수를 쓴다. 한 곳이라도 직교화하지 않은
// 행렬을 쓰면 shear가 있는 인스턴스의 상자와 그림이 어긋난다.
//
// 사용 예:
//   const Mat4d world = InstanceWorldMatrix(group.Local(slot), scene.LocalToWorld(row));
//
// 오류는 없다. 입력이 유한하면 결과도 유한하다(축 길이의 제곱이 double 범위를 벗어나지 않는 한).
ROCKS_RENDERER_API Mat4d InstanceWorldMatrix(const RenderInstanceMatrix& local,
                                             const Mat4d& primitiveToWorld) noexcept;

// local 행렬 3×3 부분의 행렬식이 음수인가다.
ROCKS_RENDERER_API bool IsInstanceMirrored(const RenderInstanceMatrix& local) noexcept;

} // namespace rocks::render
