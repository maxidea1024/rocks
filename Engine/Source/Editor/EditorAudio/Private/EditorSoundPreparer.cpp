#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "EditorSoundPreparer.h"

#include "EditorAudioLog.h"

#include <AssetCooker/EditorDependencyOpener.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <AssetRuntime/FilePackageBulkStore.h>
#include <AudioAssets/DialogueLine.generated.h>
#include <AudioAssets/DialogueLine.h>
#include <AudioAssets/ImpulseResponse.generated.h>
#include <AudioAssets/ImpulseResponse.h>
#include <AudioAssets/SoundClip.generated.h>
#include <AudioAssets/SoundClip.h>
#include <AudioAssets/SoundSource.generated.h>
#include <AudioAssets/SoundSource.h>
#include <AudioAssets/WaveTableBank.generated.h>
#include <AudioAssets/WaveTableBank.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <NodeGraph/GraphDiagnostic.h>
#include <Object/ObjectRegistry.h>
#include <Platform/Memory.h>
#include <SoundGraph/SoundGraph.generated.h>
#include <SoundGraph/SoundGraph.h>
#include <SoundGraph/SoundGraphAssetHooks.h>
#include <SoundGraph/SoundGraphGeneratorFactory.h>
#include <SoundGraph/SoundGraphProgramFormat.h>
#include <SoundGraphTools/SoundGraphAssetTools.h>
#include <SoundGraphTools/SoundGraphNodeRegistry.h>
#include <SoundGraphTools/SoundGraphPatchTools.h>
#include <SoundGraphTools/SoundGraphReferences.h>

// 에디터 패키지의 사운드를 재생 스냅숏으로 만든다(Docs/Design/AudioSystem 3.60.5절).
namespace rocks::editor {

namespace {

Result<Span<const uint8>> ReadEditorBulk(void* context, const BulkDataRef& ref) noexcept {
    return static_cast<PackageBulkSource*>(context)->ReadBulk(ref);
}

Result<void> Fail(EditorSoundFailure& failure, EditorSoundProblem problem, ErrorCode error,
                  AssetId asset) noexcept {
    failure.problem = problem;
    failure.error = error;
    failure.asset = asset;
    return Result<void>::Failure(error);
}

bool Holds(Span<const AssetId> ids, AssetId id) noexcept {
    for (const AssetId& each : ids) {
        if (each == id) {
            return true;
        }
    }

    return false;
}

Result<void> AddUnique(Array<AssetId>& ids, AssetId id) noexcept {
    return Holds(ids.View(), id) ? Result<void>::Success() : ids.TryPushBack(id);
}

// 대표 에셋을 T로 읽는다. 다른 형식이면 null이다. 부르는 쪽이 패키지를 열어 둔 동안만 쓴다.
template <class T>
Result<const T*> ReadAs(ObjectRegistry& registry, const ObjectAccessContext& access,
                        ObjectHandle asset) noexcept {
    auto borrowed = registry.Resolve<T>(access, asset);
    if (!borrowed) {
        return borrowed.Error() == ErrorCode::TypeMismatch
                   ? Result<const T*>::Success(nullptr)
                   : Result<const T*>::Failure(borrowed.Error());
    }

    auto value = borrowed.Value().Get();
    return value ? Result<const T*>::Success(value.Value())
                 : Result<const T*>::Failure(value.Error());
}

// asset이 T면 run(T&)을 부른다. 다른 형식이면 handled가 거짓인 채다.
template <class T, class Run>
Result<void> LoadIfType(ObjectRegistry& registry, const ObjectAccessContext& access,
                        ObjectHandle asset, bool& handled, Run&& run) noexcept {
    auto read = ReadAs<T>(registry, access, asset);
    if (!read) {
        return Result<void>::Failure(read.Error());
    }

    if (read.Value() == nullptr) {
        return Result<void>::Success();
    }

    handled = true;
    auto borrowed = registry.ResolveForWrite<T>(access, asset);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto value = borrowed.Value().Get();
    return value ? run(*value.Value()) : Result<void>::Failure(value.Error());
}

// 패키지 하나의 재생 데이터를 올린다(그래프 제외 — bank·clip이 모두 올라온 뒤 따로 컴파일한다).
Result<void> LoadPackageData(EditorPackageSet& packages, const EditorPackageInfo& info,
                             Allocator& allocator) noexcept {
    ObjectRegistry& registry = packages.Registry();
    const ObjectAccessContext access = packages.Access();
    auto asset = registry.FindChild(access, info.package, "");
    if (!asset) {
        return Result<void>::Failure(asset.Error());
    }

    PackageBulkSource* bulk = info.store;
    bool handled = false;
    auto loaded = LoadIfType<WaveTableBank>(
        registry, access, asset.Value(), handled, [&](WaveTableBank& bank) noexcept {
            return bank.RebuildTables(allocator, registry, access, &ReadEditorBulk, bulk);
        });
    if (loaded && !handled) {
        loaded = LoadIfType<SoundClip>(
            registry, access, asset.Value(), handled,
            [&](SoundClip& clip) noexcept { return clip.LoadEditorPcm(allocator, *bulk); });
    }

    if (loaded && !handled) {
        loaded = LoadIfType<ImpulseResponse>(
            registry, access, asset.Value(), handled, [&](ImpulseResponse& impulse) noexcept {
                return impulse.LoadSamples(allocator, &ReadEditorBulk, bulk);
            });
    }

    return loaded;
}

// 그래프 문서를 지금 상태로 컴파일해 싣는다. 부르는 Patch는 opener가 편집 패키지에서 연다(쿠킹과
// 같은 길). 그래프가 아니면 아무것도 하지 않는다. probes가 있으면 출력 핀의 출처를 채운다.
Result<void> CompileGraph(EditorPackageSet& packages, const EditorPackageInfo& info,
                          const soundgraph::SoundGraphNodeRegistry& nodes,
                          const soundgraph::SoundGraphPatchSources& patches, Allocator& allocator,
                          soundgraph::SoundGraphProbeTable* probes,
                          EditorSoundFailure& failure) noexcept {
    ObjectRegistry& registry = packages.Registry();
    const ObjectAccessContext access = packages.Access();
    auto asset = registry.FindChild(access, info.package, "");
    if (!asset) {
        return Fail(failure, EditorSoundProblem::Load, asset.Error(), info.id);
    }

    auto graph = ReadAs<SoundGraph>(registry, access, asset.Value());
    if (!graph) {
        return Fail(failure, EditorSoundProblem::Load, graph.Error(), info.id);
    }

    if (graph.Value() == nullptr) {
        return Result<void>::Success();
    }

    Array<uint8> bytes(allocator);
    nodegraph::GraphDiagnosticList diagnostics(allocator);
    auto compiled =
        soundgraph::CompileSoundGraphAsset(*graph.Value(), registry, access, nodes, allocator,
                                           diagnostics, bytes, false, &patches, probes);
    if (!compiled) {
        for (const nodegraph::GraphDiagnostic& diagnostic : diagnostics.items) {
            if (diagnostic.severity != nodegraph::GraphDiagnosticSeverity::Error) {
                continue;
            }

            Log::Error(LogEditorAudio, "Sound graph {Asset} error {Code} at node {Node}: {Message}",
                       info.id, diagnostic.code, diagnostic.node, diagnostic.message.View());
            if (failure.message.IsEmpty()) {
                (void)failure.message.TryAssign(diagnostic.message.View());
            }
        }

        return Fail(failure,
                    compiled.Error() == ErrorCode::InvalidArgument ? EditorSoundProblem::GraphErrors
                                                                   : EditorSoundProblem::Load,
                    compiled.Error(), info.id);
    }

    bool handled = false;
    auto stored = LoadIfType<SoundGraph>(
        registry, access, asset.Value(), handled,
        [&](SoundGraph& value) noexcept { return value.SetProgramBytes(bytes.View()); });
    return stored ? Move(stored) : Fail(failure, EditorSoundProblem::Load, stored.Error(), info.id);
}

// 대표 에셋의 스냅숏이다. 대사는 음성이 있는 첫 문맥을 쓴다.
Result<SoundSourceRef> MakeSnapshot(EditorPackageSet& packages, const EditorPackageInfo& info,
                                    Allocator& allocator, EditorSoundFailure& failure) noexcept {
    using Output = Result<SoundSourceRef>;
    ObjectRegistry& registry = packages.Registry();
    const ObjectAccessContext access = packages.Access();
    const auto fail = [&](EditorSoundProblem problem, ErrorCode error) noexcept {
        (void)Fail(failure, problem, error, info.id);
        return Output::Failure(error);
    };
    auto asset = registry.FindChild(access, info.package, "");
    if (!asset) {
        return fail(EditorSoundProblem::Load, asset.Error());
    }

    auto line = ReadAs<DialogueLine>(registry, access, asset.Value());
    if (!line) {
        return fail(EditorSoundProblem::Load, line.Error());
    }

    if (line.Value() != nullptr) {
        const auto& contexts = line.Value()->contexts;
        for (usize index = 0; index < contexts.Size(); ++index) {
            if (contexts[index].clip.Handle().IsNull()) {
                continue;
            }

            auto made =
                line.Value()->MakePlayable(static_cast<uint32>(index), allocator, registry, access);
            return made ? Move(made) : fail(EditorSoundProblem::Load, made.Error());
        }

        return fail(EditorSoundProblem::NoVoice, ErrorCode::NotFound);
    }

    auto source = ReadAs<SoundSource>(registry, access, asset.Value());
    if (!source) {
        return fail(EditorSoundProblem::Load, source.Error());
    }

    if (source.Value() == nullptr) {
        return fail(EditorSoundProblem::NotSound, ErrorCode::TypeMismatch);
    }

    auto made = source.Value()->MakePlayable(allocator, registry, access);
    return made ? Move(made) : fail(EditorSoundProblem::Load, made.Error());
}

} // namespace

struct EditorSoundPreparer::BorrowedGraph {
    BorrowedGraph(Allocator& allocator, ObjectHandle asset) noexcept
        : graph(asset), tables(allocator) {
    }

    ObjectHandle graph{};
    soundgraph::SoundGraphReferenceTables tables;
};

EditorSoundPreparer::EditorSoundPreparer(Allocator& allocator) noexcept
    : allocator_(allocator), stamps_(allocator), graphBytes_(allocator), graphAssets_(allocator),
      graphProbes_(allocator), borrowed_(allocator) {
}

EditorSoundPreparer::~EditorSoundPreparer() noexcept = default;

void EditorSoundPreparer::Release() noexcept {
    playable_ = SoundSourceRef();
    stamps_.Clear();
    ForgetGraph();
    packages_ = nullptr;
    sound_ = AssetId{};
    nodes_.Reset();
    nodesNames_ = nullptr;
}

Result<const soundgraph::SoundGraphNodeRegistry*>
EditorSoundPreparer::NodesFor(NamePool& names) noexcept {
    using Found = Result<const soundgraph::SoundGraphNodeRegistry*>;
    if (nodes_ && nodesNames_ == &names) {
        return Found::Success(nodes_.Get());
    }

    nodes_.Reset();
    nodesNames_ = nullptr;
    auto made =
        UniquePtr<soundgraph::SoundGraphNodeRegistry>::TryMake(allocator_, allocator_, names);
    if (!made) {
        return Found::Failure(made.Error());
    }

    if (auto ready = made.Value()->Initialize(); !ready) {
        return Found::Failure(ready.Error());
    }

    nodes_ = Move(made.Value());
    nodesNames_ = &names;
    return Found::Success(nodes_.Get());
}

const soundgraph::SoundGraphProbeTable*
EditorSoundPreparer::ProbesFor(const soundgraph::SoundGraphProgram* program) const noexcept {
    soundgraph::SoundGraphGeneratorFactory* graph =
        playable_.IsValid() && playable_.Get()->generator
            ? playable_.Get()->generator.Get()->AsSoundGraph()
            : nullptr;
    return program != nullptr && graph != nullptr && graph->Program().Get() == program
               ? &graphProbes_
               : nullptr;
}

void EditorSoundPreparer::ForgetGraph() noexcept {
    graphIds_.Reset();
    graphBytes_.Clear();
    graphAssets_.Clear();
    graphProbes_.origins.Clear();
    ++probeRevision_;
}

namespace {

AssetId TableAsset(const Array<Guid>& table, int64 index) noexcept {
    return index >= 0 && static_cast<uint64>(index) < table.Size()
               ? AssetId{table[static_cast<usize>(index)]}
               : AssetId{};
}

} // namespace

AssetId EditorSoundPreparer::GraphClip(int64 index) const noexcept {
    return graphIds_ ? TableAsset(graphIds_->clips, index) : AssetId{};
}

AssetId EditorSoundPreparer::GraphWaveTableBank(int64 index) const noexcept {
    return graphIds_ ? TableAsset(graphIds_->waveTableBanks, index) : AssetId{};
}

Result<void> EditorSoundPreparer::KeepGraph(EditorPackageSet& packages, AssetId sound,
                                            Span<const AssetId> hard) noexcept {
    ObjectRegistry& registry = packages.Registry();
    const ObjectAccessContext access = packages.Access();
    auto asset = registry.FindChild(access, packages.Find(sound)->package, "");
    if (!asset) {
        return Result<void>::Failure(asset.Error());
    }

    auto graph = ReadAs<SoundGraph>(registry, access, asset.Value());
    if (!graph) {
        return Result<void>::Failure(graph.Error());
    }

    if (graph.Value() == nullptr) {
        return Result<void>::Success();
    }

    auto ids = UniquePtr<soundgraph::SoundGraphReferenceIds>::TryMake(allocator_, allocator_);
    if (!ids) {
        return Result<void>::Failure(ids.Error());
    }

    if (auto listed =
            soundgraph::SoundGraphTableIds(*graph.Value(), registry, access, *ids.Value());
        !listed) {
        return listed;
    }

    if (auto copied = graphBytes_.TryAppend(graph.Value()->ProgramBytes()); !copied) {
        return copied;
    }

    for (usize at = 1; at < hard.Size(); ++at) {
        if (auto pushed = graphAssets_.TryPushBack(StampEditorPackage(packages, hard[at]));
            !pushed) {
            return pushed;
        }
    }

    graphIds_ = Move(ids.Value());
    return Result<void>::Success();
}

Result<EditorGraphRebuild>
EditorSoundPreparer::Rebuild(EditorPackageSet& packages, AssetId sound,
                             const soundgraph::SoundGraphPatchSources& patches,
                             SoundSourceRef& out) noexcept {
    using Output = Result<EditorGraphRebuild>;
    const EditorPackageInfo* info = packages.Find(sound);
    if (packages_ != &packages || sound_ != sound || !playable_.IsValid() || !graphIds_ ||
        info == nullptr) {
        return Output::Success(EditorGraphRebuild::NeedsPrepare);
    }

    for (const EditorPackageStamp& seen : graphAssets_) {
        if (!SameEditorPackageContent(seen, StampEditorPackage(packages, seen.id))) {
            return Output::Success(EditorGraphRebuild::NeedsPrepare);
        }
    }

    ObjectRegistry& registry = packages.Registry();
    const ObjectAccessContext access = packages.Access();
    NamePool* names = registry.Names();
    auto nodes =
        names != nullptr
            ? NodesFor(*names)
            : Result<const soundgraph::SoundGraphNodeRegistry*>::Failure(ErrorCode::NotReady);
    if (!nodes) {
        return Output::Failure(nodes.Error());
    }

    auto asset = registry.FindChild(access, info->package, "");
    if (!asset) {
        return Output::Failure(asset.Error());
    }

    auto graph = ReadAs<SoundGraph>(registry, access, asset.Value());
    if (!graph || graph.Value() == nullptr) {
        return Output::Failure(graph ? ErrorCode::TypeMismatch : graph.Error());
    }

    soundgraph::SoundGraphReferenceIds used(allocator_);
    if (auto listed = soundgraph::CollectSoundGraphReferenceIds(graph.Value()->document, allocator_,
                                                                used, &patches);
        !listed) {
        return Output::Failure(listed.Error());
    }

    if (!graphIds_->Contains(used)) {
        return Output::Success(EditorGraphRebuild::NeedsPrepare);
    }

    Array<uint8> bytes(allocator_);
    nodegraph::GraphDiagnosticList diagnostics(allocator_);
    soundgraph::SoundGraphProbeTable probes(allocator_);
    if (auto compiled = soundgraph::CompileSoundGraphDocument(
            graph.Value()->document, sound.value, *graphIds_, *nodes.Value(), allocator_,
            diagnostics, bytes, &patches, &probes);
        !compiled) {
        return compiled.Error() == ErrorCode::InvalidArgument
                   ? Output::Success(EditorGraphRebuild::Errors)
                   : Output::Failure(compiled.Error());
    }

    if (bytes.Size() == graphBytes_.Size() &&
        platform::MemoryCompare(bytes.Data(), graphBytes_.Data(), bytes.Size()) == 0) {
        // 프로그램이 같으므로 새 출처도 재생 중인 것에 맞는다. 노드를 옮기기만 했으면 출처도 같다.
        if (!graphProbes_.IsSame(probes)) {
            graphProbes_ = Move(probes);
            ++probeRevision_;
        }

        return Output::Success(EditorGraphRebuild::Unchanged);
    }

    // 테이블이 같으므로 clip은 앞 프로그램의 것을, 나머지는 앞 스냅숏의 것을 그대로 쓴다.
    const SoundPlayable& previous = *playable_.Get();
    auto program = soundgraph::ReadSoundGraphProgram(
        bytes.View(), previous.generator.Get()->AsSoundGraph()->Program()->Clips(), allocator_);
    if (!program) {
        return Output::Failure(program.Error());
    }

    auto factory = SharedPtr<soundgraph::SoundGraphGeneratorFactory>::TryMake(
        allocator_, allocator_, Move(program.Value()), audio::DefaultMixSampleRate);
    if (!factory) {
        return Output::Failure(factory.Error());
    }

    SoundPlayable next = previous;
    next.generator = SharedPtr<SoundGeneratorFactory>(Move(factory.Value()));
    ++next.revision;
    auto made = SoundSourceRef::TryCreate(allocator_, next);
    if (!made) {
        return Output::Failure(made.Error());
    }

    playable_ = made.Value();
    // 이제 스냅숏은 저장된 파일이 아니라 편집한 문서의 것이다.
    stamps_.Clear();
    graphBytes_ = Move(bytes);
    graphProbes_ = Move(probes);
    ++probeRevision_;
    out = Move(made.Value());
    return Output::Success(EditorGraphRebuild::Rebuilt);
}

bool EditorSoundPreparer::IsCurrent(const EditorPackageSet& packages,
                                    AssetId sound) const noexcept {
    if (packages_ != &packages || sound_ != sound || stamps_.IsEmpty()) {
        return false;
    }

    const AssetIndex* index = packages.Index();
    for (const Stamp& stamp : stamps_) {
        const EditorPackageInfo* info = packages.Find(stamp.id);
        // 그 사이 열렸으면 편집했을 수 있다.
        if (info != nullptr || index == nullptr) {
            return false;
        }

        auto entry = index->FindById(stamp.id);
        if (!entry || entry.Value()->fingerprint != stamp.fingerprint) {
            return false;
        }
    }

    return true;
}

void EditorSoundPreparer::KeepStamps(const EditorPackageSet& packages, Span<const AssetId> reached,
                                     Span<const AssetId> before) noexcept {
    stamps_.Clear();
    for (const AssetId& id : reached) {
        const EditorPackageInfo* info = packages.Find(id);
        if (info == nullptr || Holds(before, id) ||
            !stamps_.TryPushBack({.id = id, .fingerprint = info->fingerprint})) {
            stamps_.Clear();
            return;
        }
    }
}

Result<SoundSourceRef> EditorSoundPreparer::Prepare(EditorPackageSet& packages, AssetId sound,
                                                    EditorSoundFailure& failure) noexcept {
    using Output = Result<SoundSourceRef>;
    if (IsCurrent(packages, sound)) {
        return Output::Success(playable_);
    }

    // 앞 스냅숏은 새것을 만들기 전에 놓는다(긴 음악 둘을 함께 쥐지 않는다).
    playable_ = SoundSourceRef();
    stamps_.Clear();
    ForgetGraph();
    packages_ = &packages;
    sound_ = sound;

    Array<AssetId> before(allocator_);
    for (usize at = 0; at < packages.Count(); ++at) {
        if (auto pushed = before.TryPushBack(packages.At(at).id); !pushed) {
            (void)Fail(failure, EditorSoundProblem::Load, pushed.Error(), sound);
            return Output::Failure(pushed.Error());
        }
    }

    auto made = PrepareOpened(packages, sound, before.View(), failure);
    if (auto restored = RestoreGraphs(packages); !restored) {
        // 닫으면 열린 그래프가 없는 객체를 가리킨다. 연 패키지를 남긴다.
        Log::Error(LogEditorAudio,
                   "The references of an open sound graph could not be restored after previewing "
                   "{Asset} ({Error}); the packages opened for the preview stay open",
                   sound, ErrorCodeName(restored.Error()));
        stamps_.Clear();
        ForgetGraph();
        (void)Fail(failure, EditorSoundProblem::Load, restored.Error(), sound);
        return Output::Failure(restored.Error());
    }

    if (auto closed = packages.CloseTemporary(before.View()); !closed) {
        Log::Error(LogEditorAudio,
                   "The packages opened to preview {Asset} could not be closed ({Error})", sound,
                   ErrorCodeName(closed.Error()));
        stamps_.Clear();
        ForgetGraph();
        if (made) {
            (void)Fail(failure, EditorSoundProblem::Load, closed.Error(), sound);
        }

        return Output::Failure(made ? closed.Error() : made.Error());
    }

    if (made) {
        playable_ = made.Value();
    } else {
        stamps_.Clear();
        ForgetGraph();
    }

    return made;
}

Result<void> EditorSoundPreparer::SyncGraph(EditorPackageSet& packages, AssetId id,
                                            Span<const AssetId> before,
                                            EditorSoundFailure& failure) noexcept {
    ObjectRegistry& registry = packages.Registry();
    const ObjectAccessContext access = packages.Access();
    const EditorPackageInfo* info = packages.Find(id);
    auto asset = info != nullptr ? registry.FindChild(access, info->package, "")
                                 : Result<ObjectHandle>::Failure(ErrorCode::NotFound);
    if (!asset) {
        return Fail(failure, EditorSoundProblem::Load, asset.Error(), id);
    }

    auto graph = ReadAs<SoundGraph>(registry, access, asset.Value());
    if (!graph) {
        return Fail(failure, EditorSoundProblem::Load, graph.Error(), id);
    }

    if (graph.Value() == nullptr) {
        return Result<void>::Success();
    }

    // 바꾸기 전에 적어 둔다. 맞춤이 도중에 실패해도 되돌릴 수 있다.
    if (Holds(before, id)) {
        auto kept = UniquePtr<BorrowedGraph>::TryMake(allocator_, allocator_, asset.Value());
        if (!kept) {
            return Fail(failure, EditorSoundProblem::Load, kept.Error(), id);
        }

        if (auto read = soundgraph::ReadSoundGraphReferences(registry, access, asset.Value(),
                                                             kept.Value()->tables);
            !read) {
            return Fail(failure, EditorSoundProblem::Load, read.Error(), id);
        }

        if (auto pushed = borrowed_.TryPushBack(Move(kept.Value())); !pushed) {
            return Fail(failure, EditorSoundProblem::Load, pushed.Error(), id);
        }
    }

    uint64 opens = 0;
    EditorDependencyOpener opener(packages, opens);
    AssetDiagnostic diagnostic;
    bool changed = false;
    auto synced = soundgraph::SyncSoundGraphReferences({.registry = &registry,
                                                        .access = access,
                                                        .opener = &opener,
                                                        .index = packages.Index(),
                                                        .failure = &diagnostic},
                                                       asset.Value(), changed);
    return synced ? Result<void>::Success()
                  : Fail(failure, EditorSoundProblem::Load, synced.Error(),
                         diagnostic.asset != AssetId{} ? diagnostic.asset : id);
}

Result<void> EditorSoundPreparer::RestoreGraphs(EditorPackageSet& packages) noexcept {
    Result<void> restored = Result<void>::Success();
    for (const UniquePtr<BorrowedGraph>& each : borrowed_) {
        bool changed = false;
        auto wrote = soundgraph::WriteSoundGraphReferences(packages.Registry(), packages.Access(),
                                                           each->graph, each->tables, changed);
        if (!wrote && restored) {
            restored = Move(wrote);
        }
    }

    borrowed_.Clear();
    return restored;
}

Result<SoundSourceRef> EditorSoundPreparer::PrepareOpened(EditorPackageSet& packages, AssetId sound,
                                                          Span<const AssetId> before,
                                                          EditorSoundFailure& failure) noexcept {
    using Output = Result<SoundSourceRef>;
    const auto fail = [&](ErrorCode error, AssetId asset) noexcept {
        (void)Fail(failure, EditorSoundProblem::Load, error, asset);
        return Output::Failure(error);
    };
    AssetDiagnostic diagnostic;
    if (auto opened = packages.Open(sound, nullptr, &diagnostic); !opened) {
        return fail(opened.Error(), diagnostic.asset != AssetId{} ? diagnostic.asset : sound);
    }

    // 하드 참조로 닿는 패키지다(너비 우선). 저장하지 않은 편집이 바꾼 참조도 본다.
    Array<AssetId> reached(allocator_);
    Array<AssetId> direct(allocator_);
    if (auto pushed = reached.TryPushBack(sound); !pushed) {
        return fail(pushed.Error(), sound);
    }

    for (usize next = 0; next < reached.Size(); ++next) {
        const AssetId owner = reached[next];
        // 그래프면 배열을 먼저 맞춘다(저장하지 않은 새 clip도 아래 참조에 든다).
        if (auto synced = SyncGraph(packages, owner, before, failure); !synced) {
            return Output::Failure(synced.Error());
        }

        if (auto listed = packages.References(owner, direct); !listed) {
            return fail(listed.Error(), owner);
        }

        for (const AssetId& id : direct) {
            if (auto added = AddUnique(reached, id); !added) {
                return fail(added.Error(), id);
            }
        }
    }

    // 닿은 그래프가 부르는 Patch다. Build 의존이라 위 참조에 없다.
    ObjectRegistry& registry = packages.Registry();
    const ObjectAccessContext access = packages.Access();
    soundgraph::SoundGraphPatchSources patches(allocator_);
    uint64 opens = 0;
    EditorDependencyOpener opener(packages, opens);
    bool hasGraph = false;
    const usize hardCount = reached.Size();
    for (usize at = 0; at < hardCount; ++at) {
        const EditorPackageInfo* info = packages.Find(reached[at]);
        auto asset = info != nullptr ? registry.FindChild(access, info->package, "")
                                     : Result<ObjectHandle>::Failure(ErrorCode::NotFound);
        if (!asset) {
            return fail(asset.Error(), reached[at]);
        }

        Array<Guid> roots(allocator_);
        {
            auto graph = ReadAs<SoundGraph>(registry, access, asset.Value());
            if (!graph) {
                return fail(graph.Error(), reached[at]);
            }

            if (graph.Value() == nullptr) {
                continue;
            }

            hasGraph = true;
            if (auto listed = CollectSoundGraphPatchIds(graph.Value()->document, allocator_, roots);
                !listed) {
                return fail(listed.Error(), reached[at]);
            }
        }

        if (auto gathered = patches.Gather(roots.View(), registry, access, &opener,
                                           packages.Index(), &diagnostic);
            !gathered) {
            return fail(gathered.Error(),
                        diagnostic.asset != AssetId{} ? diagnostic.asset : reached[at]);
        }
    }

    // 연 Patch도 상태를 적는 패키지에 넣는다(Patch 편집이 스냅숏을 낡게 한다).
    for (usize at = 0; hasGraph && at < packages.Count(); ++at) {
        const AssetId id = packages.At(at).id;
        if (patches.Find(id.value) != nullptr) {
            if (auto added = AddUnique(reached, id); !added) {
                return fail(added.Error(), id);
            }
        }
    }

    for (const AssetId& id : reached) {
        const EditorPackageInfo* info = packages.Find(id);
        if (info == nullptr) {
            return fail(ErrorCode::NotFound, id);
        }

        if (!info->unresolved.IsEmpty()) {
            (void)Fail(failure, EditorSoundProblem::MissingReference, ErrorCode::InvalidArgument,
                       id);
            return Output::Failure(ErrorCode::InvalidArgument);
        }

        if (auto loaded = LoadPackageData(packages, *info, allocator_); !loaded) {
            return fail(loaded.Error(), id);
        }
    }

    if (hasGraph) {
        NamePool* names = registry.Names();
        auto nodes =
            names != nullptr
                ? NodesFor(*names)
                : Result<const soundgraph::SoundGraphNodeRegistry*>::Failure(ErrorCode::NotReady);
        if (!nodes) {
            return fail(nodes.Error(), sound);
        }

        for (usize at = 0; at < hardCount; ++at) {
            if (auto compiled =
                    CompileGraph(packages, *packages.Find(reached[at]), *nodes.Value(), patches,
                                 allocator_, at == 0 ? &graphProbes_ : nullptr, failure);
                !compiled) {
                return Output::Failure(compiled.Error());
            }
        }
    }

    auto made = MakeSnapshot(packages, *packages.Find(sound), allocator_, failure);
    if (made) {
        if (auto kept = KeepGraph(packages, sound, Span<const AssetId>(reached.Data(), hardCount));
            !kept) {
            return fail(kept.Error(), sound);
        }

        KeepStamps(packages, reached.View(), before);
    }

    return made;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
