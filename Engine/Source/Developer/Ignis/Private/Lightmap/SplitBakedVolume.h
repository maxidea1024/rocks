#pragma once

#include <Core/Result.h>
#include <Ignis/BakedVolumeParts.h>

namespace rocks {

struct BakeExtractResult;

namespace ignis {

struct BakedVolume;

} // namespace ignis

} // namespace rocks

namespace rocks::bake_publish {

// 볼륨을 저장할 Level마다 나눠 out에 담는다(Docs/Design/Ignis 14.18.8절). 주 Level의 몫은 거친
// 벽돌 모두와 자기 단계 0 벽돌, 다른 몫은 자기 단계 0 벽돌이다. 이번에 게시하지 않는 Level의
// 벽돌은 버린다.
//
// 실패: CorruptData(벽돌의 Level이 장면에 없음), OutOfMemory. 실패하면 out의 내용은
// 정해지지 않는다.
ROCKS_IGNIS_API Result<void> SplitBakedVolume(const BakeExtractResult& extracted,
                                              const ignis::BakedVolume& baked,
                                              BakedVolumeParts& out) noexcept;

} // namespace rocks::bake_publish
