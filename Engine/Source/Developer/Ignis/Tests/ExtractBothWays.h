#pragma once

#include <Core/Delegate.h>
#include <Core/Result.h>
#include <Ignis/BakeExtractOptions.h>
#include <Ignis/BakeExtractResult.h>

namespace rocks {

class World;

} // namespace rocks

namespace rocks::bake_extract {

class ExtractGameLane;

} // namespace rocks::bake_extract

// 추출을 두 길로 하고 견주는 시험 도구다(Docs/Design/Ignis 14.20.10절 IG-V6a).
namespace rocks::ignis_extract_test {

// 게임 스레드가 항목 하나를 하기 바로 앞에 부른다. item은 0부터 세는 번호다.
using BeforeExtractItem = Delegate<void(usize item, bake_extract::ExtractGameLane& lane)>;

// 뒤 스레드에서 추출하고 게임 스레드의 일은 여기서 한 항목씩 한다. 항목마다 연 패키지를 닫으므로
// 가장 잘게 나눈 경우다.
Result<void> ExtractInBackground(World& world, const BakeExtractOptions& options,
                                 BakeExtractResult& out,
                                 const BeforeExtractItem& beforeItem = {}) noexcept;

// 두 결과의 장면 byte·진단·지문·번호가 모두 같은지다. 다르면 다른 칸을 stderr에 적는다.
bool SameExtraction(const BakeExtractResult& left, const BakeExtractResult& right) noexcept;

// ExtractBakeScene과 같다. 이어서 ExtractInBackground도 해 결과가 같은지 CHECK한다. out은 앞의
// 결과다.
Result<void> ExtractBothWays(World& world, const BakeExtractOptions& options,
                             BakeExtractResult& out) noexcept;

} // namespace rocks::ignis_extract_test
