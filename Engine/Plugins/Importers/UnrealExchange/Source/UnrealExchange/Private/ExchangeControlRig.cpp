#include <UnrealExchange/ExchangeControlRig.h>

#include <ControlRig/ControlRig.generated.h>
#include <ControlRigTools/ControlRigCatalog.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>

#include "ExchangeContentGuid.h"
#include "ExchangeObjectList.h"
#include "ExchangeRigContext.h"
#include "ExchangeRigElements.h"
#include "ExchangeRigGraphConversion.h"
#include "ExchangeRigNames.h"
#include "ExchangeRigTypes.h"
#include "ExchangeRigValue.h"
#include "ExchangeRigVariables.h"

// 교환 Control Rig → ControlRig 변환이다(Docs/Design/UnrealExchange 27.4절).

namespace rocks {

namespace exchange_control_rig {

using namespace exchange_detail;
using Row = ExchangeControlRigRow;

// ExchangeControlRigType의 차례다.
constexpr StringView RigTypeNames[] = {"IndependentRig", "RigModule", "ModularRig"};
static_assert(static_cast<usize>(ExchangeControlRigType::ModularRig) == 2,
              "the Unreal rig types must follow the order of ExchangeControlRigType");

// ControlRig::variables의 상한이다.
constexpr usize MaxVariables = 4096;

// 이름을 바꿔야 해 뒤로 미룬 변수다.
struct RenamedVariable {
    explicit RenamedVariable(Allocator& allocator) noexcept : place(allocator) {
    }

    usize index = 0;
    Name source;
    // UE의 이름과 구조 안의 자리다.
    String place;
};

} // namespace exchange_control_rig

// ExchangeControlRig::Build의 단계들이다.
struct ExchangeControlRigBuilder : exchange_detail::ExchangeRigContext {
    using Field = exchange_detail::ExchangeField;
    using Row = ExchangeControlRigRow;

    ExchangeControlRig& out;
    const ExchangeControlRigInput& input;
    exchange_detail::ExchangeRigNames elementNames;
    exchange_detail::ExchangeRigNames variableNames;
    exchange_detail::ExchangeRigTypes types;
    // 그래프에서 변수를 찾는 표다.
    exchange_detail::ExchangeRigVariables graphVariables;
    Array<exchange_control_rig::RenamedVariable> renamedVariables;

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

    // 변수 하나를 칸마다 하나씩 더한다.
    Result<void> ReadVariable(JsonValue item) noexcept {
        StringView text;
        if (!exchange_detail::ReadString(exchange_detail::Member(item, "name"), text) ||
            text.IsEmpty()) {
            return CorruptRow(Row::Variables, "data.variables");
        }

        Array<exchange_detail::ExchangeRigCell> cells(allocator);
        const auto isKnown = types.Flatten(item, cells);
        if (!isKnown) {
            return Result<void>::Failure(isKnown.Error());
        }

        if (!isKnown.Value() ||
            out.variables_.Size() + cells.Size() > exchange_control_rig::MaxVariables) {
            return WarnItem(Row::Variables, text,
                            isKnown.Value()
                                ? StringView("the rig has too many variables; it is not imported")
                                : StringView("Rocks rigs have no variable of this type; it is not "
                                             "imported"));
        }

        const usize first = out.variables_.Size();
        for (const exchange_detail::ExchangeRigCell& cell : cells) {
            if (auto added = AddVariable(item, text, cell); !added) {
                return added;
            }
        }

        const auto name = names.TryIntern(text);
        return name ? graphVariables.Add(name.Value(), first, cells.Size())
                    : Result<void>::Failure(name.Error());
    }

    Result<void> AddVariable(JsonValue item, StringView text,
                             const exchange_detail::ExchangeRigCell& cell) noexcept {
        using exchange_detail::Member;
        StringBuilder<128> place(allocator);
        auto placed = cell.path.IsEmpty() ? place.TryAppend(text)
                                          : place.TryAppendFormat("{}.{}", text, cell.path.View());
        if (!placed) {
            return placed;
        }

        const auto source = names.TryIntern(place.View());
        if (!source) {
            return source.Error() == ErrorCode::InvalidArgument
                       ? CorruptRow(Row::Variables, "data.variables")
                       : Result<void>::Failure(source.Error());
        }

        ControlRigVariable variable(allocator);
        // 바꿀 것이 없는 이름이 먼저 자리를 차지한다.
        if (exchange_detail::ExchangeRigNames::NeedsChange(place.View())) {
            exchange_control_rig::RenamedVariable renamed(allocator);
            renamed.index = out.variables_.Size();
            renamed.source = source.Value();
            if (auto kept = renamed.place.TryAssign(place.View()); !kept) {
                return kept;
            }

            if (auto kept = renamedVariables.TryPushBack(Move(renamed)); !kept) {
                return kept;
            }
        } else if (auto named = NameVariable(source.Value(), place.View(), variable); !named) {
            return named;
        }

        variable.type = exchange_detail::ExchangeRigValueType(cell.leaf);
        variable.isArray = cell.isArray;
        StringView tooltip;
        if (!exchange_detail::OptBool(Member(item, "isPublic"), variable.isPublic) ||
            !exchange_detail::OptString(Member(item, "tooltip"), tooltip)) {
            return CorruptRow(Row::Variables, text);
        }

        if (!tooltip.IsEmpty()) {
            variable.tooltip = Text::FromValue(tooltip);
            if (variable.tooltip.IsEmpty()) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }
        }

        exchange_detail::ExchangeRigValueReader values(names, elementNames);
        const auto isExact = values.Read(Member(item, "value"), cell, variable.defaultValue);
        if (!isExact) {
            return Result<void>::Failure(isExact.Error());
        }

        if (!isExact.Value()) {
            if (auto warned = WarnItem(Row::Variables, text,
                                       "its default value cannot be kept as it is; the nearest or "
                                       "default value is used");
                !warned) {
                return warned;
            }
        }

        if (values.HasOldName()) {
            if (auto warned =
                    WarnItem(Row::Variables, text, exchange_detail::ExchangeRigOldNameReason);
                !warned) {
                return warned;
            }
        }

        return out.variables_.TryPushBack(Move(variable));
    }

    Result<void> NameVariable(Name source, StringView place,
                              ControlRigVariable& variable) noexcept {
        // 변수에는 종류가 없다. 이름만 견준다.
        const auto name = variableNames.Add({RigElementKind::Bone, source}, place);
        if (!name) {
            return Result<void>::Failure(name.Error());
        }

        variable.name = name.Value();
        if (variable.name != source) {
            Log::Info(exchange_detail::LogUnrealExchangeControlRig,
                      "Unreal Control Rig {Asset}: the variable {Item} is renamed; its name is "
                      "taken or has \"/\"",
                      asset, place);
        }

        return Result<void>::Success();
    }

    Result<void> ReadVariables(JsonValue items) noexcept {
        const auto read = [&](JsonValue item, usize) noexcept { return ReadVariable(item); };
        if (auto done = ForEach(items, Row::Variables, "data.variables", read); !done) {
            return done;
        }

        for (const exchange_control_rig::RenamedVariable& renamed : renamedVariables) {
            if (auto named = NameVariable(renamed.source, renamed.place.View(),
                                          out.variables_[renamed.index]);
                !named) {
                return named;
            }
        }

        return Result<void>::Success();
    }

    // 아직 옮기지 않는 목록이다. 말없이 버리지 않는다.
    Result<void> WarnIfAny(StringView key, Row row, StringView place, StringView reason) noexcept {
        const JsonValue items = exchange_detail::Member(input.asset->data, key);
        if (items.IsValid() && !items.IsArray()) {
            return CorruptRow(row, place);
        }

        return items.IsValid() && items.Size() != 0 ? WarnItem(row, place, reason)
                                                    : Result<void>::Success();
    }

    Result<void> ConvertGraphs(JsonValue graphs) noexcept {
        if (out.type_ == ExchangeControlRigType::ModularRig) {
            // UE도 조립 rig 자신의 그래프는 돌리지 않는다.
            return WarnIfAny("graphs", Row::Graphs, "data.graphs",
                             "the graphs of a modular rig do not run; they are not imported");
        }

        const exchange_detail::ExchangeRigGraphConversionInput conversionInput{graphs,
                                                                               types,
                                                                               elementNames,
                                                                               graphVariables,
                                                                               out.variables_,
                                                                               out.elements_.View(),
                                                                               out.controls_.View(),
                                                                               out.document_,
                                                                               out.layout_,
                                                                               input.documentNodes};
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

        if (auto read = ReadVariables(Member(data, "variables")); !read) {
            return read;
        }

        if (auto converted = ConvertGraphs(Member(data, "graphs")); !converted) {
            return converted;
        }

        if (auto warned = WarnIfAny("modules", Row::Modules, "data.modules",
                                    "the modules are not imported; add them by hand");
            !warned) {
            return warned;
        }

        return WarnIfAny("connections", Row::Modules, "data.connections",
                         "the connections of the modules are not imported; add them by hand");
    }
};

ExchangeControlRig::ExchangeControlRig(Allocator& allocator) noexcept
    : allocator_(&allocator), elements_(allocator), controls_(allocator), connectors_(allocator),
      variables_(allocator), document_(allocator), layout_(allocator), warnings_(allocator) {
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
        {names, *allocator_},
        exchange_detail::ExchangeRigTypes(*allocator_),
        {variables_, *allocator_},
        Array<exchange_control_rig::RenamedVariable>(*allocator_)};
    return builder.Run();
}

Result<void> ExchangeControlRig::Write(ObjectRegistry& registry, const ObjectAccessContext& access,
                                       ObjectHandle output) noexcept {
    exchange_detail::ExchangeObjectWriter writer{registry, access, *allocator_};
    return writer.With<ControlRig>(output, [&](ControlRig& rig) noexcept -> Result<void> {
        if (auto cleared = registry.ClearElements(access, output, rig.modules); !cleared) {
            return cleared;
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
