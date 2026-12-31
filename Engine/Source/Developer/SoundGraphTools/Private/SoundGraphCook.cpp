#include <AssetCooker/CookBulkSource.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Core/Move.h>
#include <Object/ObjectRegistry.h>
#include <SoundGraph/SoundGraph.generated.h>
#include <SoundGraph/SoundGraph.h>
#include <SoundGraph/SoundGraphAssetHooks.h>
#include <SoundGraphTools/SoundGraphAssetTools.h>
#include <SoundGraphTools/SoundGraphCook.h>
#include <SoundGraphTools/SoundGraphDiagnosticCode.h>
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

// 노드가 쓰는 에셋이 참조 배열에 없다는 컴파일 진단인지다.
bool IsUnresolvedReference(uint64 code) noexcept {
    using Code = soundgraph::SoundGraphDiagnosticCode;
    return code == static_cast<uint64>(Code::UnresolvedClip) ||
           code == static_cast<uint64>(Code::UnresolvedModulator) ||
           code == static_cast<uint64>(Code::UnresolvedSignalBus) ||
           code == static_cast<uint64>(Code::UnresolvedWaveTableBank);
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

            // 참조를 못 찾은 까닭이 낡은 배열이면 그렇게 알린다(3.60a.3절). 컴파일이 성공한
            // 그래프는 보지 않는다 — 이어지지 않아 지워진 노드의 참조는 배열에 없어도 된다.
            if (compiled.Error() == ErrorCode::InvalidArgument && IsUnresolvedReference(detail)) {
                AssetId missing{};
                auto inSync = soundgraph::SoundGraphReferencesInSync(
                    registry, access, asset.Value(), patches, context.index, missing);
                if (!inSync) {
                    return GraphCookFail(context, AssetDiagnosticCode::None, inSync.Error());
                }

                if (!inSync.Value()) {
                    auto failed =
                        GraphCookFail(context, AssetDiagnosticCode::SoundGraphReferencesOutOfSync,
                                      ErrorCode::InvalidArgument, detail);
                    if (context.failure != nullptr) {
                        context.failure->related = missing;
                    }

                    return failed;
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
