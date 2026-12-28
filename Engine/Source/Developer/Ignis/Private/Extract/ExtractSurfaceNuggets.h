#pragma once

#include "ExtractSurfaceNuggetRead.h"
#include "ExtractSurfaceNuggetShape.h"

#include <Core/Result.h>

namespace rocks {

class Allocator;
class NuggetCache;
struct BakeSurfaceChannels;

} // namespace rocks

// 표면 채널의 너겟 읽기·쓰기다(Docs/Design/Ignis 14.9.9절 IG4a5d). 값은 id 0 하나이고
// WriteBakeSurfaceChannels byte다. 캐시 실패는 캐시가 필수(IsRequired)일 때만 오류다. 여러
// 스레드에서 부를 수 있다.
//
// 사용 예:
//   auto read = ReadSurfaceNugget(allocator, nuggets, key, shape, channels);
//   if (read && !read.Value().hit) {
//       /* 평가해 channels를 채운 뒤 */
//       auto stored = WriteSurfaceNugget(allocator, nuggets, key, channels);
//   }
namespace rocks::bake_extract {

// key의 채널을 channels에 읽는다. 적중이 아니면 channels는 그대로다. 오류: 할당 실패, 필수 캐시의
// backend 실패.
ROCKS_IGNIS_API Result<SurfaceNuggetRead>
ReadSurfaceNugget(Allocator& allocator, NuggetCache& nuggets, const ContentHash& key,
                  const SurfaceNuggetShape& shape, BakeSurfaceChannels& channels) noexcept;

// channels를 key에 쓴다. 오류: 할당 실패, 필수 캐시의 backend 실패.
ROCKS_IGNIS_API Result<void> WriteSurfaceNugget(Allocator& allocator, NuggetCache& nuggets,
                                                const ContentHash& key,
                                                const BakeSurfaceChannels& channels) noexcept;

} // namespace rocks::bake_extract
