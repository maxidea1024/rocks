#pragma once

#include <Base/Types.h>

namespace rocks {

struct BakeExtractResult;
struct BakeTargetLevel;

} // namespace rocks

namespace rocks::bake_publish {

// target의 결과를 넣을 Level이다(BakeExtractResult::publishLevels의 번호). Level 인스턴스의 결과는
// 주 Level이 갖는다(Docs/Design/Ignis 9.6절). 게시하지 않는 Level이면 ignis::BakeNoIndex다.
uint32 FindPublishLevel(const BakeExtractResult& extracted, const BakeTargetLevel& target) noexcept;

} // namespace rocks::bake_publish
