#include <NodeGraph/GraphCommand.h>
#include <NodeGraph/GraphIdSource.h>
#include <SoundGraphTools/SoundGraphCatalog.h>
#include <SoundGraphTools/SoundGraphDiagnosticCode.h>
#include <SoundGraphTools/SoundGraphSchema.h>

// SoundGraph 문서 도메인 schema다(Docs/Design/AudioSystem 3.57.17절).
namespace rocks::soundgraph {

namespace {

// 핀 타입 표다(색인 = SoundPinType 값).
constexpr nodegraph::PinTypeInfo SoundPinTypeInfos[] = {{"Audio"},
                                                        {"Trigger"},
                                                        {"Float"},
                                                        {"Int"},
                                                        {"Bool"},
                                                        {"Time"},
                                                        {"Clip"},
                                                        {"String"},
                                                        {"FloatArray"},
                                                        {"IntArray"},
                                                        {"BoolArray"},
                                                        {"ClipArray"},
                                                        {"StringArray"},
                                                        {"TimeArray"},
                                                        {"WaveTable"},
                                                        {"WaveTableBank"},
                                                        {"WaveTableBankArray"}};
static_assert(sizeof(SoundPinTypeInfos) / sizeof(SoundPinTypeInfos[0]) == SoundPinTypeCount,
              "every sound pin type needs a name");

const nodegraph::PinTypeTable SoundPinTypeTable{
    Span<const nodegraph::PinTypeInfo>(SoundPinTypeInfos)};

// 새 주 그래프 기본 노드의 가로 위치(캔버스 단위)다.
constexpr float DefaultInputNodeX = -400.0f;
constexpr float DefaultOutputNodeX = 400.0f;

Result<void> AddDefaultNode(Guid graph, Name type, float x, nodegraph::GraphIdSource& ids,
                            nodegraph::GraphCommandList& out, Allocator& scratch) noexcept {
    auto id = ids.Next();
    if (!id) {
        return Result<void>::Failure(id.Error());
    }

    nodegraph::GraphNode node(scratch);
    node.id = id.Value();
    node.type = type;
    node.typeSchemaVersion = SoundDocumentNodeVersion;
    nodegraph::NodeLayout layout(scratch);
    layout.node = node.id;
    layout.position = Vec2(x, 0.0f);
    return out.AddNode(graph, node, layout);
}

} // namespace

SoundGraphSchema::SoundGraphSchema(const SoundGraphCatalog& catalog, Allocator& scratch) noexcept
    : catalog_(catalog), scratch_(scratch) {
}

Name SoundGraphSchema::Domain() const noexcept {
    return catalog_.Domain();
}

const nodegraph::PinTypeTable& SoundGraphSchema::PinTypes() const noexcept {
    return SoundPinTypeTable;
}

nodegraph::ConnectVerdict
SoundGraphSchema::CanConnect(const nodegraph::GraphReadView& view,
                             const nodegraph::ConnectQuery& query) const noexcept {
    nodegraph::ConnectVerdict deny;
    if (query.graph == nullptr || query.fromPin == nullptr || query.toPin == nullptr) {
        return deny;
    }

    // 사운드 그래프는 순환을 받지 않는다(되먹임은 지연 변수 — f5).
    auto cycle = nodegraph::WouldCreateCycle(*query.graph, query.from, query.to, scratch_);
    if (!cycle || cycle.Value()) {
        deny.reasonCode = static_cast<uint32>(SoundGraphDiagnosticCode::Cycle);
        return deny;
    }

    const nodegraph::PinTypeId from = query.fromPin->type;
    const nodegraph::PinTypeId to = query.toPin->type;
    if (from == to || from == nodegraph::UnresolvedPinType || to == nodegraph::UnresolvedPinType ||
        from >= SoundPinTypeCount || to >= SoundPinTypeCount) {
        return GraphSchema::CanConnect(view, query);
    }

    const Name conversion =
        catalog_.ConvertType(static_cast<SoundPinType>(from), static_cast<SoundPinType>(to));
    if (conversion.IsNone() || query.fromPin->kind != query.toPin->kind) {
        deny.reasonCode = static_cast<uint32>(SoundGraphDiagnosticCode::TypeMismatch);
        return deny;
    }

    nodegraph::ConnectVerdict verdict;
    verdict.action = nodegraph::ConnectAction::MakeWithConversion;
    verdict.conversionNodeType = conversion;
    return verdict;
}

Result<void> SoundGraphSchema::CreateDefaultNodes(nodegraph::GraphRole role, uint32 /*domainRole*/,
                                                  Guid graph, nodegraph::GraphIdSource& ids,
                                                  nodegraph::GraphCommandList& out) const noexcept {
    if (role != nodegraph::GraphRole::Main) {
        return Result<void>::Success();
    }

    if (catalog_.OnPlayType().IsNone() || catalog_.DefaultOutputType().IsNone()) {
        // 종류 표가 등록되지 않았다.
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (auto added =
            AddDefaultNode(graph, catalog_.OnPlayType(), DefaultInputNodeX, ids, out, scratch_);
        !added) {
        return added;
    }

    return AddDefaultNode(graph, catalog_.DefaultOutputType(), DefaultOutputNodeX, ids, out,
                          scratch_);
}

} // namespace rocks::soundgraph
