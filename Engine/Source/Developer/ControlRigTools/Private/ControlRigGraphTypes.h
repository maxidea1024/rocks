#pragma once

#include "ControlRigCompileGraph.h"
#include "ControlRigCompileLibrary.h"

#include <Base/Guid.h>
#include <ControlRigTools/ControlRigCompiler.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <NodeGraph/GraphReadView.h>
#include <NodeGraph/NodeTypeDescriptor.h>

namespace rocks {

class ControlRigCatalog;

// 컴파일이 보는 핀의 타입을 구한다. Any 핀은 이어진 것에서 정한다. 그래프는 처음 물을 때 편다.
class ControlRigGraphTypes {
public:
    // context는 접히지 않은 그래프다. 노드는 그 안의 접힌 그래프에 있어도 된다.
    ControlRigGraphTypes(const nodegraph::GraphReadView& view, const ControlRigCatalog& catalog,
                         Guid context, Allocator& scratch) noexcept
        : input_{view.Document(), {}, nullptr, view.Registry(), catalog, Guid{}}, context_(context),
          scratch_(scratch), library_(input_, scratch) {
    }

    // node의 pin의 타입이다. 정할 수 없으면 UnresolvedPinType이다. 오류: 이름과 할당의 오류.
    Result<nodegraph::PinTypeId> TypeOf(Guid node, Name pin) noexcept;

private:
    const ControlRigCompileInput input_;
    const Guid context_;
    Allocator& scratch_;
    ControlRigCompileLibrary library_;
    // 펼 수 없는 그래프면 nullptr이다.
    const ControlRigCompileGraph* graph_ = nullptr;
    bool isOpened_ = false;
};

} // namespace rocks
