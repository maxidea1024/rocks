#include "RigNodeCase.h"

#include <Base/InitializerList.h>

using namespace rocks;
using namespace rocks::rig_test;

using Type = RigValueType;

// 노드를 더하고 시험을 빠뜨리면 여기서 걸린다.
TEST(RigNodeCoverage_EveryNodeAndTypeHasACase) {
    const auto isTested = [](StringView key, Type type, bool usesAny) noexcept {
        const auto matches = [&](const NodeCase& each) noexcept {
            return each.key == key && (!usesAny || each.type == type);
        };
        for (const Span<const NodeCase> cases : {ValueNodeCases(), SpatialNodeCases()}) {
            for (const NodeCase& each : cases) {
                if (matches(each)) {
                    return true;
                }
            }
        }

        for (NodeCase each : EqualNodeCases()) {
            if (matches(each)) {
                return true;
            }

            each.key = "Rig.Logic.NotEqual";
            if (matches(each)) {
                return true;
            }
        }

        for (const Span<const StringView> tested :
             {ArrayModelNodes(),        ElementTransformNodeTests(),
              ControlNodeTests(),       ParentNodeTests(),
              SearchNodeTests(),        MetadataNodeTests(),
              BuildNodeTests(),         PoseNodeTests(),
              TimeNodeTests(),          RandomNodeTests(),
              DebugNodeTests(),         ConstraintNodeTests(),
              AimNodeTests(),           TwoBoneNodeTests(),
              ChainNodeTests(),         FullBodyNodeTests(),
              ChainShapeNodeTests(),    CurveChainNodeTests(),
              ListTransformNodeTests(), HarmonicsNodeTests(),
              PendulumNodeTests(),      SpringNodeTests(),
              AccumulateNodeTests(),    SampleNodeTests(),
              FollowNodeTests(),        ClockNodeTests(),
              RbfNodeTests(),           PoseReaderNodeTests(),
              SplineNodeTests(),        SplineChainNodeTests(),
              CollisionNodeTests(),     AttributeNodeTests(),
              ModuleNodeTests(),        CandidateNodeTests(),
              ListPartNodeTests()}) {
            for (const StringView each : tested) {
                if (each == key) {
                    return true;
                }
            }
        }

        return HasNameNodeCase(key);
    };

    for (const RegisteredRigNode& node : EngineRigNodes().Nodes()) {
        const bool usesAny = !node.type.anyTypes.IsEmpty();
        const bool isFixedTested = usesAny || isTested(node.type.key, Type::Bool, false);
        CHECK(isFixedTested);
        if (!isFixedTested) {
            fprintf(stderr, "  no case: %.*s\n", static_cast<int>(node.type.key.ByteCount()),
                    node.type.key.Data());
        }

        for (const Type type : node.type.anyTypes) {
            const bool found = isTested(node.type.key, type, true);
            CHECK(found);
            if (!found) {
                fprintf(stderr, "  no case: %.*s, type %u\n",
                        static_cast<int>(node.type.key.ByteCount()), node.type.key.Data(),
                        static_cast<uint32>(type));
            }
        }

        CHECK(!node.type.tooltip.IsEmpty() && !node.type.category.IsEmpty() &&
              !node.type.keywords.IsEmpty());
    }
}
