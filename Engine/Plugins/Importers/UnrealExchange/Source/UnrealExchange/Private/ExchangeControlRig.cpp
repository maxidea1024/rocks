#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Base/Compiler.h>
#include <UnrealExchange/ExchangeControlRig.h>

#include <ControlRig/ControlRig.generated.h>
#include <ControlRigTools/ControlRigCatalog.h>
#include <Core/Move.h>

#include "ExchangeContentGuid.h"
#include "ExchangeObjectList.h"
#include "ExchangeRigContext.h"
#include "ExchangeRigElements.h"
#include "ExchangeRigGraphConversion.h"
#include "ExchangeRigModules.h"
#include "ExchangeRigNames.h"
#include "ExchangeRigTypes.h"
#include "ExchangeRigVariableReader.h"
#include "ExchangeRigVariables.h"

// 교환 Control Rig → ControlRig 변환이다(Docs/Design/UnrealExchange 28.4절).

namespace rocks {

namespace exchange_control_rig {

using namespace exchange_detail;
using Row = ExchangeControlRigRow;

// ExchangeControlRigType의 차례다.
constexpr StringView RigTypeNames[] = {"IndependentRig", "RigModule", "ModularRig"};
static_assert(static_cast<usize>(ExchangeControlRigType::ModularRig) == 2,
              "the Unreal rig types must follow the order of ExchangeControlRigType");

} // namespace exchange_control_rig

// ExchangeControlRig::Build의 단계들이다.
struct ExchangeControlRigBuilder : exchange_detail::ExchangeRigContext {
    using Field = exchange_detail::ExchangeField;
    using Row = ExchangeControlRigRow;

    ExchangeControlRig& out;
    const ExchangeControlRigInput& input;
    exchange_detail::ExchangeRigNames elementNames;
    exchange_detail::ExchangeRigTypes types;
    // 그래프에서 변수를 찾는 표다.
    exchange_detail::ExchangeRigVariables variables;

    // settings의 key가 가리키는 에셋이다. 묶음에 없으면 비우고 알린다.
    Result<void> ReadSource(StringView key, AssetId& id) noexcept {
        constexpr uint64 Detail = static_cast<uint64>(Row::Sources);
        const JsonValue source = exchange_detail::Member(input.asset->settings, key);
        bool isPresent = false;
        if (auto read = DumpReference(source, id, isPresent, Detail); !read) {
            return read;
        }

        if (!isPresent || !id.IsNull()) {
            return Result<void>::Success();
        }

        StringView path;
        (void)exchange_detail::ReadString(exchange_detail::Member(source, "objectPath"), path);
        return Warn(AssetDiagnosticCode::MissingUnrealDependency, Detail, path);
    }

    Result<void> ReadSettings() noexcept {
        const Field fields[] = {
            Field::Ignored("PreviewSkeletalMesh"), Field::Ignored("SourceHierarchyImport"),
            Field::Ignored("SourceCurveImport"),   Field::Ignored("ShapeLibraries"),
            Field::Ignored("RigModuleSettings"),
        };
        exchange_detail::ExchangeFieldReader reader = MakeReader(Row::Sources, "settings");
        reader.SetUnknownDetail(ExchangeUnknownSettingDetail);
        if (auto read = reader.Read(input.asset->settings, fields); !read) {
            return read;
        }

        if (auto read = ReadSource("PreviewSkeletalMesh", out.previewMesh_); !read) {
            return read;
        }

        return ReadSource("SourceHierarchyImport", out.skeletonSource_);
    }

    // UE도 조립 rig 자신의 그래프는 돌리지 않는다. 빈 그래프는 언제나 있다.
    Result<void> WarnAboutGraphs(JsonValue graphs) noexcept {
        bool hasNodes = false;
        const auto read = [&](JsonValue graph, usize) noexcept -> Result<void> {
            const JsonValue nodes = exchange_detail::Member(graph, "nodes");
            hasNodes = hasNodes || (nodes.IsArray() && nodes.Size() != 0);
            return exchange_detail::OptArray(nodes) ? Result<void>::Success()
                                                    : CorruptRow(Row::Graphs, "data.graphs");
        };
        auto done = ForEach(graphs, Row::Graphs, "data.graphs", read);
        return done && hasNodes
                   ? WarnItem(Row::Graphs, "data.graphs",
                              "the graphs of a modular rig do not run; they are not imported")
                   : Move(done);
    }

    Result<void> ReadModules(JsonValue items, JsonValue connections) noexcept {
        if (out.type_ == ExchangeControlRigType::ModularRig) {
            exchange_detail::ExchangeRigModules modules(
                {*this, types, elementNames, variables, input.moduleRigs}, out.modules_);
            auto done = modules.Read(items);
            return done ? modules.ReadConnections(connections) : Move(done);
        }

        if (!exchange_detail::OptArray(items) || !exchange_detail::OptArray(connections)) {
            return CorruptRow(Row::Modules, "data.modules");
        }

        const bool isEmpty = (!items.IsValid() || items.Size() == 0) &&
                             (!connections.IsValid() || connections.Size() == 0);
        return isEmpty ? Result<void>::Success()
                       : WarnItem(Row::Modules, "data.modules",
                                  "only a modular rig has modules; they are not imported");
    }

    Result<void> ConvertGraphs(JsonValue graphs,
                               exchange_detail::ExchangeRigVariableReader& reader) noexcept {
        if (out.type_ == ExchangeControlRigType::ModularRig) {
            return WarnAboutGraphs(graphs);
        }

        const exchange_detail::ExchangeRigGraphConversionInput conversionInput{
            .graphs = graphs,
            .types = types,
            .elementNames = elementNames,
            .variables = variables,
            .variableReader = reader,
            .elements = out.elements_.View(),
            .controls = out.controls_.View(),
            .document = out.document_,
            .layout = out.layout_,
            .report = out.nodes_,
            .documentNodes = input.documentNodes,
            .functions = input.functions};
        exchange_detail::ExchangeRigGraphConversion conversion(*this, conversionInput);
        return conversion.Run();
    }

    // 빈 주 그래프를 만든다.
    Result<void> AddMainGraph() noexcept {
        auto domain = names.TryIntern(ControlRigDomainName);
        if (!domain) {
            return Result<void>::Failure(domain.Error());
        }

        out.document_.domain = domain.Value();
        out.document_.mainGraph = exchange_detail::ContentGuid(
            input.asset->objectPath, exchange_detail::MainGraphRole, StringView());
        nodegraph::Graph graph(*out.allocator_);
        graph.id = out.document_.mainGraph;
        if (auto added = out.document_.graphs.TryPushBack(Move(graph)); !added) {
            return added;
        }

        nodegraph::GraphLayout placed(*out.allocator_);
        placed.graph = out.document_.mainGraph;
        return out.layout_.graphs.TryPushBack(Move(placed));
    }

    Result<void> Run() noexcept {
        using exchange_detail::Member;
        if (auto added = AddMainGraph(); !added) {
            return added;
        }

        if (auto read = ReadSettings(); !read) {
            return read;
        }

        const JsonValue data = input.asset->data;
        const Field fields[] = {
            {"rigType", out.type_, exchange_control_rig::RigTypeNames},
            // 나머지는 아래에서 읽는다.
            Field::Ignored("elements"),
            Field::Ignored("variables"),
            Field::Ignored("graphs"),
            Field::Ignored("modules"),
            Field::Ignored("connections"),
            Field::Ignored("types"),
        };
        exchange_detail::ExchangeFieldReader reader = MakeReader(Row::Rig, "data");
        if (auto read = reader.Read(data, fields); !read) {
            return read;
        }

        const auto hasTypes = types.Read(Member(data, "types"));
        if (!hasTypes) {
            return Result<void>::Failure(hasTypes.Error());
        }

        if (!hasTypes.Value()) {
            return CorruptRow(Row::Types, "data.types");
        }

        // 변수의 값이 요소를 가리키므로 요소의 이름을 먼저 정한다.
        exchange_detail::ExchangeRigElements elements(
            *this, elementNames, out.type_, {out.elements_, out.controls_, out.connectors_});
        if (auto read = elements.Read(Member(data, "elements")); !read) {
            return read;
        }

        exchange_detail::ExchangeRigVariableReader variableReader(*this, types, elementNames,
                                                                  variables);
        if (auto read = variableReader.Read(Member(data, "variables")); !read) {
            return read;
        }

        if (auto converted = ConvertGraphs(Member(data, "graphs"), variableReader); !converted) {
            return converted;
        }

        return ReadModules(Member(data, "modules"), Member(data, "connections"));
    }
};

ExchangeControlRig::ExchangeControlRig(Allocator& allocator) noexcept
    : allocator_(&allocator), elements_(allocator), controls_(allocator), connectors_(allocator),
      variables_(allocator), modules_(allocator), document_(allocator), layout_(allocator),
      nodes_(allocator), warnings_(allocator) {
}

Result<void> ExchangeControlRig::Build(const ExchangeControlRigInput& input,
                                       ExchangeMeshFailure& failure) noexcept {
    failure = ExchangeMeshFailure{};
    if (input.asset == nullptr || input.registry == nullptr || input.registry->Names() == nullptr ||
        input.asset->exchangeClass != ExchangeClass::ControlRig || started_) {
        failure.code = AssetDiagnosticCode::InvalidSource;
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    started_ = true;
    NamePool& names = *input.registry->Names();
    ExchangeControlRigBuilder builder{
        {{failure, *allocator_, *input.registry, input.access, input.references, names, warnings_},
         input.asset->objectPath},
        *this,
        input,
        {names, *allocator_},
        exchange_detail::ExchangeRigTypes(*allocator_),
        {variables_, *allocator_}};
    return builder.Run();
}

Result<void> ExchangeControlRig::WriteModule(ObjectRegistry& registry,
                                             const ObjectAccessContext& access, ObjectHandle output,
                                             ControlRig& rig, usize index,
                                             ObjectHandle moduleRig) noexcept {
    const auto added = registry.AddElement(access, output, rig.modules);
    if (!added) {
        return Result<void>::Failure(added.Error());
    }

    ExchangeControlRigModule& source = modules_[index];
    ControlRigModuleEntry& entry = rig.modules[added.Value()];
    entry.name = source.name;
    entry.parent = source.parent;
    entry.values = Move(source.values);
    entry.bindings = Move(source.bindings);
    entry.connections = Move(source.connections);
    return registry.SetElementReference(access, output, rig.modules, added.Value(), entry.rig,
                                        moduleRig);
}

Result<void> ExchangeControlRig::Write(ObjectRegistry& registry, const ObjectAccessContext& access,
                                       ObjectHandle output,
                                       Span<const ObjectHandle> moduleRigs) noexcept {
    if (moduleRigs.Size() != modules_.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    exchange_detail::ExchangeObjectWriter writer{registry, access, *allocator_};
    return writer.With<ControlRig>(output, [&](ControlRig& rig) noexcept -> Result<void> {
        if (auto cleared = registry.ClearElements(access, output, rig.modules); !cleared) {
            return cleared;
        }

        for (usize index = 0; index < modules_.Size(); ++index) {
            if (auto added = WriteModule(registry, access, output, rig, index, moduleRigs[index]);
                !added) {
                return added;
            }
        }

        rig.elements = Move(elements_);
        rig.controls = Move(controls_);
        rig.connectors = Move(connectors_);
        rig.program.Clear();
#if ROCKS_WITH_EDITOR_DATA
        rig.variables = Move(variables_);
        rig.document = Move(document_);
        rig.layout = Move(layout_);
        if (auto assigned = rig.previewMesh.TryAssign(previewMesh_, StringView()); !assigned) {
            return assigned;
        }

        return rig.skeletonSource.TryAssign(skeletonSource_, StringView());
#else
        return Result<void>::Success();
#endif
    });
}

} // namespace rocks
