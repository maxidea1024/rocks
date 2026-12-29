#pragma once

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Core/Optional.h>
#include <Object/AssetId.h>

namespace rocks {

class EditorPackageSet;

} // namespace rocks

namespace rocks::editor {

// graph를 노드로 부르는 다른 애니메이션 그래프의 수다(Docs/Design/AnimationGraph 24.7절). 저장된
// 것은 에셋 색인에서, 고치는 중인 것은 열린 패키지에서 찾아 합친다. 저장된 참조를 열린 그래프에서
// 지웠지만 아직 저장하지 않았으면 센다. 파일이 없는 새 그래프는 다른 에셋이 가리킬 수 없으므로
// 0이다.
//
// 색인이 없거나 읽지 못하면 값이 없다(Warning). 0으로 치지 않는다.
//
// 사용 예:
//   const Optional<usize> callers = CountAnimationGraphCallers(packages, graph, allocator);
//   if (!callers || *callers != 0) { /* 이름을 바꾸거나 지우기 전에 묻는다 */ }
Optional<usize> CountAnimationGraphCallers(EditorPackageSet& packages, AssetId graph,
                                           Allocator& allocator) noexcept;

} // namespace rocks::editor
