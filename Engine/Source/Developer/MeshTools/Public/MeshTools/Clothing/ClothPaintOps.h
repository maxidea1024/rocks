#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector3.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <MeshTools/Clothing/ClothPaintTopology.h>

// 천 마스크 칠하기의 순수 함수다(Docs/Design/MeshEditor 14.3절 — UE ClothPaintTools·
// FClothMeshPaintAdapter). 메시 편집기의 칠하기 모드가 부른다. 값은 마스크 값 배열(길이 =
// 시뮬레이션 정점 수)이고, 다 칠한 값은 SetClothMaskValues(ClothingEditing.h)로 메시에 넣는다.
//
// 좌표는 모두 컴포넌트 공간이다. 정점 위치는 부르는 쪽이 skin한 위치다. 값은 자르지 않는다.
//
// 사용 예(Brush 한 번):
//   const ClothPaintSurface surface{.positions = skinned, .indices = simMesh.indices.View()};
//   const auto hit = TraceClothPaint(surface, rayOrigin, rayDirection);
//   if (!hit.HasValue()) { return; }
//   const ClothPaintBrush brush{.position = hit.Value().position, .normal = hit.Value().normal,
//                               .viewPosition = Vec3(rayOrigin), .radius = 128.0f};
//   if (auto found = CollectClothPaintVertices(surface, brush, vertices); !found) { ... }
//   PaintClothVertices(surface, brush, vertices.View(), 100.0f, values);
//
// 스레드: 인자만 읽고 쓴다.
namespace rocks {

// 칠할 면이다. indices는 삼각형 목록이고(셋이 안 되는 끝은 보지 않는다) 번호는 positions 안이어야
// 한다. 밖이면 Fatal이다.
struct ClothPaintSurface {
    Span<const Vec3> positions;
    Span<const uint32> indices;
};

// 브러시가 놓인 자리와 모양이다(UE UPaintBrushSettings의 천 칠하기 기본값).
struct ClothPaintBrush {
    // 교점과 그 자리의 단위 법선이다(TraceClothPaint).
    Vec3 position{};
    Vec3 normal = Vec3(0.0f, 0.0f, 1.0f);
    // 시점 위치다(frontFacingOnly만 쓴다).
    Vec3 viewPosition{};
    float radius = 128.0f;
    // 한 번에 목표 값 쪽으로 가는 비율이다(0–1).
    float strength = 0.5f;
    // 세기가 줄지 않는 안쪽 원의 비율이다(0–1, 1이면 가장자리까지 같다 — UE BrushFalloffAmount).
    float falloff = 0.5f;
    // 시점을 등진 삼각형의 정점을 뺀다(UE bOnlyFrontFacingTriangles).
    bool frontFacingOnly = false;
};

// ray와 면의 교점이다.
struct ClothPaintHit {
    Vec3 position{};
    // Cross(b − a, c − a)를 정규화한 것이다.
    Vec3 normal{};
    // 삼각형 번호다.
    uint32 triangle = 0;
};

// 시작점에서 direction(0이 아니면 길이는 상관없다) 쪽으로 가장 가까운 교점이다. 앞뒤를 가리지 않고
// 넓이 0 삼각형은 건너뛴다. 없으면 빈 값이다.
ROCKS_MESHTOOLS_API Optional<ClothPaintHit> TraceClothPaint(const ClothPaintSurface& surface,
                                                            const Vec3d& origin,
                                                            const Vec3d& direction) noexcept;

// 삼각형이 쓰는 정점 중 brush.position에서 반지름 안의 것을 오름차순으로 out에 넣는다(앞 내용은
// 지운다).
// 오류: 할당 실패(out이 빈다).
ROCKS_MESHTOOLS_API Result<void> CollectClothPaintVertices(const ClothPaintSurface& surface,
                                                           const ClothPaintBrush& brush,
                                                           Array<uint32>& out) noexcept;

// CollectClothPaintVertices가 고르는 정점 중 가장 가까운 것이다. 거리가 같으면 번호가 작은 것이다.
ROCKS_MESHTOOLS_API Optional<uint32> NearestClothPaintVertex(const ClothPaintSurface& surface,
                                                             const ClothPaintBrush& brush) noexcept;

// Brush: vertices의 값을 paintValue 쪽으로 옮긴다. 세기는 브러시 평면에 내린 거리로 준다(깊이
// 감쇠 없음 — UE MeshPaintHelpers::ApplyBrushToVertex). vertices는 values 안의 번호다.
ROCKS_MESHTOOLS_API void PaintClothVertices(const ClothPaintSurface& surface,
                                            const ClothPaintBrush& brush,
                                            Span<const uint32> vertices, float paintValue,
                                            Span<float> values) noexcept;

// Smooth: vertices의 값을 이웃 평균 쪽으로 strength(0–1)만큼 옮긴다. 평균은 바꾸기 전 값으로 모두
// 먼저 구한다. 이웃이 없는 정점은 그대로다. vertices는 겹치지 않는 values 안의 번호다.
// 오류: values 길이가 topology 정점 수와 다르거나 vertices가 밖이면 InvalidArgument, 할당
// 실패(values는 그대로다).
ROCKS_MESHTOOLS_API Result<void> SmoothClothVertices(const ClothPaintTopology& topology,
                                                     Span<const uint32> vertices, float strength,
                                                     Span<float> values) noexcept;

// Fill: start에서 변으로 이어진 정점 중 값이 start의 옛 값 ± threshold 안인 것을 fillValue로
// 채운다(start 포함).
// 오류: start가 범위 밖이거나 values 길이가 topology 정점 수와 다르면 InvalidArgument, 할당
// 실패(values는 그대로다).
ROCKS_MESHTOOLS_API Result<void> FillClothVertices(const ClothPaintTopology& topology, uint32 start,
                                                   float threshold, float fillValue,
                                                   Span<float> values) noexcept;

// Gradient: 모든 정점에 두 집합까지의 가장 짧은 거리 제곱 비로 섞은 값을 쓴다(starts에서
// startValue, ends에서 endValue).
// 오류: 두 집합 중 하나가 비었거나 번호가 밖이거나 values 길이가 positions와 다르면
// InvalidArgument(values는 그대로다).
ROCKS_MESHTOOLS_API Result<void> ApplyClothGradient(Span<const Vec3> positions,
                                                    Span<const uint32> starts,
                                                    Span<const uint32> ends, float startValue,
                                                    float endValue, Span<float> values) noexcept;

} // namespace rocks
