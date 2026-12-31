#pragma once

#include "BakePreviewLayout.h"

#include <Core/CancelToken.h>
#include <Core/Memory/UniquePtr.h>
#include <StaticLightingWorld/Preview/LightmapPreview.h>

namespace rocks::bake_preview {

// worker를 띄우기 전에 만들어 둔 미리보기다(PrepareBakePreview). BakePreviewFeed::Begin이 가져간다.
struct PreparedBakePreview {
    BakePreviewLayout layout;
    // 만들지 못했으면 null이고 까닭은 error에 있다.
    UniquePtr<LightmapPreview> preview;
    ErrorCode error = ErrorCode::None;
};

// extracted의 미리보기의 배치와 빈 CPU 그림을 만든다. 그림은 수십 MiB일 수 있어 추출 스레드에서
// 부른다(Docs/Design/Ignis 14.20.9절 IG-V6c). maximumBytes와 cancel은 LightmapPreviewDesc의 것이다.
//
// 실패하면 out.error에 적는다: InvalidArgument(결과를 게시할 Level이 없는 할당),
// CapacityExceeded(maximumBytes를 넘음), OutOfMemory. 미리보기가 없어도 구울 수 있다.
//
// 예:
//   PrepareBakePreview(extracted, MaximumLightmapPreviewBytes(), cancel, prepared);
//   feed.Begin(world, extracted, revision, outDirectory, Move(prepared), cancelSource);
ROCKS_IGNIS_API void PrepareBakePreview(const BakeExtractResult& extracted, uint64 maximumBytes,
                                        const CancelToken& cancel,
                                        PreparedBakePreview& out) noexcept;

} // namespace rocks::bake_preview
