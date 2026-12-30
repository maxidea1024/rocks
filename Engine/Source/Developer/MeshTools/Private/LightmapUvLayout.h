#pragma once

#include "MeshBuildInternal.h"

namespace rocks {
class WorkerScheduler;
} // namespace rocks

// 라이트맵 UV 생성이다(Docs/Design/Ignis 5.3·14.7.1절, UE FLayoutUV — MeshUtilitiesCommon
// LayoutUV.cpp의 판 10 ScaleByEdgesLength). 정적 메시 빌더가 5.2절 6단계에서 부른다.
//
// 사용 예(빌더 안):
//   LightmapUvLayoutInput input;
//   input.positions = wedgePositions;   // wedge = 3 × 삼각형 + 칸
//   input.normals = wedgeNormals;
//   input.texCoords = wedgeUvs;         // srcLightmapIndex 채널
//   input.overlapping = &overlaps;      // FindOverlappingWedges 결과
//   input.minLightmapResolution = settings.minLightmapResolution;
//   LightmapUvLayoutResult layout(scratch);
//   LightmapUvLayoutFailure failure;
//   if (auto laid = LayoutLightmapUvs(input, layout, &failure); !laid) {
//       // CapacityExceeded면 배치 실패(failure에 사유) — 경고를 내고 결과 채널을 쓰지 않는다.
//   }
namespace rocks::mesh_build {

// 병렬 시도 문턱이다(UE MultithreadChartsCountThreshold·MultithreadTextureResolutionThreshold·
// MultithreadAheadWorkCount — 결과에는 영향이 없다).
inline constexpr uint32 LightmapUvParallelChartThreshold = 100 * 1000;
inline constexpr uint32 LightmapUvParallelResolutionThreshold = 1000;
inline constexpr uint32 LightmapUvParallelAheadCount = 3;

// 배치 실패 사유다(메시 진단 index에 그대로 쓴다 — 값을 바꾸지 않는다).
enum class LightmapUvLayoutFailureReason : uint8 {
    // chart 수가 R²보다 많다.
    TooManyCharts,
    // world 배율을 곱한 UV 면적 합이 0 이하이거나 유한하지 않다(원본 UV가 없거나 모두 퇴화).
    InvalidArea
};

struct LightmapUvLayoutFailure {
    LightmapUvLayoutFailureReason reason = LightmapUvLayoutFailureReason::TooManyCharts;
    uint32 chartCount = 0;
    // 여백을 뺀 배치 해상도 R이다.
    uint32 resolution = 0;
};

// 입력은 wedge 단위로 펼친 배열이다(세 span의 길이가 같고 3의 배수다).
struct LightmapUvLayoutInput {
    Span<const Vec3> positions{};
    // 코너 법선(5.2절 5단계 결과)이다.
    Span<const Vec3> normals{};
    // chart를 찾을 원본 UV(srcLightmapIndex 채널)다.
    Span<const Vec2> texCoords{};
    // 같은 위치 wedge 테이블(빌더 4단계 결과 — 필수)이다.
    const OverlappingWedges* overlapping = nullptr;
    // 설정 값이다(3–2048 — 여백 2를 빼는 것은 함수 안, UE ForceLightmapPadding).
    uint32 minLightmapResolution = 0;
    // 배율 후보 병렬 시도다. null이면 차례로 한다(결과가 같다).
    WorkerScheduler* scheduler = nullptr;
    // 병렬 시도 chart 수 문턱이다(시험만 낮춘다 — 결과는 같다).
    uint32 parallelChartThreshold = LightmapUvParallelChartThreshold;
    // 임시 배열의 할당기다. null이면 결과의 할당기다. scheduler를 주면 여러 스레드가 함께
    // 할당·해제할 수 있어야 한다.
    Allocator* scratch = nullptr;
};

struct LightmapUvLayoutResult {
    explicit LightmapUvLayoutResult(Allocator& allocator) noexcept
        : texCoords(allocator), triangleOrder(allocator) {
    }

    // wedge마다의 라이트맵 UV다([0, 1] 안).
    Array<Vec2> texCoords;
    // UE CommitPackedUVs가 결과를 쓰는 삼각형 순서다(chart 순서, chart 안은 정렬된 삼각형 순서).
    // 코너 하나를 여러 삼각형이 쓰면 이 순서의 마지막 값이 남아야 UE와 같다
    // (Docs/Design/Ignis 14.7.2절).
    Array<uint32> triangleOrder;
    uint32 chartCount = 0;
    // 배치 격자에서 쓴 texel 비율이다.
    float efficiency = 0.0f;
};

// 라이트맵 UV를 만든다. 결정적 부동소수점 환경 안에서 부른다(빌더가 그 안이다 — 병렬 worker도 각자
// 그 환경에 들어간다). 오류: InvalidArgument(입력 길이·해상도 범위·겹침 테이블 없음),
// CapacityExceeded(배치 실패 — failure에 사유), 할당 실패.
ROCKS_MESHTOOLS_API Result<void> LayoutLightmapUvs(const LightmapUvLayoutInput& input,
                                                   LightmapUvLayoutResult& out,
                                                   LightmapUvLayoutFailure* failure) noexcept;

} // namespace rocks::mesh_build
