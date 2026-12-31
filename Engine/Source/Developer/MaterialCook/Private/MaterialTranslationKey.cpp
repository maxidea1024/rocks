#include "MaterialCookLog.h"

#include <AssetNugget/NuggetReflected.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Memory/SystemAllocator.h>
#include <Material/MaterialGraphReferences.h>
#include <MaterialCompiler/MaterialConstants.h>
#include <MaterialCompiler/MaterialTranslationRuleVersion.h>
#include <MaterialCook/MaterialTranslationKey.h>
#include <MaterialSchema/MaterialSchemaModule.h>
#include <MaterialSchema/MaterialShaderTraits.h>
#include <MaterialSchema/MaterialTraitsDesc.generated.h>
#include <MaterialSchema/StaticLayerWeightParameters.h>
#include <NodeGraph/GraphSemantic.h>

// 머티리얼 번역 너겟 키다(Docs/Design/MaterialSystem 12.2절 테이블·12.8절 MS3c).
namespace rocks {

namespace {

using material::MaterialAssetReferenceRole;

// byte 사전순 비교다.
bool TextLess(StringView left, StringView right) noexcept {
    return StringView::CompareBytes(left, right) < 0;
}

// 의존 역할 문자열이다(키에 든다 — 12.2절 테이블).
StringView RoleName(MaterialAssetReferenceRole role) noexcept {
    switch (role) {
    case MaterialAssetReferenceRole::Texture:
        return "Texture";
    case MaterialAssetReferenceRole::Function:
        return "Function";
    case MaterialAssetReferenceRole::Material:
        return "Material";
    case MaterialAssetReferenceRole::ColorCurve:
        return "ColorCurve";
    case MaterialAssetReferenceRole::CurveAtlas:
        return "CurveAtlas";
    case MaterialAssetReferenceRole::Collection:
        return "Collection";
    case MaterialAssetReferenceRole::Aggregate:
        return "Aggregate";
    case MaterialAssetReferenceRole::SubsurfaceProfile:
        return "SubsurfaceProfile";
    case MaterialAssetReferenceRole::SparseVolumeTexture:
        return "SparseVolumeTexture";
    case MaterialAssetReferenceRole::VirtualTexture:
        return "VirtualTexture";
    case MaterialAssetReferenceRole::ToonProfile:
        return "ToonProfile";
    case MaterialAssetReferenceRole::PhysicalMaterial:
        return "PhysicalMaterial";
    case MaterialAssetReferenceRole::SpecularProfile:
        return "SpecularProfile";
    case MaterialAssetReferenceRole::Font:
        return "Font";
    case MaterialAssetReferenceRole::Opaque:
        return "Opaque";
    }

    return "Unknown";
}

} // namespace

void WriteMaterialTranslationTarget(NuggetKeyWriter& writer,
                                    const material::MaterialTranslationTarget& target) noexcept {
    writer.WriteU32(static_cast<uint32>(target.quality));
    writer.WriteBool(target.isMobile);
    writer.WriteBool(target.isPc);
    writer.WriteBool(target.isConsole);
    writer.WriteU32(target.maxSamplers);
    writer.WriteU32(static_cast<uint32>(target.bindless));
    writer.WriteBool(target.distanceFields);
    writer.WriteBool(target.virtualTexturing);
    writer.WriteBool(target.rayTracing);
    writer.WriteBool(target.virtualizedGeometry);
    writer.WriteBool(target.proxyBake);
    writer.WriteBool(target.lightBake);
    writer.WriteBool(target.simulateMobileForLowQuality);
    // 표면 예산(6.11절 LS-G3 — 키 layout 5).
    writer.WriteU32(static_cast<uint32>(target.surfaceStorage));
    writer.WriteU32(target.surfaceBytesPerPixel);
    writer.WriteU32(target.surfaceClosuresPerPixel);
    // 프로젝트 셰이더 설정(Renderer 32.4절 RS9a2 — 키 layout 6, 32.10.4절 RS9b5b irisNormal —
    // 키 layout 7).
    writer.WriteBool(target.clearCoatBottomNormal);
    writer.WriteBool(target.irisNormal);
    // 형식 dual-source 블렌드(Renderer 32.12절 RS9d2 — 키 layout 8).
    writer.WriteBool(target.dualSourceBlending);
    // Forward+ screen-space 반사(Renderer 34.2절 RS10d — 키 layout 9).
    writer.WriteBool(target.forwardScreenSpaceReflections);
    // 형식의 런타임 가상 텍스처(VirtualTexture 7.6절 — 키 layout 13).
    writer.WriteBool(target.runtimeVirtualTextures);
}

namespace {

void WriteFacts(NuggetKeyWriter& writer, const material::MaterialTextureFacts& facts) noexcept {
    writer.WriteU32(static_cast<uint32>(facts.kind));
    writer.WriteU32(static_cast<uint32>(facts.compression));
    writer.WriteU32(static_cast<uint32>(facts.lodGroup));
    writer.WriteBool(facts.srgb);
    writer.WriteBool(facts.virtualTexture);
    // 정수 형식의 render target(Docs/Design/RenderTargetTexture 4.4절 — 키 layout 12).
    writer.WriteBool(facts.integerFormat);
    for (TextureAddress address : facts.address) {
        writer.WriteU32(static_cast<uint32>(address));
    }
}

// asset SVT의 사실이다(없으면 없음 표시 — 6.14절 6항, 키 layout 10).
void WriteSparseVolumeFacts(NuggetKeyWriter& writer, const MaterialCookSources& sources,
                            Guid asset) noexcept {
    const material::MaterialSparseVolumeTextureFacts* facts =
        sources.FindSparseVolumeTexture(asset);
    if (facts == nullptr) {
        writer.WriteNone();
        return;
    }

    for (TextureAddress address : facts->address) {
        writer.WriteU32(static_cast<uint32>(address));
    }
}

// asset 가상 텍스처의 사실이다(없으면 없음 표시 — VirtualTexture 7.6절, 키 layout 13).
void WriteVirtualTextureFacts(NuggetKeyWriter& writer, const MaterialCookSources& sources,
                              Guid asset) noexcept {
    const material::MaterialVirtualTextureFacts* facts = sources.FindVirtualTexture(asset);
    if (facts == nullptr) {
        writer.WriteNone();
        return;
    }

    writer.WriteU32(static_cast<uint32>(facts->content));
    writer.WriteBool(facts->isAdaptive);
}

// 텍스처 역할의 사실이다. 번호 공간처럼 사실의 종류도 역할마다 다르다.
void WriteTextureFacts(NuggetKeyWriter& writer, const MaterialCookSources& sources,
                       MaterialAssetReferenceRole role, Guid asset) noexcept {
    if (role == MaterialAssetReferenceRole::SparseVolumeTexture) {
        WriteSparseVolumeFacts(writer, sources, asset);
    } else if (role == MaterialAssetReferenceRole::VirtualTexture) {
        WriteVirtualTextureFacts(writer, sources, asset);
    } else if (const material::MaterialTextureFacts* facts = sources.FindTexture(asset)) {
        WriteFacts(writer, *facts);
    } else {
        writer.WriteNone();
    }
}

// asset 글꼴의 page번 페이지 텍스처다. 글꼴이나 페이지가 없으면 null이다.
Guid ChosenFontPage(const MaterialCookSources& sources, Guid asset, int32 page) noexcept {
    const material::MaterialFontFacts* font = sources.FindFont(asset);
    return font != nullptr ? material::MaterialFontPage(*font, page) : Guid{};
}

// 글꼴 참조 하나다. 페이지 수는 진단의 문구에 든다. 페이지 텍스처의 사실은 위치 목록이 담는다.
void WriteFont(NuggetKeyWriter& writer, const MaterialCookSources& sources, Guid asset,
               int32 page) noexcept {
    writer.WriteU32(static_cast<uint32>(page));
    const material::MaterialFontFacts* font = sources.FindFont(asset);
    if (font == nullptr) {
        writer.WriteNone();
        return;
    }

    writer.WriteBool(font->isPrebaked);
    writer.WriteList(font->pages.Size());
    writer.WriteGuid(material::MaterialFontPage(*font, page));
}

void WriteCurve(NuggetKeyWriter& writer,
                const material::MaterialColorCurveSnapshot& curve) noexcept {
    const TangentCurve* channels[] = {curve.r, curve.g, curve.b, curve.a};
    for (const TangentCurve* channel : channels) {
        if (channel == nullptr) {
            writer.WriteNone();
            continue;
        }

        writer.WriteList(channel->KeyCount());
        for (const TangentCurveKey& key : channel->Keys()) {
            writer.WriteF32(key.time);
            writer.WriteF32(key.value);
            writer.WriteU32(static_cast<uint32>(key.interp));
            writer.WriteU32(static_cast<uint32>(key.tangentMode));
            writer.WriteU32(static_cast<uint32>(key.tangentWeight));
            writer.WriteF32(key.arriveTangent);
            writer.WriteF32(key.arriveTangentWeight);
            writer.WriteF32(key.leaveTangent);
            writer.WriteF32(key.leaveTangentWeight);
        }
    }

    const ColorCurveAdjustments& adjust = curve.adjustments;
    const float values[] = {
        adjust.hue,      adjust.saturation, adjust.brightness, adjust.brightnessCurve,
        adjust.vibrance, adjust.minAlpha,   adjust.maxAlpha};
    for (float value : values) {
        writer.WriteF32(value);
    }
}

// 그래프의 semantic hash다(파라미터 기본값·화면 데이터 제외 — 5.5절).
Result<void> WriteGraph(NuggetKeyWriter& writer, const MaterialCookCatalog& catalog,
                        const nodegraph::GraphDocument& document) noexcept {
    SystemAllocator scratch;
    auto hash = nodegraph::ComputeSemanticHash(document, catalog.Registry(), scratch);
    if (!hash) {
        return Result<void>::Failure(hash.Error());
    }

    writer.WriteDigest(hash.Value());
    return Result<void>::Success();
}

// 문서에 쓰인 노드 종류 Name을 out에 더한다(중복 없음).
Result<void> CollectUsedTypes(const nodegraph::GraphDocument& document, Array<Name>& out) noexcept {
    for (const nodegraph::Graph& graph : document.graphs) {
        for (const nodegraph::GraphNode& node : graph.nodes) {
            bool seen = false;
            for (Name existing : out) {
                seen = seen || existing == node.type;
            }

            if (!seen) {
                if (auto pushed = out.TryPushBack(node.type); !pushed) {
                    return pushed;
                }
            }
        }
    }

    return Result<void>::Success();
}

// 노드 종류 목록이다(이름 순 — catalog 스냅숏의 노드 정의, 루트와 모은 그래프 전부에 쓰인 것). 쓰인
// Name 집합을 한 번 모으고 정의를 한 번 훑어 고른 뒤 이름 순으로 정렬한다.
Result<void> WriteNodeTypes(NuggetKeyWriter& writer,
                            const MaterialTranslationKeyDesc& desc) noexcept {
    NamePool& names = desc.catalog->Names();
    SystemAllocator scratch;
    Array<Name> used(scratch);
    if (auto collected = CollectUsedTypes(*desc.root, used); !collected) {
        return collected;
    }

    for (usize index = 0; index < desc.sources->GraphCount(); ++index) {
        const material::MaterialGraphSnapshot& snapshot = desc.sources->Graph(index);
        if (snapshot.document != nullptr) {
            if (auto collected = CollectUsedTypes(*snapshot.document, used); !collected) {
                return collected;
            }
        }
    }

    Array<const material::MaterialNodeDefinition*> picked(scratch);
    for (const material::MaterialNodeGroup& group : desc.catalog->Nodes().Groups()) {
        for (const Span<const material::MaterialNodeDefinition> list : group.definitions) {
            for (const material::MaterialNodeDefinition& definition : list) {
                auto type = names.TryFind(definition.type);
                if (!type) {
                    continue;
                }

                bool inUse = false;
                for (Name name : used) {
                    inUse = inUse || name == type.Value();
                }

                if (inUse) {
                    if (auto pushed = picked.TryPushBack(&definition); !pushed) {
                        return pushed;
                    }
                }
            }
        }
    }

    for (usize index = 1; index < picked.Size(); ++index) {
        for (usize at = index; at > 0 && TextLess(picked[at]->type, picked[at - 1]->type); --at) {
            const material::MaterialNodeDefinition* swap = picked[at];
            picked[at] = picked[at - 1];
            picked[at - 1] = swap;
        }
    }

    writer.WriteList(picked.Size());
    for (const material::MaterialNodeDefinition* definition : picked) {
        WriteMaterialNodeSignature(writer, desc.catalog->Nodes(), *definition);
    }

    return Result<void>::Success();
}

// 함수 인스턴스 override 테이블이다(12.9절 MS6c 5항 — 테이블은 이미 정렬·유일이다). static 종류는
// 값까지, 숫자 종류는 자리만(기본값은 키 밖 — 처리기가 다시 읽는다), 텍스처는 사실(MS3d1 파라미터
// 기본 텍스처 규칙)이다. 빈 callPath 항목은 숫자 값과 텍스처 AssetId도 쓴다: 공유 파라미터에 걸릴
// 수 있어, 바깥 override가 다른 두 호출의 충돌(번역 ParameterConflicts)이 적중으로 숨지 않게 한다.
void WriteFunctionOverrides(
    NuggetKeyWriter& writer, const MaterialTranslationKeyDesc& desc,
    Span<const material::MaterialFunctionParameterOverride> overrides) noexcept {
    writer.WriteList(overrides.Size());
    for (const material::MaterialFunctionParameterOverride& entry : overrides) {
        writer.WriteGuid(entry.parameterId);
        writer.WriteList(entry.callPath.Size());
        for (const Guid call : entry.callPath) {
            writer.WriteGuid(call);
        }

        writer.WriteU32(static_cast<uint32>(entry.type));
        if (entry.callPath.IsEmpty()) {
            for (usize index = 0; index < material::MaterialParameterComponents; ++index) {
                writer.WriteF64(entry.values[index]);
            }

            writer.WriteGuid(entry.texture);
        }

        switch (entry.type) {
        case material::MaterialParameterType::StaticSwitch:
            writer.WriteU32(entry.values[0] != 0.0 ? 1u : 0u);
            break;
        case material::MaterialParameterType::StaticComponentMask: {
            uint32 mask = 0;
            for (usize index = 0; index < material::MaterialParameterComponents; ++index) {
                mask |= entry.values[index] != 0.0 ? 1u << index : 0u;
            }

            writer.WriteU32(mask);
            break;
        }

        case material::MaterialParameterType::Texture:
            WriteTextureFacts(writer, *desc.sources, MaterialAssetReferenceRole::Texture,
                              entry.texture);
            break;
        case material::MaterialParameterType::SparseVolumeTexture:
            WriteTextureFacts(writer, *desc.sources,
                              MaterialAssetReferenceRole::SparseVolumeTexture, entry.texture);
            break;
        case material::MaterialParameterType::RuntimeVirtualTexture:
            WriteTextureFacts(writer, *desc.sources, MaterialAssetReferenceRole::VirtualTexture,
                              entry.texture);
            break;
        // 글꼴의 id와 내용은 Font 역할 의존이 담는다. 여기에는 어느 페이지인가와 그 텍스처의 사실만
        // 쓴다.
        case material::MaterialParameterType::Font:
            writer.WriteU32(static_cast<uint32>(entry.fontPage));
            WriteTextureFacts(writer, *desc.sources, MaterialAssetReferenceRole::Texture,
                              ChosenFontPage(*desc.sources, entry.texture, entry.fontPage));
            break;
        default:
            break;
        }
    }
}

// 텍스처 참조 위치 하나다(그래프 asset·노드 id·필드 순으로 정렬해 쓴다 — 저장 순서와 무관).
struct TextureSite {
    Guid graph;
    Guid node;
    StringView field;
    Guid texture;
    // 파라미터 기본값 필드인가(그러면 AssetId 없이 사실만 — 12.8절 MS3d1).
    bool parameterDefault = false;
    // 역할이다(사실의 종류가 다르다 — 6.14절 6항).
    MaterialAssetReferenceRole role = MaterialAssetReferenceRole::Texture;
};

bool SiteLess(const TextureSite& left, const TextureSite& right) noexcept {
    if (!(left.graph == right.graph)) {
        return GuidLess(left.graph, right.graph);
    }

    if (!(left.node == right.node)) {
        return GuidLess(left.node, right.node);
    }

    return TextLess(left.field, right.field);
}

Result<void> CollectTextureSites(const MaterialTranslationKeyDesc& desc, Guid graphAsset,
                                 const nodegraph::GraphDocument& document,
                                 Array<TextureSite>& out) noexcept {
    SystemAllocator scratch;
    Array<MaterialGraphReference> references(scratch);
    if (auto collected = CollectMaterialGraphReferences(
            desc.catalog->Nodes(), desc.catalog->Names(), document, references);
        !collected) {
        return collected;
    }

    for (const MaterialGraphReference& reference : references) {
        if (reference.role == MaterialAssetReferenceRole::Font) {
            // 글꼴 노드의 자리에는 고른 페이지의 텍스처를 쓴다(6.15절 2항). 페이지의 샘플러 종류와
            // 가상 텍스처 여부가 번역을 바꾼다.
            const Guid page = ChosenFontPage(*desc.sources, reference.asset.value, reference.page);
            if (auto pushed = out.TryPushBack(
                    TextureSite{graphAsset, reference.node, reference.field, page,
                                reference.parameterDefault, MaterialAssetReferenceRole::Texture});
                !pushed) {
                return pushed;
            }

            continue;
        }

        if (reference.role != MaterialAssetReferenceRole::Texture &&
            reference.role != MaterialAssetReferenceRole::CurveAtlas &&
            reference.role != MaterialAssetReferenceRole::SparseVolumeTexture &&
            reference.role != MaterialAssetReferenceRole::VirtualTexture) {
            continue;
        }

        if (auto pushed = out.TryPushBack(TextureSite{graphAsset, reference.node, reference.field,
                                                      reference.asset.value,
                                                      reference.parameterDefault, reference.role});
            !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

// 텍스처 참조 위치 목록이다(루트 그래프는 asset null). 파라미터 기본값 필드(이름 있는 파라미터
// 노드의 비의미 필드)는 AssetId 없이 사실만, 그 밖은 AssetId와 사실이다 — 이름이 빈 파라미터 샘플은
// 보통 샘플이라 모듈 텍스처 테이블이 그 AssetId로 slot을 합치고 정렬하는데 그 필드는 semantic hash
// 밖이다(12.8절 MS3d1, UE TextureReferencesHash).
Result<void> WriteTextureSites(NuggetKeyWriter& writer,
                               const MaterialTranslationKeyDesc& desc) noexcept {
    SystemAllocator scratch;
    Array<TextureSite> sites(scratch);
    if (auto collected = CollectTextureSites(desc, Guid{}, *desc.root, sites); !collected) {
        return collected;
    }

    for (usize index = 0; index < desc.sources->GraphCount(); ++index) {
        const material::MaterialGraphSnapshot& snapshot = desc.sources->Graph(index);
        if (snapshot.document == nullptr) {
            continue;
        }

        if (auto collected = CollectTextureSites(desc, snapshot.asset, *snapshot.document, sites);
            !collected) {
            return collected;
        }
    }

    for (usize index = 1; index < sites.Size(); ++index) {
        for (usize at = index; at > 0 && SiteLess(sites[at], sites[at - 1]); --at) {
            const TextureSite swap = sites[at];
            sites[at] = sites[at - 1];
            sites[at - 1] = swap;
        }
    }

    writer.WriteList(sites.Size());
    for (const TextureSite& site : sites) {
        writer.WriteGuid(site.graph);
        writer.WriteGuid(site.node);
        writer.WriteString(site.field);
        if (site.parameterDefault) {
            writer.WriteNone();
        } else {
            writer.WriteGuid(site.texture);
        }

        WriteTextureFacts(writer, *desc.sources, site.role, site.texture);
    }

    return Result<void>::Success();
}

} // namespace

Result<void>
WriteMaterialAttributeSignature(NuggetKeyWriter& writer,
                                const material::MaterialAttributeTable* table) noexcept {
    if (table == nullptr) {
        writer.WriteString("builtin");
        return Result<void>::Success();
    }

    SystemAllocator scratch;
    Array<const material::MaterialAttributeDefinition*> order(scratch);
    for (usize index = 0; index < table->Size(); ++index) {
        if (auto pushed = order.TryPushBack(&table->At(index)); !pushed) {
            return pushed;
        }
    }

    for (usize index = 1; index < order.Size(); ++index) {
        for (usize at = index; at > 0 && GuidLess(order[at]->id, order[at - 1]->id); --at) {
            const material::MaterialAttributeDefinition* swap = order[at];
            order[at] = order[at - 1];
            order[at - 1] = swap;
        }
    }

    writer.WriteString("registered");
    writer.WriteList(order.Size());
    for (const material::MaterialAttributeDefinition* definition : order) {
        writer.WriteGuid(definition->id);
        writer.WriteString(definition->name);
        writer.WriteU32(static_cast<uint32>(definition->type));
        writer.WriteU32(definition->defaultValue.componentCount);
        for (float value : definition->defaultValue.values) {
            writer.WriteF32(value);
        }

        writer.WriteU32(static_cast<uint32>(definition->frequency));
        writer.WriteBool(definition->hidden);
        writer.WriteString(definition->customOutput);
        writer.WriteU32(definition->customOutputIndex);
    }

    return Result<void>::Success();
}

void WriteMaterialNodeSignature(NuggetKeyWriter& writer,
                                const material::MaterialNodeSnapshot& nodes,
                                const material::MaterialNodeDefinition& definition) noexcept {
    writer.WriteString(definition.type);
    writer.WriteU32(definition.schemaVersion);
    writer.WriteU32(definition.loweringVersion);
    const material::MaterialCustomOutputKind* output =
        nodes.FindRegisteredCustomOutput(definition.type);
    if (output == nullptr) {
        return;
    }

    writer.WriteString(output->name);
    writer.WriteString(output->defineName);
    writer.WriteU32(static_cast<uint32>(output->frequency));
    writer.WriteBool(output->dynamicInputs);
    writer.WriteU32(output->dynamicWidth);
    writer.WriteU32(static_cast<uint32>(output->dynamicMissing));
    writer.WriteString(output->assetField);
    writer.WriteList(output->inputs.Size());
    for (const material::MaterialCustomOutputInput& input : output->inputs) {
        writer.WriteString(input.key);
        writer.WriteU32(input.width);
        writer.WriteBool(input.hasDefault);
        writer.WriteBool(input.required);
        for (float component : input.fallback) {
            writer.WriteF32(component);
        }
    }
}

namespace {

// static 값 하나를 종류의 정규형으로 쓴다: Bool은 값만, ComponentMask는 mask만이다. 오류: 모르는
// 종류 InvalidArgument(다른 종류의 정규형으로 쓰면 값이 바뀌어도 키가 같을 수 있다).
Result<void> WriteStaticValue(NuggetKeyWriter& writer,
                              const material::MaterialStaticParameterValue& value) noexcept {
    switch (value.kind) {
    case material::MaterialStaticParameterKind::Bool:
        writer.WriteBool(value.value);
        return Result<void>::Success();
    case material::MaterialStaticParameterKind::ComponentMask:
        for (bool channel : value.mask) {
            writer.WriteBool(channel);
        }

        return Result<void>::Success();
    }

    Log::Error(LogMaterialCook,
               "Material translation key: static parameter {Parameter} has the unknown kind {Kind}",
               value.parameterId, static_cast<uint32>(value.kind));
    return Result<void>::Failure(ErrorCode::InvalidArgument);
}

// 칠 layer weight와 미리보기 여부다(지형 14.6.2절). 빈 weightmap 텍스처는 가리키는 노드가 없어
// 텍스처 위치 목록에 나오지 않으므로 사실을 여기서 쓴다.
void WriteLayerWeights(NuggetKeyWriter& writer, const MaterialTranslationKeyDesc& desc) noexcept {
    writer.WriteBool(desc.preview);
    writer.WriteList(desc.layerWeights.Size());
    for (const material::MaterialStaticLayerWeight& weight : desc.layerWeights) {
        writer.WriteString(weight.layerName.View());
        writer.WriteU32(weight.weightmapIndex);
    }

    if (desc.layerWeights.IsEmpty()) {
        return;
    }

    const material::MaterialTextureFacts* facts =
        desc.sources->FindTexture(material::EmptyWeightmapTextureId.value);
    if (facts == nullptr) {
        writer.WriteNone();
        return;
    }

    WriteFacts(writer, *facts);
}

} // namespace

Result<ContentHash> ComputeMaterialTranslationKey(const MaterialTranslationKeyDesc& desc) noexcept {
    // 키·모으기·hook은 같은 NamePool을 쓴다(다르면 노드 종류·참조 위치가 조용히 빈다).
    if (desc.catalog == nullptr || desc.registry == nullptr || desc.root == nullptr ||
        desc.traits == nullptr || desc.sources == nullptr ||
        desc.registry->Names() != &desc.catalog->Names()) {
        return Result<ContentHash>::Failure(ErrorCode::InvalidArgument);
    }

    NuggetKeyWriter writer;
    WriteNuggetKeyHeader(writer, MaterialTranslationNuggetId, desc.projectGeneration);
    writer.WriteU32(MaterialTranslationKeyLayoutVersion);
    writer.WriteU32(material::MaterialTranslationRuleVersion);
    writer.WriteGuid(desc.assetType);
    if (auto graph = WriteGraph(writer, *desc.catalog, *desc.root); !graph) {
        return Result<ContentHash>::Failure(graph.Error());
    }

    // 기본 속성은 리플렉션 정규 인코딩이다(필드가 늘어도 키가 따라간다).
    {
        auto lease = desc.registry->Types().AcquireValueType(
            GeneratedType<material::MaterialTraitsDesc>::Id(), TypeKind::Struct);
        if (!lease) {
            return Result<ContentHash>::Failure(lease.Error());
        }

        SystemAllocator scratch;
        // 쓰기 문맥은 바꿀 수 있는 값을 받는다(읽기만 한다 — 사본).
        material::MaterialTraitsDesc traits = *desc.traits;
        const reflection_text::AssignmentTarget target = reflection_text::AssignmentTarget::Value(
            *desc.registry, desc.access, lease.Value(), &traits, scratch);
        if (auto written = WriteReflected(writer, target); !written) {
            return Result<ContentHash>::Failure(written.Error());
        }
    }

    // static 값((parameterId, 레이어 scope, layer) 순 — 12.10절 MS7a0).
    {
        SystemAllocator scratch;
        Array<const material::MaterialStaticParameterValue*> order(scratch);
        for (const material::MaterialStaticParameterValue& value : desc.statics) {
            if (auto pushed = order.TryPushBack(&value); !pushed) {
                return Result<ContentHash>::Failure(pushed.Error());
            }
        }

        // (parameterId, 레이어 scope인가, scope, layer) 순이다(12.10절 MS7a0 — 레이어마다 값이
        // 있다).
        const auto before = [](const material::MaterialStaticParameterValue& left,
                               const material::MaterialStaticParameterValue& right) noexcept {
            if (!(left.parameterId == right.parameterId)) {
                return GuidLess(left.parameterId, right.parameterId);
            }

            const uint32 leftScope =
                material::IsLayerStaticScope(left.scope) ? static_cast<uint32>(left.scope) : 0u;
            const uint32 rightScope =
                material::IsLayerStaticScope(right.scope) ? static_cast<uint32>(right.scope) : 0u;
            if (leftScope != rightScope) {
                return leftScope < rightScope;
            }

            return GuidLess(left.layer, right.layer);
        };
        for (usize index = 1; index < order.Size(); ++index) {
            for (usize at = index; at > 0 && before(*order[at], *order[at - 1]); --at) {
                const material::MaterialStaticParameterValue* swap = order[at];
                order[at] = order[at - 1];
                order[at - 1] = swap;
            }
        }

        // 같은 (parameterId, scope, layer)가 둘이면 입력 오류다(합친 사슬은 하나여야 한다).
        for (usize index = 1; index < order.Size(); ++index) {
            if (!before(*order[index - 1], *order[index]) &&
                !before(*order[index], *order[index - 1])) {
                Log::Error(LogMaterialCook,
                           "Material translation key: static parameter {Parameter} has two values "
                           "(a static switch and a component mask share the parameter id)",
                           order[index]->parameterId);
                return Result<ContentHash>::Failure(ErrorCode::InvalidArgument);
            }
        }

        // 정규형: Bool은 값만, ComponentMask는 mask만 쓴다.
        writer.WriteList(order.Size());
        for (const material::MaterialStaticParameterValue* value : order) {
            writer.WriteGuid(value->parameterId);
            writer.WriteU32(static_cast<uint32>(value->kind));
            const bool layered = material::IsLayerStaticScope(value->scope);
            writer.WriteU32(layered ? static_cast<uint32>(value->scope) : 0u);
            writer.WriteGuid(layered ? value->layer : Guid{});
            if (auto written = WriteStaticValue(writer, *value); !written) {
                return Result<ContentHash>::Failure(written.Error());
            }
        }
    }

    // 인스턴스 유효 레이어 스택이다(12.10절 MS7a 3항 — 함수 내용은 Function 역할 의존이 담는다).
    writer.WriteBool(desc.overridesLayers);
    if (desc.overridesLayers) {
        writer.WriteList(desc.layers.Size());
        for (const material::MaterialLayerOverride& layer : desc.layers) {
            writer.WriteGuid(layer.layerId);
            writer.WriteGuid(layer.layer);
            writer.WriteGuid(layer.blend);
            writer.WriteBool(layer.visible);
        }
    }

    WriteLayerWeights(writer, desc);
    WriteMaterialTranslationTarget(writer, desc.target);
    if (auto attributes = WriteMaterialAttributeSignature(writer, desc.attributes); !attributes) {
        return Result<ContentHash>::Failure(attributes.Error());
    }

    if (auto types = WriteNodeTypes(writer, desc); !types) {
        return Result<ContentHash>::Failure(types.Error());
    }

    writer.WriteU32(MaterialCommonContractVersion);
    writer.WriteU32(material::MaterialConstantProgramVersion);
    writer.WriteU32(material::MaterialShaderTraitsVersion);

    // 의존 내용 키다(텍스처·SVT 역할은 위치 목록이 대신한다 — 파라미터 기본값이면 AssetId 없이
    // 사실만 담으므로 여기서 AssetId를 쓰지 않는다).
    for (const MaterialCookReference& reference : desc.sources->References()) {
        if (reference.role == MaterialAssetReferenceRole::Texture ||
            reference.role == MaterialAssetReferenceRole::SparseVolumeTexture ||
            reference.role == MaterialAssetReferenceRole::VirtualTexture) {
            continue;
        }

        writer.WriteString(RoleName(reference.role));
        writer.WriteGuid(reference.asset.value);
        const Guid asset = reference.asset.value;
        switch (reference.role) {
        case MaterialAssetReferenceRole::Function: {
            const material::MaterialGraphSnapshot* snapshot = desc.sources->FindFunction(asset);
            if (snapshot == nullptr || snapshot->document == nullptr) {
                writer.WriteNone();
                break;
            }

            if (auto graph = WriteGraph(writer, *desc.catalog, *snapshot->document); !graph) {
                return Result<ContentHash>::Failure(graph.Error());
            }

            writer.WriteU32(static_cast<uint32>(snapshot->usage));
            writer.WriteString(snapshot->name);
            WriteFunctionOverrides(writer, desc, snapshot->overrides);
            break;
        }

        case MaterialAssetReferenceRole::Material: {
            const material::MaterialGraphSnapshot* snapshot = desc.sources->FindMaterial(asset);
            if (snapshot == nullptr || snapshot->document == nullptr) {
                writer.WriteNone();
                break;
            }

            if (auto graph = WriteGraph(writer, *desc.catalog, *snapshot->document); !graph) {
                return Result<ContentHash>::Failure(graph.Error());
            }

            writer.WriteString(snapshot->name);
            break;
        }

        case MaterialAssetReferenceRole::ColorCurve: {
            const material::MaterialColorCurveSnapshot* curve = desc.sources->FindColorCurve(asset);
            if (curve == nullptr) {
                writer.WriteNone();
                break;
            }

            WriteCurve(writer, *curve);
            break;
        }

        case MaterialAssetReferenceRole::CurveAtlas: {
            const material::MaterialCurveAtlasSnapshot* atlas = desc.sources->FindCurveAtlas(asset);
            if (atlas == nullptr) {
                writer.WriteNone();
                break;
            }

            writer.WriteList(atlas->curves.Size());
            for (Guid row : atlas->curves) {
                writer.WriteGuid(row);
            }

            break;
        }

        case MaterialAssetReferenceRole::Collection: {
            const material::MaterialCollectionLayout* layout = desc.sources->FindCollection(asset);
            if (layout == nullptr) {
                writer.WriteNone();
                break;
            }

            writer.WriteU32(layout->vectors);
            writer.WriteList(layout->entries.Size());
            for (const material::MaterialCollectionEntry& entry : layout->entries) {
                writer.WriteGuid(entry.parameterId);
                writer.WriteU32(entry.vector);
                writer.WriteU32(entry.component);
            }

            break;
        }

        case MaterialAssetReferenceRole::Aggregate: {
            // 표시 이름과 칸 정규 바이트다(중첩 aggregate는 모은 닫힘에 따로 든다 — 6.12절 개정
            // 88).
            const material::MaterialAggregateSnapshot* aggregate =
                desc.sources->FindAggregate(asset);
            if (aggregate == nullptr) {
                writer.WriteNone();
                break;
            }

            writer.WriteString(aggregate->name);
            writer.WriteList(aggregate->attributes.Size());
            for (const material::MaterialAggregateSnapshotAttribute& attribute :
                 aggregate->attributes) {
                writer.WriteString(attribute.name);
                writer.WriteU32(static_cast<uint32>(attribute.type));
                writer.WriteGuid(attribute.aggregate);
                for (float component : attribute.defaultValue) {
                    writer.WriteF32(component);
                }
            }

            break;
        }

        // 위에서 거른다(위치 목록이 대신한다).
        case MaterialAssetReferenceRole::Texture:
        case MaterialAssetReferenceRole::SparseVolumeTexture:
        case MaterialAssetReferenceRole::VirtualTexture:
        // profile은 역할·AssetId만이다(번역은 asset id만 쓴다 — Renderer 32.6.5절).
        case MaterialAssetReferenceRole::SubsurfaceProfile:
        case MaterialAssetReferenceRole::ToonProfile:
        case MaterialAssetReferenceRole::SpecularProfile:
            break;

        case MaterialAssetReferenceRole::Font:
            WriteFont(writer, *desc.sources, asset, reference.page);
            break;

        // 물리 재질은 있는지만 번역에 든다(없으면 그 입력의 오류다).
        case MaterialAssetReferenceRole::PhysicalMaterial:
            writer.WriteBool(desc.sources->HasPhysicalMaterial(asset));
            break;

        // 모르는 에셋의 내용은 번역에 들지 않는다.
        case MaterialAssetReferenceRole::Opaque:
            break;
        }
    }

    writer.WriteNone();

    // 텍스처 참조 위치다.
    if (auto sites = WriteTextureSites(writer, desc); !sites) {
        return Result<ContentHash>::Failure(sites.Error());
    }

    // 노드를 보이는 번역만 쓴다(보통 머티리얼의 키는 바뀌지 않는다). 그 번역의 속성은 위의 속성과
    // 그래프에서 정해진다.
    if (!(desc.previewNode == Guid{})) {
        writer.WriteGuid(desc.previewNode);
    }

    return writer.Finish();
}

} // namespace rocks
