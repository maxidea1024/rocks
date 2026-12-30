#include "ControlRigConnectorRules.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

namespace rocks {

Result<void> ControlRigConnectorRules::Begin(Span<const ControlRigConnectorRule> rules,
                                             const RigHierarchy& hierarchy,
                                             uint32 primary) noexcept {
    rules_ = rules;
    primary_ = primary;
    root_ = primary;
    if (primary != RigHierarchy::NoElement && hierarchy.Kind(primary) == RigElementKind::Socket &&
        hierarchy.ParentCount(primary) != 0) {
        root_ = hierarchy.Parent(primary, 0);
    }

    rows_.Clear();
    return rows_.TryResize(rules.Size());
}

bool ControlRigConnectorRules::Accepts(const RigHierarchy& hierarchy, uint32 element) noexcept {
    for (Row& row : rows_) {
        row = Row{};
    }

    // 묶는 규칙이 안의 규칙보다 앞에 있으므로, 뒤에서부터 보면 안의 것을 먼저 안다.
    bool isAccepted = true;
    for (usize index = rules_.Size(); index-- > 0;) {
        const ControlRigConnectorRule& rule = rules_[index];
        const bool passes = Passes(rule, rows_[index], hierarchy, element);
        if (rule.parent == ControlRigConnectorRule::NoParent) {
            isAccepted = isAccepted && passes;
            continue;
        }

        Row& parent = rows_[static_cast<usize>(rule.parent)];
        parent.hasRules = true;
        parent.allPass = parent.allPass && passes;
        parent.anyPasses = parent.anyPasses || passes;
    }

    return isAccepted;
}

bool ControlRigConnectorRules::Passes(const ControlRigConnectorRule& rule, const Row& row,
                                      const RigHierarchy& hierarchy,
                                      uint32 element) const noexcept {
    using Kind = ControlRigConnectorRuleKind;
    switch (rule.kind) {
    case Kind::Kind:
        return hierarchy.Kind(element) == rule.elementKind;
    case Kind::Tag:
        return hierarchy.HasTag(element, rule.tag, hierarchy.ModuleOf(element)) ||
               hierarchy.HasTag(element, rule.tag);
    case Kind::ChildOfPrimary:
        return root_ != RigHierarchy::NoElement && element != root_ && element != primary_ &&
               hierarchy.DependsOn(element, root_);
    case Kind::Count:
        // 이은 뒤에 수를 본다.
        return true;
    case Kind::All:
        return row.allPass;
    case Kind::Any:
        return row.anyPasses || !row.hasRules;
    }

    return false;
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
