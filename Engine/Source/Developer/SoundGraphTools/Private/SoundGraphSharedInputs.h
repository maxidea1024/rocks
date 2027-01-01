#pragma once

#include <Core/Containers/Array.h>
#include <Core/Guid.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <NodeGraph/GraphDocument.h>
#include <SoundGraphTools/SoundGraphCatalog.h>

// 같은 입력을 여러 곳에 둔 노드를 합친다(Docs/Design/AudioSystem 3.60a.7절). 컴파일러와 Patch
// interface 모으기가 평탄화한 그래프에 쓴다.
namespace rocks::soundgraph {

// 합쳐 없앤 입력 노드와 그 대신 남은 노드다. 남은 노드의 오류는 없앤 노드에도 낸다(3.68.1절 —
// 사용자가 보는 화면에는 둘 다 있다).
struct SharedInput {
    Guid removed;
    Guid kept;
};

// 종류·버전·상태·속성 byte가 같은 입력 노드는 한 입력이다. id가 가장 작은 노드만 남기고 나머지의
// 나가는 간선을 그 노드로 옮긴다. 속성이 다르면 그대로 둔다(이름 겹침은 부르는 쪽이 진단한다).
//
// graph는 볼 그래프이고 flat이면 merged 자신이다. 합칠 것이 있으면 결과는 merged다(flat이 아니면
// 먼저 복사한다). 돌려주는 값은 merged를 봐야 하는지다. sharedInputs가 있으면 합친 짝을 채운다(먼저
// 비운다). 오류: 할당 실패.
Result<bool> MergeSharedInputs(const nodegraph::Graph& graph, bool flat,
                               const SoundGraphCatalog& catalog, Allocator& allocator,
                               nodegraph::Graph& merged,
                               Array<SharedInput>* sharedInputs = nullptr) noexcept;

} // namespace rocks::soundgraph
