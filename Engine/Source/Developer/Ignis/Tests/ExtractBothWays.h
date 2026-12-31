#pragma once

#include <Core/Delegate.h>
#include <Core/Result.h>
#include <Ignis/BakeExtractOptions.h>
#include <Ignis/BakeExtractResult.h>

namespace rocks {

class BakeExtractCache;
class World;

} // namespace rocks

namespace rocks::bake_extract {

class ExtractGameLane;
struct ExtractMadeCounts;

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

// 추출이 새로 만든 것이 expected뿐인지다. 다르면 두 쪽의 수를 stderr에 적는다.
bool MadeOnly(const bake_extract::ExtractMadeCounts& made,
              const bake_extract::ExtractMadeCounts& expected) noexcept;

// 처음부터 한 추출과 cache를 쓴 추출이 모두 되고 결과가 같은지다. out은 cache를 쓴 결과다.
bool MatchesFresh(World& world, const BakeExtractOptions& options, BakeExtractCache& cache,
                  BakeExtractResult& out) noexcept;

// MatchesFresh이고, 그때 cache에 없어 새로 만든 것이 expected뿐인지다.
bool RemakesOnly(World& world, const BakeExtractOptions& options, BakeExtractCache& cache,
                 const bake_extract::ExtractMadeCounts& expected) noexcept;

// ExtractBakeScene과 같다. 이어서 다르게 두 번 더 해 결과가 같은지 CHECK한다. out은 앞의 결과다.
// - 뒤 스레드에서 한다(ExtractInBackground).
// - cache를 써서 한다. 시험이 장면을 고치며 여러 번 부르면 앞의 추출이 간직한 것이 섞인다. 바로
//   한 번 더 하면 새로 만드는 것이 없어야 한다.
Result<void> ExtractBothWays(World& world, const BakeExtractOptions& options,
                             BakeExtractResult& out, BakeExtractCache& cache) noexcept;

} // namespace rocks::ignis_extract_test
