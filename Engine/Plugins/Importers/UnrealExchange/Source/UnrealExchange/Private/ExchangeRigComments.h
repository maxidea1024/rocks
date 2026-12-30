#pragma once

#include "ExchangeRigFailures.h"
#include "ExchangeRigGraphSource.h"

#include <Base/Guid.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector2.h>
#include <Core/Result.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>
#include <NodeGraph/GraphDocument.h>

namespace rocks::exchange_detail {

// 옮긴 그래프에 두는 주석 상자다(Docs/Design/UnrealExchange 28.9절). UE의 주석, 옮기지 못한 노드의
// 자리, 실행 줄을 끊은 이벤트에 하나씩 둔다. id는 에셋과 UE 노드의 이름에서 나온다.
//
// 오류는 모두 할당 실패다.
class ExchangeRigComments {
public:
    // 인자는 모두 이 객체보다 오래 산다. offsets는 UE 그래프마다 자리에 더하는 값이고, places는 UE
    // 그래프마다 상자를 둘 Rocks의 그래프다.
    ExchangeRigComments(const ExchangeRigGraphSource& source, StringView asset,
                        Span<const Vec2> offsets, nodegraph::GraphDocumentLayout& layout,
                        Span<const Guid> places, Allocator& allocator) noexcept
        : source_(source), asset_(asset), offsets_(offsets), layout_(layout), places_(places),
          allocator_(allocator) {
    }

    // UE의 주석 node를 옮긴다.
    Result<void> AddSource(uint32 node) noexcept;
    // 옮기지 못한 노드의 이름, 까닭, 핀의 연결과 값을 적는다.
    Result<void> AddFailure(const ExchangeRigFailures::Item& item) noexcept;
    // 끊은 이벤트 event를 어디에 다시 이을지 적는다. target은 이어졌던 노드의 이름이다.
    Result<void> AddDisabledEvent(uint32 event, StringView target) noexcept;

private:
    Result<void> AppendPins(const ExchangeRigSourceNode& node, StringBuilderBase& out) noexcept;
    Result<void> Add(uint32 node, StringView role, StringView text, Vec2 position, Vec2 size,
                     LinearColor color) noexcept;

    const ExchangeRigGraphSource& source_;
    StringView asset_;
    Span<const Vec2> offsets_;
    nodegraph::GraphDocumentLayout& layout_;
    Span<const Guid> places_;
    Allocator& allocator_;
};

} // namespace rocks::exchange_detail
