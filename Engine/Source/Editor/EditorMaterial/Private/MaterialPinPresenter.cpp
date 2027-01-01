#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialPinPresenter.h"

#include "EditorMaterialLog.h"
#include "Functions/MaterialSubject.h"

#include <ContentHashing/ContentHasher.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <GraphView/GraphCanvas.h>
#include <Localization/Text.h>
#include <MaterialSchema/MaterialGraphTypes.h>
#include <MaterialSchema/MaterialPinType.h>
#include <NodeGraph/GraphDocument.h>
#include <Object/ObjectRegistry.h>

namespace rocks::editor {

namespace {

using material::MaterialOutputPin;
using material::MaterialOutputPinCount;

constexpr StringView MaterialMakeAttributesTypeName = "Material.MakeAttributes";
constexpr StringView MaterialBreakAttributesTypeName = "Material.BreakAttributes";
constexpr StringView MaterialShadingModelTypeName = "Material.ShadingModel";
constexpr StringView MaterialFunctionCallTypeName = "Material.FunctionCall";
constexpr StringView MaterialGetAttributesTypeName = "Material.GetAttributes";
constexpr StringView MaterialSetAttributesTypeName = "Material.SetAttributes";

// 결과 노드와 키가 다른 묶기·풀기 노드 핀이다(그 밖은 결과 노드와 같은 키).
struct MaterialAttributePinKeys {
    MaterialOutputPin pin;
    StringView make;
    StringView breakOut;
};

constexpr MaterialAttributePinKeys MaterialAttributeKeyTable[] = {
    {MaterialOutputPin::CustomData0, "ClearCoat", "ClearCoat"},
    {MaterialOutputPin::CustomData1, "ClearCoatRoughness", "ClearCoatRoughness"},
    {MaterialOutputPin::CustomizedUv0, "CustomizedUVs_0", "CustomizedUV0"},
    {MaterialOutputPin::CustomizedUv1, "CustomizedUVs_1", "CustomizedUV1"},
    {MaterialOutputPin::CustomizedUv2, "CustomizedUVs_2", "CustomizedUV2"},
    {MaterialOutputPin::CustomizedUv3, "CustomizedUVs_3", "CustomizedUV3"},
    {MaterialOutputPin::CustomizedUv4, "CustomizedUVs_4", "CustomizedUV4"},
    {MaterialOutputPin::CustomizedUv5, "CustomizedUVs_5", "CustomizedUV5"},
    {MaterialOutputPin::CustomizedUv6, "CustomizedUVs_6", "CustomizedUV6"},
    {MaterialOutputPin::CustomizedUv7, "CustomizedUVs_7", "CustomizedUV7"},
    // 묶기·풀기 노드에 없는 핀이다.
    {MaterialOutputPin::SurfaceThickness, "", ""},
    {MaterialOutputPin::Attributes, "", ""},
    {MaterialOutputPin::Surface, "", ""},
};

// 노드 위에 줄여 쓰는 입력 이름이다(UE UMaterialGraphNode::GetShortenPinName). 빈 글이면 이름을
// 보이지 않는다.
struct MaterialShortPinName {
    StringView name;
    StringView shown;
};

constexpr MaterialShortPinName MaterialShortInputNames[] = {
    {"Coordinates", "UVs"},  {"TextureObject", "Tex"},   {"Input", ""},
    {"Exponent", "Exp"},     {"AGreaterThanB", "A > B"}, {"AEqualsB", "A == B"},
    {"ALessThanB", "A < B"}, {"MipLevel", "Level"},      {"MipBias", "Bias"},
};

struct FunctionInputSuffix {
    material::MaterialPinType type;
    StringView suffix;
};

// UE GetInputTypeName(MaterialExpressions.cpp)의 이름이다(함수 입력 종류마다 핀 타입이 하나다).
constexpr FunctionInputSuffix FunctionInputSuffixes[] = {
    {material::MaterialPinType::Float1, "S"},
    {material::MaterialPinType::Float2, "V2"},
    {material::MaterialPinType::Float3, "V3"},
    {material::MaterialPinType::Float4, "V4"},
    {material::MaterialPinType::Texture2D, "T2d"},
    {material::MaterialPinType::TextureCube, "TCube"},
    {material::MaterialPinType::Texture2DArray, "T2dArr"},
    {material::MaterialPinType::Texture3D, "TVol"},
    {material::MaterialPinType::StaticBool, "SB"},
    {material::MaterialPinType::MaterialAttributes, "MA"},
    {material::MaterialPinType::TextureExternal, "TExt"},
    {material::MaterialPinType::Bool, "B"},
    {material::MaterialPinType::Surface, "Stra"},
};

// 함수 호출 입력의 이름이다: 함수가 정한 원문 뒤에 타입(UE GetInputNameWithType). 긴 이름을 줄이지
// 않는다.
void PresentFunctionInputName(const nodegraph::PinDescriptor& pin, Allocator& allocator,
                              GraphPinPresentation& out) noexcept {
    for (const FunctionInputSuffix& entry : FunctionInputSuffixes) {
        if (!(material::ToPinTypeId(entry.type) == pin.type)) {
            continue;
        }

        StringBuilder<> name(allocator);
        name << pin.displayName << " (" << entry.suffix << ")";
        // 메모리가 모자라면 서술 이름 그대로 보인다.
        if (name.Status()) {
            out.name = Text::FromValue(name.View());
        }

        return;
    }
}

bool SameMaterialPinLook(const MaterialPinLook& left, const MaterialPinLook& right) noexcept {
    return left.visible == right.visible && left.visibleInAttributes == right.visibleInAttributes &&
           left.active == right.active && left.label.View() == right.label.View();
}

// 등록부가 이미 만든 이름을 찾는다(빈 글이면 빈 Name).
Result<void> FindMaterialPinName(NamePool& names, StringView text, Name& out) noexcept {
    if (text.IsEmpty()) {
        out = Name{};
        return Result<void>::Success();
    }

    auto found = names.TryFind(text);
    if (!found) {
        Log::Error(LogEditorMaterial, "The material node registry has no name {Name}", text);
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    out = found.Value();
    return Result<void>::Success();
}

} // namespace

StringView MaterialAttributePinKey(MaterialOutputPin pin, bool isBreak) noexcept {
    for (const MaterialAttributePinKeys& entry : MaterialAttributeKeyTable) {
        if (entry.pin == pin) {
            return isBreak ? entry.breakOut : entry.make;
        }
    }

    return material::MaterialOutputPinInfoOf(pin).key;
}

MaterialPinPresenter::MaterialPinPresenter(Allocator& allocator) noexcept
    : allocator_(allocator), titleColors_(allocator), assetNames_(allocator) {
}

MaterialPinPresenter::~MaterialPinPresenter() noexcept {
    Stop();
}

Result<void> MaterialPinPresenter::Initialize(NamePool& names) noexcept {
    struct Wanted {
        StringView text;
        Name& name;
    };

    const Wanted types[] = {
        {material::MaterialOutputNodeTypeName, outputType_},
        {MaterialMakeAttributesTypeName, makeType_},
        {MaterialBreakAttributesTypeName, breakType_},
        {MaterialShadingModelTypeName, shadingModelType_},
        {MaterialFunctionCallTypeName, functionCallType_},
        {MaterialGetAttributesTypeName, getAttributesType_},
        {MaterialSetAttributesTypeName, setAttributesType_},
        {material::MaterialRerouteDeclarationNodeTypeName, rerouteDeclarationType_}};
    for (const Wanted& type : types) {
        if (auto found = FindMaterialPinName(names, type.text, type.name); !found) {
            return found;
        }
    }

    for (const material::MaterialOutputPinInfo& info : material::MaterialOutputPins()) {
        const usize index = static_cast<usize>(info.pin);
        const Wanted keys[] = {{info.key, outputKeys_[index]},
                               {MaterialAttributePinKey(info.pin, false), makeKeys_[index]},
                               {MaterialAttributePinKey(info.pin, true), breakKeys_[index]}};
        for (const Wanted& key : keys) {
            if (auto found = FindMaterialPinName(names, key.text, key.name); !found) {
                return found;
            }
        }
    }

    names_ = &names;
    return Result<void>::Success();
}

Result<void> MaterialPinPresenter::Start(EditDocument& document, ObjectHandle asset,
                                         const SharedPtr<GraphCanvas>& canvas) noexcept {
    if (auto added = document.AddListener(*this); !added) {
        return added;
    }

    document_ = &document;
    asset_ = asset;
    canvas_ = WeakPtr<GraphCanvas>(canvas);
    return Result<void>::Success();
}

void MaterialPinPresenter::Stop() noexcept {
    if (document_ != nullptr) {
        document_->RemoveListener(*this);
        document_ = nullptr;
    }

    canvas_ = {};
    titles_.Reset();
    called_ = nullptr;
}

void MaterialPinPresenter::SetAssetTitles(const SharedPtr<MaterialAssetTitles>& titles) noexcept {
    titles_ = titles;
}

Result<void>
MaterialPinPresenter::SetFunctionSources(const MaterialGraphSources& sources) noexcept {
    auto made = UniquePtr<MaterialCalledShadingModels>::TryMake(allocator_, allocator_, sources,
                                                                shadingModelType_);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    called_ = Move(made.Value());
    return Result<void>::Success();
}

void MaterialPinPresenter::FollowAssets() noexcept {
    const uint64 titles = titles_ ? titles_->Revision() : titlesRevision_;
    const bool isRenamed = titles != titlesRevision_ && titles != requestedTitles_;
    const bool isCallChanged = !isCallRequested_ && called_ && called_->HasChanges();
    if (!isRenamed && !isCallChanged) {
        return;
    }

    requestedTitles_ = titles;
    isCallRequested_ = isCallRequested_ || isCallChanged;
    if (const SharedPtr<GraphCanvas> canvas = canvas_.Lock()) {
        canvas->RefreshPinPresentation();
    }
}

void MaterialPinPresenter::OnRevisionChanged(const EditDocument&, uint64) noexcept {
    if (const SharedPtr<GraphCanvas> canvas = canvas_.Lock()) {
        canvas->RefreshPinPresentation();
    }
}

Result<material::MaterialShadingModelSet>
MaterialPinPresenter::GraphModels(const nodegraph::GraphReadView& view) const noexcept {
    auto models =
        material::MaterialGraphShadingModels(view.Document(), shadingModelType_, allocator_);
    if (!models || !called_) {
        return models;
    }

    const auto called = called_->Collect(view);
    if (!called) {
        return Result<material::MaterialShadingModelSet>::Failure(called.Error());
    }

    models.Value().Add(called.Value());
    return models;
}

Result<void>
MaterialPinPresenter::Compute(const material::MaterialTraitsDesc& traits,
                              const nodegraph::GraphReadView& view, Guid graph,
                              MaterialPinLook (&looks)[MaterialOutputPinCount]) const noexcept {
    material::MaterialShadingModelSet graphModels;
    if (traits.shadingModel == material::ShadingModelPreset::FromMaterialExpression) {
        auto collected = GraphModels(view);
        if (!collected) {
            return Result<void>::Failure(collected.Error());
        }

        graphModels = collected.Value();
    }

    // Surface 핀은 결과 노드가 있는 그래프에서만 이어진다.
    bool surfaceConnected = false;
    const Name surfaceKey = outputKeys_[static_cast<usize>(MaterialOutputPin::Surface)];
    if (const nodegraph::Graph* shown = view.FindGraph(graph)) {
        for (const nodegraph::GraphEdge& edge : shown->edges) {
            if (!(edge.toPin == surfaceKey)) {
                continue;
            }

            const nodegraph::GraphNode* node = view.FindNode(*shown, edge.toNode);
            if (node != nullptr && node->type == outputType_) {
                surfaceConnected = true;
                break;
            }
        }
    }

    const material::MaterialShadingModelSet models =
        material::MaterialShadingModelsForDomain(traits, graphModels);
    const material::MaterialOutputPinState state{traits, surfaceConnected, models};
    material::MaterialTraitsDesc separate = traits;
    separate.useMaterialAttributes = false;
    const material::MaterialOutputPinState attributes{separate, surfaceConnected, models};
    for (const material::MaterialOutputPinInfo& info : material::MaterialOutputPins()) {
        MaterialPinLook& look = looks[static_cast<usize>(info.pin)];
        look.visible = material::IsMaterialOutputPinVisible(info.pin, state);
        look.visibleInAttributes = material::IsMaterialOutputPinVisible(info.pin, attributes);
        look.active = material::IsMaterialOutputPinActive(info.pin, state);
        look.label = material::MaterialOutputPinDisplayName(info.pin, state);
    }

    return Result<void>::Success();
}

void MaterialPinPresenter::ShowAll(MaterialPinLook (&looks)[MaterialOutputPinCount],
                                   ErrorCode error) noexcept {
    // 숨기면 연결을 볼 수 없으므로 모두 보통 모양으로 둔다(MEP9). 다시 읽힐 때까지 한 번만 알린다.
    if (!failureLogged_) {
        failureLogged_ = true;
        Log::Warning(LogEditorMaterial,
                     "The material pins could not follow the material settings ({Error}); all "
                     "pins are shown",
                     ErrorCodeName(error));
    }

    for (MaterialPinLook& look : looks) {
        look = MaterialPinLook{};
    }
}

bool MaterialPinPresenter::Replace(
    const MaterialPinLook (&looks)[MaterialOutputPinCount]) noexcept {
    bool changed = false;
    for (usize index = 0; index < MaterialOutputPinCount; ++index) {
        if (!SameMaterialPinLook(looks_[index], looks[index])) {
            looks_[index] = looks[index];
            changed = true;
        }
    }

    return changed;
}

bool MaterialPinPresenter::Follow(const material::MaterialTraitsDesc& traits,
                                  const nodegraph::GraphReadView& view, Guid graph) noexcept {
    // 함수를 보지 않는 설정이면 알린 채로 둔다. 바뀐 함수를 프레임마다 다시 알리지 않는다.
    isCallRequested_ = isCallRequested_ &&
                       traits.shadingModel != material::ShadingModelPreset::FromMaterialExpression;
    MaterialPinLook next[MaterialOutputPinCount]{};
    if (auto computed = Compute(traits, view, graph, next); !computed) {
        ShowAll(next, computed.Error());
    } else {
        failureLogged_ = false;
    }

    return Replace(next);
}

bool MaterialPinPresenter::Update(const nodegraph::GraphReadView& view, Guid graph) noexcept {
    if (document_ == nullptr) {
        return false;
    }

    const bool isRecolored = UpdateTitleColors(view);
    const bool isRetitled = UpdateTitleNames(view) || isRecolored;
    const TransactionHistory& history = document_->History();
    const auto subject = MaterialSubject::Read(history.Registry(), history.Access(), asset_);
    if (subject && !IsFunctionSubject(subject.Value().Kind())) {
        return Follow(subject.Value().Traits(), view, graph) || isRetitled;
    }

    // 함수에는 결과 노드가 없고, 속성을 묶고 푸는 노드는 모든 속성을 보인다.
    MaterialPinLook next[MaterialOutputPinCount]{};
    if (!subject) {
        ShowAll(next, subject.Error());
    }

    return Replace(next) || isRetitled;
}

bool MaterialPinPresenter::UpdateTitleNames(const nodegraph::GraphReadView& view) noexcept {
    // 사용 노드는 다른 노드인 선언의 이름을 보이므로 선언이 바뀌면 함께 다시 채워야 한다.
    ContentHasher hasher;
    for (const nodegraph::Graph& graph : view.Document().graphs) {
        for (const nodegraph::GraphNode& node : graph.nodes) {
            if (!(node.type == rerouteDeclarationType_)) {
                continue;
            }

            const uint64 head[] = {node.id.high, node.id.low, node.properties.bytes.Size()};
            hasher.Update(Span<const uint8>(reinterpret_cast<const uint8*>(head), sizeof(head)));
            hasher.Update(node.properties.bytes.View());
        }
    }

    const ContentHash reroutes = hasher.Finish();
    const bool isRenamed = !(reroutes == rerouteNames_);
    rerouteNames_ = reroutes;
    return UpdateAssetNames(view) || isRenamed;
}

bool MaterialPinPresenter::UpdateAssetNames(const nodegraph::GraphReadView& view) noexcept {
    if (!titles_) {
        return false;
    }

    titlesRevision_ = titles_->Revision();
    Array<MaterialAssetTitles::ShownName> next(allocator_);
    if (auto collected = titles_->CollectNames(view, next); !collected) {
        Log::Warning(LogEditorMaterial,
                     "The asset names of the material nodes could not be read ({Error})",
                     ErrorCodeName(collected.Error()));
        return false;
    }

    // 새로 가리킨 에셋의 노드는 방금 바뀌어 이미 다시 채워진다. 색인만 바뀐 것(상관없는 에셋의
    // 저장)으로 모든 노드를 다시 채우지 않는다.
    bool changed = false;
    for (const MaterialAssetTitles::ShownName& shown : next) {
        for (usize index = 0; !changed && index < assetNames_.Size(); ++index) {
            changed = assetNames_[index].asset == shown.asset &&
                      !(assetNames_[index].name.View() == shown.name.View());
        }
    }

    assetNames_ = Move(next);
    return changed;
}

Result<void> MaterialPinPresenter::AdjustTitle(const nodegraph::GraphReadView& view,
                                               const nodegraph::GraphNode& node,
                                               nodegraph::GraphNodeTitle& title) const noexcept {
    (void)view;
    return titles_ ? titles_->Adjust(node, title) : Result<void>::Success();
}

bool MaterialPinPresenter::UpdateTitleColors(const nodegraph::GraphReadView& view) noexcept {
    if (catalog_ == nullptr) {
        return false;
    }

    const Result<bool> updated = titleColors_.Update(view, *catalog_);
    if (!updated) {
        Log::Warning(LogEditorMaterial, "The material node colors could not be updated ({Error})",
                     ErrorCodeName(updated.Error()));
        return false;
    }

    return updated.Value();
}

Optional<LinearColor>
MaterialPinPresenter::TitleColor(const nodegraph::GraphNode& node) const noexcept {
    return titleColors_.Find(node.id);
}

void PresentMaterialPinName(const nodegraph::PinDescriptor& pin,
                            GraphPinPresentation& out) noexcept {
    // 이름 없는 출력(결과 하나)은 핀 그림만 있다(UE CreateOutputPins — SpaceText).
    if (pin.displayName.IsEmpty()) {
        out.unnamed = true;
        return;
    }

    if (pin.direction != nodegraph::PinDirection::Input) {
        return;
    }

    for (const MaterialShortPinName& entry : MaterialShortInputNames) {
        if (entry.name == pin.displayName) {
            out.unnamed = entry.shown.IsEmpty();
            out.name = out.unnamed ? Text() : Text::FromValue(entry.shown);
            return;
        }
    }
}

void MaterialPinPresenter::PresentAssetName(const GraphPinPresentationQuery& query,
                                            GraphPinPresentation& out) const noexcept {
    if (!titles_ || names_ == nullptr) {
        return;
    }

    String name(allocator_);
    const Result<bool> read = titles_->ReadPinName(query.node, query.pin.key, *names_, name);
    if (!read) {
        Log::Warning(LogEditorMaterial,
                     "The asset name of a material pin could not be read ({Error})",
                     ErrorCodeName(read.Error()));
        return;
    }

    if (read.Value()) {
        out.unnamed = false;
        out.name = Text::FromValue(name.View());
    }
}

void MaterialPinPresenter::Present(const GraphPinPresentationQuery& query,
                                   GraphPinPresentation& out) const noexcept {
    const bool isInput = query.pin.direction == nodegraph::PinDirection::Input;
    const bool isOutputNode = query.node.type == outputType_ && isInput;
    const bool isMake = query.node.type == makeType_ && isInput;
    const bool isBreak = query.node.type == breakType_ && !isInput;
    // 속성 표에 없는 속성의 핀은 이름을 모르는 것이지 이름이 없는 것이 아니다. 비워 두면 핀을
    // 구별할 수 없으므로 키를 보인다.
    const bool isUnknownAttribute =
        query.pin.displayName.IsEmpty() && ((query.node.type == getAttributesType_ && !isInput) ||
                                            (query.node.type == setAttributesType_ && isInput));
    if (query.node.type == functionCallType_ && isInput) {
        PresentFunctionInputName(query.pin, allocator_, out);
    } else if (!isOutputNode && !isUnknownAttribute) {
        PresentMaterialPinName(query.pin, out);
        if (isInput) {
            PresentAssetName(query, out);
        }
    }

    if (!isOutputNode && !isMake && !isBreak) {
        return;
    }

    const Name(&keys)[MaterialOutputPinCount] = isOutputNode ? outputKeys_
                                                : isMake     ? makeKeys_
                                                             : breakKeys_;
    for (const material::MaterialOutputPinInfo& info : material::MaterialOutputPins()) {
        const usize index = static_cast<usize>(info.pin);
        if (!(keys[index] == query.pin.key)) {
            continue;
        }

        const MaterialPinLook& look = looks_[index];
        if (!isOutputNode) {
            out.hidden = !look.visibleInAttributes;
            return;
        }

        out.hidden = !look.visible;
        out.inactive = !look.active;
        const StringView label = look.label.View();
        if (!label.IsEmpty()) {
            out.name = Text::FromValue(label);
        }

        // Custom Data 핀은 지금 이름이 설명이다(UE).
        const bool isCustomData = info.pin == MaterialOutputPin::CustomData0 ||
                                  info.pin == MaterialOutputPin::CustomData1;
        out.toolTip = Text::FromValue(isCustomData && !label.IsEmpty() ? label : info.tooltip);
        return;
    }
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
