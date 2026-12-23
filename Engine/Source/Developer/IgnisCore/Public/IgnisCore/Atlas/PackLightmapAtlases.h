#pragma once

#include <Core/Containers/Span.h>
#include <Core/Error.h>
#include <IgnisCore/Atlas/LightmapAtlasLayout.h>
#include <IgnisCore/Atlas/LightmapAtlasRequest.h>

namespace rocks::ignis {

// atlas 한 변의 상한이다.
inline constexpr uint32 LightmapAtlasMaxSize = 16384;

// 할당들을 atlas에 나눠 담는다(Docs/Design/Ignis 14.15.9절 — UE FLightMap2D::EncodeTextures와
// FTextureLayout). 넓은 할당부터 앞선 atlas에 넣어 보고, 들어가지 않으면 새로 만든다. 한 atlas는
// maxWidth × maxWidth / 2까지 커진다. 그보다 큰 할당은 들어갈 만큼 큰 atlas를 만들고, 남은 자리에
// 다른 할당도 넣는다.
//
// 입력의 순서를 바꾸면 같은 크기끼리의 자리와 Level 사이의 atlas 번호만 바뀐다. 실패하면 out의
// 내용은 정해지지 않는다.
//
// 예:
//   LightmapAtlasLayout layout(allocator);
//   const ErrorCode error = PackLightmapAtlases(requests.View(), 1024, layout);
//
// 실패: InvalidArgument(maxWidth가 8 이상 LightmapAtlasMaxSize 이하인 2의 거듭제곱이 아님, 크기가
// 0이거나 상한을 넘음, 라이트맵·하늘 가림 층이 서로 다름), OutOfMemory.
ROCKS_IGNISCORE_API ErrorCode PackLightmapAtlases(Span<const LightmapAtlasRequest> requests,
                                                  uint32 maxWidth,
                                                  LightmapAtlasLayout& out) noexcept;

} // namespace rocks::ignis
