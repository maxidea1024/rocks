#include <NodeGraph/GraphCommand.h>
#include <NodeGraph/GraphIdSource.h>
#include <NodeGraph/GraphReadView.h>
#include <NodeGraph/NodePropertyWriter.h>
#include <PlantGraphTools/Graph/PlantGraphCatalog.h>
#include <PlantGraphTools/Graph/PlantGraphSchema.h>

// `Plant` 도메인 schema다(Docs/Design/Foliage 15.4절).
namespace rocks::plant {

namespace {

// 핀 타입 표다(색인 = PlantPinType 값).
constexpr nodegraph::PinTypeInfo PlantPinTypeInfos[] = {{"Seeds"},
                                                        {"Skeleton"},
                                                        {"Growth"},
                                                        {"Phyllotaxy"},
                                                        {"Bifurcation"},
                                                        {"Auxin"},
                                                        {"Phototropism"},
                                                        {"Directional"},
                                                        {"Gravity"},
                                                        {"Foliage"},
                                                        {"AgeSenescence"},
                                                        {"LightSenescence"},
                                                        {"Mesh"},
                                                        {"MeshDetails"},
                                                        {"BranchRadius"},
                                                        {"SkeletonShaping"},
                                                        {"FoliagePalette"},
                                                        {"ParametricDistribution"},
                                                        {"HormoneDistribution"},
                                                        {"DistributionOrientation"},
                                                        {"DistributionConditions"},
                                                        {"GraftPalette"},
                                                        {"PlantProfile"},
                                                        {"ProfileDetails"},
                                                        {"Displacement"},
                                                        {"BarkSheet"}};
static_assert(sizeof(PlantPinTypeInfos) / sizeof(PlantPinTypeInfos[0]) == PlantPinTypeCount,
              "every plant pin type needs a name");

const nodegraph::PinTypeTable PlantPinTypes{Span<const nodegraph::PinTypeInfo>(PlantPinTypeInfos)};

// 새 그래프의 두 노드 사이의 가로 거리(캔버스 단위)다.
constexpr float DefaultNodeSpacing = 300.0f;

// CanConnect의 거부 사유다(0은 없음).
enum class PlantConnectReject : uint32 {
    None,
    Cycle,
    TypeMismatch
};

} // namespace

PlantGraphSchema::PlantGraphSchema(const PlantGraphCatalog& catalog, Allocator& scratch) noexcept
    : catalog_(catalog), scratch_(scratch) {
}

Name PlantGraphSchema::Domain() const noexcept {
    return catalog_.Domain();
}

const nodegraph::PinTypeTable& PlantGraphSchema::PinTypes() const noexcept {
    return PlantPinTypes;
}

nodegraph::ConnectVerdict
PlantGraphSchema::CanConnect(const nodegraph::GraphReadView& view,
                             const nodegraph::ConnectQuery& query) const noexcept {
    nodegraph::ConnectVerdict verdict;
    if (query.graph == nullptr || query.fromPin == nullptr || query.toPin == nullptr) {
        return verdict;
    }

    auto cycle = nodegraph::WouldCreateCycle(*query.graph, query.from, query.to, scratch_);
    if (!cycle || cycle.Value()) {
        verdict.reasonCode = static_cast<uint32>(PlantConnectReject::Cycle);
        return verdict;
    }

    verdict = GraphSchema::CanConnect(view, query);
    if (verdict.action == nodegraph::ConnectAction::Deny) {
        verdict.reasonCode = static_cast<uint32>(PlantConnectReject::TypeMismatch);
    }

    return verdict;
}

StringView PlantGraphSchema::ConnectReasonMessage(uint32 reasonCode) const noexcept {
    switch (static_cast<PlantConnectReject>(reasonCode)) {
    case PlantConnectReject::Cycle:
        return "The connection would create a loop";
    case PlantConnectReject::TypeMismatch:
        return "The input does not accept this type";
    default:
        return StringView();
    }
}

Result<void> PlantGraphSchema::CreateDefaultNodes(nodegraph::GraphRole role, uint32 /*domainRole*/,
                                                  Guid graph, nodegraph::GraphIdSource& ids,
                                                  nodegraph::GraphCommandList& out) const noexcept {
    if (role != nodegraph::GraphRole::Main) {
        return Result<void>::Success();
    }

    const Name types[] = {catalog_.TypeName(PlantPointScatterNode),
                          catalog_.TypeName(PlantSeedGeneratorNode)};
    Guid nodes[2];
    for (usize at = 0; at < 2; ++at) {
        auto id = ids.Next();
        if (!id) {
            return Result<void>::Failure(id.Error());
        }

        nodegraph::GraphNode node(scratch_);
        node.id = id.Value();
        node.type = types[at];
        node.typeSchemaVersion = PlantNodeVersion;
        nodegraph::NodePropertyWriter writer(scratch_, catalog_.Find(types[at])->settings());
        auto settings = writer.Finish();
        if (!settings) {
            return Result<void>::Failure(settings.Error());
        }

        node.properties.bytes = Move(settings.Value());
        nodegraph::NodeLayout layout(scratch_);
        layout.node = node.id;
        layout.position = Vec2(DefaultNodeSpacing * static_cast<float>(at), 0.0f);
        if (auto added = out.AddNode(graph, node, layout); !added) {
            return added;
        }

        nodes[at] = node.id;
    }

    nodegraph::GraphEdge edge;
    edge.fromNode = nodes[0];
    edge.fromPin = catalog_.OutputKey();
    edge.toNode = nodes[1];
    edge.toPin = catalog_.InputKey(types[1], 0);
    return out.Connect(graph, edge);
}

Result<void> PlantGraphSchema::WriteNewNodeProperties(const nodegraph::GraphReadView& /*view*/,
                                                      const nodegraph::NodeTypeDescriptor& type,
                                                      nodegraph::GraphIdSource* /*ids*/,
                                                      Allocator& allocator,
                                                      Array<uint8>& out) const noexcept {
    out.Clear();
    const PlantNodeType* const created = catalog_.Find(type.type);
    if (created == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    // 쓰지 않은 필드는 읽을 때 기본값이다.
    nodegraph::NodePropertyWriter writer(allocator, created->settings());
    auto bytes = writer.Finish();
    if (!bytes) {
        return Result<void>::Failure(bytes.Error());
    }

    out = Move(bytes.Value());
    return Result<void>::Success();
}

} // namespace rocks::plant
