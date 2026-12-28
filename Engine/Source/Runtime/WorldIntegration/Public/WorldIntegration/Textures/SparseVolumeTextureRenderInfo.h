#pragma once

#include <Core/Containers/Span.h>
#include <Core/Error.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Transform.h>
#include <RenderData/RenderSparseVolumeTextureDesc.h>

// SVT 렌더 캐시(SparseVolumeTextureRenderCache)가 쓰는 쪽에 주는 값이다(Docs/Design/Renderer
// 48.9절 10 — SVT3b).
namespace rocks {

// SVT 렌더 캐시 항목의 상태다.
enum class SparseVolumeTextureRenderState : uint8 {
    // 에셋을 요청했고 lease를 기다린다(desc 없음).
    Loading,
    // desc를 만들었다(추가를 실을 수 있다).
    Ready,
    // 로드·검증·bulk 열기가 실패했다(desc 없음 — 추가를 싣지 않는다).
    Failed
};

// 상태 이름이다(열거자 이름, 정적 수명, 범위 밖 "Unknown").
ROCKS_WORLDINTEGRATION_API const char*
SparseVolumeTextureRenderStateName(SparseVolumeTextureRenderState state) noexcept;

// 프레임 하나의 해상도와 voxel 격자 → 볼륨 local 변환이다(UE USparseVolumeTextureFrame의
// GetVolumeResolution·GetFrameTransform). 이종 볼륨이 프레임마다 받는다(47.5g절 6).
struct SparseVolumeTextureFramePlacement {
    IntVec3 volumeResolution{1, 1, 1};
    Transform transform;
};

// 캐시 항목의 값이다. desc(Ready일 때만)는 캐시가 가진 사본을 가리키고 그 항목의 마지막 Release까지
// 유효하다(배열 span도 캐시 사본이다 — 추가 packet에 값으로 복사해 싣는다).
struct SparseVolumeTextureRenderInfo {
    SparseVolumeTextureRenderState state = SparseVolumeTextureRenderState::Loading;
    // Failed면 그 오류다.
    ErrorCode error = ErrorCode::None;
    const render::RenderSparseVolumeTextureDesc* desc = nullptr;
    // desc->frames와 같은 순서의 프레임 배치다(수명은 desc와 같다).
    Span<const SparseVolumeTextureFramePlacement> placements;
    // 볼륨 전체의 mip 수다. 프레임의 mip 수(desc->frames[i].mips)는 작은 프레임에서 더 적을 수
    // 있다.
    int32 mipCount = 0;
};

} // namespace rocks
