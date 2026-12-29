#pragma once

#include "ExchangeRigAssembly.h"
#include "ExchangeRigComments.h"
#include "ExchangeRigContext.h"
#include "ExchangeRigControls.h"
#include "ExchangeRigDraft.h"
#include "ExchangeRigExecutionOrder.h"
#include "ExchangeRigFailures.h"
#include "ExchangeRigGraphSource.h"
#include "ExchangeRigNames.h"
#include "ExchangeRigNodeTable.h"
#include "ExchangeRigTypes.h"
#include "ExchangeRigValue.h"
#include "ExchangeRigVariables.h"

#include <ControlRig/ControlRigVariable.h>
#include <ControlRig/RigNodeRegistry.h>
#include <ControlRigTools/ControlRigDocumentNodeRegistry.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Vector2.h>
#include <Core/Result.h>
#include <Core/Text/Json.h>
#include <NodeGraph/GraphDiagnostic.h>
#include <NodeGraph/GraphDocument.h>

namespace rocks::exchange_detail {

struct ExchangeRigGraphConversionInput {
    // 덤프의 data.graphs다.
    JsonValue graphs;
    const ExchangeRigTypes& types;
    const ExchangeRigNames& elementNames;
    // rigVariables 목록에서 UE의 변수를 찾는 표다. 숨은 변수를 더한다.
    ExchangeRigVariables& variables;
    const Array<ControlRigVariable>& rigVariables;
    // 에셋에 적힌 요소와 컨트롤이다.
    Span<const ControlRigElement> elements;
    Span<const ControlRigControl> controls;
    // 빈 주 그래프와 그 배치만 들어 있다.
    nodegraph::GraphDocument& document;
    nodegraph::GraphDocumentLayout& layout;
    // ExchangeControlRigInput::documentNodes다.
    const ControlRigDocumentNodeRegistry* documentNodes = nullptr;
};

// 덤프의 이벤트 그래프를 Rocks의 주 그래프로 옮긴다(Docs/Design/UnrealExchange 27.6절–27.9절).
//
// 만든 그래프를 Rocks의 컴파일러로 확인한다. 읽는 때가 다르다는 진단은 숨은 변수로 고치고, 다른
// 오류가 난 노드는 옮기지 못한 노드로 적고 처음부터 다시 만든다. 이벤트에서 닿는 노드 가운데 옮기지
// 못한 것이 있으면 이벤트의 실행 줄을 끊고 RigDisabled를 알린다.
//
//   ExchangeRigGraphConversion conversion(context, input);
//   return conversion.Run();
class ExchangeRigGraphConversion {
public:
    // 둘 다 이 객체보다 오래 산다.
    ExchangeRigGraphConversion(ExchangeRigContext& context,
                               const ExchangeRigGraphConversionInput& input) noexcept
        : context_(context), input_(input), allocator_(context.allocator),
          source_(context.allocator), order_(source_, context.allocator),
          failures_(context.allocator), offsets_(context.allocator),
          values_(context.names, input.elementNames), table_(context.allocator),
          controls_(input.elements, input.controls, input.elementNames, context.names),
          ownNodes_(context.allocator, context.names, EngineRigNodes()),
          nodes_(input.documentNodes != nullptr ? *input.documentNodes : ownNodes_) {
    }

    ExchangeRigGraphConversion(const ExchangeRigGraphConversion&) = delete;
    ExchangeRigGraphConversion& operator=(const ExchangeRigGraphConversion&) = delete;

    // 한 번만 부른다. 오류: 덤프의 형식이 틀림(context에 알린다) CorruptData, 이름과 할당의 오류.
    Result<void> Run() noexcept;

private:
    // 읽는 때를 맞추려고 담은 출력이다.
    struct Latch {
        ExchangeRigPort port;
        Name name;
        nodegraph::PinTypeId type = nodegraph::UnresolvedPinType;
    };

    bool IsEventNode(uint32 node) const noexcept {
        return source_.Graphs()[source_.Nodes()[node].graph].role == ExchangeRigGraphRole::Event;
    }

    // 이벤트 그래프마다 앞의 것 아래에 놓이도록 자리를 정한다.
    Result<void> FindOffsets() noexcept;
    Result<void> WarnAboutFunctions() noexcept;
    // 한 번 만들어 본다. 거짓이면 옮기지 못한 노드가 늘어 다시 만들어야 한다.
    Result<bool> TryBuild() noexcept;
    Result<void> WriteNodes(ExchangeRigAssembly& assembly) noexcept;
    // 컴파일러가 받을 때까지 읽는 때를 맞춘다. 고칠 수 없는 오류는 failures_에 적는다.
    Result<void> Check(ExchangeRigAssembly& assembly, ExchangeRigDraft& draft) noexcept;
    Result<void> Compile(const ExchangeRigDraft& draft,
                         nodegraph::GraphDiagnosticList& diagnostics) noexcept;
    // 진단 하나를 고친다. 고친 것이 있으면 참이다.
    Result<bool> Fix(const nodegraph::GraphDiagnostic& item, ExchangeRigAssembly& assembly,
                     ExchangeRigDraft& draft, Array<Latch>& latches) noexcept;
    // edge가 읽는 출력을 낸 노드의 바로 뒤에서 숨은 변수에 담고 edge는 그 변수를 읽게 한다.
    // 거짓이면 담을 자리가 없다.
    Result<bool> ReadFromVariable(uint32 edge, ExchangeRigAssembly& assembly,
                                  ExchangeRigDraft& draft, Array<Latch>& latches) noexcept;
    Result<void> FailNode(const nodegraph::GraphDiagnostic& item,
                          const ExchangeRigDraft& draft) noexcept;
    // 문서와 배치를 채우고 알릴 것을 알린다.
    Result<void> Commit(ExchangeRigAssembly& assembly, ExchangeRigDraft& draft) noexcept;
    Result<void> DisableEvents(ExchangeRigAssembly& assembly, ExchangeRigDraft& draft,
                               ExchangeRigComments& comments) noexcept;
    Result<void> WarnAboutFailures(uint32 disabledCount) noexcept;
    Result<void> WarnAboutValues(Span<const uint32> nodes, StringView reason) noexcept;
    Result<void> WarnAboutDifferences(Span<const ExchangeRigNote> notes) noexcept;
    void LogSkipped(Span<const uint32> nodes) const noexcept;
    uint32 CountReachedFailures() const noexcept;

    ExchangeRigContext& context_;
    const ExchangeRigGraphConversionInput& input_;
    Allocator& allocator_;
    ExchangeRigGraphSource source_;
    ExchangeRigExecutionOrder order_;
    ExchangeRigFailures failures_;
    Array<Vec2> offsets_;
    ExchangeRigValueReader values_;
    ExchangeRigNodeTable table_;
    ExchangeRigControls controls_;
    // 받은 등록표가 없을 때만 채운다.
    ControlRigDocumentNodeRegistry ownNodes_;
    const ControlRigDocumentNodeRegistry& nodes_;
};

} // namespace rocks::exchange_detail
