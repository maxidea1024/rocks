#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Error.h>
#include <Terrain/EditLayers/TerrainHeightBlendMode.h>

// 높이 병합 입력의 height alpha 평면을 고르는 도우미다(Docs/Design/Terrain 2.7절 — 묶음 읽기
// ReadCombinedHeights와 World 병합 처리가 같은 규칙을 쓴다).
namespace rocks::terrain_merge_height_alpha {

// layer의 height alpha 평면이다. Additive가 아닌 layer에 평면이 없으면(새로 만든 spline layer)
// alpha 0·표지 없음 평면 zero를 돌려준다. zero는 호출자가 쥐고 여러 layer·component에 다시 쓴다
// (크기가 vertexCount가 아니면 다시 만든다 — 값 초기화라 모두 0). 오류: zero 할당 실패.
inline Result<Span<const uint16>> HeightAlphaInput(TerrainHeightBlendMode mode,
                                                   Span<const uint16> alpha, usize vertexCount,
                                                   Array<uint16>& zero) noexcept {
    if (mode == TerrainHeightBlendMode::Additive || !alpha.IsEmpty()) {
        return Result<Span<const uint16>>::Success(alpha);
    }

    if (zero.Size() != vertexCount) {
        zero.Clear();
        if (auto resized = zero.TryResize(vertexCount); !resized) {
            return Result<Span<const uint16>>::Failure(resized.Error());
        }
    }

    return Result<Span<const uint16>>::Success(Span<const uint16>(zero.View()));
}

} // namespace rocks::terrain_merge_height_alpha
