#include <Base/Compiler.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Material/Material.h>
#include <Material/MaterialReferenceTables.h>
#include <MaterialCompiler/MaterialConstants.h>
#include <MaterialCompiler/MaterialShaderTraitsBuilder.h>
#include <MaterialCompiler/MaterialSourceWriter.h>
#include <MaterialCompiler/MaterialTranslation.h>
#include <MaterialCompiler/MaterialTranslator.h>
#include <MaterialCook/MaterialArtifactBuild.h>
#include <MaterialCook/MaterialCookCatalog.h>
#include <MaterialCook/MaterialNodePreview.h>
#include <MaterialCook/MaterialTranslationLinker.h>
#include <MaterialCook/MaterialTranslationNugget.h>
#include <MaterialCook/MaterialTranslationPrepared.h>
#include <MaterialSchema/MaterialShaderTraits.h>

// 노드 미리보기 만들기다(Docs/Design/MaterialEditor 12.5b절). 규칙은 공개 헤더 주석을 따른다.
namespace rocks {

material::MaterialTraitsDesc MakeNodeViewTraits(const material::MaterialTraitsDesc& material,
                                                material::MaterialPreviewRoot root) noexcept {
    material::MaterialTraitsDesc traits;
    const bool keepsDomain = material.domain == MaterialDomain::UserInterface ||
                             material.domain == MaterialDomain::PostProcess;
    traits.domain = keepsDomain ? material.domain : MaterialDomain::Surface;
    traits.blendMode = BlendMode::Opaque;
    traits.shadingModel = root == material::MaterialPreviewRoot::Color
                              ? material::ShadingModelPreset::Unlit
                              : material::ShadingModelPreset::DefaultLit;
    traits.useMaterialAttributes = root == material::MaterialPreviewRoot::Attributes;
    return traits;
}

Result<void> TranslateNodeView(Allocator& allocator, const material::MaterialTraitsDesc& material,
                               material::MaterialTranslationInput& input,
                               material::MaterialTraitsDesc& traits,
                               material::MaterialTranslation& out) noexcept {
    input.previewRoot = material::MaterialPreviewRoot::Color;
    traits = MakeNodeViewTraits(material, input.previewRoot);
    if (auto translated = material::TranslateMaterial(allocator, input, out);
        !translated || !out.succeeded || traits.domain != MaterialDomain::Surface ||
        out.previewRoot == material::MaterialPreviewRoot::Color) {
        return translated;
    }

    // 어디에 이을지도 대상에 따라 정해졌다.
    const auto consulted = out.consultedTarget;
    input.previewRoot = out.previewRoot;
    traits = MakeNodeViewTraits(material, input.previewRoot);
    auto translated = material::TranslateMaterial(allocator, input, out);
    out.consultedTarget |= consulted;
    return translated;
}

#if ROCKS_WITH_EDITOR_DATA
namespace material_node_preview_file {

namespace {

constexpr StringView NoReasonMessage = "This node has no preview";
constexpr StringView CollectionMessage =
    "A node that uses a parameter collection cannot be previewed";
constexpr StringView TextureKindMessage = "Only 2D textures can be previewed on a node";
constexpr StringView ParameterConflictMessage =
    "Parameters with the same name have different default values";

// 노드 그림의 기본 속성이다(MED43). 나머지는 기본값이다.
material::MaterialTraitsDesc NodePreviewTraits() noexcept {
    material::MaterialTraitsDesc traits;
    traits.domain = MaterialDomain::UserInterface;
    traits.blendMode = BlendMode::Opaque;
    return traits;
}

// 첫 오류를 problem에 적는다.
Result<void> TakeProblem(const nodegraph::GraphDiagnosticList& diagnostics,
                         MaterialNodePreview& out) noexcept {
    for (const nodegraph::GraphDiagnostic& diagnostic : diagnostics.items) {
        if (diagnostic.severity == nodegraph::GraphDiagnosticSeverity::Error) {
            return out.problem.TryAssign(diagnostic.message.View());
        }
    }

    return out.problem.TryAssign(NoReasonMessage);
}

// UI 렌더러가 그리지 못하는 값을 읽으면 그 까닭이다(UiToolkit 41.11절). 그릴 수 있으면 비었다.
StringView FindUiLimit(const material::MaterialArtifact& artifact) noexcept {
    if (!artifact.collections.IsEmpty()) {
        return CollectionMessage;
    }

    for (const material::MaterialTextureSlot& slot : artifact.textures) {
        if (slot.kind != material::MaterialTextureKind::Texture2D) {
            return TextureKindMessage;
        }
    }

    return {};
}

// 번역 값을 파라미터 표와 artifact로 옮긴다. 파라미터가 서로 어긋나거나 UI가 그리지 못하면
// problem을 적는다.
Result<void> LinkNodePreview(Allocator& allocator, const MaterialNodePreviewInputs& inputs,
                             const MaterialTranslationValue& value,
                             MaterialNodePreview& out) noexcept {
    MaterialTranslationLinkSource source;
    source.origins = value.origins.View();
    source.parameters = value.parameters.View();
    source.textures = value.textures.View();
    source.collections = value.collections.View();
    source.steps = value.steps.View();
    MaterialTranslationLinkInputs link =
        inputs.prepared.LinkInputs(inputs.catalog, inputs.references, inputs.prepared.RootId());
    link.translatedOnly = true;
    MaterialTranslationLinker linker(allocator, link);
    if (auto added = linker.AddOrigins(source.origins); !added) {
        return added;
    }

    auto conflict = linker.Finish(inputs.names, out.parameters);
    if (!conflict) {
        return Result<void>::Failure(conflict.Error());
    }

    if (conflict.Value()) {
        return out.problem.TryAssign(ParameterConflictMessage);
    }

    auto links = linker.Link(source);
    if (!links) {
        return Result<void>::Failure(links.Error());
    }

    material::MaterialArtifact artifact(out.artifacts.GetAllocator());
    if (auto made = MakeMaterialArtifact(value, inputs.names, links.Value(), artifact); !made) {
        return made;
    }

    if (const StringView limit = FindUiLimit(artifact); !limit.IsEmpty()) {
        return out.problem.TryAssign(limit);
    }

    if (auto kept = out.artifacts.TryPushBack(Move(artifact)); !kept) {
        return kept;
    }

    material::MaterialFormatArtifact format(out.formatArtifacts.GetAllocator());
    if (auto named = format.formatId.TryAssign(inputs.formatId); !named) {
        return named;
    }

    format.quality = inputs.target.quality;
    return out.formatArtifacts.TryPushBack(Move(format));
}

} // namespace

} // namespace material_node_preview_file

Result<void> BuildMaterialNodePreview(Allocator& allocator, const MaterialNodePreviewInputs& inputs,
                                      Guid node, MaterialNodePreview& out) noexcept {
    using namespace material_node_preview_file;
    out.parameters.Clear();
    out.artifacts.Clear();
    out.formatArtifacts.Clear();
    out.bundle = nullptr;
    out.components = 0;
    out.problem.Clear();
    if (inputs.prepared.Root() == nullptr || node == Guid{}) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const material::MaterialTraitsDesc traits = NodePreviewTraits();
    const Guid asset = inputs.prepared.RootId().value;
    material::MaterialTranslationInput input = inputs.prepared.InputWithTraits(
        traits, inputs.catalog, inputs.names, inputs.attributes, inputs.target);
    input.previewNode = node;
    material::MaterialTranslation translation(allocator);
    if (auto translated = material::TranslateMaterial(allocator, input, translation); !translated) {
        return translated;
    }

    if (!translation.succeeded) {
        return TakeProblem(translation.diagnostics, out);
    }

    material::MaterialGeneratedSource source(allocator);
    if (auto written =
            material::WriteMaterialSource(allocator, translation.module, traits, asset,
                                          inputs.prepared.Root()->graph.mainGraph, source);
        !written) {
        return written;
    }

    if (!source.succeeded) {
        return TakeProblem(source.diagnostics, out);
    }

    material::MaterialConstants constants(allocator);
    if (auto made = material::BuildMaterialConstants(translation.module, constants); !made) {
        return made;
    }

    material::MaterialShaderTraits shaderTraits(allocator);
    if (auto made = material::MakeMaterialShaderTraits(translation, traits, inputs.target.quality,
                                                       shaderTraits);
        !made) {
        return made;
    }

    MaterialTranslationValue value(allocator);
    if (auto made = MakeMaterialTranslationValue(inputs.names, translation, source, constants,
                                                 Move(shaderTraits), asset, value);
        !made) {
        return made;
    }

    if (auto linked = LinkNodePreview(allocator, inputs, value, out); !linked) {
        return linked;
    }

    if (out.artifacts.IsEmpty()) {
        return Result<void>::Success();
    }

    // UI 도메인은 정점 입력 타입을 쓰지 않는다.
    shader::MaterialShaderBundle bundle;
    bundle.formatId = inputs.formatId;
    bundle.shaderSetId = out.artifacts[0].shaderSetId;
    bundle.materialSource = value.source.View();
    bundle.traits = out.artifacts[0].traits.View();
    bundle.asset = inputs.prepared.RootId();
    auto shared = shader::MakeDevelopmentMaterialBundle(allocator, bundle);
    if (!shared) {
        return Result<void>::Failure(shared.Error());
    }

    out.bundle = Move(shared.Value());
    out.components = translation.previewComponents;
    return Result<void>::Success();
}
#else
Result<void> BuildMaterialNodePreview(Allocator&, const MaterialNodePreviewInputs&, Guid,
                                      MaterialNodePreview&) noexcept {
    return Result<void>::Failure(ErrorCode::Unsupported);
}
#endif

} // namespace rocks
