#include "BcEncoder.h"
#include "CompilationChecker.h"
#include "IrBuilder.h"

// 디버거가 멈춘 자리에서 계산하는 식이다(Docs/Design/SparksDebugger.ko.md 6.3절). InsertProbe가
// 원문에 넣은 문장 하나를 찾아 값과 효과를 검사하고 그 식만 내린다.

namespace rocks::sparks::detail {

bool TypeChecker::IsProbe(uint32 module, uint32 node) const noexcept {
    const Compilation& c = compilation_;
    if (module != c.probeModule_ || node == NoNode) {
        return false;
    }

    const SyntaxNode& entry = c.trees_[module].Node(node);
    return entry.kind == SyntaxKind::ExpressionStatement && entry.span.begin == c.probePosition_;
}

void TypeChecker::CheckProbe(const CheckContext& context, uint32 valueNode) noexcept {
    const ProbeKind kind = compilation_.probeKind_;
    const uint32 expected = kind == ProbeKind::Condition ? boolType_
                            : kind == ProbeKind::Text    ? stringType_
                                                         : NoType;
    static_cast<void>(Coerce(context, Check(context, valueNode, expected), expected, valueNode));
}

void TypeChecker::AddProbeBody() noexcept {
    const Compilation& c = compilation_;
    if (c.probeModule_ == NoModule || c.nodeBase_[c.probeModule_] == NoNode) {
        return;
    }

    const SyntaxTree& tree = c.trees_[c.probeModule_];
    auto holds = [&](uint32 node) noexcept {
        const SourceSpan span = tree.Node(node).span;
        return span.begin <= c.probePosition_ && c.probePosition_ < span.end;
    };
    for (usize index = 0; index < effectBodies_.Size(); ++index) {
        const EffectBody body = effectBodies_[index];
        if (body.module != c.probeModule_ || !holds(body.node)) {
            continue;
        }

        // 위치를 담은 자식으로 내려간다(형제의 범위는 겹치지 않는다).
        uint32 node = body.node;
        while (node != NoNode && !IsProbe(body.module, node)) {
            uint32 next = NoNode;
            for (const uint32 child : tree.Children(node)) {
                next = child != NoNode && holds(child) ? child : next;
            }

            node = next;
        }

        if (node == NoNode) {
            return;
        }

        probeNode_ = node;
        probeOwner_ = body.owner;
        if (auto pushed =
                effectBodies_.TryPushBack(EffectBody{body.module, node, NoSymbol, body.owner});
            !pushed) {
            binder_.error_ = pushed.Error();
        }

        return;
    }
}

void TypeChecker::LowerProbe() noexcept {
    Compilation& c = compilation_;
    if (probeNode_ == NoNode) {
        return;
    }

    IrFunction function(allocator_);
    function.module = c.probeModule_;
    function.node = probeNode_;
    function.symbol = NoSymbol;
    function.owner = probeOwner_;
    IrBuilder builder(*this, function);
    if (!builder.Build()) {
        return;
    }

    RequireLowered(builder, function);
    BytecodeModule bytecode(*c.allocator_);
    BytecodeEncoder encoder(*this, c.probeModule_, bytecode, true);
    if (!encoder.Encode(function, 0, "$probe", probeNode_)) {
        return;
    }

    encoder.AddTypes(function.returnType);
    bytecode.compiler = encoder.String(SparksCompilerVersion);
    bytecode.path = encoder.String("$probe");
    const uint32 package = c.modules_[c.probeModule_].package;
    bytecode.profile = package != NoPackage && package < c.packages_.Size() &&
                               c.packages_[package].manifest.GetProfile() == Profile::Full
                           ? 1
                           : 0;
    if (binder_.error_ != ErrorCode::None) {
        return;
    }

    RequireVerified(bytecode);
    if (auto pushed = c.probeBytecode_.TryPushBack(static_cast<BytecodeModule&&>(bytecode));
        !pushed) {
        binder_.error_ = pushed.Error();
    }
}

} // namespace rocks::sparks::detail
