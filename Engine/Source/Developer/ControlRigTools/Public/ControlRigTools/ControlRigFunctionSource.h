#pragma once

#include <Base/Guid.h>
#include <NodeGraph/GraphDocument.h>

namespace rocks {

// 컴파일하는 동안 함수가 든 다른 rig 에셋의 문서를 찾는다(Docs/Design/ControlRig 16.7절). 편집기는
// 열린 에셋에서, 쿠킹은 빌드 의존에서 찾는다.
//
// 사용 예:
//   class OpenRigs final : public ControlRigFunctionSource {
//       const nodegraph::GraphDocument* Find(Guid rig) const noexcept override;
//   };
//   input.functions = &openRigs;
class ControlRigFunctionSource {
public:
    virtual ~ControlRigFunctionSource() noexcept = default;

    // id가 rig인 에셋의 문서다. 지금 버전으로 옮긴 것이고 정규 순서다. 없으면 nullptr이고, 부르는
    // 노드에 FunctionMissing을 알린다. 준 문서는 컴파일이 끝날 때까지 바뀌지 않는다.
    virtual const nodegraph::GraphDocument* Find(Guid rig) const noexcept = 0;

    // 그 문서의 배치다. 함수를 다른 문서로 복사할 때 노드의 자리를 여기서 가져온다. nullptr이면
    // 원점에 놓는다. 컴파일은 부르지 않는다.
    virtual const nodegraph::GraphDocumentLayout* FindLayout(Guid /*rig*/) const noexcept {
        return nullptr;
    }
};

} // namespace rocks
