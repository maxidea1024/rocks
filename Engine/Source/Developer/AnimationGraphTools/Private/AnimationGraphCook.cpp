#include <AnimationGraphTools/AnimationGraphCook.h>

#include <AnimationGraph/AnimationGraph.generated.h>
#include <AnimationGraph/AnimationGraph.h>
#include <AnimationGraphTools/AnimationGraphAssetCompiler.h>
#include <AnimationGraphTools/AnimationGraphDiagnosticCode.h>
#include <AnimationGraphTools/AnimationGraphReferences.h>
#include <AssetNugget/NuggetKey.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Core/Algorithms.h>
#include <Core/Containers/Array.h>
#include <Core/Move.h>
#include <Object/ObjectRegistry.h>

namespace rocks {
namespace animation_graph_cook {

Result<void> CookFail(const CookContext& context, AssetDiagnosticCode code, ErrorCode error,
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

uint64 FirstErrorCode(const nodegraph::GraphDiagnosticList& diagnostics) noexcept {
    for (const nodegraph::GraphDiagnostic& diagnostic : diagnostics.items) {
        if (diagnostic.severity == nodegraph::GraphDiagnosticSeverity::Error) {
            return diagnostic.code;
        }
    }

    return 0;
}

bool HasUnresolvedAsset(const nodegraph::GraphDiagnosticList& diagnostics) noexcept {
    for (const nodegraph::GraphDiagnostic& diagnostic : diagnostics.items) {
        if (diagnostic.code == static_cast<uint32>(AnimationGraphDiagnosticCode::UnresolvedAsset)) {
            return true;
        }
    }

    return false;
}

// 에셋의 프로그램과 program을 맞바꾼다.
Result<void> SwapProgram(ObjectRegistry& registry, const ObjectAccessContext& access,
                         ObjectHandle graph, Array<uint8>& program) noexcept {
    auto borrowed = registry.ResolveForWrite<AnimationGraph>(access, graph);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto value = borrowed.Value().Get();
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    Array<uint8> held = Move(value.Value()->program);
    value.Value()->program = Move(program);
    program = Move(held);
    return Result<void>::Success();
}

// 컴파일이 실패한 까닭을 진단으로 바꾼다.
Result<void> FailCompile(const CookContext& context, const AnimationGraph& graph,
                         const AnimationDocumentNodeRegistry& nodes, ErrorCode error,
                         const nodegraph::GraphDiagnosticList& diagnostics) noexcept {
    // 배열에 빈 원소가 있거나, 노드가 쓰는 에셋이 배열에 없다.
    const uint64 detail = FirstErrorCode(diagnostics);
    if (error == ErrorCode::NotFound || HasUnresolvedAsset(diagnostics)) {
        AssetId missing;
        auto inSync = AnimationGraphReferencesInSync(*context.registry, context.access, graph,
                                                     nodes.Catalog(), nodes.Registry(),
                                                     context.index, missing);
        if (!inSync) {
            return CookFail(context, AssetDiagnosticCode::None, inSync.Error());
        }

        if (!inSync.Value() || error == ErrorCode::NotFound) {
            auto failed = CookFail(context, AssetDiagnosticCode::AnimationGraphReferencesOutOfSync,
                                   ErrorCode::InvalidArgument, detail);
            if (context.failure != nullptr) {
                context.failure->related = missing;
            }

            return failed;
        }
    }

    return CookFail(context,
                    error == ErrorCode::InvalidArgument
                        ? AssetDiagnosticCode::AnimationGraphCompileFailed
                        : AssetDiagnosticCode::None,
                    error, detail);
}

} // namespace animation_graph_cook

void AnimationGraphCookProcessor::WriteSettingsKey(NuggetKeyWriter& writer,
                                                   const AssetIndexEntry&) const noexcept {
    // 모듈을 올린 순서에 따라 키가 달라지지 않게 이름순으로 적는다.
    Array<const AnimationNodeType*> types(*allocator_);
    for (const RegisteredAnimationNode& node : nodes_->Nodes()) {
        if (auto pushed = types.TryPushBack(&node.type); !pushed) {
            writer.Fail(pushed.Error());
            return;
        }
    }

    algo::Sort(types.View(),
               [](const AnimationNodeType* left, const AnimationNodeType* right) noexcept {
                   return StringView::CompareBytes(left->key, right->key) < 0;
               });
    writer.WriteList(types.Size());
    for (const AnimationNodeType* type : types) {
        const TypeSchema* properties = type->properties != nullptr ? &type->properties() : nullptr;
        writer.WriteString(type->key);
        writer.WriteU32(type->version);
        writer.WriteGuid(properties != nullptr ? properties->id : Guid{});
        writer.WriteU32(properties != nullptr ? properties->version : 0);
    }
}

Result<const AnimationDocumentNodeRegistry*>
AnimationGraphCookProcessor::DocumentNodes(NamePool& names) const noexcept {
    using Found = Result<const AnimationDocumentNodeRegistry*>;
    if (!documentNodes_ || &documentNodes_->Names() != &names) {
        documentNodes_.Reset();
        auto made = UniquePtr<AnimationDocumentNodeRegistry>::TryMake(*allocator_, *allocator_,
                                                                      names, *nodes_);
        if (!made) {
            return Found::Failure(made.Error());
        }

        documentNodes_ = Move(made.Value());
    }

    auto updated = documentNodes_->Update();
    return updated ? Found::Success(documentNodes_.Get()) : Found::Failure(updated.Error());
}

Result<void> AnimationGraphCookProcessor::Cook(CookContext& context) const noexcept {
    using namespace animation_graph_cook;
    ObjectRegistry& registry = *context.registry;
    const ObjectAccessContext& access = context.access;
    auto asset = registry.FindChild(access, context.package, "");
    if (!asset) {
        return CookFail(context, AssetDiagnosticCode::None, asset.Error());
    }

    auto type = registry.AcquireType(access, asset.Value());
    if (!type) {
        return CookFail(context, AssetDiagnosticCode::None, type.Error());
    }

    if (type.Value().Id() != TypeIdOf<AnimationGraph>()) {
        return CookFail(context, AssetDiagnosticCode::TypeMismatch, ErrorCode::TypeMismatch);
    }

    if (registry.Names() == nullptr) {
        return CookFail(context, AssetDiagnosticCode::None, ErrorCode::NotReady);
    }

    auto nodes = DocumentNodes(*registry.Names());
    if (!nodes) {
        return CookFail(context, AssetDiagnosticCode::None, nodes.Error());
    }

    Array<uint8> program(*context.allocator);
    {
        auto borrowed = registry.Resolve<AnimationGraph>(access, asset.Value());
        auto value =
            borrowed ? borrowed.Value().Get() : Result<AnimationGraph*>::Failure(borrowed.Error());
        if (!value) {
            return CookFail(context, AssetDiagnosticCode::None, value.Error());
        }

        const AnimationGraph& graph = *value.Value();
        if (graph.skeleton.Handle().IsNull()) {
            return CookFail(context, AssetDiagnosticCode::AnimationGraphNoSkeleton,
                            ErrorCode::InvalidArgument);
        }

        nodegraph::GraphDiagnosticList diagnostics(*context.allocator);
        auto compiled = CompileAnimationGraphAsset(registry, access, graph, *nodes.Value(),
                                                   *context.allocator, diagnostics, program);
        if (!compiled) {
            return FailCompile(context, graph, *nodes.Value(), compiled.Error(), diagnostics);
        }
    }

    // 쿠킹 값으로 바꿔 쓰고, 성공하든 실패하든 되돌린다.
    if (auto swapped = SwapProgram(registry, access, asset.Value(), program); !swapped) {
        return CookFail(context, AssetDiagnosticCode::None, swapped.Error());
    }

    // 이 에셋에는 bulk가 없어 정렬 값(0)은 쓰이지 않는다.
    auto cooked = WriteCookedPackage(context, 0);
    // 되돌리지 못하면 편집한 에셋에 쿠킹 값이 남는다. 쓰기 오류보다 먼저 알린다.
    if (auto restored = SwapProgram(registry, access, asset.Value(), program); !restored) {
        return CookFail(context, AssetDiagnosticCode::None, restored.Error());
    }

    return cooked;
}

Result<void> RegisterAnimationGraphCookProcessor(void* state, CookProcessorTable& table) noexcept {
    if (state == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return table.Register(TypeIdOf<AnimationGraph>(),
                          *static_cast<const AnimationGraphCookProcessor*>(state));
}

} // namespace rocks
