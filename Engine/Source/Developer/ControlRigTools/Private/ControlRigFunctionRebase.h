#pragma once

#include <Base/Guid.h>
#include <Base/Types.h>
#include <ControlRigTools/ControlRigFunctionConversion.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <NodeGraph/GraphDocument.h>

namespace rocks {

class ControlRigCatalog;

// 다른 rig의 함수에 있는 변수 노드와 부르는 노드를 이 문서에서 같은 뜻이 되게 고친다
// (Docs/Design/ControlRig 16.4절). 이 문서의 함수면 고칠 것이 없다.
class ControlRigFunctionRebase {
public:
    // self는 이 문서가 든 rig이고 asset은 함수가 든 rig다. asset이 비어 있거나 self면 이 문서의
    // 함수다.
    ControlRigFunctionRebase(const ControlRigCatalog& catalog, Guid self, Guid asset,
                             Allocator& allocator) noexcept
        : catalog_(catalog), self_(self), asset_(asset == self ? Guid{} : asset), links_(allocator),
          moved_(allocator) {
    }

    // 함수를 부르는 노드의 속성 call에서 변수의 이음을 읽는다. 이음의 글은 call을 가리킨다.
    //
    // 오류: 읽을 수 없는 속성, 할당 실패.
    Result<void> ReadLinks(Span<const uint8> call) noexcept;

    // asset의 함수 from을 이 문서의 to로 복사하고 name이라고 부른다. from을 부르는 노드는 to를
    // 부른다. 오류: 할당 실패.
    Result<void> AddMoved(Guid from, Guid to, StringView name) noexcept;

    // from을 복사한 함수다. 없으면 비어 있다.
    Guid MovedTo(Guid from) const noexcept;

    // node의 새 속성을 out에 쓴다. 고칠 것이 없으면 비운다. 고칠 수 없으면 그 까닭을 준다. 오류:
    // 할당 실패.
    Result<ControlRigConversionProblem> Rewrite(const nodegraph::GraphNode& node,
                                                Array<uint8>& out) const noexcept;

    // AddMoved로 더한 from을 부르는 속성 call을 그 사본을 부르게 바꿔 out에 쓴다. 핀은 그대로 둔다.
    // 오류: 더하지 않은 함수 NotFound, 읽을 수 없는 속성, 할당 실패.
    Result<void> Retarget(Span<const uint8> call, Guid from, Array<uint8>& out) const noexcept;

    // 이 문서의 함수면 비어 있다.
    Guid Asset() const noexcept {
        return asset_;
    }

    // 두 노드의 이음이 같은지다. 차례는 보지 않는다.
    bool HasSameLinks(const ControlRigFunctionRebase& other) const noexcept;

private:
    struct Link {
        StringView inner;
        StringView outer;
    };

    struct MovedFunction {
        Guid from;
        Guid to;
        String name;
    };

    // 부르는 노드에 새로 적을 것이다.
    struct Target {
        Guid rig;
        Guid function;
        Span<const Link> links;
        // 비어 있으면 적힌 이름을 둔다.
        StringView name;
    };

    Result<void> ReadLinks(Span<const uint8> call, Array<Link>& out) const noexcept;
    Result<Array<Array<uint8>>> LinkRecords(Span<const Link> links) const noexcept;
    const MovedFunction* FindMoved(Guid from) const noexcept;
    Result<void> WriteCall(Span<const uint8> call, const Target& target,
                           Array<uint8>& out) const noexcept;
    // inner에 이은 이쪽 변수다. 없으면 nullptr이다.
    const Link* Find(StringView inner) const noexcept;
    Result<ControlRigConversionProblem> RewriteVariable(const nodegraph::GraphNode& node,
                                                        Array<uint8>& out) const noexcept;
    Result<ControlRigConversionProblem> RewriteCall(const nodegraph::GraphNode& node,
                                                    Array<uint8>& out) const noexcept;

    const ControlRigCatalog& catalog_;
    const Guid self_;
    const Guid asset_;
    Array<Link> links_;
    Array<MovedFunction> moved_;
};

} // namespace rocks
