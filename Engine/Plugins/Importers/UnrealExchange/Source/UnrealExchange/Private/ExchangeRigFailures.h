#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <UnrealExchange/ExchangeRigNodeProblem.h>

namespace rocks::exchange_detail {

// 옮기지 못한 UE 노드와 그 까닭이다(Docs/Design/UnrealExchange 28.9절). 그래프를 다시 만들어도 남아
// 있어서, 만들 때마다 늘기만 한다.
class ExchangeRigFailures {
public:
    struct Item {
        // ExchangeRigGraphSource::Nodes()의 번호다.
        uint32 node = 0;
        ExchangeRigNodeProblem problem = ExchangeRigNodeProblem::NoMatch;
        // 정적인 영어 문장이다.
        StringView reason;
    };

    explicit ExchangeRigFailures(Allocator& allocator) noexcept
        : items_(allocator), byNode_(allocator) {
    }

    // 같은 노드의 첫 까닭만 남는다. 오류: 할당 실패.
    Result<void> Add(uint32 node, ExchangeRigNodeProblem problem, StringView reason) noexcept {
        const auto inserted = byNode_.Insert(node, static_cast<uint32>(items_.Size()));
        if (!inserted) {
            return Result<void>::Failure(inserted.Error());
        }

        return inserted.Value() == InsertOutcome::Inserted
                   ? items_.TryPushBack(Item{node, problem, reason})
                   : Result<void>::Success();
    }

    bool Contains(uint32 node) const noexcept {
        return byNode_.Contains(node);
    }

    Span<const Item> Items() const noexcept {
        return items_.View();
    }

private:
    Array<Item> items_;
    HashMap<uint32, uint32> byNode_;
};

} // namespace rocks::exchange_detail
