#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialPlatformTranslation.h"

#include "../EditorMaterialLog.h"
#include "../MaterialDiagnosticPlace.h"
#include "../MaterialShaderAllocator.h"
#include "../NodeTitles/MaterialAssetTitles.h"
#include "MaterialPlatformShaders.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringBuilder.h>
#include <EditorFramework/Shell/AppliedDependencyOpener.h>
#include <Material/Material.h>
#include <Material/MaterialInstance.generated.h>
#include <Material/MaterialInstance.h>
#include <MaterialCook/MaterialCookCatalog.h>
#include <MaterialCook/MaterialCookGatherContext.h>
#include <MaterialCook/MaterialOutputNode.h>
#include <MaterialCook/MaterialPlatformStatistics.h>
#include <MaterialCook/MaterialStaticVariant.h>
#include <MaterialCook/MaterialTranslationPrepared.h>
#include <MaterialCook/MaterialUsageDerivation.h>
#include <NodeGraph/GraphNodeTitle.h>
#include <NodeGraph/GraphReadView.h>
#include <Object/NativeClass.h>
#include <Object/ObjectRegistry.h>
#include <RendererShaders/RendererShaderTypes.h>

namespace rocks::editor {

namespace {

Result<void> PushTranslationError(StringView text, Array<String>& out) noexcept {
    String copy(out.GetAllocator());
    if (auto copied = copy.TryAssign(text); !copied) {
        return copied;
    }

    return out.TryPushBack(Move(copy));
}

// 셰이더를 만들 정점 입력이다. StaticMesh는 늘 있다(미리보기와 레벨의 기본 메시).
Result<void> CollectPlatformVertexInputs(NamePool& names, const AssetIndex& index,
                                         const MaterialTranslationPrepared& prepared,
                                         Array<shader::VertexInputTypeId>& out) noexcept {
    Result<void> collected =
        CollectMaterialVertexInputs(names, *prepared.Root(), &index, prepared.RootId(), out);
    if (collected) {
        // Polyte 판은 형식의 대표 셰이더에 없어 세지 않는다.
        collected = AddImpliedVertexInputs(out, false);
    }

    return collected ? AddVertexInputOnce(out, render::StaticMeshVertexInputName.hash)
                     : Move(collected);
}

} // namespace

Result<ObjectHandle> FindMaterialPlatformRoot(Allocator& allocator,
                                              const MaterialPlatformSources& sources) noexcept {
    using RootResult = Result<ObjectHandle>;
    ObjectRegistry& registry = sources.packages.Registry();
    const auto type = registry.AcquireType(sources.packages.Access(), sources.material);
    if (!type) {
        return RootResult::Failure(type.Error());
    }

    if (!type.Value().IsA(ObjectTypeIdOf<MaterialInstance>())) {
        return RootResult::Success(sources.material);
    }

    uint64 opens = 0;
    AppliedDependencyOpener opener(sources.packages, opens, sources.applied, sources.edited);
    MaterialStaticVariantInputs inputs(allocator);
    const Result<void> resolved = ResolveMaterialStaticVariantInputs(
        registry, sources.packages.Access(), sources.material, inputs, &opener);
    return resolved ? RootResult::Success(inputs.root) : RootResult::Failure(resolved.Error());
}

Result<void> AddMaterialPlatformError(Allocator& allocator, const MaterialPlatformSources& sources,
                                      const nodegraph::GraphDocument& document,
                                      Span<const material::MaterialExpandedSite> sites, Guid node,
                                      StringView message, Array<String>& out) noexcept {
    const MaterialDiagnosticSite site = FindMaterialSite(sites, node);
    StringBuilder<> text(allocator);
    if (const nodegraph::GraphNode* found = FindMaterialNode(document, site.node).node) {
        const nodegraph::GraphReadView view(document, sources.catalog.Registry());
        nodegraph::GraphNodeTitle title(allocator);
        if (auto read = ReadMaterialNodeTitle(allocator, sources.titles, view, *found, title);
            !read) {
            return read;
        }

        if (auto written = text.TryAppendFormat("{}: ", title.name.View()); !written) {
            return written;
        }
    }

    if (auto written = text.TryAppendFormat("{}{}", site.path, message); !written) {
        return written;
    }

    return PushTranslationError(text.View(), out);
}

Result<void> TranslateMaterialPlatform(Allocator& allocator, const MaterialPlatformSources& sources,
                                       const MaterialPlatform& platform,
                                       material::MaterialQualityLevel quality,
                                       MaterialPlatformStatistics& out, Array<String>& errors,
                                       Array<MaterialPlatformShader>* shaders) noexcept {
    const auto fail = [&errors](ErrorCode error) noexcept {
        Log::Warning(LogEditorMaterial,
                     "The material could not be translated for a platform ({Error})",
                     ErrorCodeName(error));
        StringBuilder<> text(errors.GetAllocator());
        Result<void> written =
            text.TryAppendFormat("The material could not be translated ({})", ErrorCodeName(error));
        return written ? PushTranslationError(text.View(), errors) : Move(written);
    };
    ObjectRegistry& registry = sources.packages.Registry();
    NamePool* names = registry.Names();
    if (names == nullptr) {
        return fail(ErrorCode::NotReady);
    }

    // 연 의존 패키지는 열어 둔다(MaterialDiagnosis와 같다).
    uint64 opens = 0;
    AppliedDependencyOpener opener(sources.packages, opens, sources.applied, sources.edited);
    const MaterialCookGatherContext gather{.registry = &registry,
                                           .access = sources.packages.Access(),
                                           .opener = &opener,
                                           .nodes = &sources.catalog.Nodes()};
    MaterialTranslationPrepared prepared(allocator);
    if (auto ready = prepared.Prepare(gather, sources.catalog, sources.material); !ready) {
        return fail(ready.Error());
    }

    const nodegraph::GraphDocument& document = prepared.Root()->graph;
    if (!HasMaterialOutput(document, *names)) {
        return PushTranslationError(MissingMaterialOutputMessage, errors);
    }

    Array<shader::VertexInputTypeId> inputs(allocator);
    if (auto collected = CollectPlatformVertexInputs(*names, sources.index, prepared, inputs);
        !collected) {
        return fail(collected.Error());
    }

    if (shaders != nullptr && shaders->IsEmpty()) {
        if (auto listed =
                CollectMaterialPlatformShaders(prepared.Traits(), inputs.View(), *shaders);
            !listed) {
            return listed;
        }
    }

    if (auto built = BuildMaterialPlatformStatistics(
            allocator,
            {.names = *names,
             .catalog = sources.catalog,
             .prepared = prepared,
             .formatId = platform.facts.FormatId(),
             .target = sources.platforms->TargetOf(platform, quality),
             .vertexInputTypes = inputs.View(),
             .bundleAllocator = &MaterialShaderAllocator()},
            out);
        !built) {
        return fail(built.Error());
    }

    for (const nodegraph::GraphDiagnostic& error : out.errors.items) {
        if (auto added =
                AddMaterialPlatformError(allocator, sources, document, out.expandedSites.View(),
                                         error.node, error.message.View(), errors);
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
