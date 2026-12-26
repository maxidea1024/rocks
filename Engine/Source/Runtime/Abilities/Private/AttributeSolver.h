#pragma once

#include "AttributeNode.h"
#include "IAttributeDependent.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/StringBuilder.h>

namespace rocks::detail {

class AbilitySystemState;

// 바뀐 수치와 거기서 이어지는 것을 기대는 순서로 한 번씩만 다시 센다(Docs/Design/Abilities 2.4절).
// 고리를 만나면 고리를 닫는 의존 하나가 앞의 크기를 그대로 쓰고 Error를 남긴다.
//
// 배열은 다음 번에 다시 쓴다. 그래서 늘 하는 다시 세기는 할당하지 않는다.
class AttributeSolver {
public:
    explicit AttributeSolver(Allocator& allocator) noexcept;

    // home의 수치 start부터 센다. 이어져 다시 센 다른 컴포넌트를 others 뒤에 더한다. 부른 쪽이
    // 그 컴포넌트들의 알림을 보낸다. 오류: 할당 실패. 그때는 아무것도 세지 않았고 수치는 dirty로
    // 남는다.
    Result<void> Solve(const AbilitySystemState& home, Span<AttributeNode* const> start,
                       Array<SharedPtr<AbilitySystemState>>& others) noexcept;

    // 게임이 짠 계산을 부르는 동안 둔다(5.5·5.6절). 다시 세는 가운데와 같이 다룬다. 부른 쪽이 쥔
    // 효과나 수치를 계산이 바꾸지 못하게 한다.
    class [[nodiscard]] Calculation {
    public:
        Calculation() noexcept;
        ~Calculation();

        Calculation(const Calculation&) = delete;
        Calculation& operator=(const Calculation&) = delete;
    };

    // 이 스레드에서 다시 세거나 게임이 짠 계산을 부르는 가운데인지다. 세는 순서가 여러 컴포넌트에
    // 걸치므로 컴포넌트마다 두지 않는다. 이때 게임 코드가 바탕값이나 효과를 바꾸려 하면 어느
    // 컴포넌트든 Busy다.
    static bool IsSolving() noexcept;

    // 다시 세는 동안 바뀐 state의 알림을 세기가 끝난 뒤로 미룬다. 할당하지 않는다.
    static void FlushLater(AbilitySystemState& state) noexcept;

    // 미룬 알림을 보낸다. 다시 센 쪽이 자기 알림을 보낸 뒤에, 계산을 부른 쪽은 효과를 다 고친 뒤에
    // 부른다. 아직 세는 가운데면 아무 일도 하지 않는다.
    static void FlushWaiting() noexcept;

private:
    // 따라가는 그림의 점이다. 둘 가운데 하나만 있다.
    struct Vertex {
        AttributeNode* node = nullptr;
        IAttributeDependent* dependent = nullptr;

        AttributeVisit& Visit() const noexcept {
            return node != nullptr ? node->visit : dependent->visit;
        }

        bool operator==(const Vertex& other) const noexcept {
            return node == other.node && dependent == other.dependent;
        }
    };

    struct Frame {
        Vertex vertex;
        // children_의 구간이다.
        usize next = 0;
        usize begin = 0;
    };

    Result<void> Collect(Span<AttributeNode* const> start) noexcept;
    Result<void> Push(const Vertex& vertex) noexcept;
    Result<void> CollectOthers(const AbilitySystemState& home,
                               Array<SharedPtr<AbilitySystemState>>& others) const noexcept;
    void CloseCycle(const Vertex& from, const Vertex& to) noexcept;
    void Describe(const Vertex& vertex, StringBuilderBase& out) const noexcept;
    void Finish() noexcept;

    Allocator* allocator_;
    Array<Frame> path_;
    Array<Vertex> children_;
    Array<AttributeNode*> outputs_;
    // 따라가기를 마친 순서다. 거꾸로가 기대는 순서다.
    Array<Vertex> finished_;
};

} // namespace rocks::detail
