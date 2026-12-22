#include <AssetCooker/CookBulkSource.h>
#include <Core/Move.h>
#include <Object/ObjectRegistry.h>
#include <SoundGraph/SoundGraph.generated.h>
#include <SoundGraph/SoundGraph.h>
#include <SoundGraph/SoundGraphAssetHooks.h>
#include <SoundGraphTools/SoundGraphAssetTools.h>
#include <SoundGraphTools/SoundGraphCook.h>
#include <SoundGraphTools/SoundGraphReferences.h>

// SoundGraph 쿠킹 처리기다(Docs/Design/AudioSystem 3.57.18절).
namespace rocks {

namespace {

Result<void> GraphCookFail(const CookContext& context, AssetDiagnosticCode code, ErrorCode error,
                           uint64 detail = 0) noexcept {
    if (context.failure != nullptr) {
        *context.failure = AssetDiagnostic{};
        context.failure->code = error == ErrorCode::OutOfMemory ? AssetDiagnosticCode::None : code;
        context.failure->error = error;
        context.failure->asset = context.entry != nullptr ? context.entry->id : AssetId{};
        context.failure->detail = detail;
    }

    return Result<void>::Failure(error);
}

Result<void> GraphCookWarn(const CookContext& context, AssetDiagnosticCode code) noexcept {
    if (context.warnings == nullptr) {
        return Result<void>::Success();
    }

    CookDiagnostic warning;
    warning.warning = true;
    warning.code = code;
    warning.asset = context.entry != nullptr ? context.entry->id : AssetId{};
    return context.warnings->TryPushBack(warning);
}

// 쓰기 Borrow 안에서 program bulk를 교환한다.
Result<void> SwapGraphProgram(ObjectRegistry& registry, const ObjectAccessContext& access,
                              ObjectHandle handle, BulkDataRef& program) noexcept {
    auto borrowed = registry.ResolveForWrite<SoundGraph>(access, handle);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto value = borrowed.Value().Get();
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    const BulkDataRef held = value.Value()->program;
    value.Value()->program = program;
    program = held;
    return Result<void>::Success();
}

} // namespace

Result<const soundgraph::SoundGraphNodeRegistry*>
SoundGraphCookProcessor::NodesFor(NamePool& names) const noexcept {
    using Found = Result<const soundgraph::SoundGraphNodeRegistry*>;
    if (nodes_ && nodesNames_ == &names) {
        return Found::Success(nodes_.Get());
    }

    nodes_.Reset();
    nodesNames_ = nullptr;
    auto made =
        UniquePtr<soundgraph::SoundGraphNodeRegistry>::TryMake(*allocator_, *allocator_, names);
    if (!made) {
        return Found::Failure(made.Error());
    }

    if (auto initialized = made.Value()->Initialize(); !initialized) {
        return Found::Failure(initialized.Error());
    }

    nodes_ = Move(made.Value());
    nodesNames_ = &names;
    return Found::Success(nodes_.Get());
}

Result<void> SoundGraphCookProcessor::Cook(CookContext& context) const noexcept {
    Allocator& allocator = *context.allocator;
    ObjectRegistry& registry = *context.registry;
    const ObjectAccessContext& access = context.access;
    auto asset = registry.FindChild(access, context.package, "");
    if (!asset) {
        return GraphCookFail(context, AssetDiagnosticCode::None, asset.Error());
    }

    auto type = registry.AcquireType(access, asset.Value());
    if (!type) {
        return GraphCookFail(context, AssetDiagnosticCode::None, type.Error());
    }

    if (type.Value().Id() != TypeIdOf<SoundGraph>()) {
        return GraphCookFail(context, AssetDiagnosticCode::TypeMismatch, ErrorCode::TypeMismatch);
    }

    if (registry.Names() == nullptr) {
        return GraphCookFail(context, AssetDiagnosticCode::None, ErrorCode::NotReady);
    }

    auto nodes = NodesFor(*registry.Names());
    if (!nodes) {
        return GraphCookFail(context, AssetDiagnosticCode::None, nodes.Error());
    }

    // 문서가 부르는 Patch를 의존 패키지로 열어 모은다(중첩 포함 — 3.57.46절). 여는 동안 다른 객체를
    // 빌리지 않도록 id만 먼저 읽는다.
    soundgraph::SoundGraphPatchSources patches(allocator);
    {
        Array<Guid> roots(allocator);
        {
            auto borrowed = registry.Resolve<SoundGraph>(access, asset.Value());
            if (!borrowed || !borrowed.Value().Get()) {
                return GraphCookFail(context, AssetDiagnosticCode::None,
                                     ErrorCode::InvalidArgument);
            }

            if (auto collected = CollectSoundGraphPatchIds(borrowed.Value().Get().Value()->document,
                                                           allocator, roots);
                !collected) {
                return GraphCookFail(context, AssetDiagnosticCode::None, collected.Error());
            }
        }

        if (auto gathered = patches.Gather(roots.View(), registry, access, context.dependencies,
                                           context.index, context.failure);
            !gathered) {
            // opener 밖 실패는 에셋 없이 채워진다 — 쿠킹하는 에셋으로 둔다.
            if (context.failure != nullptr && context.failure->asset == AssetId{} &&
                context.entry != nullptr) {
                context.failure->asset = context.entry->id;
            }

            return Result<void>::Failure(gathered.Error());
        }
    }

    // 배열이 문서와 Patch의 참조를 모두 담는지 본다(3.60a.3절). 쿠킹 대상이 Hard 의존으로
    // 정해지므로 여기서 배열을 고치지 않는다.
    AssetId missing{};
    auto inSync = soundgraph::SoundGraphReferencesInSync(registry, access, asset.Value(), patches,
                                                         context.index, missing);
    if (!inSync) {
        return GraphCookFail(context, AssetDiagnosticCode::None, inSync.Error());
    }

    if (!inSync.Value()) {
        auto failed = GraphCookFail(context, AssetDiagnosticCode::SoundGraphReferencesOutOfSync,
                                    ErrorCode::InvalidArgument);
        if (context.failure != nullptr) {
            context.failure->related = missing;
        }

        return failed;
    }

    // 문서를 clips 테이블로 다시 컴파일한다.
    Array<uint8> bytes(allocator);
    bool oneShot = true;
    bool finishes = false;
    {
        auto borrowed = registry.Resolve<SoundGraph>(access, asset.Value());
        if (!borrowed || !borrowed.Value().Get()) {
            return GraphCookFail(context, AssetDiagnosticCode::None, ErrorCode::InvalidArgument);
        }

        const SoundGraph& graph = *borrowed.Value().Get().Value();
        oneShot = graph.oneShot;
        nodegraph::GraphDiagnosticList diagnostics(allocator);
        // 쿠킹 결과에는 에디터 전용 노드(Debug Log)가 없다(3.57.44절 f7a2).
        auto compiled = soundgraph::CompileSoundGraphAsset(
            graph, registry, access, *nodes.Value(), allocator, diagnostics, bytes, true, &patches);
        if (!compiled) {
            uint64 detail = 0;
            for (const nodegraph::GraphDiagnostic& diagnostic : diagnostics.items) {
                if (detail == 0 &&
                    diagnostic.severity == nodegraph::GraphDiagnosticSeverity::Error) {
                    detail = diagnostic.code;
                }
            }

            const AssetDiagnosticCode code = compiled.Error() == ErrorCode::InvalidArgument
                                                 ? AssetDiagnosticCode::SoundGraphCompileFailed
                                                 : AssetDiagnosticCode::None;
            return GraphCookFail(context, code, compiled.Error(), detail);
        }

        finishes = compiled.Value()->FinishedSlot() != soundgraph::NoSoundSlot;
    }

    if (oneShot && !finishes) {
        if (auto warned = GraphCookWarn(context, AssetDiagnosticCode::SoundGraphNoFinish);
            !warned) {
            return GraphCookFail(context, AssetDiagnosticCode::None, warned.Error());
        }
    }

    // 쿠킹 값을 교환해 쓰고, 성공·실패 모두 다시 교환한다.
    CookChainedBulkSource bulk(allocator, context.bulkSource);
    auto added = bulk.Add(bytes.View());
    if (!added) {
        return GraphCookFail(context, AssetDiagnosticCode::None, added.Error());
    }

    BulkDataRef program = added.Value();
    if (auto swapped = SwapGraphProgram(registry, access, asset.Value(), program); !swapped) {
        return GraphCookFail(context, AssetDiagnosticCode::None, swapped.Error());
    }

    CookContext write = context;
    write.bulkSource = &bulk;
    Result<void> cooked = WriteCookedPackage(write, 0);
    // 되돌리기 실패는 에디터 객체에 쿠킹 값이 남은 것이라 쓰기 오류보다 먼저 알린다.
    if (auto restored = SwapGraphProgram(registry, access, asset.Value(), program); !restored) {
        return GraphCookFail(context, AssetDiagnosticCode::None, restored.Error());
    }

    return cooked;
}

Result<void> RegisterSoundGraphCookProcessor(void* state, CookProcessorTable& table) noexcept {
    if (state == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return table.Register(TypeIdOf<SoundGraph>(),
                          *static_cast<const SoundGraphCookProcessor*>(state));
}

} // namespace rocks
