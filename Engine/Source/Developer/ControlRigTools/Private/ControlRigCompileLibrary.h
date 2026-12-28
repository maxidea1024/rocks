#pragma once

#include "ControlRigCompileDocument.h"
#include "ControlRigCompileGraph.h"

#include <Base/Guid.h>
#include <ControlRigTools/ControlRigCompiler.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <NodeGraph/GraphFlatten.h>

namespace rocks {

// 컴파일이 읽는 문서들과 그래프들이다. 저마다 한 번만 준비한다. 함수를 몇 번 불러도 하나다.
class ControlRigCompileLibrary {
public:
    ControlRigCompileLibrary(const ControlRigCompileInput& input, Allocator& allocator) noexcept
        : input_(input), allocator_(allocator), documents_(allocator), graphs_(allocator) {
    }

    ControlRigCompileLibrary(const ControlRigCompileLibrary&) = delete;
    ControlRigCompileLibrary& operator=(const ControlRigCompileLibrary&) = delete;

    // from의 노드가 rig로 가리키는 문서다. 없으면 nullptr이다.
    const nodegraph::GraphDocument* Find(Guid rig,
                                         const ControlRigCompileDocument& from) const noexcept;

    // 컴파일하는 rig의 문서다. 불변식은 부르는 쪽이 본다. 오류: 이름과 할당의 오류.
    Result<const ControlRigCompileDocument*> OpenMain() noexcept;

    // OpenMain이 준비한 문서다.
    const ControlRigCompileDocument& Main() const noexcept {
        return *documents_[0];
    }

    // OpenGraph로 준비한 그래프인지다.
    bool IsOpen(const ControlRigCompileDocument& document, Guid graph) const noexcept {
        return FindGraph(document, graph) != nullptr;
    }

    // Find가 준 문서를 준비한다. 문서가 rig가 아니거나 불변식을 어겼으면 nullptr이다. 오류: 이름과
    // 할당의 오류.
    Result<const ControlRigCompileDocument*> Open(Guid rig,
                                                  const ControlRigCompileDocument& from) noexcept;

    // 문서의 그래프를 준비한다. 펼 수 없으면 problem에 까닭이 있고 nullptr이다. 오류: 없는 그래프
    // NotFound, 이름과 할당의 오류.
    Result<const ControlRigCompileGraph*> OpenGraph(const ControlRigCompileDocument& document,
                                                    Guid graph,
                                                    nodegraph::FlattenProblem& problem) noexcept;

    const ControlRigCompileInput& Input() const noexcept {
        return input_;
    }

private:
    const ControlRigCompileGraph* FindGraph(const ControlRigCompileDocument& document,
                                            Guid graph) const noexcept;
    Result<const ControlRigCompileDocument*> Add(const nodegraph::GraphDocument& document,
                                                 Guid asset) noexcept;

    const ControlRigCompileInput& input_;
    Allocator& allocator_;
    // 첫째가 컴파일하는 rig의 것이다.
    Array<UniquePtr<ControlRigCompileDocument>> documents_;
    Array<UniquePtr<ControlRigCompileGraph>> graphs_;
};

} // namespace rocks
