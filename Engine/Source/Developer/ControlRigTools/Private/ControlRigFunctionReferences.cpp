#include <ControlRigTools/ControlRigFunctionReferences.h>

#include <ControlRig/RigNodeRegistry.h>
#include <ControlRigTools/ControlRigCallFunctionProperties.generated.h>
#include <ControlRigTools/ControlRigNodeKeys.h>
#include <Core/Algorithms.h>
#include <Meta/GeneratedType.h>
#include <NodeGraph/NodePropertyReader.h>

namespace rocks {

Result<void> CollectControlRigFunctionRigs(const nodegraph::GraphDocument& document, Guid self,
                                           NamePool& names, Array<Guid>& out) noexcept {
    out.Clear();
    // 이 이름이 없으면 부르는 노드도 없다.
    auto type = names.TryFind(ControlRigCallFunctionNodeKey);
    if (!type) {
        return Result<void>::Success();
    }

    for (const nodegraph::Graph& graph : document.graphs) {
        for (const nodegraph::GraphNode& node : graph.nodes) {
            if (!(node.type == type.Value())) {
                continue;
            }

            auto properties =
                OpenRigNodeProperties(GeneratedType<ControlRigCallFunctionProperties>::Schema(),
                                      node.properties.bytes.View(), out.GetAllocator());
            auto rig = properties ? properties.Value().ReadGuid("rig", Guid{})
                                  : Result<Guid>::Failure(properties.Error());
            if (!rig && rig.Error() == ErrorCode::OutOfMemory) {
                return Result<void>::Failure(rig.Error());
            }

            if (!rig || rig.Value() == Guid{} || rig.Value() == self) {
                continue;
            }

            const usize at = algo::LowerBound(out.View(), rig.Value(), &GuidLess);
            if (at < out.Size() && out[at] == rig.Value()) {
                continue;
            }

            if (auto added = out.TryInsert(rig.Value(), at); !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
