#include "TypeChecker.h"

#include <Core/Algorithms.h>

// 빌드별 본문 제거다(Docs/Design/SparksLanguage 14.7절, SD86·SD89). 진단이 없는 컴파일의 구문
// 노드에 뺀 자리를 표시하고, IR 내림(IrStatements.cpp·IrLower.cpp)이 그 자리에 `FAULT 5`를 낸다.
//
// 표시하는 노드: 본문 블록(서버 RPC 등·뺀 본문만 부르던 함수), 권한 구역의 갈래와 조기 반환 뒤의
// 문장, 권한 시험 뒤의 조건 항.

namespace rocks::sparks::detail {

namespace {

constexpr StringView RpcTargetServer = "Server";
constexpr StringView RpcTargetAllClients = "AllClients";
constexpr StringView RpcTargetOwnerClient = "OwnerClient";

// 문맥만 제한하는 attribute다: 이것만 있는 함수는 엔진이 직접 부르지 않는다.
constexpr StringView ContextOnlyAttributes[] = {"pure", "worker", "deterministic"};

// 호출 간선 (부르는 본문 << 32 | 불리는 본문)의 정렬 목록에서 from의 간선을 차례로 방문한다.
template <typename Visit>
void ForEachEdge(Span<const uint64> edges, uint32 from, Visit&& visit) noexcept {
    usize low = 0;
    usize high = edges.Size();
    const uint64 key = uint64(from) << 32;
    while (low < high) {
        const usize middle = low + (high - low) / 2;
        if (edges[middle] < key) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    for (; low < edges.Size() && static_cast<uint32>(edges[low] >> 32) == from; ++low) {
        visit(static_cast<uint32>(edges[low]));
    }
}

} // namespace

bool TypeChecker::IsReplicatedClass(uint32 symbol) const noexcept {
    const Compilation& c = compilation_;
    for (uint32 step = 0; step < c.symbols_.Size() && symbol != NoSymbol; ++step) {
        const Symbol& entry = c.symbols_[symbol];
        if (entry.kind != SymbolKind::Class) {
            return false; // 엔진 기반의 복제 여부는 schema에 실릴 때 본다(EI7b)
        }

        const SyntaxTree& tree = c.trees_[entry.module];
        const uint32 members = tree.Child(entry.node, 4);
        if (members != NoNode && tree.Node(members).kind == SyntaxKind::List) {
            for (const uint32 member : tree.Children(members)) {
                const SyntaxKind kind = tree.Node(member).kind;
                if ((kind == SyntaxKind::Field && HasAttribute(entry.module, member, "net")) ||
                    (kind == SyntaxKind::Function && HasAttribute(entry.module, member, "rpc"))) {
                    return true;
                }
            }
        }

        symbol = entry.base;
    }

    return false;
}

bool TypeChecker::IsStripped(uint32 module, uint32 node) const noexcept {
    return node != NoNode && !stripMarks_.IsEmpty() &&
           stripMarks_[compilation_.nodeBase_[module] + node] != 0;
}

void TypeChecker::MarkStripped(uint32 module, uint32 node) noexcept {
    if (node != NoNode) {
        stripMarks_[compilation_.nodeBase_[module] + node] = 1;
    }
}

void TypeChecker::StripConditionTail(uint32 module, uint32 expression, bool negated) noexcept {
    // 권한 시험이 거짓이면 그 뒤의 항은 돌지 않는다: `&&` 사슬(부정이면 `||` 사슬)에서 권한
    // 시험보다 뒤에 있는 항을 뺀다. 앞의 항은 클라이언트에서도 도므로 남긴다.
    const SyntaxTree& tree = compilation_.trees_[module];
    while (expression != NoNode) {
        const SyntaxNode& entry = tree.Node(expression);
        if (entry.kind == SyntaxKind::Parenthesized) {
            expression = tree.Child(expression, 0);
            continue;
        }

        if (negated && entry.kind == SyntaxKind::Unary && TokenText(module, expression) == "!") {
            negated = false; // `!(HasAuthority && X)`
            expression = tree.Child(expression, 0);
            continue;
        }

        if (entry.kind != SyntaxKind::Binary ||
            TokenText(module, expression) != (negated ? StringView("||") : StringView("&&"))) {
            return;
        }

        const uint32 left = tree.Child(expression, 0);
        const bool first =
            negated ? IsNegatedAuthorityTest(module, left) : IsAuthorityTest(module, left);
        if (first) {
            MarkStripped(module, tree.Child(expression, 1));
        }

        expression = first ? left : tree.Child(expression, 1);
    }
}

void TypeChecker::StripAuthorityZones(uint32 module, uint32 block) noexcept {
    // 구역의 판정은 CollectBodyEffects와 같다(3.15절). 바깥 구역을 뺐으면 안은 보지 않는다.
    const SyntaxTree& tree = compilation_.trees_[module];
    Array<uint32> pending(allocator_);
    auto push = [&](uint32 node) noexcept {
        if (node == NoNode || IsStripped(module, node)) {
            return;
        }

        if (auto pushed = pending.TryPushBack(node); !pushed) {
            binder_.error_ = pushed.Error();
        }
    };
    push(block);
    while (!pending.IsEmpty() && binder_.error_ == ErrorCode::None) {
        const uint32 node = pending.TryPopBack().Value(); // 비어 있지 않다
        const SyntaxNode& entry = tree.Node(node);
        if (entry.kind == SyntaxKind::If) {
            const uint32 condition = tree.Child(node, 0);
            if (IsAuthorityTest(module, condition)) {
                StripConditionTail(module, condition, false);
                MarkStripped(module, tree.Child(node, 1));
            } else if (IsNegatedAuthorityTest(module, condition)) {
                StripConditionTail(module, condition, true);
                MarkStripped(module, tree.Child(node, 2));
            }
        }

        bool guarded = false;
        for (const uint32 child : tree.Children(node)) {
            if (child == NoNode) {
                continue;
            }

            if (guarded) {
                MarkStripped(module, child);
                continue;
            }

            guarded = entry.kind == SyntaxKind::Block && tree.Node(child).kind == SyntaxKind::If &&
                      IsNegatedAuthorityTest(module, tree.Child(child, 0)) &&
                      AlwaysReturns(module, tree.Child(child, 1));
            push(child);
        }
    }
}

bool TypeChecker::IsStripRoot(uint32 bodyIndex) const noexcept {
    // 엔진·도구가 직접 부를 수 있는 본문이다(진입 본문은 CheckBodyContext의 S1003과 같은 판정).
    const EffectBody& body = effectBodies_[bodyIndex];
    if (body.symbol == NoSymbol) {
        return true; // handler
    }

    const Compilation& c = compilation_;
    if (!RpcTarget(body.symbol).IsEmpty() || OverridesEngineFunction(body.symbol) ||
        engineImplementations_[body.symbol] != 0 ||
        ImplementsInterfaceMethod(body.owner, c.symbols_[body.symbol].name, true)) {
        return true;
    }

    const SyntaxTree& tree = c.trees_[body.module];
    const uint32 attributes = tree.Child(body.node, 1);
    if (attributes == NoNode || tree.Node(attributes).kind != SyntaxKind::List) {
        return false;
    }

    for (const uint32 attribute : tree.Children(attributes)) {
        bool contextOnly = false;
        for (const StringView name : ContextOnlyAttributes) {
            contextOnly = contextOnly || TokenText(body.module, attribute) == name;
        }

        if (!contextOnly) {
            return true;
        }
    }

    return false;
}

template <typename Visit>
void TypeChecker::ForEachReference(uint32 module, uint32 start, Visit&& visit) noexcept {
    // start 아래의 함수 참조마다 visit(함수 심볼, 뺀 자리인지)다. 함수·handler의 본문과 `@rpc`의
    // 인자(`Validate:` — 서버만 부른다)로는 내려가지 않는다. 선언 이름(Name)은 참조가 아니다.
    const Compilation& c = compilation_;
    const SyntaxTree& tree = c.trees_[module];
    Array<uint64> pending(allocator_); // (뺀 자리 << 32) | 노드
    auto push = [&](uint32 node, bool stripped) noexcept {
        if (node == NoNode) {
            return;
        }

        stripped = stripped || IsStripped(module, node);
        if (auto pushed = pending.TryPushBack((uint64(stripped ? 1 : 0) << 32) | node); !pushed) {
            binder_.error_ = pushed.Error();
        }
    };
    push(start, false);
    while (!pending.IsEmpty() && binder_.error_ == ErrorCode::None) {
        const uint64 item = pending.TryPopBack().Value(); // 비어 있지 않다
        const uint32 node = static_cast<uint32>(item);
        const bool stripped = (item >> 32) != 0;
        const SyntaxNode& entry = tree.Node(node);
        if (entry.kind == SyntaxKind::Attribute && TokenText(module, node) == "rpc") {
            continue;
        }

        const uint32 symbol =
            entry.kind == SyntaxKind::Name ? NoSymbol : c.NodeSymbol(module, node);
        if (symbol != NoSymbol) {
            const SymbolKind kind = c.symbols_[symbol].kind;
            if (kind == SymbolKind::Function || kind == SymbolKind::Method ||
                kind == SymbolKind::InterfaceMethod || kind == SymbolKind::EngineFunction) {
                visit(symbol, stripped);
            }
        }

        const uint32 body = entry.kind == SyntaxKind::Function  ? tree.Child(node, 5)
                            : entry.kind == SyntaxKind::Handler ? tree.Child(node, 4)
                                                                : NoNode;
        for (const uint32 child : tree.Children(node)) {
            if (child != body || body == NoNode) {
                push(child, stripped);
            }
        }
    }
}

void TypeChecker::PlanStrip() noexcept {
    const Compilation& c = compilation_;
    if (auto resized = stripMarks_.TryResize(c.exprTypes_.Size()); !resized) {
        binder_.error_ = resized.Error();
        return;
    }

    for (uint8& mark : stripMarks_) {
        mark = 0;
    }

    const bool server = c.codeStrip_ == CodeStrip::Server;
    const uint32 bodyCount = static_cast<uint32>(effectBodies_.Size());
    auto blockOf = [&](uint32 index) noexcept {
        const EffectBody& body = effectBodies_[index];
        const SyntaxTree& tree = c.trees_[body.module];
        return tree.Child(body.node, body.symbol == NoSymbol ? 4 : 5);
    };

    // 1. 대상이 돌리지 않는 본문과 권한 구역이다.
    if (server) {
        for (const uint64 handler : replicatedAuthorityHandlers_) {
            const uint32 module = static_cast<uint32>(handler >> 32);
            MarkStripped(module, c.trees_[module].Child(static_cast<uint32>(handler), 4));
        }
    }

    uint32 lastOwner = NoSymbol;
    bool lastReplicated = false;
    for (uint32 index = 0; index < bodyCount && binder_.error_ == ErrorCode::None; ++index) {
        const EffectBody& body = effectBodies_[index];
        const uint32 block = blockOf(index);
        if (block == NoNode) {
            continue;
        }

        const StringView target = body.symbol == NoSymbol ? StringView() : RpcTarget(body.symbol);
        if (!server) {
            if (target == RpcTargetAllClients || target == RpcTargetOwnerClient) {
                MarkStripped(body.module, block);
            }

            continue;
        }

        if (target == RpcTargetServer) {
            MarkStripped(body.module, block);
            continue;
        }

        // 한 class의 본문은 이어져 있어 마지막 답만 기억한다.
        if (body.owner != lastOwner) {
            lastOwner = body.owner;
            lastReplicated = IsReplicatedClass(body.owner);
        }

        if (lastReplicated && !IsStripped(body.module, block)) {
            StripAuthorityZones(body.module, block);
        }
    }

    // 2. 호출 간선이다: 빼기 전의 전체와 뺀 뒤에 남는 것.
    Array<uint64> edges(allocator_);
    Array<uint64> keptEdges(allocator_);
    Array<uint8> root(allocator_);
    Array<uint8> called(allocator_);
    if (!root.TryResize(bodyCount) || !called.TryResize(bodyCount)) {
        binder_.error_ = ErrorCode::OutOfMemory;
        return;
    }

    for (uint32 index = 0; index < bodyCount; ++index) {
        root[index] = 0;
        called[index] = 0;
    }

    auto addEdge = [&](uint32 from, uint32 callee, bool stripped) noexcept {
        ForEachCallTarget(callee, true, [&](uint32 target) noexcept {
            const uint64 edge = (uint64(from) << 32) | target;
            called[target] = 1;
            if (!edges.TryPushBack(edge) || (!stripped && !keptEdges.TryPushBack(edge))) {
                binder_.error_ = ErrorCode::OutOfMemory;
            }
        });
    };
    for (uint32 index = 0; index < bodyCount && binder_.error_ == ErrorCode::None; ++index) {
        const EffectBody& body = effectBodies_[index];
        ForEachReference(body.module, blockOf(index), [&](uint32 symbol, bool stripped) noexcept {
            addEdge(index, symbol, stripped);
        });

        // 실행부는 RPC 본문 앞에서 `Validate:` 함수를 부른다: 본문과 함께 빠진다.
        const uint32 value = body.symbol == NoSymbol || body.owner == NoSymbol
                                 ? NoNode
                                 : RpcValidateArgument(body.module, body.node);
        const uint32 check =
            value == NoNode ? NoSymbol
                            : binder_.FindMemberInChain(body.owner, TokenText(body.module, value));
        if (check != NoSymbol) {
            addEdge(index, check, server);
        }
    }

    // 본문 밖(필드 초기값·const·struct 기본값)의 참조는 언제나 남는다. 지금 초기값은 상수식이라
    // 함수를 부르지 않는다(S0510) — 규칙이 넓어져도 부르는 본문을 빼지 않게 한다.
    for (uint32 module = 0; module < c.modules_.Size() && binder_.error_ == ErrorCode::None;
         ++module) {
        if (c.nodeBase_[module] == NoNode) {
            continue;
        }

        ForEachReference(module, c.trees_[module].Root(), [&](uint32 symbol, bool) noexcept {
            ForEachCallTarget(symbol, true, [&](uint32 target) noexcept { root[target] = 1; });
        });
    }

    if (binder_.error_ != ErrorCode::None) {
        return;
    }

    algo::Sort(edges.View());
    algo::Sort(keptEdges.View());
    for (uint32 index = 0; index < bodyCount; ++index) {
        root[index] = root[index] != 0 || called[index] == 0 || IsStripRoot(index) ? 1 : 0;
    }

    // 3. 빼기 전에는 닿고 뺀 뒤에는 닿지 않는 함수의 본문을 뺀다. 원래부터 닿지 않던 함수는 남은
    // 쪽의 뿌리로 본다(남기는 본문이 부르는 것은 남긴다).
    auto reach = [&](Array<uint8>& marks, Span<const uint64> graph) noexcept {
        Array<uint32> work(allocator_);
        for (uint32 index = 0; index < bodyCount; ++index) {
            if (marks[index] != 0 && !work.TryPushBack(index)) {
                binder_.error_ = ErrorCode::OutOfMemory;
                return;
            }
        }

        while (!work.IsEmpty() && binder_.error_ == ErrorCode::None) {
            ForEachEdge(graph, work.TryPopBack().Value(), [&](uint32 target) noexcept {
                if (marks[target] != 0) {
                    return;
                }

                marks[target] = 1;
                if (auto pushed = work.TryPushBack(target); !pushed) {
                    binder_.error_ = pushed.Error();
                }
            });
        }
    };
    Array<uint8> before(allocator_);
    Array<uint8> after(allocator_);
    if (!before.TryAppend(root.View()) || !after.TryAppend(root.View())) {
        binder_.error_ = ErrorCode::OutOfMemory;
        return;
    }

    reach(before, edges.View());
    for (uint32 index = 0; index < bodyCount; ++index) {
        after[index] = after[index] != 0 || before[index] == 0 ? 1 : 0;
    }

    reach(after, keptEdges.View());
    for (uint32 index = 0; index < bodyCount && binder_.error_ == ErrorCode::None; ++index) {
        if (after[index] == 0) {
            MarkStripped(effectBodies_[index].module, blockOf(index));
        }
    }
}

} // namespace rocks::sparks::detail
