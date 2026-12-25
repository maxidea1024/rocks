#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialDiagnosis.h"

#include "NodeTitles/MaterialAssetTitles.h"

#include <AssetCooker/EditorDependencyOpener.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <ContentHashing/ContentHasher.h>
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
#include <MaterialCook/MaterialNodePreview.h>
#include <MaterialCook/MaterialOutputNode.h>
#include <MaterialCook/MaterialTranslationPrepared.h>
#include <NodeGraph/GraphNodeTitle.h>
#include <NodeGraph/GraphReadView.h>
#include <NodeGraph/NodeTypeRegistry.h>
#include <Object/ObjectRegistry.h>
#include <ShaderCompiler/DevelopmentMaterialBundles.h>

namespace rocks::editor {

namespace {

constexpr StringView MissingOutputMessage = "The material has no Material Output node";
// 상수 블록 한 칸(float4)의 크기다.
constexpr uint32 ConstantVectorBytes = 16;

struct FoundGraphNode {
    const nodegraph::Graph* graph = nullptr;
    const nodegraph::GraphNode* node = nullptr;
};

FoundGraphNode FindGraphNode(const nodegraph::GraphDocument& document, Guid id) noexcept {
    for (const nodegraph::Graph& graph : document.graphs) {
        for (const nodegraph::GraphNode& node : graph.nodes) {
            if (node.id == id) {
                return {&graph, &node};
            }
        }
    }

    return {};
}

// 펼친 사본이면 부른 노드와 호출 경로다. 아니면 node 자신이고 경로는 비었다.
struct FoundSite {
    Guid node{};
    StringView path;
};

FoundSite FindSite(Span<const material::MaterialExpandedSite> sites, Guid node) noexcept {
    for (const material::MaterialExpandedSite& expanded : sites) {
        if (expanded.site == node) {
            return {expanded.node, expanded.path.View()};
        }
    }

    return {node, StringView()};
}

// 그래프 구조는 번역 키가 보므로 노드 속성만 더한다.
void HashNodeProperties(const nodegraph::GraphDocument& document, ContentHasher& hasher) noexcept {
    for (const nodegraph::Graph& graph : document.graphs) {
        for (const nodegraph::GraphNode& node : graph.nodes) {
            const uint64 head[] = {node.id.high, node.id.low, node.properties.bytes.Size()};
            hasher.Update(Span<const uint8>(reinterpret_cast<const uint8*>(head), sizeof(head)));
            hasher.Update(node.properties.bytes.View());
        }
    }
}

ContentHash HashNodeProperties(const MaterialTranslationPrepared& prepared) noexcept {
    ContentHasher hasher;
    HashNodeProperties(prepared.Root()->graph, hasher);
    const MaterialCookSources& sources = prepared.Sources();
    for (usize index = 0; index < sources.GraphCount(); ++index) {
        if (const nodegraph::GraphDocument* document = sources.Graph(index).document) {
            HashNodeProperties(*document, hasher);
        }
    }

    return hasher.Finish();
}

} // namespace

MaterialDiagnosis::MaterialDiagnosis(Allocator& allocator, const Sources& sources) noexcept
    : allocator_(allocator), sources_(sources), translated_(allocator), view_(allocator),
      found_(allocator), marks_(allocator), reported_(allocator), dependencies_(allocator) {
}

MaterialDiagnosis::~MaterialDiagnosis() noexcept = default;

Result<MaterialDiagnosisChange> MaterialDiagnosis::Update() noexcept {
    using ChangeResult = Result<MaterialDiagnosisChange>;
    Findings next(allocator_);
    Findings view(allocator_);
    bool unchanged = false;
    bool isViewUnchanged = !HasViewChange();
    examined_ = false;
    // 실패해도 같은 노드를 프레임마다 다시 하지 않는다.
    examinedNode_ = viewedNode_;
    if (auto examined = Examine(next, unchanged, view, isViewUnchanged); !examined) {
        // 틀린 앞 결과를 남기지 않는다. 다음에 부르면 다시 번역한다.
        translated_ = Findings(allocator_);
        view_ = Findings(allocator_);
        found_ = Findings(allocator_);
        marks_ = nodegraph::GraphDiagnosticList(allocator_);
        key_.Reset();
        ++codeRevision_;
        return ChangeResult::Failure(examined.Error());
    }

    if (!unchanged) {
        codeRevision_ += translated_.source.View() == next.source.View() ? 0 : 1;
        translated_ = Move(next);
    }

    if (!isViewUnchanged) {
        view_ = Move(view);
    }

    examined_ = true;
    return Present();
}

bool MaterialDiagnosis::HasShaderChanges() const noexcept {
    return examined_ && sources_.shaders != nullptr &&
           sources_.shaders->ResultsRevision() != shaderRevision_;
}

bool MaterialDiagnosis::HasNameChanges() const noexcept {
    return examined_ && sources_.titles != nullptr && sources_.titles->Revision() != namesRevision_;
}

Result<MaterialDiagnosisChange> MaterialDiagnosis::UpdateShaderErrors() noexcept {
    return Present();
}

Result<MaterialDiagnosisChange> MaterialDiagnosis::Present() noexcept {
    using ChangeResult = Result<MaterialDiagnosisChange>;
    if (sources_.shaders != nullptr) {
        // 읽는 사이 또 끝나면 다음에 다시 본다.
        shaderRevision_ = sources_.shaders->ResultsRevision();
    }

    Findings next(allocator_);
    Findings view(allocator_);
    nodegraph::GraphDiagnosticList marks(allocator_);
    MaterialShaderVerdict verdict = MaterialShaderVerdict::Pending;
    MaterialShaderVerdict viewVerdict = MaterialShaderVerdict::Pending;
    Result<void> made = Result<void>::Success();
    if (HasNameChanges()) {
        namesRevision_ = sources_.titles->Revision();
        made = RefreshTitles(translated_);
        if (made) {
            made = RefreshTitles(view_);
        }
    }

    if (made) {
        made = Combine(translated_, next, verdict);
    }

    if (made) {
        made = Combine(view_, view, viewVerdict);
    }

    if (made) {
        made = JoinMarks(next, view, marks);
    }

    if (!made) {
        found_ = Findings(allocator_);
        marks_ = nodegraph::GraphDiagnosticList(allocator_);
        ++codeRevision_;
        return ChangeResult::Failure(made.Error());
    }

    MaterialDiagnosisChange change = Compare(next);
    codeRevision_ += change.diagnostics ? 1 : 0;
    change.marks = !nodegraph::SameGraphDiagnostics(marks_, marks);
    found_ = Move(next);
    marks_ = Move(marks);
    auto noted = NoteErrors(verdict);
    if (!noted) {
        return ChangeResult::Failure(noted.Error());
    }

    change.newErrors = noted.Value();
    return ChangeResult::Success(change);
}

Result<void> MaterialDiagnosis::RefreshTitles(Findings& findings) const noexcept {
    if (findings.titles.IsEmpty()) {
        return Result<void>::Success();
    }

    ObjectRegistry& registry = sources_.packages.Registry();
    auto borrow = registry.Resolve<Material>(sources_.packages.Access(), sources_.material);
    auto material = borrow ? borrow.Value().Get() : Result<Material*>::Failure(borrow.Error());
    if (!material) {
        return Result<void>::Failure(material.Error());
    }

    const nodegraph::GraphDocument& document = material.Value()->graph;
    const nodegraph::GraphReadView view(document, sources_.catalog.Registry());
    for (usize index = 0; index < findings.titles.Size(); ++index) {
        // 그 사이 지운 노드의 제목은 다음 번역까지 그대로다.
        const nodegraph::GraphNode* node =
            FindGraphNode(document, findings.diagnostics.items[index].node).node;
        if (node == nullptr) {
            continue;
        }

        nodegraph::GraphNodeTitle title(allocator_);
        if (auto read = ReadTitle(view, *node, title); !read) {
            return read;
        }

        findings.titles[index] = Move(title.name);
    }

    return Result<void>::Success();
}

Result<void> MaterialDiagnosis::Combine(const Findings& translated, Findings& out,
                                        MaterialShaderVerdict& verdict) const noexcept {
    MaterialShaderReport shaders(allocator_);
    // 셰이더를 보지 않으면 번역만으로 끝난 결과다.
    shaders.verdict = sources_.shaders == nullptr ? MaterialShaderVerdict::Compiled
                                                  : MaterialShaderVerdict::Pending;
    if (sources_.shaders != nullptr && !translated.source.IsEmpty()) {
        if (auto read = ReadMaterialShaderReport(*sources_.shaders, translated.source.View(),
                                                 translated.locations.View(), shaders);
            !read) {
            return read;
        }
    }

    verdict = shaders.verdict;
    if (!shaders.errors.IsEmpty()) {
        if (auto added = AddShaderErrors(translated, shaders.errors.View(), out); !added) {
            return added;
        }
    } else {
        out.statistics = translated.statistics;
        out.shaderCount = shaders.shaderCount;
    }

    // 원문이 있으면 번역에는 경고만 있으므로 오류가 여전히 앞이다.
    out.errors = out.diagnostics.items.Size() + translated.errors;
    for (usize index = 0; index < translated.titles.Size(); ++index) {
        String title(allocator_);
        if (auto copied = title.TryAssign(translated.titles[index].View()); !copied) {
            return copied;
        }

        if (auto added = AddFinding(translated.diagnostics.items[index], Move(title),
                                    translated.marks[index].View(), out);
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> MaterialDiagnosis::JoinMarks(const Findings& material, const Findings& view,
                                          nodegraph::GraphDiagnosticList& out) noexcept {
    const auto add = [&out](const nodegraph::GraphDiagnostic& diagnostic) noexcept {
        return out.Add(diagnostic.severity, diagnostic.code, diagnostic.asset, diagnostic.graph,
                       diagnostic.node, diagnostic.pin, diagnostic.message.View());
    };
    for (const nodegraph::GraphDiagnostic& diagnostic : material.diagnostics.items) {
        if (auto added = add(diagnostic); !added) {
            return added;
        }
    }

    // 오류가 앞에 있다.
    for (usize index = 0; index < view.errors; ++index) {
        const nodegraph::GraphDiagnostic& error = view.diagnostics.items[index];
        bool known = false;
        for (usize other = 0; !known && other < material.errors; ++other) {
            const nodegraph::GraphDiagnostic& shown = material.diagnostics.items[other];
            known = shown.node == error.node && shown.pin == error.pin &&
                    shown.message.View() == error.message.View();
        }

        if (known) {
            continue;
        }

        if (auto added = add(error); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> MaterialDiagnosis::AddShaderErrors(const Findings& translated,
                                                Span<const MaterialErrorLine> errors,
                                                Findings& out) const noexcept {
    ObjectRegistry& registry = sources_.packages.Registry();
    auto borrow = registry.Resolve<Material>(sources_.packages.Access(), sources_.material);
    auto material = borrow ? borrow.Value().Get() : Result<Material*>::Failure(borrow.Error());
    if (!material) {
        return Result<void>::Failure(material.Error());
    }

    const nodegraph::GraphDocument& document = material.Value()->graph;
    const nodegraph::GraphReadView view(document, sources_.catalog.Registry());
    for (const MaterialErrorLine& error : errors) {
        const FoundSite site = FindSite(translated.expandedSites.View(), error.node);
        const FoundGraphNode place = FindGraphNode(document, site.node);
        nodegraph::GraphDiagnostic diagnostic(allocator_);
        diagnostic.asset = asset_.value;
        diagnostic.graph = place.graph != nullptr ? place.graph->id : document.mainGraph;
        // 그 사이 지운 노드로는 갈 수 없다.
        diagnostic.node = place.node != nullptr ? place.node->id : Guid{};
        if (auto copied = diagnostic.message.TryAssign(site.path); !copied) {
            return copied;
        }

        if (auto copied = diagnostic.message.TryAppend(error.message.View()); !copied) {
            return copied;
        }

        nodegraph::GraphNodeTitle title(allocator_);
        if (place.node != nullptr) {
            if (auto read = ReadTitle(view, *place.node, title); !read) {
                return read;
            }
        }

        if (auto added = AddFinding(diagnostic, Move(title.name), error.marks.View(), out);
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<bool> MaterialDiagnosis::NoteErrors(MaterialShaderVerdict verdict) noexcept {
    if (found_.errors == 0) {
        // 다시 컴파일하는 동안 잠깐 사라진 셰이더 오류는 기억해 둔다.
        if (!reportedShaders_ || verdict == MaterialShaderVerdict::Compiled) {
            reported_.Clear();
        }

        return Result<bool>::Success(false);
    }

    Array<MaterialErrorLine> errors(allocator_);
    for (usize index = 0; index < found_.errors; ++index) {
        const nodegraph::GraphDiagnostic& diagnostic = found_.diagnostics.items[index];
        MaterialErrorLine line(allocator_);
        line.node = diagnostic.node;
        Result<void> kept = line.message.TryAssign(diagnostic.message.View());
        if (kept) {
            kept = errors.TryPushBack(Move(line));
        }

        if (!kept) {
            return Result<bool>::Failure(kept.Error());
        }
    }

    const bool changed = !SameMaterialErrorLines(errors.View(), reported_.View());
    reported_ = Move(errors);
    reportedShaders_ = translated_.errors == 0;
    return Result<bool>::Success(changed);
}

bool MaterialDiagnosis::HasDependencyChanges() const noexcept {
    return dependencies_.HasChanges(sources_.packages);
}

Result<void> MaterialDiagnosis::Examine(Findings& out, bool& unchanged, Findings& view,
                                        bool& isViewUnchanged) noexcept {
    ObjectRegistry& registry = sources_.packages.Registry();
    const ObjectAccessContext access = sources_.packages.Access();
    const NamePool* names = registry.Names();
    if (names == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    // 여기서 실패해도 같은 변경을 되풀이해 보지 않는다.
    dependencies_.Refresh(sources_.packages);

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

    if (auto tracked = dependencies_.Track(sources_.packages, prepared); !tracked) {
        return tracked;
    }

    asset_ = prepared.RootId();
    const nodegraph::GraphDocument& document = prepared.Root()->graph;
    if (!HasMaterialOutput(document, *names)) {
        // 번역기는 이 경우를 내부 오류와 구별하지 않으므로 먼저 본다.
        key_.Reset();
        isViewUnchanged = false;
        nodegraph::GraphDiagnostic missing(allocator_);
        missing.asset = prepared.RootId().value;
        missing.graph = document.mainGraph;
        out.errors = 1;
        if (auto written = missing.message.TryAssign(MissingOutputMessage); !written) {
            return written;
        }

        return AddFinding(missing, String(allocator_), {}, out);
    }

    auto key = prepared.TranslationKey(registry, access, sources_.catalog, nullptr, sources_.target,
                                       Guid{});
    if (!key) {
        return Result<void>::Failure(key.Error());
    }

    const ContentHash properties = HashNodeProperties(prepared);
    if (key_ && *key_ == key.Value() && properties_ == properties) {
        unchanged = true;
    } else {
        isViewUnchanged = false;
        if (auto translated = Translate(prepared, Guid{}, out); !translated) {
            return translated;
        }
    }

    // 지운 노드의 보기는 쓰는 쪽이 곧 끈다.
    if (!isViewUnchanged && FindGraphNode(document, viewedNode_).node != nullptr) {
        if (auto translated = Translate(prepared, viewedNode_, view); !translated) {
            return translated;
        }
    }

    key_ = key.Value();
    properties_ = properties;
    return Result<void>::Success();
}

Result<void> MaterialDiagnosis::Translate(const MaterialTranslationPrepared& prepared, Guid node,
                                          Findings& out) noexcept {
    using nodegraph::GraphDiagnosticSeverity;
    NamePool& names = *sources_.packages.Registry().Names();
    const nodegraph::GraphDocument& document = prepared.Root()->graph;
    material::MaterialTranslation translation(allocator_);
    material::MaterialTraitsDesc traits = prepared.Traits();
    material::MaterialTranslationInput input =
        prepared.InputWithTraits(traits, sources_.catalog, names, nullptr, sources_.target);
    input.previewNode = node;
    ++translations_;
    const bool isView = !(node == Guid{});
    Result<void> done =
        isView ? TranslateNodeView(allocator_, prepared.Traits(), input, traits, translation)
               : material::TranslateMaterial(allocator_, input, translation);
    if (!done) {
        return done;
    }

    // 셰이더 원문으로 쓸 수 없는 값도 쿠킹을 막는다.
    material::MaterialGeneratedSource source(allocator_);
    if (translation.succeeded) {
        auto written =
            material::WriteMaterialSource(allocator_, translation.module, traits,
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
            if (auto collected =
                    Collect(document, *list, translation.expandedSites.View(), severity, out);
                !collected) {
                return collected;
            }
        }

        if (severity == GraphDiagnosticSeverity::Error) {
            out.errors = out.diagnostics.items.Size();
        }
    }

    if (out.errors != 0 || !source.succeeded) {
        return Result<void>::Success();
    }

    out.source = Move(source.text);
    out.locations = Move(source.locations);
    out.expandedSites = Move(translation.expandedSites);
    // 자원 수는 머티리얼의 것만 보인다.
    return isView ? Result<void>::Success() : ReadStatistics(translation, out);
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
                           .interpolants = translation.interpolants,
                           .constantBytes = constants.floatVectors * ConstantVectorBytes,
                           .values = static_cast<uint32>(translation.module.Values().Size())};
    return Result<void>::Success();
}

Result<void> MaterialDiagnosis::ReadTitle(const nodegraph::GraphReadView& view,
                                          const nodegraph::GraphNode& node,
                                          nodegraph::GraphNodeTitle& out) const noexcept {
    return sources_.titles != nullptr ? sources_.titles->Read(view, node, out)
                                      : nodegraph::ReadGraphNodeTitle(view, node, allocator_, out);
}

Result<void> MaterialDiagnosis::Collect(const nodegraph::GraphDocument& document,
                                        const nodegraph::GraphDiagnosticList& from,
                                        Span<const material::MaterialExpandedSite> sites,
                                        nodegraph::GraphDiagnosticSeverity severity,
                                        Findings& out) const noexcept {
    const nodegraph::GraphReadView view(document, sources_.catalog.Registry());
    for (const nodegraph::GraphDiagnostic& diagnostic : from.items) {
        if (diagnostic.severity != severity) {
            continue;
        }

        const FoundSite site = FindSite(sites, diagnostic.node);
        nodegraph::GraphNodeTitle title(allocator_);
        if (const nodegraph::GraphNode* node = FindGraphNode(document, site.node).node) {
            if (auto read = ReadTitle(view, *node, title); !read) {
                return read;
            }
        }

        if (site.node == diagnostic.node) {
            if (auto added = AddFinding(diagnostic, Move(title.name), {}, out); !added) {
                return added;
            }

            continue;
        }

        // 원문 쓰기의 진단은 펼친 사본을 가리킬 수 있다.
        nodegraph::GraphDiagnostic outer(allocator_);
        outer.severity = diagnostic.severity;
        outer.code = diagnostic.code;
        outer.asset = diagnostic.asset;
        outer.graph = diagnostic.graph;
        outer.node = site.node;
        if (auto copied = outer.message.TryAssign(site.path); !copied) {
            return copied;
        }

        if (auto copied = outer.message.TryAppend(diagnostic.message.View()); !copied) {
            return copied;
        }

        if (auto added = AddFinding(outer, Move(title.name), {}, out); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> MaterialDiagnosis::AddFinding(const nodegraph::GraphDiagnostic& diagnostic,
                                           String&& title, Span<const MaterialCodeMark> marks,
                                           Findings& out) noexcept {
    if (auto named = out.titles.TryPushBack(Move(title)); !named) {
        return named;
    }

    Array<MaterialCodeMark> places(out.marks.GetAllocator());
    if (auto copied = CopyMaterialCodeMarks(marks, places); !copied) {
        return copied;
    }

    if (auto placed = out.marks.TryPushBack(Move(places)); !placed) {
        return placed;
    }

    return out.diagnostics.Add(diagnostic.severity, diagnostic.code, diagnostic.asset,
                               diagnostic.graph, diagnostic.node, diagnostic.pin,
                               diagnostic.message.View());
}

MaterialDiagnosisChange MaterialDiagnosis::Compare(const Findings& next) const noexcept {
    MaterialDiagnosisChange change;
    change.statistics = !(found_.statistics == next.statistics);
    change.shaderCount = found_.shaderCount != next.shaderCount;
    change.diagnostics = !nodegraph::SameGraphDiagnostics(found_.diagnostics, next.diagnostics);
    for (usize index = 0; !change.diagnostics && index < next.titles.Size(); ++index) {
        change.diagnostics =
            !(found_.titles[index].View() == next.titles[index].View()) ||
            !SameMaterialCodeMarks(found_.marks[index].View(), next.marks[index].View());
    }

    return change;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
