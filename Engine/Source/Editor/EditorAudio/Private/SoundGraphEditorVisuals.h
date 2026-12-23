#pragma once

#include <Core/Math/Color.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <SoundGraph/SoundGraphTypes.h>
#include <SoundGraphTools/SoundDocumentNodeType.h>

namespace rocks::soundgraph {

class SoundGraphNodeRegistry;

} // namespace rocks::soundgraph

namespace rocks::editor {

class GraphVisualRegistry;

// SoundGraph 편집기의 그래프 색이다(Docs/Design/AudioSystem 3.60a.4절 — UE MetaSound 편집기 설정의
// 기본값).

// 값 타입의 핀·연결선 색이다. 배열은 원소 타입의 색이다.
LinearColor SoundGraphPinColor(soundgraph::SoundPinType type) noexcept;

// 노드 종류의 제목색이다. 입력, 출력, 변수, Patch가 저마다 다르고 나머지는 기본색이다.
LinearColor SoundGraphTitleColor(soundgraph::SoundDocumentRole role) noexcept;

// 그래프 화면의 색 테이블을 만든다. nodes는 Initialize가 끝난 것이다. 테이블은 nodes를 가리키지
// 않는다. 오류: 할당 실패.
//
// 사용 예:
//   auto visuals = MakeSoundGraphEditorVisuals(allocator, nodes);
//   canvas->SetVisuals(visuals.Value());
Result<SharedPtr<const GraphVisualRegistry>>
MakeSoundGraphEditorVisuals(Allocator& allocator,
                            const soundgraph::SoundGraphNodeRegistry& nodes) noexcept;

} // namespace rocks::editor
