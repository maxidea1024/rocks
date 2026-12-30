#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialDiagnosis.h"

#include "Functions/MaterialFunctionOutputs.h"
#include "Functions/MaterialStandIn.h"
#include "Functions/MaterialSubject.h"
#include "MaterialDiagnosticPlace.h"
#include "NodeTitles/MaterialAssetTitles.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <ContentHashing/ContentHasher.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <EditorFramework/Shell/AppliedDependencyOpener.h>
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

// 상수 블록 한 칸(float4)의 크기다.
constexpr uint32 ConstantVectorBytes = 16;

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

bool SameNodes(Span<const Guid> left, Span<const Guid> right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        if (!(left[index] == right[index])) {
            return false;
        }
    }

    return true;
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
      found_(allocator), marks_(allocator), reported_(allocator), outputs_(allocator),
      dependencies_(allocator, sources.applied) {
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

Result<ObjectHandle> MaterialDiagnosis::OpenRoot() const noexcept {
    // 번역한 뒤에 적용하면 그때 읽은 임시 판이 사라지므로 객체를 기억하지 않고 다시 연다.
    uint64 opens = 0;
    AppliedDependencyOpener opener(sources_.packages, opens, sources_.applied, sources_.edited);
    auto package = opener.Open(asset_, nullptr);
    if (!package) {
        return package;
    }

    return sources_.packages.Registry().FindChild(sources_.packages.Access(), package.Value(),
                                                  StringView());
}

Result<void> MaterialDiagnosis::RefreshTitles(Findings& findings) const noexcept {
    if (findings.titles.IsEmpty()) {
        return Result<void>::Success();
    }

    ObjectRegistry& registry = sources_.packages.Registry();
    auto root = OpenRoot();
    if (!root) {
        return Result<void>::Failure(root.Error());
    }

    const auto subject = MaterialSubject::Read(registry, sources_.packages.Access(), root.Value());
    if (!subject) {
        return Result<void>::Failure(subject.Error());
    }

    const nodegraph::GraphDocument& document = subject.Value().Graph();
    const nodegraph::GraphReadView view(document, sources_.catalog.Registry());
    for (usize index = 0; index < findings.titles.Size(); ++index) {
        // 그 사이 지운 노드의 제목은 다음 번역까지 그대로다.
        const nodegraph::GraphNode* node =
            FindMaterialNode(document, findings.diagnostics.items[index].node).node;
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

        if (auto added =
                AddFinding(translated.diagnostics.items[index], Move(title),
                           translated.marks[index].View(), translated.innerSites[index], out);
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
    auto root = OpenRoot();
    if (!root) {
        return Result<void>::Failure(root.Error());
    }

    const auto subject = MaterialSubject::Read(registry, sources_.packages.Access(), root.Value());
    if (!subject) {
        return Result<void>::Failure(subject.Error());
    }

    const nodegraph::GraphDocument& document = subject.Value().Graph();
    const nodegraph::GraphReadView view(document, sources_.catalog.Registry());
    for (const MaterialErrorLine& error : errors) {
        const MaterialDiagnosticSite site =
            FindMaterialSite(translated.expandedSites.View(), error.node);
        const MaterialNodePlaceInGraph place = FindMaterialNode(document, site.node);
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

        if (auto added =
                AddFinding(diagnostic, Move(title.name), error.marks.View(), site.inner, out);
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

    auto translated = OpenTranslated();
    if (!translated) {
        return Result<void>::Failure(translated.Error());
    }

    // 임시 머티리얼은 함수와 id가 같다. 그것을 함수의 적용한 판으로 바꾸지 않게 한다. 연 의존
    // 패키지는 열어 둔다. 닫으면 편집할 때마다 다시 읽는다.
    const AssetId self =
        sources_.standIn != nullptr ? sources_.standIn->FunctionAsset() : sources_.edited;
    uint64 opens = 0;
    AppliedDependencyOpener opener(sources_.packages, opens, sources_.applied, self);
    const MaterialCookGatherContext gather{.registry = &registry,
                                           .access = access,
                                           .opener = &opener,
                                           .nodes = &sources_.catalog.Nodes()};
    Array<Guid> outputs(allocator_);
    if (auto listed = ListOutputs(*names, outputs); !listed) {
        return listed;
    }

    // 머티리얼 읽기 borrow를 쥐므로 이 함수 안에서 끝낸다.
    MaterialTranslationPrepared prepared(allocator_);
    if (auto ready = prepared.Prepare(gather, sources_.catalog, translated.Value()); !ready) {
        return ready;
    }

    if (auto tracked = dependencies_.Track(sources_.packages, prepared); !tracked) {
        return tracked;
    }

    const bool isFunction = sources_.standIn != nullptr;
    asset_ = isFunction ? self : prepared.RootId();
    const nodegraph::GraphDocument& document = prepared.Root()->graph;
    if (isFunction ? outputs.IsEmpty() : !HasMaterialOutput(document, *names)) {
        // 번역기는 이 경우를 내부 오류와 구별하지 않으므로 먼저 본다.
        key_.Reset();
        isViewUnchanged = false;
        nodegraph::GraphDiagnostic missing(allocator_);
        missing.asset = asset_.value;
        missing.graph = document.mainGraph;
        out.errors = 1;
        if (auto written = missing.message.TryAssign(isFunction ? MissingFunctionOutputMessage
                                                                : MissingMaterialOutputMessage);
            !written) {
            return written;
        }

        return AddFinding(missing, String(allocator_), {}, {}, out);
    }

    auto key = prepared.TranslationKey(registry, access, sources_.catalog, nullptr, sources_.target,
                                       Guid{});
    if (!key) {
        return Result<void>::Failure(key.Error());
    }

    const ContentHash properties = HashNodeProperties(prepared);
    const bool isSameResult = SameNodes(outputs_.View(), outputs.View());
    if (key_ && *key_ == key.Value() && properties_ == properties && isSameResult) {
        unchanged = true;
    } else {
        isViewUnchanged = false;
        // 실패하면 다음에 모두 다시 번역한다.
        key_.Reset();
        if (auto done = TranslateResult(prepared, outputs.View(), out); !done) {
            return done;
        }
    }

    // 지운 노드의 보기는 쓰는 쪽이 곧 끈다. 함수의 출력은 위에서 이미 보았다.
    if (!isViewUnchanged && !outputs.Contains(viewedNode_) &&
        FindMaterialNode(document, viewedNode_).node != nullptr) {
        if (auto done = Translate(prepared, viewedNode_, false, view); !done) {
            return done;
        }
    }

    outputs_ = Move(outputs);

    key_ = key.Value();
    properties_ = properties;
    return Result<void>::Success();
}

Result<ObjectHandle> MaterialDiagnosis::OpenTranslated() const noexcept {
    return sources_.standIn != nullptr ? sources_.standIn->Refresh()
                                       : Result<ObjectHandle>::Success(sources_.material);
}

Result<void> MaterialDiagnosis::ListOutputs(const NamePool& names,
                                            Array<Guid>& out) const noexcept {
    if (sources_.standIn == nullptr) {
        return Result<void>::Success();
    }

    // 부모가 없는 함수 인스턴스는 볼 그래프가 없다.
    const ObjectHandle function = sources_.standIn->Function();
    if (function.IsNull()) {
        return Result<void>::Failure(ErrorCode::DependencyFailed);
    }

    const auto subject =
        MaterialSubject::Read(sources_.packages.Registry(), sources_.packages.Access(), function);
    if (!subject) {
        return Result<void>::Failure(subject.Error());
    }

    if (auto listed = ListMaterialFunctionOutputs(subject.Value().Graph(), subject.Value().Layout(),
                                                  names, out);
        !listed) {
        return listed;
    }

    for (usize index = 1; index < out.Size(); ++index) {
        if (out[index] == viewedNode_) {
            // 나머지의 순서는 지킨다.
            for (usize moved = index; moved > 0; --moved) {
                out[moved] = out[moved - 1];
            }

            out[0] = viewedNode_;
            break;
        }
    }

    return Result<void>::Success();
}

Result<void> MaterialDiagnosis::TranslateResult(const MaterialTranslationPrepared& prepared,
                                                Span<const Guid> outputs, Findings& out) noexcept {
    if (outputs.IsEmpty()) {
        return Translate(prepared, Guid{}, true, out);
    }

    Array<Findings> found(allocator_);
    for (const Guid& output : outputs) {
        Findings each(allocator_);
        if (auto done = Translate(prepared, output, output == outputs[0], each); !done) {
            return done;
        }

        if (auto kept = found.TryPushBack(Move(each)); !kept) {
            return kept;
        }
    }

    return MergeOutputs(found.View(), out);
}

Result<void> MaterialDiagnosis::MergeOutputs(Span<Findings> found, Findings& out) noexcept {
    const auto isKnown = [&out](const nodegraph::GraphDiagnostic& diagnostic) noexcept {
        for (const nodegraph::GraphDiagnostic& shown : out.diagnostics.items) {
            if (shown.severity == diagnostic.severity && shown.node == diagnostic.node &&
                shown.pin == diagnostic.pin && shown.message.View() == diagnostic.message.View()) {
                return true;
            }
        }

        return false;
    };
    const auto add = [&](Findings& from, usize begin, usize end) noexcept -> Result<void> {
        for (usize index = begin; index < end; ++index) {
            const nodegraph::GraphDiagnostic& diagnostic = from.diagnostics.items[index];
            if (isKnown(diagnostic)) {
                continue;
            }

            if (auto added = AddFinding(diagnostic, Move(from.titles[index]),
                                        from.marks[index].View(), from.innerSites[index], out);
                !added) {
                return added;
            }
        }

        return Result<void>::Success();
    };
    for (Findings& from : found) {
        if (auto added = add(from, 0, from.errors); !added) {
            return added;
        }
    }

    out.errors = out.diagnostics.items.Size();
    for (Findings& from : found) {
        if (auto added = add(from, from.errors, from.diagnostics.items.Size()); !added) {
            return added;
        }
    }

    Findings& shown = found[0];
    out.source = Move(shown.source);
    out.locations = Move(shown.locations);
    out.expandedSites = Move(shown.expandedSites);
    if (out.errors == 0) {
        out.statistics = shown.statistics;
    }

    return Result<void>::Success();
}

Result<void> MaterialDiagnosis::Translate(const MaterialTranslationPrepared& prepared, Guid node,
                                          bool countsResources, Findings& out) noexcept {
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
        auto written = material::WriteMaterialSource(allocator_, translation.module, traits,
                                                     asset_.value, document.mainGraph, source);
        if (!written) {
            return written;
        }
    }

    // 임시 머티리얼의 노드는 함수의 노드다.
    for (nodegraph::GraphDiagnostic& diagnostic : translation.diagnostics.items) {
        if (diagnostic.asset == prepared.RootId().value) {
            diagnostic.asset = asset_.value;
        }
    }

    // 원문 쓰기의 진단은 사본을 가리키므로 안쪽 자리를 expandedSites에서 찾는다.
    struct DiagnosticLists {
        const nodegraph::GraphDiagnosticList& items;
        Span<const material::MaterialDiagnosticInnerSite> inner;
    };
    const DiagnosticLists lists[] = {{translation.diagnostics, translation.innerSites.View()},
                                     {source.diagnostics, {}}};
    constexpr GraphDiagnosticSeverity Order[] = {GraphDiagnosticSeverity::Error,
                                                 GraphDiagnosticSeverity::Warning};
    for (const GraphDiagnosticSeverity severity : Order) {
        for (const DiagnosticLists& list : lists) {
            if (auto collected = Collect(document, list.items, list.inner,
                                         translation.expandedSites.View(), severity, out);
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
    return countsResources ? ReadStatistics(translation, out) : Result<void>::Success();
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
    return ReadMaterialNodeTitle(allocator_, sources_.titles, view, node, out);
}

Result<void> MaterialDiagnosis::Collect(const nodegraph::GraphDocument& document,
                                        const nodegraph::GraphDiagnosticList& from,
                                        Span<const material::MaterialDiagnosticInnerSite> inner,
                                        Span<const material::MaterialExpandedSite> sites,
                                        nodegraph::GraphDiagnosticSeverity severity,
                                        Findings& out) const noexcept {
    const nodegraph::GraphReadView view(document, sources_.catalog.Registry());
    for (usize index = 0; index < from.items.Size(); ++index) {
        const nodegraph::GraphDiagnostic& diagnostic = from.items[index];
        if (diagnostic.severity != severity) {
            continue;
        }

        MaterialDiagnosticSite site = FindMaterialSite(sites, diagnostic.node);
        for (const material::MaterialDiagnosticInnerSite& each : inner) {
            if (each.diagnostic == index) {
                site.inner = each.site;
                break;
            }
        }

        nodegraph::GraphNodeTitle title(allocator_);
        if (const nodegraph::GraphNode* node = FindMaterialNode(document, site.node).node) {
            if (auto read = ReadTitle(view, *node, title); !read) {
                return read;
            }
        }

        if (site.node == diagnostic.node) {
            if (auto added = AddFinding(diagnostic, Move(title.name), {}, site.inner, out);
                !added) {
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

        if (auto added = AddFinding(outer, Move(title.name), {}, site.inner, out); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> MaterialDiagnosis::AddFinding(const nodegraph::GraphDiagnostic& diagnostic,
                                           String&& title, Span<const MaterialCodeMark> marks,
                                           const material::MaterialInnerSite& inner,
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

    if (auto placed = out.innerSites.TryPushBack(inner); !placed) {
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
