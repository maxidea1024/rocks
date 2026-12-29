#pragma once

#include <AnimationGraphTools/AnimationGraphMembers.h>
#include <Base/Compiler.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <NodeGraph/GraphDocument.h>

// 노드의 속성이 이름으로 가리키는 것들의 목록이다(Docs/Design/AnimationGraph 24.8.3절). Details의
// 이름 칸이 고를 이름을 보이고, 없는 이름을 표시한다. 찾는 범위는 컴파일러와 같다.
//
// 목록은 이름순이고 겹치지 않는다. 빈 이름과 읽을 수 없는 노드는 뺀다. out은 먼저 비운다.
//
// 사용 예:
//   Array<String> names(allocator);
//   (void)CollectAnimationGraphNames(document, catalog, AnimationGraphNameKind::SavedPose,
//                                    allocator, names);
//
// 오류: 할당 실패.
// 스레드: 문서의 소유 스레드.
namespace rocks {

class AnimationGraphCatalog;

enum class AnimationGraphNameKind : uint8 {
    // 저장한 자세다.
    SavedPose,
    StateMachine,
    // 노드들이 쓰는 동기 그룹이다. 전이가 요구하는 것도 넣는다.
    SyncGroup,
    // 조건의 Transition Requested 노드가 읽는 전이 요청이다.
    TransitionRequest
};

// 문서 전체에서 kind의 이름을 모은다. 하위 그래프의 것도 넣는다.
ROCKS_ANIMATIONGRAPHTOOLS_API Result<void>
CollectAnimationGraphNames(const nodegraph::GraphDocument& document,
                           const AnimationGraphCatalog& catalog, AnimationGraphNameKind kind,
                           Allocator& allocator, Array<String>& out) noexcept;

// machine이라는 상태 기계의 상태를 모은다. 갈림점과 별칭은 상태가 아니다. machine이 비었으면
// reader를 담은 상태 기계다. 전이의 조건과 전이 그래프의 노드만 비울 수 있으므로, 그 밖의
// 노드면 목록이 비어 있다. 그런 상태 기계가 없어도 비어 있다.
ROCKS_ANIMATIONGRAPHTOOLS_API Result<void>
CollectAnimationStateNames(const nodegraph::GraphDocument& document,
                           const AnimationGraphCatalog& catalog,
                           const AnimationGraphMemberNode& reader, StringView machine,
                           Allocator& allocator, Array<String>& out) noexcept;

} // namespace rocks
