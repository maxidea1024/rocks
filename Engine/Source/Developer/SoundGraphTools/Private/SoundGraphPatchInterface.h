#pragma once

#include <NodeGraph/GraphFlatten.h>
#include <SoundGraphTools/SoundGraphPatchTools.h>

// Patch interface 모으기 내부다(Docs/Design/AudioSystem 3.57.46절). 공용 함수
// CollectSoundGraphPatchInterface와 컴파일러(평탄화한 Patch 그래프)가 같은 규칙을 쓴다.
namespace rocks::soundgraph::patch_interface {

// nodes의 interface 노드 핀을 pins 끝에, 노드 문제를 problems 끝에 더한다(정렬·겹침 검사 전).
Result<void> AppendNodes(Span<const nodegraph::GraphNode> nodes, const SoundGraphCatalog& catalog,
                         NamePool& names, Allocator& allocator, Array<SoundPatchInterfacePin>& pins,
                         Array<SoundPatchInterfaceProblem>& problems) noexcept;

// 입력 형식 노드를 하나로 고르고(id가 가장 작은 노드) interface 순서로 정렬한 뒤 겹친 이름의 뒤
// 핀을 뺀다. 문제는 관련된 노드 모두에 남긴다(DuplicateInputFormat·PatchPinNameClash — 3.68.1절).
// 오류: 할당 실패.
Result<void> Finish(Array<SoundPatchInterfacePin>& pins,
                    Array<SoundPatchInterfaceProblem>& problems) noexcept;

// 평탄화 문제의 진단 코드다.
SoundGraphDiagnosticCode CodeOf(nodegraph::FlattenProblemKind kind) noexcept;

} // namespace rocks::soundgraph::patch_interface
