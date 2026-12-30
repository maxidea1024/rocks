#pragma once

#include <Base/Compiler.h>
#include <Base/Types.h>
#include <ControlRig/ControlRigConnectorRule.h>
#include <ControlRig/RigHierarchy.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>

namespace rocks {

#if ROCKS_WITH_EDITOR_DATA

// 요소가 커넥터의 규칙을 지나는지 본다(Docs/Design/ControlRig 18.8절). 규칙은 BuildRigHierarchy의
// 검사를 지난 것이어야 한다.
class ControlRigConnectorRules {
public:
    explicit ControlRigConnectorRules(Allocator& allocator) noexcept : rows_(allocator) {
    }

    // primary는 기본 커넥터가 이은 요소이고, 없으면 RigHierarchy::NoElement다. rules는 이것보다
    // 오래 산다. 오류: OutOfMemory.
    Result<void> Begin(Span<const ControlRigConnectorRule> rules, const RigHierarchy& hierarchy,
                       uint32 primary) noexcept;

    bool Accepts(const RigHierarchy& hierarchy, uint32 element) noexcept;

private:
    // All과 Any가 안의 규칙에서 모은 것이다.
    struct Row {
        bool hasRules = false;
        bool allPass = true;
        bool anyPasses = false;
    };

    bool Passes(const ControlRigConnectorRule& rule, const Row& row, const RigHierarchy& hierarchy,
                uint32 element) const noexcept;

    Span<const ControlRigConnectorRule> rules_;
    Array<Row> rows_;
    uint32 primary_ = RigHierarchy::NoElement;
    // ChildOfPrimary가 자손을 보는 요소다. primary가 소켓이면 그 부모다.
    uint32 root_ = RigHierarchy::NoElement;
};

#endif // ROCKS_WITH_EDITOR_DATA

} // namespace rocks
