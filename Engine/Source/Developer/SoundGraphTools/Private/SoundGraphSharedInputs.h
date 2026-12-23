#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <NodeGraph/GraphDocument.h>
#include <SoundGraphTools/SoundGraphCatalog.h>

// 같은 입력을 여러 곳에 둔 노드를 합친다(Docs/Design/AudioSystem 3.60a.7절). 컴파일러와 Patch
// interface 모으기가 평탄화한 그래프에 쓴다.
namespace rocks::soundgraph {

// 종류·버전·상태·속성 byte가 같은 입력 노드는 한 입력이다. id가 가장 작은 노드만 남기고 나머지의
// 나가는 간선을 그 노드로 옮긴다. 속성이 다르면 그대로 둔다(이름 겹침은 부르는 쪽이 진단한다).
//
// graph는 볼 그래프이고 flat이면 merged 자신이다. 합칠 것이 있으면 결과는 merged다(flat이 아니면
// 먼저 복사한다). 돌려주는 값은 merged를 봐야 하는지다. 오류: 할당 실패.
Result<bool> MergeSharedInputs(const nodegraph::Graph& graph, bool flat,
                               const SoundGraphCatalog& catalog, Allocator& allocator,
                               nodegraph::Graph& merged) noexcept;

} // namespace rocks::soundgraph
