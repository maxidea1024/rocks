#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Error.h>
#include <IgnisCore/Backend/BakeWorkSplitter.h>
#include <IgnisCore/Lightmap/LightmapTexelValue.h>

namespace rocks::ignis {

// 덮이지 않은 texel을 denoise 입력에서 무엇으로 채울지 찾는다(Docs/Design/Ignis 10.1·14.15.6절).
//
// out[i]는 texel i 대신 읽을 texel의 번호다. 덮인 texel은 자기 자신이고, 덮이지 않은 texel은 여덟
// 이웃 가운데 처음 만난 덮인 texel이다(위·아래·왼쪽·오른쪽·왼쪽 위·오른쪽 위·왼쪽 아래·오른쪽
// 아래). 이를 두 번 반복하므로 덮인 곳에서 2 texel까지 채운다. 그보다 멀면 BakeNoIndex다.
//
// texels는 width × height(줄 순서)다. 반복 하나는 앞 반복의 결과만 읽으므로 나누는 방법이 결과를
// 바꾸지 않는다.
//
// 예:
//   Array<uint32> sources(allocator);
//   const ErrorCode error = FindLightmapHoleSources(texels, width, height, splitter, sources);
//   const uint32 from = sources[texel]; // BakeNoIndex면 0으로 읽는다.
//
// 실패: InvalidArgument(크기가 width × height와 다름), OutOfMemory, splitter의 오류.
ROCKS_IGNISCORE_API ErrorCode FindLightmapHoleSources(Span<const LightmapTexelValue> texels,
                                                      uint32 width, uint32 height,
                                                      BakeWorkSplitter& splitter,
                                                      Array<uint32>& out) noexcept;

} // namespace rocks::ignis
