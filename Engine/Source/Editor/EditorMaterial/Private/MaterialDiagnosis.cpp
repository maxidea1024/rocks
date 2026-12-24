#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialDiagnosis.h"

#include <AssetCooker/EditorDependencyOpener.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Material/Material.generated.h>
#include <Material/Material.h>
#include <MaterialCompiler/MaterialConstants.h>
#include <MaterialCompiler/MaterialSourceWriter.h>
#include <MaterialCompiler/MaterialTranslation.h>
#include <MaterialCompiler/MaterialTranslator.h>
#include <MaterialCook/MaterialCookCatalog.h>
#include <MaterialCook/MaterialCookGatherContext.h>
#include <MaterialCook/MaterialOutputNode.h>
#include <MaterialCook/MaterialTranslationPrepared.h>
#include <NodeGraph/GraphNodeTitle.h>
#include <NodeGraph/NodeTypeRegistry.h>
#include <Object/ObjectRegistry.h>

namespace rocks::editor {

namespace {

constexpr StringView MissingOutputMessage = "The material has no Material Output node";
// 상수 블록 한 칸(float4)의 크기다.
constexpr uint32 ConstantVectorBytes = 16;

const nodegraph::GraphNode* FindGraphNode(const nodegraph::GraphDocument& document,
                                          Guid id) noexcept {
    for (const nodegraph::Graph& graph : document.graphs) {
        for (const nodegraph::GraphNode& node : graph.nodes) {
            if (node.id == id) {
                return &node;
            }
        }
    }

    return nullptr;
}

} // namespace

MaterialDiagnosis::MaterialDiagnosis(Allocator& allocator, const Sources& sources) noexcept
    : allocator_(allocator), sources_(sources), found_(allocator), dependencies_(allocator) {
}

MaterialDiagnosis::~MaterialDiagnosis() noexcept = default;

Result<MaterialDiagnosisChange> MaterialDiagnosis::Update() noexcept {
    using ChangeResult = Result<MaterialDiagnosisChange>;
    Findings next(allocator_);
    bool unchanged = false;
    if (auto examined = Examine(next, unchanged); !examined) {
        // 틀린 앞 결과를 남기지 않는다. 다음에 부르면 다시 번역한다.
        found_ = Findings(allocator_);
        key_.Reset();
        return ChangeResult::Failure(examined.Error());
    }

    if (unchanged) {
        return ChangeResult::Success({});
    }

    const MaterialDiagnosisChange change = Compare(next);
    found_ = Move(next);
    return ChangeResult::Success(change);
}

bool MaterialDiagnosis::HasDependencyChanges() const noexcept {
    for (const EditorPackageStamp& seen : dependencies_) {
        if (!SameEditorPackageContent(seen, StampEditorPackage(sources_.packages, seen.id))) {
            return true;
        }
    }

    return false;
}

Result<void> MaterialDiagnosis::Examine(Findings& out, bool& unchanged) noexcept {
    ObjectRegistry& registry = sources_.packages.Registry();
    const ObjectAccessContext access = sources_.packages.Access();
    const NamePool* names = registry.Names();
    if (names == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    // 여기서 실패해도 같은 변경을 되풀이해 보지 않는다.
    for (EditorPackageStamp& seen : dependencies_) {
        seen = StampEditorPackage(sources_.packages, seen.id);
    }

    // 연 의존 패키지는 열어 둔다. 닫으면 편집할 때마다 다시 읽는다.
    uint64 opens = 0;
    EditorDependencyOpener opener(sources_.packages, opens);
    const MaterialCookGatherContext gather{
        .registry = &registry, .access = access, .opener = &opener};
    // 머티리얼 읽기 borrow를 쥐므로 이 함수 안에서 끝낸다. 저장 전에는 참조가 아직 맞춰지지 않을 수
    // 있어 MissingReference는 보지 않는다.
    MaterialTranslationPrepared prepared(allocator_);
    if (auto ready = prepared.Prepare(gather, sources_.catalog, sources_.material); !ready) {
        return ready;
    }

    if (auto stamped = StampDependencies(prepared); !stamped) {
        return stamped;
    }

    const nodegraph::GraphDocument& document = prepared.Root()->graph;
    if (!HasMaterialOutput(document, *names)) {
        // 번역기는 이 경우를 내부 오류와 구별하지 않으므로 먼저 본다.
        key_.Reset();
        nodegraph::GraphDiagnostic missing(allocator_);
        missing.asset = prepared.RootId().value;
        missing.graph = document.mainGraph;
        out.errors = 1;
        if (auto written = missing.message.TryAssign(MissingOutputMessage); !written) {
            return written;
        }

        return AddFinding(missing, String(allocator_), out);
    }

    auto key = prepared.TranslationKey(registry, access, sources_.catalog, nullptr, sources_.target,
                                       Guid{});
    if (!key) {
        return Result<void>::Failure(key.Error());
    }

    if (key_ && *key_ == key.Value()) {
        unchanged = true;
        return Result<void>::Success();
    }

    if (auto translated = Translate(prepared, out); !translated) {
        return translated;
    }

    key_ = key.Value();
    return Result<void>::Success();
}

Result<void> MaterialDiagnosis::Translate(const MaterialTranslationPrepared& prepared,
                                          Findings& out) noexcept {
    using nodegraph::GraphDiagnosticSeverity;
    NamePool& names = *sources_.packages.Registry().Names();
    const nodegraph::GraphDocument& document = prepared.Root()->graph;
    material::MaterialTranslation translation(allocator_);
    const material::MaterialTranslationInput input =
        prepared.Input(sources_.catalog, names, nullptr, sources_.target);
    ++translations_;
    if (auto done = material::TranslateMaterial(allocator_, input, translation); !done) {
        return done;
    }

    // 셰이더 원문으로 쓸 수 없는 값도 쿠킹을 막는다.
    material::MaterialGeneratedSource source(allocator_);
    if (translation.succeeded) {
        auto written =
            material::WriteMaterialSource(allocator_, translation.module, prepared.Traits(),
                                          prepared.RootId().value, document.mainGraph, source);
        if (!written) {
            return written;
        }
    }

    const nodegraph::GraphDiagnosticList* const lists[] = {&translation.diagnostics,
                                                           &source.diagnostics};
    constexpr GraphDiagnosticSeverity Order[] = {GraphDiagnosticSeverity::Error,
                                                 GraphDiagnosticSeverity::Warning};
    for (const GraphDiagnosticSeverity severity : Order) {
        for (const nodegraph::GraphDiagnosticList* list : lists) {
            if (auto collected = Collect(document, *list, severity, out); !collected) {
                return collected;
            }
        }

        if (severity == GraphDiagnosticSeverity::Error) {
            out.errors = out.diagnostics.items.Size();
        }
    }

    return out.errors == 0 && source.succeeded ? ReadStatistics(translation, out)
                                               : Result<void>::Success();
}

Result<void> MaterialDiagnosis::ReadStatistics(const material::MaterialTranslation& translation,
                                               Findings& out) const noexcept {
    material::MaterialConstants constants(allocator_);
    if (auto built = material::BuildMaterialConstants(translation.module, constants); !built) {
        return built;
    }

    out.statistics =
        MaterialStatistics{.textures = static_cast<uint32>(translation.module.Textures().Size()),
                           .samplers = translation.samplers,
                           .maxSamplers = sources_.target.maxSamplers,
                           .interpolants = translation.module.InterpolantComponents(),
                           .constantBytes = constants.floatVectors * ConstantVectorBytes,
                           .values = static_cast<uint32>(translation.module.Values().Size())};
    return Result<void>::Success();
}

Result<void> MaterialDiagnosis::Collect(const nodegraph::GraphDocument& document,
                                        const nodegraph::GraphDiagnosticList& from,
                                        nodegraph::GraphDiagnosticSeverity severity,
                                        Findings& out) const noexcept {
    for (const nodegraph::GraphDiagnostic& diagnostic : from.items) {
        if (diagnostic.severity != severity) {
            continue;
        }

        String title(allocator_);
        if (const nodegraph::GraphNode* node = FindGraphNode(document, diagnostic.node)) {
            if (auto read = nodegraph::ReadGraphNodeTitle(
                    sources_.catalog.Registry(), document.domain, *node, allocator_, title);
                !read) {
                return read;
            }
        }

        if (auto added = AddFinding(diagnostic, Move(title), out); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> MaterialDiagnosis::AddFinding(const nodegraph::GraphDiagnostic& diagnostic,
                                           String&& title, Findings& out) noexcept {
    if (auto named = out.titles.TryPushBack(Move(title)); !named) {
        return named;
    }

    return out.diagnostics.Add(diagnostic.severity, diagnostic.code, diagnostic.asset,
                               diagnostic.graph, diagnostic.node, diagnostic.pin,
                               diagnostic.message.View());
}

Result<void>
MaterialDiagnosis::StampDependencies(const MaterialTranslationPrepared& prepared) noexcept {
    dependencies_.Clear();
    for (const MaterialCookReference& reference : prepared.Sources().References()) {
        // 역할만 다른 같은 에셋이 잇달아 올 수 있다. 두 번 보아도 답은 같다.
        if (auto stamped =
                dependencies_.TryPushBack(StampEditorPackage(sources_.packages, reference.asset));
            !stamped) {
            return stamped;
        }
    }

    return Result<void>::Success();
}

MaterialDiagnosisChange MaterialDiagnosis::Compare(const Findings& next) const noexcept {
    MaterialDiagnosisChange change;
    change.statistics = !(found_.statistics == next.statistics);
    change.diagnostics = !nodegraph::SameGraphDiagnostics(found_.diagnostics, next.diagnostics);
    for (usize index = 0; !change.diagnostics && index < next.titles.Size(); ++index) {
        change.diagnostics = !(found_.titles[index].View() == next.titles[index].View());
    }

    change.errors = found_.errors != next.errors;
    for (usize index = 0; !change.errors && index < next.errors; ++index) {
        change.errors = !nodegraph::SameGraphDiagnostic(found_.diagnostics.items[index],
                                                        next.diagnostics.items[index]);
    }

    return change;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
