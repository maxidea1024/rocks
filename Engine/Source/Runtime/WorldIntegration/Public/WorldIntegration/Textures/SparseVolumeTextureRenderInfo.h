#pragma once

#include <Core/Error.h>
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

// 캐시 항목의 값이다. desc(Ready일 때만)는 캐시가 가진 사본을 가리키고 그 항목의 마지막 Release까지
// 유효하다(배열 span도 캐시 사본이다 — 추가 packet에 값으로 복사해 싣는다).
struct SparseVolumeTextureRenderInfo {
    SparseVolumeTextureRenderState state = SparseVolumeTextureRenderState::Loading;
    // Failed면 그 오류다.
    ErrorCode error = ErrorCode::None;
    const render::RenderSparseVolumeTextureDesc* desc = nullptr;
};

} // namespace rocks
