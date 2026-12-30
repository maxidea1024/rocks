#pragma once

#include "ControlRigToolsTestEnv.h"

#include <NodeGraph/NodeTypeRegistry.h>

namespace rocks::rig_tools_test {

// 핀 이름을 바꾼 뒤 버전을 올린 게임 노드다. 버전 1의 핀은 Amount다.
inline constexpr RigNodePin ScalePins[] = {
    RigInputPin("Value", RigValueType::Float),
    RigInputPin("Factor", RigValueType::Float, 1.0),
    RigOutputPin("Result", RigValueType::Float),
};

inline void EvaluateScale(RigNodeContext&, const void*, Span<const RigValueView> inputs,
                          Span<const RigValueSlot> outputs) noexcept {
    outputs[0].Get<double>() = inputs[0].Get<double>() * inputs[1].Get<double>();
}

inline Result<void> MigrateScale(const nodegraph::NodeMigrationInput& input,
                                 nodegraph::NodeMigrationResult& out) noexcept {
    auto from = input.names.TryIntern("Amount");
    auto to = input.names.TryIntern("Factor");
    if (!from || !to) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    out.schemaVersion = 2;
    nodegraph::PinKeyRename rename;
    rename.from = from.Value();
    rename.to = to.Value();
    return out.renames.TryPushBack(rename);
}

inline RigNodeType ScaleNode(nodegraph::MigrateFn migrate = &MigrateScale) noexcept {
    RigNodeType type = rig_test::PureNode("Test.Scale", ScalePins, &EvaluateScale);
    type.version = 2;
    type.migrate = migrate;
    return type;
}

} // namespace rocks::rig_tools_test
