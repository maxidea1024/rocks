#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Renderer/VolumeLightmapLayout.h>

namespace rocks::render {

// 올리는 벽돌 texel 하나의 32 bit 낱말 수다: ambient(RG11B10 bit 그대로), SH 층 여섯(RGBA8), bent
// normal과 알파의 directional 그림자(RGBA8)다.
inline constexpr uint32 VolumeLightmapTexelWords = 1 + VolumeLightmapStackLayers;

// render.volume_lightmap.max_upload_kib_per_frame의 기본값이다.
inline constexpr uint32 DefaultVolumeLightmapMaxUploadKib = 8192;

// 한 프레임에 올릴 수 있는 양이다.
struct VolumeLightmapUploadLimits {
    // 장치의 3D 텍스처 한 변 상한이다.
    uint32 textureSize3D = 0;
    // 벽돌 byte의 한도다. 이보다 큰 벽돌도 하나는 올린다.
    uint64 brickBytes = 0;
    // 벽돌 수의 한도다(dispatch 그룹 수).
    uint32 bricks = 0;
    // 셰이더가 읽는 버퍼 하나의 상한이다. 색인은 나누어 올리지 않으므로 넘는 바탕은 거부한다.
    uint64 bufferBytes = NumericLimits<uint64>::Max();
};

// 볼륨 하나에서 이번에 올릴 벽돌이다. Span은 테이블의 다음 Apply, Plan, Commit이나
// 거부까지 산다.
struct VolumeLightmapBrickUpload {
    uint32 row = 0;
    uint32 brickCount = 0;
    // 벽돌마다의 자리다.
    Span<const uint32> slots;
    // 벽돌 순서로 이어진 texel이다(벽돌 안은 x, y, z 순, texel마다 VolumeLightmapTexelWords).
    Span<const uint32> texels;
};

// 합친 색인에서 고칠 칸 하나다. 셰이더(VolumeLightmapIndirection.rsf)가 낱말 둘로 읽는다.
struct VolumeLightmapCellEdit {
    uint32 cell = 0;
    // 새 색인 값이다(VolumeLightmapUploadPlan::indirection의 낱말과 같다).
    uint32 entry = 0;
};

static_assert(sizeof(VolumeLightmapCellEdit) == 2 * sizeof(uint32));

// 한 프레임의 볼륨 라이트맵 갱신이다(RenderVolumeLightmapTable::Plan이 채운다). GPU는 previous의
// 벽돌 옮기기 → uploads → 색인(indirection이나 cellEdits) 순으로 적용한다.
struct VolumeLightmapUploadPlan {
    explicit VolumeLightmapUploadPlan(Allocator& allocator) noexcept : uploads(allocator) {
    }

    // 이번 프레임부터의 배치다. 비면 볼륨이 없어 텍스처를 놓는다.
    VolumeLightmapLayout layout;
    // 비어 있지 않으면 이 배치의 텍스처에서 앞의 copiedSlots개 자리를 layout의 같은 자리로 옮긴다.
    VolumeLightmapLayout previous;
    uint32 copiedSlots = 0;
    Array<VolumeLightmapBrickUpload> uploads;
    // 합친 색인 전체다(칸마다 벽돌 x, y, z, 칸 수를 아래 byte부터 담는다). 비면 올리지 않는다.
    Span<const uint32> indirection;
    // 색인에서 바뀐 칸만이다. 칸 번호가 커지는 순서이고 겹치지 않는다. indirection이 있으면 비어
    // 있다.
    Span<const VolumeLightmapCellEdit> cellEdits;

    bool WritesIndirection() const noexcept {
        return !indirection.IsEmpty() || !cellEdits.IsEmpty();
    }
};

} // namespace rocks::render
