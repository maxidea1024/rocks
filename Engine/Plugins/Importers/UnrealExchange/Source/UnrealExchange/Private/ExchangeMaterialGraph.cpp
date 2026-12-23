#include "ExchangeJsonRead.h"
#include "ExchangeMaterialFold.h"
#include "ExchangeMaterialGraphTables.h"
#include "ExchangeSettingValues.h"

#include <Base/NumericLimits.h>
#include <ContentHashing/ContentHasher.h>
#include <Core/Hash/Sha256.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringBuilder.h>
#include <Platform/Memory.h>
#include <MaterialCompiler/MaterialReachQuery.h>
#include <MaterialSchema/MaterialAttributeTable.h>
#include <MaterialSchema/MaterialGraphTypes.h>
#include <MaterialSchema/MaterialGuidPinKey.h>
#include <MaterialSchema/MaterialPinValue.generated.h>
#include <MaterialSchema/MaterialPinType.h>
#include <MaterialSchema/MaterialPinValue.h>
#include <MaterialSchema/MaterialTraitEnums.generated.h>
#include <MaterialSchema/MaterialTraitEnums.h>
#include <MaterialSchema/MaterialUnrealClassEntry.h>
#include <NodeGraph/GraphValidation.h>
#include <ObjectSerialization/StructRecord.h>
#include <ReflectionText/TextAssignments.h>
#include <ReflectionText/TextDiagnostics.h>
#include <ReflectionText/TextJson.h>
#include <UnrealExchange/ExchangeMaterialGraph.h>

// 머티리얼 그래프 순수 변환이다(Docs/Design/UnrealExchange 8.7절 14번 "UX4b1b 착수 세부").

namespace rocks {

namespace exchange_material_graph {

constexpr StringView UnrealClassPrefix = "U";
constexpr StringView MaterialDomainName = "Material";
// 임포터가 만드는 노드 타입과 핀·속성 이름이다(MaterialSystem 19.8절).
constexpr StringView OutputType = "Material.Output";
constexpr StringView SurfaceType = "Material.SurfaceFromShadingModel";
constexpr StringView MaskType = "Material.ComponentMask";
constexpr StringView ConstantType = "Material.Constant";
constexpr StringView Constant2Type = "Material.Constant2";
constexpr StringView Constant3Type = "Material.Constant3";
constexpr StringView ResultPin = "Result";
constexpr StringView MaskInputPin = "Input";
constexpr StringView OutputSurfacePin = "Surface";
constexpr StringView OutputAttributesPin = "Attributes";
// 속성 집합 + Substrate 모드의 FrontMaterial 칸 삽입이다(8.8절 9번 1).
constexpr StringView SetAttributesType = "Material.SetAttributes";
constexpr StringView SetAttributesInputPin = "MaterialAttributes";
constexpr StringView AttributeSetTypesKey = "attributeSetTypes";
constexpr StringView FrontAttributeName = "FrontMaterial";
constexpr StringView AttributePinPrefix = "A_";
constexpr StringView ShadingOverrideKey = "shadingModelOverride";
constexpr StringView EmissiveOnlyProperties = "{\"emissiveOnly\": true}";
constexpr StringView AssetIdKey = "assetId";
// 결정적 id의 종류 문자열이다(2).
constexpr StringView NodeRole = "node:";
constexpr StringView CommentRole = "comment:";
constexpr StringView GraphRole = "graph:main";
constexpr StringView OutputRole = "output";
// 결과 3번 그래프의 노드다(8.9절 10번 UX6b1 3).
constexpr StringView DefaultRole = "default";
constexpr StringView MaterialSampleType = "Material.MaterialSample";
constexpr StringView MaterialSampleOutputPin = "Front Material";
constexpr StringView DefaultMaterialClass = "Material";
constexpr float DefaultSampleOffset = 300.0f;
// 결과 2번 그래프의 노드다(8.9절 10번 UX6b2 3).
constexpr StringView BakedRole = "baked:";
constexpr StringView BakedParameterOwner = "UnrealExchange";
constexpr StringView BakedParameterPrefix = "Baked";
constexpr StringView TextureParameterType = "Material.TextureSampleParameter2D";
constexpr StringView BakedTextureClass = "Texture2D";
// 구운 텍스처 samplerType 이름이다(MaterialSchema SamplerType 열거자).
constexpr StringView NormalSampler = "Normal";
constexpr StringView GrayscaleSampler = "Grayscale";
constexpr StringView LinearGrayscaleSampler = "LinearGrayscale";
constexpr StringView ColorSampler = "Color";
constexpr StringView LinearColorSampler = "LinearColor";
constexpr StringView ColorOutputPin = "RGB";
constexpr StringView RedOutputPin = "R";

// 구운 속성 하나의 보조 텍스처 압축(UX6b2 2)과 연결(텍스처 출력 핀 → 표면 노드·Material.Output의
// 속성 이름 핀 — UX6b2 3)이다.
struct BakedWire {
    TextureCompressionSettings compression;
    StringView texturePin;
    bool surface;
    bool output;
};

// ExchangeBakedPropertyNames 순이다(Opacity는 출력 칸 테이블의 "둘 다").
constexpr BakedWire BakedWires[ExchangeBakedPropertyCount] = {
    {TextureCompressionSettings::Default, ColorOutputPin, true, false},
    {TextureCompressionSettings::Normalmap, ColorOutputPin, true, false},
    {TextureCompressionSettings::Grayscale, RedOutputPin, true, false},
    {TextureCompressionSettings::Grayscale, RedOutputPin, true, false},
    {TextureCompressionSettings::Grayscale, RedOutputPin, true, false},
    {TextureCompressionSettings::HDR, ColorOutputPin, true, false},
    {TextureCompressionSettings::Grayscale, RedOutputPin, true, true},
    {TextureCompressionSettings::Grayscale, RedOutputPin, false, true},
    {TextureCompressionSettings::Grayscale, RedOutputPin, false, true},
};

constexpr StringView SurfaceRole = "surface";
constexpr StringView DomainRole = "domain";
constexpr StringView FrontAttributesRole = "attrs:front";
constexpr StringView MaskRole = "mask:";
constexpr StringView ConstRole = "const:";
constexpr StringView OutputMaskTarget = "output";
constexpr StringView ParameterRole = "param:";
// 핀을 만드는 배열 원소의 id와 그 칸 이름이다(8.7절 15번).
constexpr StringView ElementRole = "element:";
constexpr StringView ElementIdKey = "id";
// 하위 그래프와 PinBase가 없는 Composite의 경계 노드다(UX4b1b4a 2).
constexpr StringView SubgraphRole = "subgraph:";
constexpr StringView BoundaryInputRole = "input:";
constexpr StringView BoundaryOutputRole = "output:";
// 이름 없는 경계 핀(UE 기본 이름 "Pin <번호>")과 겹친 key의 덧붙임 첫 수다(UX4b1b4a 3).
constexpr StringView DefaultPinNameFormat = "Pin {}";
constexpr StringView DuplicatePinFormat = "{}_{}";
constexpr usize FirstDuplicateSuffix = 2;
// UE ReroutePins 기본 이름의 번호는 칸 번호 + 1이다(MaterialExpressions.cpp:11744).
constexpr usize PinNumberBase = 1;
// mask 성분 수다(ComponentMask 속성 r·g·b·a).
constexpr usize MaskComponents = 4;
// 상수 값 성분 이름이다(UE FVector `{X,Y,Z}`, FLinearColor `{R,G,B,A}`).
constexpr StringView VectorKeys[MaskComponents] = {"X", "Y", "Z", "W"};
constexpr StringView ColorKeys[MaskComponents] = {"R", "G", "B", "A"};
// 임포터 노드의 layout 자리다(출력 노드 왼쪽 — 표면, domain, 상수 열).
constexpr float GeneratedNodeSpacing = 200.0f;
constexpr float SurfaceColumn = -2.0f * GeneratedNodeSpacing;
constexpr float DomainColumn = -1.0f * GeneratedNodeSpacing;
constexpr float ConstantColumn = -3.0f * GeneratedNodeSpacing;
constexpr float ConstantNodeSpacing = 60.0f;
// 결과 2번 텍스처 열과 세로 간격이다(UX6b2 3).
constexpr float BakedTextureColumn = -4.0f * GeneratedNodeSpacing;
constexpr float BakedTextureSpacing = GeneratedNodeSpacing;
// position 배열 길이다(x, y).
constexpr usize PositionComponents = 2;
// 내용 해시에서 Guid로 쓰는 바이트 수와 한 칸의 비트 수다.
constexpr usize GuidHalfBytes = 8;
constexpr uint32 ByteBits = 8;

// domain 변환(6 — UE Material.cpp:4026-4134)이다.
struct DomainConversion {
    MaterialDomain domain;
    StringView type;
    // SurfaceFromShadingModel 결과를 받는 핀(비면 표면 노드를 만들지 않는다).
    StringView surfacePin;
    // DomainInput 순(None 제외)으로 바로 받는 핀이다.
    StringView emissivePin;
    StringView opacityPin;
    StringView baseColorPin;
    StringView subsurfacePin;
    StringView occlusionPin;
};

constexpr DomainConversion DomainConversions[] = {
    {MaterialDomain::DeferredDecal, "Material.SurfaceToDecal", "DecalMaterial", {}, {}, {}, {}, {}},
    {MaterialDomain::LightFunction, "Material.SurfaceLightFunction", {}, "Color", {}, {}, {}, {}},
    {MaterialDomain::PostProcess,
     "Material.SurfacePostProcess",
     {},
     "Color",
     "Opacity",
     {},
     {},
     {}},
    {MaterialDomain::UserInterface,
     "Material.SurfaceUserInterface",
     {},
     "Color",
     "Opacity",
     {},
     {},
     {}},
    {MaterialDomain::Volume,
     "Material.SurfaceVolumetricFogCloud",
     {},
     "EmissiveColor",
     {},
     "Albedo",
     "Extinction",
     "AmbientOcclusion"},
};

StringView DomainPin(const DomainConversion& conversion, DomainInput input) noexcept {
    switch (input) {
    case DomainInput::Emissive:
        return conversion.emissivePin;
    case DomainInput::Opacity:
        return conversion.opacityPin;
    case DomainInput::BaseColor:
        return conversion.baseColorPin;
    case DomainInput::Subsurface:
        return conversion.subsurfacePin;
    case DomainInput::Occlusion:
        return conversion.occlusionPin;
    case DomainInput::None:
        break;
    }

    return StringView();
}

// 내보낸 노드 하나다.
struct SourceNode {
    JsonValue json;
    StringView name;
    StringView ueClass;
    JsonValue inputs;
    JsonValue outputs;
    JsonValue properties;
    const material::MaterialNodeDefinition* definition = nullptr;
    const ParameterClass* parameter = nullptr;
    Name type;
    bool comment = false;
    // Composite·PinBase다(접기가 만든다 — 번역 가능, 평탄 노드 없음).
    bool structural = false;
    bool translatable = false;
    bool reached = false;
    // 번역 못 한 custom output(출력 없는 번역 못 한 노드)에서 거꾸로 닿는가다(UX4b1b4b 3).
    bool customReached = false;
    // 함수·컬렉션 참조 대상이 없어 번역 못 한 노드다(UX4b1b3a 1·2).
    bool missingReference = false;
    // 닿는 함수 호출 노드의 입력에서 거꾸로 닿는가다. 판정 번역은 함수 원본을 받지 않아 호출 입력을
    // lowering하지 않으므로 이 노드들은 구조 도달로 닿음이다(UX4b1b3a 1 — UX4b1b3b 전까지).
    bool callReached = false;
    Guid id;
    // 주 그래프 nodes·layout nodes 안의 번호다(넣지 않았으면 NoIndex — 정규화 전까지 같다).
    usize slot = NoIndex;
    // 파라미터 맞춤(7): 그룹 첫 노드, 그룹·정렬 칸을 가져올 노드, 맞춘 parameterId다.
    usize parameterLeader = NoIndex;
    usize groupSource = NoIndex;
    // 그룹 첫 값이 함수 쪽 파라미터면 그 functionParameters 번호다(UX4b1b3b2 2 — 아니면 NoIndex).
    usize functionValue = NoIndex;
    // 그룹 첫 노드의 UE 덤프 기본값과 다른가다(경고는 함수 쪽 첫 값을 정한 뒤 — UX4b1b3b2 2).
    bool defaultDiffers = false;
    Guid parameterId;
};

// 노드의 핀 목록(입력·출력)이다.
struct NodePins {
    explicit NodePins(Allocator& allocator) noexcept
        : collected(allocator), inputs(allocator), outputs(allocator) {
    }

    // 노드 종류가 계산한 핀이다. inputs와 outputs의 표시 이름이 이 목록의 글자를 가리킬 수 있어
    // 함께 둔다(PinList::AddWithName). 자리 노드에서는 비어 있다.
    nodegraph::PinList collected;
    Array<nodegraph::PinDescriptor> inputs;
    Array<nodegraph::PinDescriptor> outputs;
};

bool SameIgnoreCase(StringView left, StringView right) noexcept {
    return left.ByteCount() == right.ByteCount() &&
           left.StartsWith(right, StringComparison::IgnoreAsciiCase);
}

template <usize Count>
bool Contains(const StringView (&names)[Count], StringView name) noexcept {
    for (const StringView& entry : names) {
        if (entry == name) {
            return true;
        }
    }

    return false;
}

Span<const uint8> Bytes(StringView text) noexcept {
    return Span<const uint8>(reinterpret_cast<const uint8*>(text.Data()), text.ByteCount());
}

// Hasher(parts를 \0으로 이음)의 앞 128비트다(0이면 다음 순번 — NodeGraph GI11). Hasher는
// ContentHasher(노드·그래프 id) 또는 Sha256(고정 파라미터 id)이다.
template <typename Hasher>
Guid HashGuid(Span<const StringView> parts) noexcept {
    Hasher hasher;
    const uint8 separator = 0;
    for (usize index = 0; index < parts.Size(); ++index) {
        if (index != 0) {
            hasher.Update(Span<const uint8>(&separator, 1));
        }

        hasher.Update(Bytes(parts[index]));
    }

    const auto digest = hasher.Finish();
    uint64 high = 0;
    uint64 low = 0;
    for (usize index = 0; index < GuidHalfBytes; ++index) {
        high = (high << ByteBits) | digest.bytes[index];
        low = (low << ByteBits) | digest.bytes[GuidHalfBytes + index];
    }

    Guid id{high, low};
    if (id == Guid{}) {
        id.low = 1;
    }

    return id;
}

// 노드·그래프·주석 id다(공용 내용 해시 ContentHasher — 해시가 바뀌면 같이 바뀌어도 외부 참조가
// 없어 무해하다, 8.7절 14번 2).
Guid ContentGuid(StringView owner, StringView role, StringView name) noexcept {
    const StringView parts[] = {owner, role, name};
    return HashGuid<ContentHasher>(Span<const StringView>(parts));
}

// 충돌을 피해 바꾼 parameterId다(인스턴스 override 키라 해시 일괄과 상관없이 SHA-256 고정 —
// (objectPath, "param:", 종류 이름, 파라미터 이름)).
Guid FixedParameterId(StringView owner, ParameterKind kind, StringView name) noexcept {
    const StringView parts[] = {owner, ParameterRole, ParameterKindNames[static_cast<usize>(kind)],
                                name};
    return HashGuid<Sha256>(Span<const StringView>(parts));
}

// 구운 속성 텍스처 파라미터의 samplerType 이름이다(번역 V10 — UE GetSamplerTypeForTexture가
// 압축·SRGB에서 기대하는 값, UX6b2 3).
StringView BakedSamplerTypeName(usize property, bool srgb) noexcept {
    switch (ExchangeBakedCompression(property)) {
    case TextureCompressionSettings::Normalmap:
        return NormalSampler;
    case TextureCompressionSettings::Grayscale:
        return srgb ? GrayscaleSampler : LinearGrayscaleSampler;
    default:
        return srgb ? ColorSampler : LinearColorSampler;
    }
}

const ParameterClass* FindParameterClass(StringView ueClass) noexcept {
    for (const ParameterClass& entry : ParameterClasses) {
        if (entry.ueClass == ueClass) {
            return &entry;
        }
    }

    return nullptr;
}

bool IsDefaultKey(const ParameterClass& parameter, StringView key) noexcept {
    for (const StringView& entry : parameter.defaultKeys) {
        if (!entry.IsEmpty() && entry == key) {
            return true;
        }
    }

    return false;
}

// enum 값의 Rocks 이름이다: 클래스 접두가 있으면 떼고, 이름이 다른 값은 테이블로 바꾼다. 둘 다
// 아니면 빈 값(공용 접두 떼기를 쓴다).
StringView FindEnumValueAlias(StringView ueClass, StringView key, StringView value) noexcept {
    bool stripped = false;
    for (const EnumValuePrefix& entry : EnumValuePrefixes) {
        if (entry.ueClass == ueClass && entry.ueKey == key &&
            value.StartsWith(entry.prefix, StringComparison::CaseSensitive)) {
            value = value.SliceBytes(entry.prefix.ByteCount(),
                                     value.ByteCount() - entry.prefix.ByteCount());
            stripped = true;
        }
    }

    for (const EnumValueAlias& alias : EnumValueAliases) {
        if (alias.ueClass == ueClass && alias.ueKey == key && alias.ueValue == value) {
            return alias.rocksValue;
        }
    }

    return stripped ? value : StringView();
}

// 함수 호출 입력 이름 "<이름> (<약자>)"을 나눈다(UX4b1b3a 1). 약자가 테이블에 없으면 거짓이다.
bool SplitFunctionInputName(StringView text, StringView& name, usize& type) noexcept {
    if (!text.EndsWith(FunctionInputTypeClose, StringComparison::CaseSensitive)) {
        return false;
    }

    const StringView body =
        text.SliceBytes(0, text.ByteCount() - FunctionInputTypeClose.ByteCount());
    for (usize at = body.ByteCount(); at >= FunctionInputTypeOpen.ByteCount(); --at) {
        const usize start = at - FunctionInputTypeOpen.ByteCount();
        if (body.SliceBytes(start, FunctionInputTypeOpen.ByteCount()) != FunctionInputTypeOpen) {
            continue;
        }

        const StringView abbreviation = body.SliceBytes(at, body.ByteCount() - at);
        for (usize index = 0; index < sizeof(FunctionInputTypeAbbreviations) /
                                          sizeof(FunctionInputTypeAbbreviations[0]);
             ++index) {
            if (FunctionInputTypeAbbreviations[index] == abbreviation) {
                name = body.SliceBytes(0, start);
                type = index;
                return true;
            }
        }

        return false;
    }

    return false;
}

const KeyRule* FindKeyRule(StringView ueClass, StringView key) noexcept {
    for (const KeyRule& rule : KeyRules) {
        if (rule.ueKey == key && (rule.ueClass.IsEmpty() || rule.ueClass == ueClass)) {
            return &rule;
        }
    }

    return nullptr;
}

// 배열 원소마다 입력 핀을 만드는 클래스인가. 이 클래스의 입력은 번호로 맞춘다(8.7절 15번).
bool HasPinElements(StringView ueClass) noexcept {
    for (const KeyRule& rule : KeyRules) {
        if (rule.kind == KeyRuleKind::PinElements && rule.ueClass == ueClass) {
            return true;
        }
    }

    return false;
}

// key가 칠 layer 이름 칸이고 value가 UE의 구멍 layer인가(FName이라 대소문자를 가리지 않는다).
bool IsHoleLayerName(StringView ueClass, StringView key, StringView value) noexcept {
    for (const PaintLayerNameKey& entry : PaintLayerNameKeys) {
        if (entry.ueClass == ueClass && entry.ueKey == key) {
            return SameIgnoreCase(value, UnrealHoleLayerName);
        }
    }

    return false;
}

const ConstInput* FindConstInput(StringView ueClass, StringView key) noexcept {
    for (const ConstInput& entry : ConstInputs) {
        if (entry.ueKey == key && entry.ueClass == ueClass) {
            return &entry;
        }
    }

    return nullptr;
}

const OutputSlot* FindOutputSlot(StringView name) noexcept {
    for (const OutputSlot& slot : OutputSlots) {
        if (slot.ueName == name) {
            return &slot;
        }
    }

    return nullptr;
}

// 참조 텍스트(objectPath나 하위 객체 경로)의 마지막 이름 칸이다(`:`·`.` 뒤).
StringView LastPathName(StringView path) noexcept {
    usize start = 0;
    for (usize index = 0; index < path.ByteCount(); ++index) {
        const char at = path.Data()[index];
        if (at == ':' || at == '.') {
            start = index + 1;
        }
    }

    return path.SliceBytes(start, path.ByteCount() - start);
}

bool IsEmptyName(JsonValue value) noexcept {
    return !value.IsValid() || value.IsNull() ||
           (value.IsString() && (value.GetString().IsEmpty() || value.GetString() == NoneName));
}

// 연결 mask(`[r,g,b,a]` 또는 null)다. null이면 present는 거짓이다.
bool ReadMask(JsonValue value, bool (&out)[MaskComponents], bool& present) noexcept {
    present = false;
    if (!value.IsValid() || value.IsNull()) {
        return true;
    }

    if (!value.IsArray() || value.Size() != MaskComponents) {
        return false;
    }

    for (usize index = 0; index < MaskComponents; ++index) {
        const JsonValue item = value.At(index);
        auto number = item.IsNumber() ? item.TryGetInt64()
                                      : Result<int64>::Failure(ErrorCode::InvalidArgument);
        if (!number || (number.Value() != 0 && number.Value() != 1)) {
            return false;
        }

        out[index] = number.Value() != 0;
    }

    present = true;
    return true;
}

bool AllSet(const bool (&mask)[MaskComponents]) noexcept {
    for (bool component : mask) {
        if (!component) {
            return false;
        }
    }

    return true;
}

// 상수 값(수, `[x, y, …]`, `{X,Y,Z}`, `{R,G,B,A}`)의 성분이다. 돌려주는 값은 읽은 성분 수(모양이
// 다르면 0)다.
usize ReadComponents(JsonValue value, float (&out)[MaskComponents]) noexcept {
    if (value.IsNumber()) {
        auto number = value.TryGetDouble();
        out[0] = number ? static_cast<float>(number.Value()) : 0.0f;
        return 1;
    }

    if (value.IsArray() && value.Size() <= MaskComponents) {
        for (usize index = 0; index < value.Size(); ++index) {
            auto number = value.At(index).TryGetDouble();
            if (!value.At(index).IsNumber() || !number) {
                return 0;
            }

            out[index] = static_cast<float>(number.Value());
        }

        return value.Size();
    }

    if (!value.IsObject()) {
        return 0;
    }

    const bool color = exchange_detail::Member(value, ColorKeys[0]).IsNumber();
    const StringView(&keys)[MaskComponents] = color ? ColorKeys : VectorKeys;
    usize count = 0;
    for (usize index = 0; index < MaskComponents; ++index) {
        const JsonValue part = exchange_detail::Member(value, keys[index]);
        if (!part.IsValid()) {
            break;
        }

        auto number = part.TryGetDouble();
        if (!part.IsNumber() || !number) {
            return 0;
        }

        out[index] = static_cast<float>(number.Value());
        ++count;
    }

    return count;
}

} // namespace exchange_material_graph

// 변환 하나의 상태다.
namespace exchange_material_graph {

// ShadingModelPreset의 리플렉션 이름(도구 이름이 있으면 그것)이다. 없는 값이면 빈 view다.
StringView ShadingPresetName(material::ShadingModelPreset preset) noexcept {
    const EnumSchema& schema = GeneratedType<material::ShadingModelPreset>::Schema();
    for (const EnumeratorSchema& value : schema.values) {
        if (value.value == static_cast<int64>(preset)) {
            const Span<const char> name = value.toolName.Size() != 0 ? value.toolName : value.name;
            return StringView(name.Data(), name.Size());
        }
    }

    return StringView();
}

} // namespace exchange_material_graph

struct ExchangeMaterialGraphBuilder {
    const ExchangeMaterialGraphInput& input;
    nodegraph::GraphDocument& document;
    nodegraph::GraphDocumentLayout& layout;
    Array<ExchangeSettingWarning>& warnings;
    ExchangeMaterialFailure& failure;
    Allocator& allocator;
    NamePool& names;
    StringView owner;
    Array<exchange_material_graph::SourceNode> nodes;
    OrderedMap<String, usize> nodeIndex;
    // 판정 문서를 만드는가다(구조로 닿는 번역 못 한 노드를 자리 노드로 넣는다 — UX4b1b4b 1).
    bool placeholders = false;
    // Substrate 모드다(8.8절 8번 1 — Prepare가 구조 도달 전에 정한다).
    bool substrateMode = false;
    // 구조로 닿는 번역 못 한 노드 수와 그 가운데 번역 못 한 custom output에서 닿는 수다(8).
    usize structuralUntranslated = 0;
    usize customUntranslated = 0;

    Result<void> Fail(AssetDiagnosticCode code, ErrorCode error, uint64 detail) noexcept {
        failure.code = code;
        failure.detail = detail;
        return Result<void>::Failure(error);
    }

    Result<void> Corrupt(uint64 detail) noexcept {
        return Fail(AssetDiagnosticCode::CorruptBundle, ErrorCode::CorruptData, detail);
    }

    Result<void> Warn(AssetDiagnosticCode code, uint64 detail, StringView key) noexcept {
        ExchangeSettingWarning warning;
        warning.code = code;
        warning.detail = detail;
        warning.key = key;
        return warnings.TryPushBack(warning);
    }

    Result<Name> Intern(StringView text) noexcept {
        return names.TryIntern(text);
    }

    nodegraph::Graph& Main() noexcept {
        return document.graphs[0];
    }

    usize FindNode(StringView name) const noexcept {
        const usize* found = nodeIndex.Find(name);
        return found != nullptr ? *found : exchange_material_graph::NoIndex;
    }

    // 1. 노드를 읽고 찾는다.
    Result<void> ReadNodes(JsonValue list) noexcept {
        using namespace exchange_material_graph;
        for (usize index = 0; index < list.Size(); ++index) {
            const JsonValue json = list.At(index);
            SourceNode node;
            node.json = json;
            const JsonValue name = exchange_detail::Member(json, "name");
            const JsonValue ueClass = exchange_detail::Member(json, "class");
            node.inputs = exchange_detail::Member(json, "inputs");
            node.outputs = exchange_detail::Member(json, "outputs");
            node.properties = exchange_detail::Member(json, "properties");
            if (!json.IsObject() || !name.IsString() || !ueClass.IsString() ||
                !node.inputs.IsArray() || !node.outputs.IsArray() || !node.properties.IsObject()) {
                return Corrupt(index);
            }

            node.name = name.GetString();
            node.ueClass = ueClass.GetString();
            if (node.name.IsEmpty() || FindNode(node.name) != NoIndex) {
                return Corrupt(index);
            }

            String key(allocator);
            if (auto assigned = key.TryAssign(node.name); !assigned) {
                return assigned;
            }

            if (auto inserted = nodeIndex.Insert(Move(key), index); !inserted) {
                return Result<void>::Failure(inserted.Error());
            }

            node.comment = node.ueClass == CommentClass;
            node.id = ContentGuid(owner, node.comment ? CommentRole : NodeRole, node.name);
            if (!node.comment) {
                if (auto found = Classify(node); !found) {
                    return found;
                }
            }

            if (auto pushed = nodes.TryPushBack(node); !pushed) {
                return pushed;
            }
        }

        return Result<void>::Success();
    }

    // 번역 가능 판정(1): 테이블 상태 Implemented·Plugin(또는 공용 Reroute), 등록된 정의가
    // Implemented, 이 단계 제외 클래스가 아님.
    Result<void> Classify(exchange_material_graph::SourceNode& node) noexcept {
        using namespace exchange_material_graph;
        if (node.ueClass == CompositeClass || node.ueClass == PinBaseClass) {
            node.structural = true;
            node.translatable = true;
            return Result<void>::Success();
        }

        StringBuilder<256> key(allocator);
        if (auto built = key.TryAppendFormat("{}{}", UnrealClassPrefix, node.ueClass); !built) {
            return built;
        }

        const material::MaterialUnrealClassEntry* entry =
            material::FindMaterialNodeForUnrealClass(key.View());
        if (entry == nullptr || entry->node.IsEmpty()) {
            return Result<void>::Success();
        }

        const bool reroute = entry->status == material::MaterialUnrealClassStatus::CommonGraph &&
                             entry->node == nodegraph::RerouteNodeTypeName;
        if (!reroute && entry->status != material::MaterialUnrealClassStatus::Implemented &&
            entry->status != material::MaterialUnrealClassStatus::Plugin) {
            return Result<void>::Success();
        }

        auto type = Intern(entry->node);
        if (!type) {
            return Result<void>::Failure(type.Error());
        }

        node.type = type.Value();
        if (reroute) {
            node.translatable = true;
            return Result<void>::Success();
        }

        node.definition = input.catalog->Find(node.type);
        node.translatable = node.definition != nullptr &&
                            node.definition->status == material::MaterialNodeStatus::Implemented;
        node.parameter = FindParameterClass(node.ueClass);
        // 함수·컬렉션 참조가 없으면(null·이번 임포트에 없음) 번역 못 한 노드다(UX4b1b3a 1·2).
        for (const RequiredReference& reference : RequiredReferences) {
            if (reference.ueClass != node.ueClass) {
                continue;
            }

            const JsonValue path = exchange_detail::Member(
                exchange_detail::Member(node.properties, reference.key), ObjectPathKey);
            const bool found = path.IsString() && input.references != nullptr &&
                               input.references->Find(path.GetString()) != nullptr;
            if (!found) {
                node.translatable = false;
                node.missingReference = true;
            }
        }

        return Result<void>::Success();
    }

    // 함수 호출·컬렉션 노드의 덤프 모양 검사다(UX4b1b3a 1·2). 참조 칸은 null 또는
    // `{objectPath: 문자열}`이고, 참조가 있는 함수 호출은 입출력 수가
    // FunctionInputs·FunctionOutputs와 같고 입력 이름에 약자 괄호가 있다. 어긋나면
    // CorruptBundle이다. 참조가 없는 호출은 번역 못 한 노드라 모양을 보지 않는다(자리 노드는 덤프
    // 이름을 쓴다).
    Result<void> CheckFunctionCalls() noexcept {
        using namespace exchange_material_graph;
        for (usize index = 0; index < nodes.Size(); ++index) {
            const SourceNode& node = nodes[index];
            for (const RequiredReference& reference : RequiredReferences) {
                const JsonValue value = exchange_detail::Member(node.properties, reference.key);
                if (reference.ueClass == node.ueClass && value.IsValid() && !value.IsNull() &&
                    !exchange_detail::Member(value, ObjectPathKey).IsString()) {
                    return Corrupt(index);
                }
            }

            if (node.ueClass != FunctionCallClass || node.missingReference) {
                continue;
            }

            const JsonValue calls = exchange_detail::Member(node.properties, FunctionInputsKey);
            const JsonValue results = exchange_detail::Member(node.properties, FunctionOutputsKey);
            if (!calls.IsArray() || !results.IsArray() || calls.Size() != node.inputs.Size() ||
                results.Size() != node.outputs.Size()) {
                return Corrupt(index);
            }

            for (usize at = 0; at < calls.Size(); ++at) {
                const JsonValue name = exchange_detail::Member(node.inputs.At(at), "name");
                StringView text;
                usize type = 0;
                Guid id;
                if (!name.IsString() || !SplitFunctionInputName(name.GetString(), text, type) ||
                    !exchange_settings::ReadUnrealGuid(
                        exchange_detail::Member(calls.At(at), ExpressionInputIdKey), id)) {
                    return Corrupt(index);
                }
            }

            for (usize at = 0; at < results.Size(); ++at) {
                Guid id;
                const JsonValue name = exchange_detail::Member(
                    exchange_detail::Member(results.At(at), CallOutputKey), CallOutputNameKey);
                if (!name.IsString() ||
                    !exchange_settings::ReadUnrealGuid(
                        exchange_detail::Member(results.At(at), ExpressionOutputIdKey), id)) {
                    return Corrupt(index);
                }
            }
        }

        return Result<void>::Success();
    }

    // 닿는 컬렉션 노드의 서로 다른 컬렉션이 상한을 넘으면 실패다(UX4b1b3a 2).
    Result<void> CheckCollections() noexcept {
        using namespace exchange_material_graph;
        Array<StringView> seen(allocator);
        for (usize index = 0; index < nodes.Size(); ++index) {
            const SourceNode& node = nodes[index];
            if (!node.reached || !node.translatable ||
                (node.ueClass != CollectionParameterClass &&
                 node.ueClass != CollectionTransformClass)) {
                continue;
            }

            const StringView path =
                exchange_detail::Member(exchange_detail::Member(node.properties, CollectionKey),
                                        ObjectPathKey)
                    .GetString();
            bool known = false;
            for (const StringView& other : seen) {
                known = known || other == path;
            }

            if (known) {
                continue;
            }

            if (seen.Size() == MaxCollectionsPerGraph) {
                return Fail(AssetDiagnosticCode::UnsupportedSetting, ErrorCode::Unsupported, index);
            }

            if (auto pushed = seen.TryPushBack(path); !pushed) {
                return pushed;
            }
        }

        return Result<void>::Success();
    }

    // 연결 대상 노드 번호다(이름이 없거나 주석이면 NoIndex).
    usize LinkedNode(JsonValue from) const noexcept {
        const JsonValue name = exchange_detail::Member(from, "node");
        const usize target =
            name.IsString() ? FindNode(name.GetString()) : exchange_material_graph::NoIndex;
        return target != exchange_material_graph::NoIndex && !nodes[target].comment
                   ? target
                   : exchange_material_graph::NoIndex;
    }

    // Substrate 모드에서 domain이 읽는 칸인가다(8.8절 8번 3).
    bool SubstrateSlot(StringView slot) const noexcept {
        using namespace exchange_material_graph;
        Span<const StringView> slots;
        switch (input.traits->domain) {
        case MaterialDomain::Surface:
            slots = Span<const StringView>(SubstrateSurfaceSlots);
            break;
        case MaterialDomain::DeferredDecal:
            slots = Span<const StringView>(SubstrateDecalSlots);
            break;
        case MaterialDomain::PostProcess:
            slots = Span<const StringView>(SubstratePostProcessSlots);
            break;
        case MaterialDomain::UserInterface:
            slots = Span<const StringView>(SubstrateInterfaceSlots);
            break;
        case MaterialDomain::LightFunction:
        case MaterialDomain::Volume:
            break;
        }

        for (const StringView entry : slots) {
            if (entry == CustomizedUvPrefix
                    ? slot.StartsWith(CustomizedUvPrefix, StringComparison::CaseSensitive)
                    : entry == slot) {
                return true;
            }
        }

        return false;
    }

    // 그 모드에서 잇는 출력 칸인가다(8.8절 8번 2 — 옛 핀 모드는 FrontMaterial 밖 전부).
    bool ActiveSlot(StringView slot) const noexcept {
        using namespace exchange_material_graph;
        if (slot == FrontSlot) {
            return substrateMode;
        }

        // 속성 집합 칸은 domain과 상관없이 잇는다(8.8절 9번 1).
        if (slot == AttributesSlot) {
            return true;
        }

        return !substrateMode || SubstrateSlot(slot);
    }

    // 8.8절 8번 1: FrontMaterial 칸이 실제 출발을 가지면(빈 reroute 사슬이 아님) 이어짐이고,
    // 프로젝트 Substrate면 Substrate 모드다. 프로젝트가 꺼졌는데 이어져 있으면 InactiveMaterialPin
    // 경고다.
    Result<void> DecideMode(JsonValue outputs) noexcept {
        using namespace exchange_material_graph;
        bool linked = false;
        for (usize index = 0; index < outputs.Size(); ++index) {
            const JsonValue name = exchange_detail::Member(outputs.At(index), "name");
            const JsonValue from = exchange_detail::Member(outputs.At(index), "from");
            if (!name.IsString() || name.GetString() != FrontSlot || !from.IsValid() ||
                from.IsNull()) {
                continue;
            }

            const usize source = LinkedNode(from);
            if (source == NoIndex) {
                return Corrupt(ExchangeMaterialGraphOutputDetail);
            }

            linked = !EmptyRerouteChain(source);
        }

        substrateMode = linked && input.substrate;
        if (input.substrateMode != nullptr) {
            *input.substrateMode = substrateMode;
        }

        if (linked && !input.substrate) {
            return Warn(AssetDiagnosticCode::InactiveMaterialPin, ExchangeMaterialGraphOutputDetail,
                        FrontSlot);
        }

        return Result<void>::Success();
    }

    // Substrate 트리 셈의 한 노드 값이다(8.8절 9번 4).
    struct SubstrateTally {
        uint64 operators = 0;
        uint64 depth = 0;
    };

    static uint64 Saturated(uint64 value) noexcept {
        return value < exchange_material_graph::SubstrateTallyCap
                   ? value
                   : exchange_material_graph::SubstrateTallyCap;
    }

    // 셈에서 노드가 하는 일이다.
    enum class SubstrateRole : uint8 {
        Stop,
        Pass,
        Switch,
        Operator,
        Blended
    };

    SubstrateRole RoleOf(const exchange_material_graph::SourceNode& node) const noexcept {
        using namespace exchange_material_graph;
        if (node.ueClass == RerouteClass || node.ueClass == NamedRerouteDeclarationClass ||
            node.ueClass == NamedRerouteUsageClass) {
            return SubstrateRole::Pass;
        }

        if (Contains(SubstrateSwitchClasses, node.ueClass)) {
            return SubstrateRole::Switch;
        }

        for (const SubstrateOperatorClass& entry : SubstrateOperatorClasses) {
            if (entry.ueClass != node.ueClass) {
                continue;
            }

            const JsonValue blending =
                exchange_detail::Member(node.properties, ParameterBlendingKey);
            const bool blended =
                entry.always || (entry.blending && blending.IsBool() && blending.GetBool());
            return blended ? SubstrateRole::Blended : SubstrateRole::Operator;
        }

        return SubstrateRole::Stop;
    }

    // 셈이 따라가는 입력 쪽 노드다(이름 있는 reroute 사용은 선언, 멈추는 노드는 없음).
    Result<void> SubstrateChildren(usize index, Array<usize>& out) const noexcept {
        using namespace exchange_material_graph;
        out.Clear();
        const SourceNode& node = nodes[index];
        const SubstrateRole role = RoleOf(node);
        if (role == SubstrateRole::Stop) {
            return Result<void>::Success();
        }

        if (node.ueClass == NamedRerouteUsageClass) {
            const usize declaration = DeclarationOf(node);
            return declaration != NoIndex ? out.TryPushBack(declaration) : Result<void>::Success();
        }

        for (usize slot = 0; slot < node.inputs.Size(); ++slot) {
            const JsonValue from = exchange_detail::Member(node.inputs.At(slot), "from");
            if (!from.IsValid() || from.IsNull()) {
                continue;
            }

            const usize source = LinkedNode(from);
            if (source != NoIndex) {
                if (auto pushed = out.TryPushBack(source); !pushed) {
                    return pushed;
                }
            }
        }

        return Result<void>::Success();
    }

    // 8.8절 9번 4: Substrate 모드에서 FrontMaterial 출발의 연산 수·깊이가 UE 한도를 넘으면
    // SubstrateLimitExceeded 실패다(셈은 포화, 순환은 끊는다 — 검증이 실패시킨다).
    Result<void> CheckSubstrateLimits(JsonValue outputs) noexcept {
        using namespace exchange_material_graph;
        if (!substrateMode) {
            return Result<void>::Success();
        }

        usize root = NoIndex;
        for (usize index = 0; index < outputs.Size(); ++index) {
            const JsonValue name = exchange_detail::Member(outputs.At(index), "name");
            const JsonValue from = exchange_detail::Member(outputs.At(index), "from");
            if (name.IsString() && name.GetString() == FrontSlot && from.IsValid() &&
                !from.IsNull()) {
                root = LinkedNode(from);
            }
        }

        if (root == NoIndex) {
            return Result<void>::Success();
        }

        enum class Visit : uint8 {
            New,
            Open,
            Done
        };

        Array<Visit> visits(allocator);
        Array<SubstrateTally> tallies(allocator);
        Array<usize> stack(allocator);
        Array<usize> children(allocator);
        if (auto sized = visits.TryResize(nodes.Size()); !sized) {
            return sized;
        }

        if (auto sized = tallies.TryResize(nodes.Size()); !sized) {
            return sized;
        }

        if (auto pushed = stack.TryPushBack(root); !pushed) {
            return pushed;
        }

        while (!stack.IsEmpty()) {
            const usize index = stack[stack.Size() - 1];
            if (visits[index] == Visit::Done) {
                (void)stack.TryPopBack();
                continue;
            }

            if (auto listed = SubstrateChildren(index, children); !listed) {
                return listed;
            }

            if (visits[index] == Visit::New) {
                visits[index] = Visit::Open;
                for (const usize child : children.View()) {
                    if (visits[child] == Visit::New) {
                        if (auto pushed = stack.TryPushBack(child); !pushed) {
                            return pushed;
                        }
                    }
                }

                continue;
            }

            // 입력 쪽은 모두 끝났다(아직 열린 노드는 순환이라 0이다).
            (void)stack.TryPopBack();
            SubstrateTally sum;
            SubstrateTally most;
            for (const usize child : children.View()) {
                if (visits[child] != Visit::Done) {
                    continue;
                }

                const SubstrateTally& value = tallies[child];
                sum.operators = Saturated(sum.operators + value.operators);
                most.operators =
                    value.operators > most.operators ? value.operators : most.operators;
                most.depth = value.depth > most.depth ? value.depth : most.depth;
            }

            SubstrateTally& tally = tallies[index];
            switch (RoleOf(nodes[index])) {
            case SubstrateRole::Stop:
                break;
            case SubstrateRole::Pass:
            case SubstrateRole::Switch:
                tally = most;
                break;
            case SubstrateRole::Operator:
                tally.operators = Saturated(sum.operators + 1);
                tally.depth = Saturated(most.depth + 1);
                break;
            case SubstrateRole::Blended:
                tally.operators = 1;
                tally.depth = Saturated(most.depth + 1);
                break;
            }

            visits[index] = Visit::Done;
        }

        const SubstrateTally& total = tallies[root];
        if (total.operators <= SubstrateMaxOperatorCount && total.depth <= SubstrateTreeMaxDepth) {
            return Result<void>::Success();
        }

        // Rocks 번역도 한도를 오류(V9)로 낸다(MaterialSystem LS1a) — 쿠킹을 막지 않게 임포트가
        // 실패한다(결과 3번 대체는 UX6b — 8.8절 9번 4, 개정 53).
        return Fail(AssetDiagnosticCode::SubstrateLimitExceeded, ErrorCode::Unsupported,
                    (total.operators << SubstrateLimitDetailShift) | total.depth);
    }

    // stack에서 시작해 입력 연결과 이름 있는 reroute 사용 → 선언을 따라 닿는 노드에 flag를 켠다.
    Result<void> Mark(Array<usize>& stack,
                      bool exchange_material_graph::SourceNode::* flag) noexcept {
        using namespace exchange_material_graph;
        while (!stack.IsEmpty()) {
            auto popped = stack.TryPopBack();
            if (!popped) {
                return Result<void>::Failure(popped.Error());
            }

            const usize index = popped.Value();
            SourceNode& node = nodes[index];
            if (node.*flag) {
                continue;
            }

            node.*flag = true;
            for (usize slot = 0; slot < node.inputs.Size(); ++slot) {
                const JsonValue item = node.inputs.At(slot);
                if (!item.IsObject()) {
                    return Corrupt(index);
                }

                const JsonValue from = exchange_detail::Member(item, "from");
                if (!from.IsValid() || from.IsNull()) {
                    continue;
                }

                const usize target = LinkedNode(from);
                if (target == NoIndex) {
                    return Corrupt(index);
                }

                if (auto pushed = stack.TryPushBack(target); !pushed) {
                    return pushed;
                }
            }

            if (node.ueClass == NamedRerouteUsageClass) {
                const usize target = DeclarationOf(node);
                if (target != NoIndex) {
                    if (auto pushed = stack.TryPushBack(target); !pushed) {
                        return pushed;
                    }
                }
            }
        }

        return Result<void>::Success();
    }

    // 8. 구조 도달: 뿌리는 연결된 출력 칸과 custom output(출력 없는 노드 — 주석·Composite·PinBase
    // 제외, 하위 그래프 안도 뿌리다), 간선은 입력 연결과 이름 있는 reroute 사용 → 선언. 번역 못 한
    // 노드는 모두 경고로 남기고(key = 클래스), 닿는 수를 센다(판정은 Run — UX4b1b4b).
    Result<void> Reach(JsonValue outputs) noexcept {
        using namespace exchange_material_graph;
        Array<usize> stack(allocator);
        Array<usize> customStack(allocator);
        for (usize index = 0; outputs.IsArray() && index < outputs.Size(); ++index) {
            const JsonValue from = exchange_detail::Member(outputs.At(index), "from");
            if (!from.IsValid() || from.IsNull()) {
                continue;
            }

            const usize target = LinkedNode(from);
            if (target == NoIndex) {
                return Corrupt(ExchangeMaterialGraphOutputDetail);
            }

            // 그 모드에서 잇지 않는 칸은 뿌리가 아니다(8.8절 8번 2).
            const JsonValue name = exchange_detail::Member(outputs.At(index), "name");
            if (!name.IsString() || !ActiveSlot(name.GetString())) {
                continue;
            }

            if (auto pushed = stack.TryPushBack(target); !pushed) {
                return pushed;
            }
        }

        for (usize index = 0; index < nodes.Size(); ++index) {
            const SourceNode& node = nodes[index];
            if (input.function && node.ueClass == FunctionOutputClass) {
                // 함수 출력은 함수 그래프의 뿌리다(UE 덤프에는 출력 칸이 하나 있다 — UX4b1b3a 3).
                if (auto pushed = stack.TryPushBack(index); !pushed) {
                    return pushed;
                }

                continue;
            }

            if (!node.comment && !node.structural && node.outputs.Size() == 0) {
                if (auto pushed = stack.TryPushBack(index); !pushed) {
                    return pushed;
                }

                // 번역 못 한 custom output은 판정 번역의 뿌리가 아니다(UX4b1b4b 3).
                if (!node.translatable) {
                    if (auto pushed = customStack.TryPushBack(index); !pushed) {
                        return pushed;
                    }
                }
            }
        }

        if (auto marked = Mark(stack, &SourceNode::reached); !marked) {
            return marked;
        }

        if (auto marked = Mark(customStack, &SourceNode::customReached); !marked) {
            return marked;
        }

        Array<usize> callStack(allocator);
        for (usize index = 0; index < nodes.Size(); ++index) {
            const SourceNode& node = nodes[index];
            if (node.reached && node.translatable && node.ueClass == FunctionCallClass) {
                if (auto pushed = callStack.TryPushBack(index); !pushed) {
                    return pushed;
                }
            }
        }

        if (auto marked = Mark(callStack, &SourceNode::callReached); !marked) {
            return marked;
        }

        for (usize index = 0; index < nodes.Size(); ++index) {
            const SourceNode& node = nodes[index];
            if (node.comment || node.translatable) {
                continue;
            }

            structuralUntranslated += node.reached ? 1 : 0;
            customUntranslated += node.customReached || node.callReached ? 1 : 0;
            if (auto warned =
                    Warn(AssetDiagnosticCode::UntranslatedMaterialNode, index, node.ueClass);
                !warned) {
                return warned;
            }

            if (node.missingReference) {
                if (auto warned =
                        Warn(AssetDiagnosticCode::MissingUnrealDependency, index, node.ueClass);
                    !warned) {
                    return warned;
                }
            }
        }

        return Result<void>::Success();
    }

    // 자리 노드(판정 문서)인가다 — 구조로 닿는 번역 못 한 노드(UX4b1b4b 1).
    bool IsPlaceholder(const exchange_material_graph::SourceNode& node) const noexcept {
        return placeholders && node.reached && !node.translatable && !node.comment &&
               !node.structural;
    }

    // 자리 노드의 핀이다: 내보낸 입력·출력 이름(None·빈 이름은 Input<n>·Output<n>, UX4b1b4b 1).
    Result<void> PlaceholderPins(usize index, exchange_material_graph::NodePins& out) noexcept {
        using namespace exchange_material_graph;
        const SourceNode& node = nodes[index];
        for (int side = 0; side < 2; ++side) {
            const bool inputSide = side == 0;
            const JsonValue list = inputSide ? node.inputs : node.outputs;
            for (usize at = 0; at < list.Size(); ++at) {
                const JsonValue name = exchange_detail::Member(list.At(at), "name");
                if (!name.IsString()) {
                    return Corrupt(index);
                }

                const StringView text = name.GetString();
                StringBuilder<64> key(allocator);
                const bool unnamed = text.IsEmpty() || text == NoneName;
                if (auto built =
                        unnamed ? key.TryAppendFormat(
                                      "{}{}", inputSide ? PlaceholderInput : PlaceholderOutput, at)
                                : key.TryAppend(text);
                    !built) {
                    return built;
                }

                auto interned = Intern(key.View());
                if (!interned) {
                    return Result<void>::Failure(interned.Error());
                }

                nodegraph::PinDescriptor pin;
                pin.key = interned.Value();
                pin.displayName = text;
                pin.direction =
                    inputSide ? nodegraph::PinDirection::Input : nodegraph::PinDirection::Output;
                if (auto pushed = (inputSide ? out.inputs : out.outputs).TryPushBack(pin);
                    !pushed) {
                    return pushed;
                }
            }
        }

        return Result<void>::Success();
    }

    // 객체 참조(`{subobject}`·`{objectPath}`)가 가리키는 노드 번호다(없으면 NoIndex).
    usize ReferencedNode(JsonValue reference) const noexcept {
        using namespace exchange_material_graph;
        JsonValue path = exchange_detail::Member(reference, SubobjectKey);
        if (!path.IsValid()) {
            path = exchange_detail::Member(reference, ObjectPathKey);
        }

        return path.IsString() ? FindNode(LastPathName(path.GetString())) : NoIndex;
    }

    // 이름 있는 reroute 사용 노드가 가리키는 선언 노드 번호다(없으면 NoIndex).
    usize DeclarationOf(const exchange_material_graph::SourceNode& node) const noexcept {
        return ReferencedNode(
            exchange_detail::Member(node.properties, exchange_material_graph::DeclarationKey));
    }

    // 7. 같은 이름(대소문자 무시)·같은 파라미터 종류를 맞춘다: 첫 노드의 parameterId·기본값, 첫
    // 노드의 그룹이 비었으면 그룹·정렬을 처음으로 채운 노드에서. id가 0이거나 앞 그룹과 같으면
    // 고정 유도로 바꾼다. 파라미터 테이블에 없는 노드도 ExpressionGUID가 있으면 그 값을 쓴다.
    Result<void> AlignParameters() noexcept {
        using namespace exchange_material_graph;
        OrderedMap<String, usize> leaders(allocator);
        Array<Guid> leaderIds(allocator);
        for (usize index = 0; index < nodes.Size(); ++index) {
            SourceNode& node = nodes[index];
            if (!node.translatable) {
                continue;
            }

            const JsonValue guid = exchange_detail::Member(node.properties, ExpressionGuidKey);
            if (guid.IsValid() && !exchange_settings::ReadUnrealGuid(guid, node.parameterId)) {
                return Corrupt(index);
            }

            if (node.parameter == nullptr) {
                continue;
            }

            const JsonValue name = exchange_detail::Member(node.properties, ParameterNameKey);
            if (!name.IsString()) {
                return Corrupt(index);
            }

            // UTF-8 글자를 byte로 자르지 않도록 대문자 사이를 통째로 붙인다.
            StringBuilder<256> lowered(allocator);
            const StringView spelled = name.GetString();
            usize kept = 0;
            for (usize at = 0; at < spelled.ByteCount(); ++at) {
                const char letter = spelled.Data()[at];
                if (letter < 'A' || letter > 'Z') {
                    continue;
                }

                lowered << spelled.SliceBytes(kept, at - kept);
                if (auto appended = lowered.TryAppendAscii(static_cast<char>(letter - 'A' + 'a'));
                    !appended) {
                    return appended;
                }

                kept = at + 1;
            }

            lowered << spelled.SliceBytes(kept, spelled.ByteCount() - kept);
            if (auto status = lowered.Status(); !status) {
                return status;
            }

            const usize* existing = leaders.Find(lowered.View());
            if (existing == nullptr) {
                String key(allocator);
                if (auto assigned = key.TryAssign(lowered.View()); !assigned) {
                    return assigned;
                }

                if (auto inserted = leaders.Insert(Move(key), index); !inserted) {
                    return Result<void>::Failure(inserted.Error());
                }

                node.groupSource =
                    IsEmptyName(exchange_detail::Member(node.properties, ParameterGroupKey))
                        ? NoIndex
                        : index;
                continue;
            }

            SourceNode& leader = nodes[*existing];
            if (leader.parameter->kind != node.parameter->kind) {
                return Fail(AssetDiagnosticCode::ParameterKindConflict, ErrorCode::Unsupported,
                            index);
            }

            node.parameterLeader = *existing;
            bool differs = false;
            for (const StringView& key : node.parameter->defaultKeys) {
                if (!key.IsEmpty() && !SameJson(exchange_detail::Member(node.properties, key),
                                                exchange_detail::Member(leader.properties, key))) {
                    differs = true;
                }
            }

            node.defaultDiffers = differs;
            if (leader.groupSource == NoIndex &&
                !IsEmptyName(exchange_detail::Member(node.properties, ParameterGroupKey))) {
                leader.groupSource = index;
            }
        }

        if (auto matched = MatchFunctionValues(); !matched) {
            return matched;
        }

        if (auto warned = WarnGroupConflicts(); !warned) {
            return warned;
        }

        // 그룹 첫 노드마다 parameterId를 정한다(0이거나 앞 그룹과 같으면 고정 유도).
        for (usize index = 0; index < nodes.Size(); ++index) {
            SourceNode& node = nodes[index];
            if (node.parameter == nullptr || !node.translatable ||
                node.parameterLeader != NoIndex) {
                continue;
            }

            bool collides = node.parameterId == Guid{};
            for (const Guid& other : leaderIds) {
                collides = collides || other == node.parameterId;
            }

            if (collides) {
                const StringView name =
                    exchange_detail::Member(node.properties, ParameterNameKey).GetString();
                node.parameterId = FixedParameterId(owner, node.parameter->kind, name);
                if (auto warned = Warn(AssetDiagnosticCode::ParameterIdCollision, index, name);
                    !warned) {
                    return warned;
                }
            }

            if (auto pushed = leaderIds.TryPushBack(node.parameterId); !pushed) {
                return pushed;
            }
        }

        for (SourceNode& node : nodes) {
            if (node.parameterLeader != NoIndex) {
                const SourceNode& leader = nodes[node.parameterLeader];
                node.parameterId = leader.parameterId;
                node.groupSource = leader.groupSource;
            }
        }

        return Result<void>::Success();
    }

    // 파라미터 종류의 MaterialParameterType이다(값 맞춤을 하지 않는 종류면 거짓).
    static bool FunctionType(exchange_material_graph::ParameterKind kind,
                             material::MaterialParameterType& out) noexcept {
        using exchange_material_graph::ParameterKind;
        switch (kind) {
        case ParameterKind::Scalar:
            out = material::MaterialParameterType::Scalar;
            return true;
        case ParameterKind::Vector:
            out = material::MaterialParameterType::Vector;
            return true;
        case ParameterKind::DoubleVector:
            out = material::MaterialParameterType::DoubleVector;
            return true;
        case ParameterKind::Texture:
            out = material::MaterialParameterType::Texture;
            return true;
        case ParameterKind::StaticSwitch:
            out = material::MaterialParameterType::StaticSwitch;
            return true;
        case ParameterKind::StaticComponentMask:
            out = material::MaterialParameterType::StaticComponentMask;
            return true;
        default:
            return false;
        }
    }

    // 비트가 같은가(NaN도 같은 비트면 같다 — MaterialCompiler SameDefault와 같다).
    template <typename Value>
    static bool SameBits(Value left, Value right) noexcept {
        uint8 leftBits[sizeof(Value)] = {};
        uint8 rightBits[sizeof(Value)] = {};
        platform::MemoryCopy(leftBits, &left, sizeof(Value));
        platform::MemoryCopy(rightBits, &right, sizeof(Value));
        for (usize at = 0; at < sizeof(Value); ++at) {
            if (leftBits[at] != rightBits[at]) {
                return false;
            }
        }

        return true;
    }

    // 이번 임포트 references에 있는 에셋인가(텍스처 값을 objectPath로 되돌릴 수 있는가).
    bool KnownAsset(AssetId asset) const noexcept {
        if (input.references == nullptr) {
            return false;
        }

        for (const auto item : *input.references) {
            if (item.value == asset) {
                return true;
            }
        }

        return false;
    }

    // 함수 쪽 값 두 개가 같은가(수 칸은 float로 — UE·Rocks 기본값은 float다, DoubleVector만
    // double).
    static bool SameFunctionValue(const ExchangeFunctionParameter& left,
                                  const ExchangeFunctionParameter& right) noexcept {
        if (left.type == material::MaterialParameterType::Texture) {
            return left.asset == right.asset;
        }

        for (usize at = 0; at < exchange_material_graph::FunctionValueComponents; ++at) {
            const bool same = left.type == material::MaterialParameterType::DoubleVector
                                  ? SameBits(left.defaults[at], right.defaults[at])
                                  : SameBits(static_cast<float>(left.defaults[at]),
                                             static_cast<float>(right.defaults[at]));
            if (!same) {
                return false;
            }
        }

        return true;
    }

    // 머티리얼 노드(UE 덤프)의 기본값을 함수 쪽 값 모양으로 읽는다. 읽지 못하면 거짓이다.
    bool ReadNodeValue(const exchange_material_graph::SourceNode& node,
                       material::MaterialParameterType type,
                       ExchangeFunctionParameter& out) const noexcept {
        using namespace exchange_material_graph;
        out.type = type;
        const JsonValue value =
            exchange_detail::Member(node.properties, node.parameter->defaultKeys[0]);
        const auto component = [&](JsonValue object, StringView key, usize at) noexcept {
            const JsonValue item = exchange_detail::Member(object, key);
            auto number = item.TryGetDouble();
            out.defaults[at] = number ? number.Value() : 0.0;
            return static_cast<bool>(number);
        };

        switch (type) {
        case material::MaterialParameterType::Scalar:
            return value.IsNumber() &&
                   component(node.properties, node.parameter->defaultKeys[0], 0);
        case material::MaterialParameterType::Vector:
        case material::MaterialParameterType::DoubleVector: {
            const bool color = type == material::MaterialParameterType::Vector;
            for (usize at = 0; at < FunctionValueComponents; ++at) {
                if (!component(value, color ? ColorComponentKeys[at] : VectorComponentKeys[at],
                               at)) {
                    return false;
                }
            }

            return true;
        }

        case material::MaterialParameterType::StaticSwitch:
            out.defaults[0] = value.IsBool() && value.GetBool() ? 1.0 : 0.0;
            return value.IsBool();
        case material::MaterialParameterType::StaticComponentMask:
            for (usize at = 0; at < FunctionValueComponents; ++at) {
                const JsonValue bit =
                    exchange_detail::Member(node.properties, node.parameter->defaultKeys[at]);
                if (!bit.IsBool()) {
                    return false;
                }

                out.defaults[at] = bit.GetBool() ? 1.0 : 0.0;
            }

            return true;
        case material::MaterialParameterType::Texture: {
            const JsonValue path = exchange_detail::Member(value, ObjectPathKey);
            const AssetId* id = path.IsString() && input.references != nullptr
                                    ? input.references->Find(path.GetString())
                                    : nullptr;
            out.asset = id != nullptr ? *id : AssetId{};
            return true;
        }

        default:
            return false;
        }
    }

    // 함수 쪽 값 맞춤(UX4b1b3b2 2): 그룹 첫 노드보다 앞선 호출의 함수 공유 파라미터가 있으면 그
    // 값이 UE 첫 값이다. 첫 값과 다른 함수 쪽 기본값은 ParameterDefaultConflict(detail = 호출 노드
    // 번호)다.
    Result<void> MatchFunctionValues() noexcept {
        using namespace exchange_material_graph;
        const Span<const ExchangeFunctionParameter> functions = input.functionParameters;
        // 머티리얼 그룹에 걸린 함수 값이다(나머지는 함수끼리 비교한다).
        Array<bool> covered(allocator);
        if (auto sized = covered.TryResize(functions.Size()); !sized) {
            return sized;
        }

        for (usize index = 0; index < nodes.Size() && !functions.IsEmpty(); ++index) {
            SourceNode& node = nodes[index];
            material::MaterialParameterType type = material::MaterialParameterType::Scalar;
            if (node.parameter == nullptr || !node.translatable ||
                node.parameterLeader != NoIndex || !FunctionType(node.parameter->kind, type)) {
                continue;
            }

            const StringView name =
                exchange_detail::Member(node.properties, ParameterNameKey).GetString();
            for (usize at = 0; at < functions.Size(); ++at) {
                const ExchangeFunctionParameter& candidate = functions[at];
                if (candidate.type != type || !SameIgnoreCase(candidate.name.View(), name)) {
                    continue;
                }

                covered[at] = true;
                if (node.functionValue == NoIndex && candidate.callNode < index) {
                    node.functionValue = at;
                }
            }

            // 함수 기본 텍스처를 objectPath로 되돌릴 수 없으면 머티리얼 값을 두고 경고한다(조용히
            // 비우지 않는다).
            if (node.functionValue != NoIndex && type == material::MaterialParameterType::Texture &&
                !functions[node.functionValue].asset.IsNull() &&
                !KnownAsset(functions[node.functionValue].asset)) {
                if (auto warned = Warn(AssetDiagnosticCode::MissingUnrealDependency,
                                       functions[node.functionValue].callNode, name);
                    !warned) {
                    return warned;
                }

                node.functionValue = NoIndex;
            }

            ExchangeFunctionParameter first(allocator);
            if (node.functionValue != NoIndex) {
                first.type = type;
                first.asset = functions[node.functionValue].asset;
                for (usize at = 0; at < FunctionValueComponents; ++at) {
                    first.defaults[at] = functions[node.functionValue].defaults[at];
                }
            } else if (!ReadNodeValue(node, type, first)) {
                continue;
            }

            for (const ExchangeFunctionParameter& candidate : functions) {
                if (candidate.type != type || !SameIgnoreCase(candidate.name.View(), name) ||
                    SameFunctionValue(candidate, first)) {
                    continue;
                }

                if (auto warned = Warn(AssetDiagnosticCode::ParameterDefaultConflict,
                                       candidate.callNode, name);
                    !warned) {
                    return warned;
                }
            }
        }

        // 머티리얼 그룹이 없는 함수 값끼리는 처음 값과 비교한다(UE는 한 값, Rocks는 키마다 —
        // 리뷰 반영).
        for (usize at = 0; at < functions.Size(); ++at) {
            if (covered[at]) {
                continue;
            }

            for (usize later = at + 1; later < functions.Size(); ++later) {
                const ExchangeFunctionParameter& candidate = functions[later];
                if (covered[later] || candidate.type != functions[at].type ||
                    !SameIgnoreCase(candidate.name.View(), functions[at].name.View())) {
                    continue;
                }

                covered[later] = true;
                if (SameFunctionValue(candidate, functions[at])) {
                    continue;
                }

                if (auto warned = Warn(AssetDiagnosticCode::ParameterDefaultConflict,
                                       candidate.callNode, candidate.name.View());
                    !warned) {
                    return warned;
                }
            }
        }

        return Result<void>::Success();
    }

    // 그룹 안 머티리얼 노드의 기본값 충돌 경고다(UX4b1b1 7 — 첫 값이 함수 쪽이면 그 값과
    // 비교하고, 첫 노드 자기 값이 바뀌었으면 첫 노드도 경고다, UX4b1b3b2 2).
    Result<void> WarnGroupConflicts() noexcept {
        using namespace exchange_material_graph;
        for (usize index = 0; index < nodes.Size(); ++index) {
            const SourceNode& node = nodes[index];
            if (node.parameter == nullptr || !node.translatable) {
                continue;
            }

            const SourceNode& head =
                node.parameterLeader != NoIndex ? nodes[node.parameterLeader] : node;
            bool differs = node.defaultDiffers;
            material::MaterialParameterType type = material::MaterialParameterType::Scalar;
            if (head.functionValue != NoIndex && FunctionType(node.parameter->kind, type)) {
                ExchangeFunctionParameter value(allocator);
                differs = !ReadNodeValue(node, type, value) ||
                          !SameFunctionValue(value, input.functionParameters[head.functionValue]);
            }

            if (!differs) {
                continue;
            }

            const StringView name =
                exchange_detail::Member(node.properties, ParameterNameKey).GetString();
            if (auto warned = Warn(AssetDiagnosticCode::ParameterDefaultConflict, index, name);
                !warned) {
                return warned;
            }
        }

        return Result<void>::Success();
    }

    // 그룹 첫 값이 함수 쪽이면 기본값 칸 key의 UE 덤프 모양 JSON을 text에 쓴다(UX4b1b3b2 2).
    Result<bool> FunctionValueJson(const exchange_material_graph::SourceNode& head, StringView key,
                                   StringBuilderBase& text) const noexcept {
        using namespace exchange_material_graph;
        if (head.functionValue == NoIndex) {
            return Result<bool>::Success(false);
        }

        const ExchangeFunctionParameter& value = input.functionParameters[head.functionValue];
        JsonWriter writer(text);
        bool written = true;
        switch (value.type) {
        case material::MaterialParameterType::Scalar:
            written = static_cast<bool>(writer.Double(value.defaults[0]));
            break;
        case material::MaterialParameterType::Vector:
        case material::MaterialParameterType::DoubleVector: {
            const bool color = value.type == material::MaterialParameterType::Vector;
            written = static_cast<bool>(writer.BeginObject());
            for (usize at = 0; written && at < FunctionValueComponents; ++at) {
                written = writer.Key(color ? ColorComponentKeys[at] : VectorComponentKeys[at]) &&
                          writer.Double(value.defaults[at]);
            }

            written = written && writer.EndObject();
            break;
        }

        case material::MaterialParameterType::StaticSwitch:
            written = static_cast<bool>(writer.Bool(value.defaults[0] != 0.0));
            break;
        case material::MaterialParameterType::StaticComponentMask: {
            usize at = 0;
            while (at < MaxDefaultKeys && head.parameter->defaultKeys[at] != key) {
                ++at;
            }

            written =
                static_cast<bool>(writer.Bool(at < MaxDefaultKeys && value.defaults[at] != 0.0));
            break;
        }

        case material::MaterialParameterType::Texture: {
            StringView path;
            if (input.references != nullptr) {
                for (const auto item : *input.references) {
                    if (item.value == value.asset) {
                        path = item.key.View();
                    }
                }
            }

            if (path.IsEmpty()) {
                written = static_cast<bool>(writer.Null());
            } else {
                written = writer.BeginObject() && writer.Key(ObjectPathKey) &&
                          writer.String(path) && writer.EndObject();
            }

            break;
        }

        default:
            return Result<bool>::Success(false);
        }

        if (!written) {
            return Result<bool>::Failure(ErrorCode::OutOfMemory);
        }

        if (auto finished = writer.Finish(); !finished) {
            return Result<bool>::Failure(finished.Error());
        }

        return Result<bool>::Success(true);
    }

    static bool SameJson(JsonValue left, JsonValue right) noexcept {
        if (left.IsValid() != right.IsValid()) {
            return false;
        }

        if (!left.IsValid() || (left.IsNull() && right.IsNull())) {
            return true;
        }

        if (left.IsObject() && right.IsObject()) {
            if (left.Size() != right.Size()) {
                return false;
            }

            for (usize index = 0; index < left.Size(); ++index) {
                if (!SameJson(left.ValueAt(index), right.Find(left.KeyAt(index)))) {
                    return false;
                }
            }

            return true;
        }

        if (left.IsArray() && right.IsArray()) {
            if (left.Size() != right.Size()) {
                return false;
            }

            for (usize index = 0; index < left.Size(); ++index) {
                if (!SameJson(left.At(index), right.At(index))) {
                    return false;
                }
            }

            return true;
        }

        if (left.IsNumber() && right.IsNumber()) {
            auto a = left.TryGetDouble();
            auto b = right.TryGetDouble();
            return a && b && a.Value() == b.Value();
        }

        if (left.IsString() && right.IsString()) {
            return left.GetString() == right.GetString();
        }

        if (left.IsBool() && right.IsBool()) {
            return left.GetBool() == right.GetBool();
        }

        return false;
    }

    // 정의 속성 struct 하나를 만들고 fill로 채운 뒤 Record를 out에 붙인다.
    template <class Fill>
    Result<void> WithProperties(const material::MaterialNodeDefinition& definition,
                                Array<uint8>& out, Fill&& fill) noexcept {
        auto lease = input.registry->Types().AcquireValueType(definition.propertiesSchema().id,
                                                              TypeKind::Struct);
        if (!lease) {
            return Result<void>::Failure(lease.Error());
        }

        const RuntimeStructOps& ops = lease.Value().StructOps();
        auto memory = allocator.Allocate(ops.size, ops.alignment);
        if (!memory) {
            return Result<void>::Failure(memory.Error());
        }

        void* value = memory.Value();
        if (auto made = ::rocks::detail::ConstructValue(ops, value, allocator); !made) {
            static_cast<void>(allocator.Deallocate(value));
            return made;
        }

        Result<void> result = fill(lease.Value(), value);
        if (result) {
            auto saved =
                SaveStructRecord(allocator, *input.registry, input.access, lease.Value(), value);
            result =
                saved ? out.TryAppend(saved.Value().View()) : Result<void>::Failure(saved.Error());
        }

        ops.destroy(value);
        (void)allocator.Deallocate(value);
        return result;
    }

    // 3. 노드 하나의 속성 Record다(키마다 ImportJson — Rocks에 없는 키·받지 못한 값은 경고).
    Result<void> BuildProperties(usize index, nodegraph::GraphNode& out) noexcept {
        const exchange_material_graph::SourceNode& node = nodes[index];
        if (node.definition == nullptr || node.definition->propertiesSchema == nullptr) {
            return Result<void>::Success();
        }

        return WithProperties(*node.definition, out.properties.bytes,
                              [&](const TypeLease& lease, void* value) noexcept -> Result<void> {
                                  if (auto filled = FillProperties(index, lease, value); !filled) {
                                      return filled;
                                  }

                                  // 일반 용도 함수의 파라미터는 공유다(UX4b1b3a 3 — UE
                                  // GlobalParameter association).
                                  if (!input.sharedParameters || node.parameter == nullptr ||
                                      FindField(lease.Struct().Schema(),
                                                exchange_material_graph::SharedKey) == nullptr) {
                                      return Result<void>::Success();
                                  }

                                  return ImportText(exchange_material_graph::SharedTrueJson, lease,
                                                    value);
                              });
    }

    Result<void> FillProperties(usize index, const TypeLease& lease, void* value) noexcept {
        using namespace exchange_material_graph;
        const SourceNode& node = nodes[index];
        const TypeSchema& schema = lease.Struct().Schema();
        const SourceNode* leader =
            node.parameterLeader != NoIndex ? &nodes[node.parameterLeader] : nullptr;
        const SourceNode* group = node.groupSource != NoIndex ? &nodes[node.groupSource] : nullptr;
        for (usize at = 0; at < node.properties.Size(); ++at) {
            const StringView key = node.properties.KeyAt(at);
            JsonValue source = node.properties.ValueAt(at);
            if (Contains(IgnoredKeys, key) || FindConstInput(node.ueClass, key) != nullptr) {
                continue;
            }

            const KeyRule* rule = FindKeyRule(node.ueClass, key);
            if (rule != nullptr && rule->kind == KeyRuleKind::Ignore) {
                continue;
            }

            if (rule != nullptr && rule->kind == KeyRuleKind::SubstrateConverted) {
                if (!input.substrate && source.IsBool() && source.GetBool()) {
                    if (auto warned = Warn(AssetDiagnosticCode::UnsupportedSetting, index, key);
                        !warned) {
                        return warned;
                    }
                }

                continue;
            }

            // 파라미터 맞춤(7): 기본값은 그룹 첫 노드, 그룹·정렬은 그룹을 채운 노드에서.
            if (leader != nullptr && node.parameter != nullptr &&
                IsDefaultKey(*node.parameter, key)) {
                source = exchange_detail::Member(leader->properties, key);
            }

            // 그룹 첫 값이 함수 쪽이면 그 값이다(UX4b1b3b2 2).
            JsonDocument functionDocument(allocator);
            StringBuilder<> functionText(allocator);
            if (node.parameter != nullptr && IsDefaultKey(*node.parameter, key)) {
                const SourceNode& head = leader != nullptr ? *leader : node;
                auto wrote = FunctionValueJson(head, key, functionText);
                if (!wrote) {
                    return Result<void>::Failure(wrote.Error());
                }

                if (wrote.Value()) {
                    const JsonError parsed = functionDocument.Parse(functionText.View());
                    if (!parsed.Succeeded()) {
                        return Result<void>::Failure(parsed.code == JsonErrorCode::OutOfMemory
                                                         ? ErrorCode::OutOfMemory
                                                         : ErrorCode::InvalidArgument);
                    }

                    source = functionDocument.Root();
                }
            }

            if (group != nullptr && node.parameter != nullptr &&
                (key == ParameterGroupKey || key == SortPriorityKey)) {
                source = exchange_detail::Member(group->properties, key);
            }

            const StringView rocksKey = rule != nullptr && !rule->rocksKey.IsEmpty()
                                            ? rule->rocksKey
                                            : exchange_settings::RocksKey(key);
            const FieldSchema* field = FindField(schema, rocksKey);
            // UE null(참조 없음 등)은 Rocks 기본값과 같다 — 쓰지 않는다.
            if (field != nullptr && source.IsNull()) {
                continue;
            }

            if (field == nullptr) {
                if (auto warned = Warn(AssetDiagnosticCode::UnsupportedSetting, index, key);
                    !warned) {
                    return warned;
                }

                continue;
            }

            StringBuilder<> text(allocator);
            JsonWriter writer(text);
            bool skip = false;
            auto written =
                WriteProperty(index, rule, lease, *field, key, rocksKey, source, writer, skip);
            if (!written && written.Error() != ErrorCode::CorruptData) {
                return written;
            }

            if (!written || skip) {
                if (auto warned = Warn(AssetDiagnosticCode::UnsupportedSetting, index, key);
                    !warned) {
                    return warned;
                }

                continue;
            }

            if (auto finished = writer.Finish(); !finished) {
                return finished;
            }

            if (auto imported = ImportText(text.View(), lease, value); !imported) {
                if (imported.Error() != ErrorCode::CorruptData) {
                    return imported;
                }

                if (auto warned = Warn(AssetDiagnosticCode::UnsupportedSetting, index, key);
                    !warned) {
                    return warned;
                }
            }
        }

        return Result<void>::Success();
    }

    static const FieldSchema* FindField(const TypeSchema& schema, StringView key) noexcept {
        for (const FieldSchema& field : schema.fields) {
            if (exchange_material_graph::SameIgnoreCase(
                    StringView(field.name.Data(), field.name.Size()), key)) {
                return &field;
            }
        }

        return nullptr;
    }

    // `{rocksKey: 값}` 하나를 쓴다. 받지 못하는 값은 CorruptData 또는 skip(둘 다 경고로
    // 바뀐다)이다.
    Result<void> WriteProperty(usize index, const exchange_material_graph::KeyRule* rule,
                               const TypeLease& lease, const FieldSchema& field, StringView key,
                               StringView rocksKey, JsonValue source, JsonWriter& writer,
                               bool& skip) noexcept {
        using namespace exchange_material_graph;
        const SourceNode& node = nodes[index];
        if (auto begun = writer.BeginObject(); !begun) {
            return begun;
        }

        if (auto keyed = writer.Key(rocksKey); !keyed) {
            return keyed;
        }

        Result<void> written = Result<void>::Success();
        StringBuilder<64> text(allocator);
        if (rule != nullptr && rule->kind == KeyRuleKind::Guid) {
            if (auto formatted = text.TryAppendFormat("{}", node.parameterId); !formatted) {
                return formatted;
            }

            written = writer.String(text.View());
        } else if (rule != nullptr && rule->kind == KeyRuleKind::Declaration) {
            const usize target = DeclarationOf(node);
            if (target == NoIndex) {
                skip = true;
                return Result<void>::Success();
            }

            if (auto formatted = text.TryAppendFormat("{}", nodes[target].id); !formatted) {
                return formatted;
            }

            written = writer.String(text.View());
        } else if (rule != nullptr && rule->kind == KeyRuleKind::UnrealGuid) {
            Guid value;
            if (!exchange_settings::ReadUnrealGuid(source, value)) {
                return Result<void>::Failure(ErrorCode::CorruptData);
            }

            if (auto formatted = text.TryAppendFormat("{}", value); !formatted) {
                return formatted;
            }

            written = writer.String(text.View());
        } else if (rule != nullptr && (rule->kind == KeyRuleKind::FunctionInputs ||
                                       rule->kind == KeyRuleKind::FunctionOutputs)) {
            written =
                WriteCallPins(node, rule->kind == KeyRuleKind::FunctionInputs, source, writer);
        } else if (rule != nullptr && rule->kind == KeyRuleKind::PinElements) {
            const usize at = static_cast<usize>(&field - lease.Struct().Schema().fields.Data());
            written = WritePinElements(index, lease.FieldStruct(at).Schema(), source, writer);
        } else if (MissingReference(source)) {
            skip = true;
            return Result<void>::Success();
        } else {
            written = WriteFieldValue(node.ueClass, field, key, source, writer);
        }

        if (!written) {
            return written;
        }

        return writer.EndObject();
    }

    // `{objectPath}` 참조인데 대상이 이번 임포트에 없는가.
    bool MissingReference(JsonValue source) const noexcept {
        const JsonValue path =
            exchange_detail::Member(source, exchange_material_graph::ObjectPathKey);
        return source.IsObject() && path.IsString() &&
               (input.references == nullptr || input.references->Find(path.GetString()) == nullptr);
    }

    // 공통 규칙으로 값 하나를 쓴다(enum 접두, 구멍 layer 이름, None, 참조, 그 밖은 그대로). 대상이
    // 없는 참조는 부르는 쪽이 MissingReference로 먼저 거른다.
    Result<void> WriteFieldValue(StringView ueClass, const FieldSchema& field, StringView key,
                                 JsonValue source, JsonWriter& writer) noexcept {
        using namespace exchange_material_graph;
        if (source.IsString() && field.value.kind == ValueKind::Enum) {
            const StringView alias = FindEnumValueAlias(ueClass, key, source.GetString());
            return writer.String(
                !alias.IsEmpty() ? alias : exchange_settings::EnumName(source.GetString()));
        }

        if (source.IsString() && IsHoleLayerName(ueClass, key, source.GetString())) {
            return writer.String(RocksHoleLayerName);
        }

        if (source.IsString() && source.GetString() == NoneName) {
            return writer.String(StringView());
        }

        const JsonValue path = exchange_detail::Member(source, ObjectPathKey);
        if (!source.IsObject() || !path.IsString()) {
            return exchange_settings::CopyValue(writer, source);
        }

        const AssetId* id =
            input.references != nullptr ? input.references->Find(path.GetString()) : nullptr;
        if (id == nullptr) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        StringBuilder<64> text(allocator);
        if (auto formatted = text.TryAppendFormat("{}", *id); !formatted) {
            return formatted;
        }

        if (auto begun = writer.BeginObject(); !begun) {
            return begun;
        }

        if (auto keyed = writer.Key(AssetIdKey); !keyed) {
            return keyed;
        }

        if (auto value = writer.String(text.View()); !value) {
            return value;
        }

        return writer.EndObject();
    }

    // 원소마다 입력 핀을 만드는 struct 배열이다(8.7절 15번). 원소에 결정적 id를 넣는다. Rocks
    // 원소에 없는 칸과 대상이 없는 참조는 그 칸만 버리고 경고한다.
    Result<void> WritePinElements(usize index, const TypeSchema& element, JsonValue source,
                                  JsonWriter& writer) noexcept {
        using namespace exchange_material_graph;
        const SourceNode& node = nodes[index];
        if (!source.IsArray()) {
            return Result<void>::Failure(ErrorCode::CorruptData);
        }

        if (auto begun = writer.BeginArray(); !begun) {
            return begun;
        }

        for (usize at = 0; at < source.Size(); ++at) {
            if (auto written = WritePinElement(index, node, element, at, source.At(at), writer);
                !written) {
                return written;
            }
        }

        return writer.EndArray();
    }

    Result<void> WritePinElement(usize index, const exchange_material_graph::SourceNode& node,
                                 const TypeSchema& element, usize at, JsonValue item,
                                 JsonWriter& writer) noexcept {
        using namespace exchange_material_graph;
        if (!item.IsObject()) {
            return Result<void>::Failure(ErrorCode::CorruptData);
        }

        StringBuilder<256> name(allocator);
        if (auto built = name.TryAppendFormat("{}:{}", node.name, at); !built) {
            return built;
        }

        StringBuilder<64> id(allocator);
        if (auto built = id.TryAppendFormat("{}", ContentGuid(owner, ElementRole, name.View()));
            !built) {
            return built;
        }

        if (auto begun = writer.BeginObject(); !begun) {
            return begun;
        }

        if (auto keyed = writer.Key(ElementIdKey); !keyed) {
            return keyed;
        }

        if (auto written = writer.String(id.View()); !written) {
            return written;
        }

        for (usize slot = 0; slot < item.Size(); ++slot) {
            const StringView key = item.KeyAt(slot);
            const JsonValue value = item.ValueAt(slot);
            // UE null(참조 없음 등)은 Rocks 기본값과 같다.
            if (value.IsNull()) {
                continue;
            }

            const StringView rocksKey = exchange_settings::RocksKey(key);
            const FieldSchema* field = FindField(element, rocksKey);
            if (field == nullptr || MissingReference(value)) {
                if (auto warned = Warn(AssetDiagnosticCode::UnsupportedSetting, index, key);
                    !warned) {
                    return warned;
                }

                continue;
            }

            if (auto keyed = writer.Key(rocksKey); !keyed) {
                return keyed;
            }

            if (auto written = WriteFieldValue(node.ueClass, *field, key, value, writer);
                !written) {
                return written;
            }
        }

        return writer.EndObject();
    }

    // 함수 호출 inputs·outputs 배열이다(UX4b1b3a 1 — 모양은 CheckFunctionCalls가 검사했다).
    Result<void> WriteCallPins(const exchange_material_graph::SourceNode& node, bool inputs,
                               JsonValue source, JsonWriter& writer) noexcept {
        using namespace exchange_material_graph;
        if (auto begun = writer.BeginArray(); !begun) {
            return begun;
        }

        for (usize at = 0; at < source.Size(); ++at) {
            const JsonValue item = source.At(at);
            Guid id;
            StringView name;
            usize type = 0;
            const bool read =
                inputs ? exchange_settings::ReadUnrealGuid(
                             exchange_detail::Member(item, ExpressionInputIdKey), id) &&
                             SplitFunctionInputName(
                                 exchange_detail::Member(node.inputs.At(at), "name").GetString(),
                                 name, type)
                       : exchange_settings::ReadUnrealGuid(
                             exchange_detail::Member(item, ExpressionOutputIdKey), id);
            if (!read) {
                return Result<void>::Failure(ErrorCode::CorruptData);
            }

            if (!inputs) {
                name = exchange_detail::Member(exchange_detail::Member(item, CallOutputKey),
                                               CallOutputNameKey)
                           .GetString();
            }

            StringBuilder<64> idText(allocator);
            if (auto formatted = idText.TryAppendFormat("{}", id); !formatted) {
                return formatted;
            }

            const bool written =
                writer.BeginObject() && writer.Key("id") && writer.String(idText.View()) &&
                writer.Key(inputs ? "inputName" : "outputName") && writer.String(name) &&
                (!inputs ||
                 (writer.Key("inputType") && writer.String(FunctionInputTypeNames[type]))) &&
                writer.EndObject();
            // writer 실패는 할당 실패뿐이다(값은 문자열).
            if (!written) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }
        }

        return writer.EndArray();
    }

    // 텍스트 `{key: 값}`을 value에 ImportJson한다. 진단을 남긴 거부는 CorruptData다.
    Result<void> ImportText(StringView text, const TypeLease& lease, void* value) noexcept {
        JsonDocument json(allocator);
        const JsonError parsed = json.Parse(text);
        if (parsed.code == JsonErrorCode::OutOfMemory) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        if (!parsed.Succeeded()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        reflection_text::TextCodecOptions codec;
        reflection_text::TextDiagnostics diagnostics(allocator);
        auto prepared =
            reflection_text::ImportJson(json.Root(),
                                        reflection_text::AssignmentTarget::Value(
                                            *input.registry, input.access, lease, value, allocator),
                                        codec, diagnostics);
        if (!prepared) {
            return prepared.Error() == ErrorCode::InvalidArgument && diagnostics.Count() != 0
                       ? Result<void>::Failure(ErrorCode::CorruptData)
                       : Result<void>::Failure(prepared.Error());
        }

        auto published = prepared.Value().Publish();
        return published ? Result<void>::Success() : Result<void>::Failure(published.Error());
    }

    // 노드 하나를 주 그래프와 layout에 넣는다(둘의 번호가 같다).
    Result<usize> AddNode(Guid id, Name type, uint32 schemaVersion, Vec2 position) noexcept {
        nodegraph::GraphNode node(allocator);
        node.id = id;
        node.type = type;
        node.typeSchemaVersion = schemaVersion;
        if (auto pushed = Main().nodes.TryPushBack(Move(node)); !pushed) {
            return Result<usize>::Failure(pushed.Error());
        }

        nodegraph::NodeLayout placed(allocator);
        placed.node = id;
        placed.position = position;
        if (auto pushed = layout.graphs[0].nodes.TryPushBack(Move(placed)); !pushed) {
            return Result<usize>::Failure(pushed.Error());
        }

        return Result<usize>::Success(Main().nodes.Size() - 1);
    }

    // 임포터 노드를 넣는다(properties는 JSON 객체 원문 — 비면 기본값). 속성이 받지 못한 값이면
    // CorruptData다(노드는 넣지 않는다).
    Result<Guid> AddGeneratedNode(StringView role, StringView type, Vec2 position,
                                  StringView properties) noexcept {
        auto name = Intern(type);
        if (!name) {
            return Result<Guid>::Failure(name.Error());
        }

        const material::MaterialNodeDefinition* definition = input.catalog->Find(name.Value());
        if (definition == nullptr) {
            return Result<Guid>::Failure(ErrorCode::NotFound);
        }

        // 속성 schema가 있는 노드는 기본값이라도 Record를 둔다(NodeGraph GI13).
        Array<uint8> record(allocator);
        if (definition->propertiesSchema != nullptr) {
            if (auto filled = WithProperties(*definition, record,
                                             [&](const TypeLease& lease, void* value) noexcept {
                                                 return properties.IsEmpty()
                                                            ? Result<void>::Success()
                                                            : ImportText(properties, lease, value);
                                             });
                !filled) {
                return Result<Guid>::Failure(filled.Error());
            }
        }

        const Guid id = exchange_material_graph::ContentGuid(owner, role, StringView());
        auto added = AddNode(id, name.Value(), definition->schemaVersion, position);
        if (!added) {
            return Result<Guid>::Failure(added.Error());
        }

        if (auto appended = Main().nodes[added.Value()].properties.bytes.TryAppend(record.View());
            !appended) {
            return Result<Guid>::Failure(appended.Error());
        }

        return Result<Guid>::Success(id);
    }

    Result<void> Connect(Guid from, Name fromPin, Guid to, Name toPin) noexcept {
        nodegraph::GraphEdge edge;
        edge.fromNode = from;
        edge.fromPin = fromPin;
        edge.toNode = to;
        edge.toPin = toPin;
        return Main().edges.TryPushBack(edge);
    }

    Result<void> Connect(Guid from, Name fromPin, Guid to, StringView toPin) noexcept {
        auto toName = Intern(toPin);
        if (!toName) {
            return Result<void>::Failure(toName.Error());
        }

        return Connect(from, fromPin, to, toName.Value());
    }

    Result<void> Connect(Guid from, StringView fromPin, Guid to, StringView toPin) noexcept {
        auto fromName = Intern(fromPin);
        if (!fromName) {
            return Result<void>::Failure(fromName.Error());
        }

        return Connect(from, fromName.Value(), to, toPin);
    }

    Vec2 PositionOf(const exchange_material_graph::SourceNode& node) const noexcept {
        const JsonValue position =
            exchange_detail::Member(node.json, exchange_material_graph::PositionKey);
        if (!position.IsArray() || position.Size() != exchange_material_graph::PositionComponents) {
            return Vec2();
        }

        auto x = position.At(0).TryGetDouble();
        auto y = position.At(1).TryGetDouble();
        return Vec2(x ? static_cast<float>(x.Value()) : 0.0f,
                    y ? static_cast<float>(y.Value()) : 0.0f);
    }

    // 노드의 핀 목록이다(정적 + 동적 — CollectPins).
    Result<void> CollectNodePins(usize slot, exchange_material_graph::NodePins& out) noexcept {
        if (auto collected =
                input.nodeTypes->CollectPins(document, Main(), Main().nodes[slot], out.collected);
            !collected) {
            return collected;
        }

        for (const nodegraph::PinDescriptor& pin : out.collected.View()) {
            Array<nodegraph::PinDescriptor>& side =
                pin.direction == nodegraph::PinDirection::Input ? out.inputs : out.outputs;
            if (auto pushed = side.TryPushBack(pin); !pushed) {
                return pushed;
            }
        }

        return Result<void>::Success();
    }

    // 4. 내보낸 입력(UE 번호 at, 이름 name)에 맞는 입력 핀 번호다(번호 별칭 → key → 표시 이름 →
    // 별칭 → 접미 별칭, None만 순서). 없으면 NoIndex.
    usize MatchInput(const exchange_material_graph::SourceNode& node, usize at, StringView name,
                     const exchange_material_graph::NodePins& pins,
                     const Array<bool>& used) const noexcept {
        using namespace exchange_material_graph;
        // 함수 호출은 번호로 맞춘다(입력 i ↔ inputs[i]의 P_<id> — UX4b1b3a 1). 배열 원소가 핀을
        // 만드는 노드도 같다: 핀 순서가 UE와 같고 이름은 겹칠 수 있다(8.7절 15번).
        if (node.ueClass == FunctionCallClass || HasPinElements(node.ueClass)) {
            return at < pins.inputs.Size() && !used[at] ? at : NoIndex;
        }

        for (const PinIndexAlias& alias : PinIndexAliases) {
            if (alias.ueClass != node.ueClass || alias.index != at) {
                continue;
            }

            auto aliased = names.TryFind(alias.pin);
            for (usize index = 0; aliased && index < pins.inputs.Size(); ++index) {
                if (!used[index] && pins.inputs[index].key == aliased.Value()) {
                    return index;
                }
            }
        }

        if (name == NoneName) {
            for (usize index = 0; index < pins.inputs.Size(); ++index) {
                if (!used[index]) {
                    return index;
                }
            }

            return NoIndex;
        }

        // UE 이름은 외부 문자열이라 pool에 넣지 않고 찾기만 한다.
        auto key = names.TryFind(name);
        if (key) {
            for (usize index = 0; index < pins.inputs.Size(); ++index) {
                if (!used[index] && pins.inputs[index].key == key.Value()) {
                    return index;
                }
            }
        }

        for (usize index = 0; index < pins.inputs.Size(); ++index) {
            if (!used[index] && pins.inputs[index].displayName == name) {
                return index;
            }
        }

        for (const PinAlias& alias : PinAliases) {
            if (alias.ueClass != node.ueClass || alias.ueName != name) {
                continue;
            }

            auto aliased = names.TryFind(alias.pin);
            for (usize index = 0; aliased && index < pins.inputs.Size(); ++index) {
                if (!used[index] && pins.inputs[index].key == aliased.Value()) {
                    return index;
                }
            }
        }

        for (const PinSuffixAlias& alias : PinSuffixAliases) {
            if (alias.ueClass == node.ueClass &&
                name.EndsWith(alias.suffix, StringComparison::CaseSensitive) &&
                name.ByteCount() > alias.suffix.ByteCount()) {
                return MatchInput(node, at,
                                  name.SliceBytes(0, name.ByteCount() - alias.suffix.ByteCount()),
                                  pins, used);
            }
        }

        return NoIndex;
    }

    // reroute 사슬(핀 reroute 포함)이 빈 입력에서 끝나는가. UE는 입력을 GetTracedInput으로 판정해
    // 이때 미연결로 보고 노드 상수 칸을 쓴다(MaterialExpressions.cpp:4732, TraceInputsToRealInput
    // :17987 — UX4b1b4a 4). 사슬이 순환하면 손상이라 여기서는 끝나지 않은 것으로 보고 번역이 따로
    // 진단한다.
    bool EmptyRerouteChain(usize source) const noexcept {
        using namespace exchange_material_graph;
        for (usize step = 0; step < nodes.Size() && source != NoIndex; ++step) {
            const SourceNode& node = nodes[source];
            // 이름 있는 reroute 사용은 선언으로 간다(선언이 없으면 연결 없음 — UE
            // TraceInputsToRealExpression, MaterialExpressions.cpp:17987·18321).
            if (node.ueClass == NamedRerouteUsageClass) {
                source = DeclarationOf(node);
                if (source == NoIndex) {
                    return true;
                }

                continue;
            }

            if (node.ueClass != RerouteClass && node.ueClass != NamedRerouteDeclarationClass) {
                return false;
            }

            const JsonValue item = node.inputs.Size() == 1 ? node.inputs.At(0) : JsonValue();
            const JsonValue from = exchange_detail::Member(item, "from");
            if (!from.IsValid() || from.IsNull()) {
                return true;
            }

            source = LinkedNode(from);
        }

        return false;
    }

    // 5. 연결 원본(노드 출력, 필요하면 ComponentMask를 끼운 결과)이다. 빼낸 번역 못 한 노드면
    // dropped다.
    Result<void> ResolveSource(JsonValue from, JsonValue inputMask, StringView maskRole,
                               Vec2 position, uint64 detail,
                               const Array<exchange_material_graph::NodePins>& pins, Guid& outNode,
                               Name& outPin, bool& dropped) noexcept {
        using namespace exchange_material_graph;
        dropped = false;
        const usize source = LinkedNode(from);
        const JsonValue output = exchange_detail::Member(from, "output");
        auto outputIndex = output.IsNumber() ? output.TryGetInt64()
                                             : Result<int64>::Failure(ErrorCode::InvalidArgument);
        if (source == NoIndex || !outputIndex || outputIndex.Value() < 0) {
            return Corrupt(detail);
        }

        const SourceNode& node = nodes[source];
        if (node.structural) {
            // UE 연결은 Composite·PinBase가 아니라 핀 reroute를 가리킨다(UX4b1b4a 1).
            return Corrupt(detail);
        }

        if (node.slot == NoIndex || EmptyRerouteChain(source)) {
            dropped = true;
            return Result<void>::Success();
        }

        const NodePins& sourcePins = pins[source];
        const usize index = static_cast<usize>(outputIndex.Value());
        if (node.outputs.Size() != sourcePins.outputs.Size() ||
            index >= sourcePins.outputs.Size()) {
            return Corrupt(source);
        }

        bool outputMask[MaskComponents] = {};
        bool connection[MaskComponents] = {};
        bool outputHasMask = false;
        bool inputHasMask = false;
        if (!ReadMask(exchange_detail::Member(node.outputs.At(index), "mask"), outputMask,
                      outputHasMask) ||
            !ReadMask(inputMask, connection, inputHasMask)) {
            return Corrupt(detail);
        }

        // UE 연결 mask(입력 mask, 없으면 출력 mask — GetConnectionMask)가 출력 mask와 다를 때만
        // mask를 끼운다.
        bool different = false;
        if (inputHasMask) {
            if (outputHasMask) {
                for (usize at = 0; at < MaskComponents; ++at) {
                    different = different || connection[at] != outputMask[at];
                }
            } else {
                different = !AllSet(connection);
            }
        }

        if (!different) {
            outNode = node.id;
            outPin = sourcePins.outputs[index].key;
            return Result<void>::Success();
        }

        // 전체 출력(mask가 없거나 전부 1인 첫 출력 — UE는 mask를 식 전체 결과에 건다)에서 받는다.
        usize full = 0;
        for (usize at = 0; at < node.outputs.Size(); ++at) {
            bool mask[MaskComponents] = {};
            bool present = false;
            if (!ReadMask(exchange_detail::Member(node.outputs.At(at), "mask"), mask, present)) {
                return Corrupt(source);
            }

            if (!present || AllSet(mask)) {
                full = at;
                break;
            }
        }

        StringBuilder<128> properties(allocator);
        if (auto built = properties.TryAppendFormat(
                "{{\"r\": {}, \"g\": {}, \"b\": {}, \"a\": {}}}", connection[0] ? "true" : "false",
                connection[1] ? "true" : "false", connection[2] ? "true" : "false",
                connection[3] ? "true" : "false");
            !built) {
            return built;
        }

        auto mask = AddGeneratedNode(maskRole, MaskType,
                                     Vec2(position.x - GeneratedNodeSpacing, position.y),
                                     properties.View());
        if (!mask) {
            return Result<void>::Failure(mask.Error());
        }

        if (auto linked =
                Connect(node.id, sourcePins.outputs[full].key, mask.Value(), MaskInputPin);
            !linked) {
            return linked;
        }

        auto result = Intern(ResultPin);
        if (!result) {
            return Result<void>::Failure(result.Error());
        }

        outNode = mask.Value();
        outPin = result.Value();
        return Result<void>::Success();
    }

    // 노드 하나의 입력 연결과 미연결 상수(5)다.
    Result<void> ConnectInputs(usize index,
                               const Array<exchange_material_graph::NodePins>& pins) noexcept {
        using namespace exchange_material_graph;
        const SourceNode& node = nodes[index];
        const NodePins& nodePins = pins[index];
        // 번호로 맞추는 배열 핀은 수가 다르면 연결이 다른 원소로 갈 수 있다(8.7절 15번).
        if (node.translatable && HasPinElements(node.ueClass) &&
            node.inputs.Size() != nodePins.inputs.Size()) {
            return Corrupt(index);
        }

        Array<bool> used(allocator);
        Array<bool> connected(allocator);
        if (auto sized = used.TryResize(nodePins.inputs.Size()); !sized) {
            return sized;
        }

        if (auto sized = connected.TryResize(nodePins.inputs.Size()); !sized) {
            return sized;
        }

        for (usize at = 0; at < node.inputs.Size(); ++at) {
            const JsonValue item = node.inputs.At(at);
            const JsonValue name = exchange_detail::Member(item, "name");
            const JsonValue from = exchange_detail::Member(item, "from");
            if (!name.IsString()) {
                return Corrupt(index);
            }

            const bool linked = from.IsValid() && !from.IsNull();
            const usize matched = MatchInput(node, at, name.GetString(), nodePins, used);
            if (matched == NoIndex) {
                if (linked) {
                    return Corrupt(index);
                }

                continue;
            }

            used[matched] = true;
            if (!linked) {
                continue;
            }

            StringBuilder<256> role(allocator);
            if (auto built = role.TryAppendFormat("{}{}:{}", MaskRole, node.name, at); !built) {
                return built;
            }

            Guid sourceNode;
            Name sourcePin;
            bool dropped = false;
            if (auto resolved =
                    ResolveSource(from, exchange_detail::Member(item, "mask"), role.View(),
                                  PositionOf(node), index, pins, sourceNode, sourcePin, dropped);
                !resolved) {
                return resolved;
            }

            if (dropped) {
                continue;
            }

            if (auto made = Connect(sourceNode, sourcePin, node.id, nodePins.inputs[matched].key);
                !made) {
                return made;
            }

            connected[matched] = true;
        }

        return ConnectConstants(index, nodePins, connected);
    }

    // 미연결 입력의 UE 상수 칸(OverridingInputProperty 테이블)을 inputDefaults로 둔다(정의 기본값과
    // 같으면 쓰지 않는다 — GD3).
    Result<void> ConnectConstants(usize index, const exchange_material_graph::NodePins& pins,
                                  const Array<bool>& connected) noexcept {
        using namespace exchange_material_graph;
        const SourceNode& node = nodes[index];
        for (const ConstInput& entry : ConstInputs) {
            // 핀마다 한 번(첫 성분 행)만 본다.
            if (entry.ueClass != node.ueClass || entry.component != 0) {
                continue;
            }

            material::MaterialPinValue value;
            float* components[MaskComponents] = {&value.x, &value.y, &value.z, &value.w};
            bool present = false;
            for (const ConstInput& part : ConstInputs) {
                if (part.ueClass != entry.ueClass || part.pin != entry.pin) {
                    continue;
                }

                const JsonValue source = exchange_detail::Member(node.properties, part.ueKey);
                float read[MaskComponents] = {};
                const usize count = source.IsValid() ? ReadComponents(source, read) : 0;
                for (usize at = 0; at < count && part.component + at < MaskComponents; ++at) {
                    *components[part.component + at] = read[at];
                    present = true;
                    if (part.component + at + 1 > value.componentCount) {
                        value.componentCount = static_cast<uint8>(part.component + at + 1);
                    }
                }
            }

            if (!present) {
                continue;
            }

            auto key = names.TryFind(entry.pin);
            usize pin = NoIndex;
            for (usize slot = 0; key && slot < pins.inputs.Size(); ++slot) {
                if (pins.inputs[slot].key == key.Value()) {
                    pin = slot;
                }
            }

            if (pin == NoIndex) {
                if (auto warned = Warn(AssetDiagnosticCode::UnsupportedSetting, index, entry.ueKey);
                    !warned) {
                    return warned;
                }

                continue;
            }

            if (connected[pin] || IsDefinitionDefault(node, entry.pin, value)) {
                continue;
            }

            if (auto stored = StorePinValue(Main().nodes[node.slot], key.Value(), value); !stored) {
                return stored;
            }
        }

        return Result<void>::Success();
    }

    // 값이 정의의 핀 기본값과 같은가(GD3).
    static bool IsDefinitionDefault(const exchange_material_graph::SourceNode& node, StringView pin,
                                    const material::MaterialPinValue& value) noexcept {
        if (node.definition == nullptr) {
            return false;
        }

        for (const material::MaterialPinDefinition& definition : node.definition->pins) {
            if (definition.key != pin) {
                continue;
            }

            const float values[exchange_material_graph::MaskComponents] = {value.x, value.y,
                                                                           value.z, value.w};
            for (usize at = 0; at < exchange_material_graph::MaskComponents; ++at) {
                if (values[at] != definition.defaultValue.values[at]) {
                    return false;
                }
            }

            return true;
        }

        return false;
    }

    Result<void> StorePinValue(nodegraph::GraphNode& node, Name pin,
                               const material::MaterialPinValue& value) noexcept {
        auto lease = input.registry->Types().AcquireValueType(
            GeneratedType<material::MaterialPinValue>::Id(), TypeKind::Struct);
        if (!lease) {
            return Result<void>::Failure(lease.Error());
        }

        auto saved =
            SaveStructRecord(allocator, *input.registry, input.access, lease.Value(), &value);
        if (!saved) {
            return Result<void>::Failure(saved.Error());
        }

        nodegraph::PinValueEntry entry(allocator);
        entry.pin = pin;
        if (auto appended = entry.value.bytes.TryAppend(saved.Value().View()); !appended) {
            return appended;
        }

        return node.inputDefaults.TryPushBack(Move(entry));
    }

    static Result<void> WriteSingle(JsonWriter& writer, StringView key, StringView value) noexcept {
        if (auto begun = writer.BeginObject(); !begun) {
            return begun;
        }

        if (auto keyed = writer.Key(key); !keyed) {
            return keyed;
        }

        if (auto written = writer.String(value); !written) {
            return written;
        }

        if (auto ended = writer.EndObject(); !ended) {
            return ended;
        }

        return writer.Finish();
    }

    // 속성 집합 + Substrate 모드의 SetAttributes(FrontMaterial 칸 하나)를 만들어 Result →
    // Output.Attributes로 잇는다. 돌려주는 값은 노드 id, pin은 FrontMaterial 속성 입력 key다(8.8절
    // 9번 1).
    Result<Guid> AddFrontAttributes(Guid outputId, Name& pin) noexcept {
        using namespace exchange_material_graph;
        const material::MaterialAttributeDefinition* front = nullptr;
        for (const material::MaterialAttributeDefinition& definition :
             material::BuiltinMaterialAttributes()) {
            if (definition.name == FrontAttributeName) {
                front = &definition;
            }
        }

        if (front == nullptr) {
            return Result<Guid>::Failure(ErrorCode::NotFound);
        }

        StringBuilder<128> properties(allocator);
        if (auto built =
                properties.TryAppendFormat("{{\"{}\": [\"{}\"]}}", AttributeSetTypesKey, front->id);
            !built) {
            return Result<Guid>::Failure(built.Error());
        }

        auto added = AddGeneratedNode(FrontAttributesRole, SetAttributesType,
                                      Vec2(SurfaceColumn, 0.0f), properties.View());
        if (!added) {
            return added;
        }

        auto key = material::MaterialGuidPinKey(names, AttributePinPrefix, front->id);
        if (!key) {
            return Result<Guid>::Failure(key.Error());
        }

        if (auto linked = Connect(added.Value(), ResultPin, outputId, OutputAttributesPin);
            !linked) {
            return Result<Guid>::Failure(linked.Error());
        }

        pin = key.Value();
        return added;
    }

    // 6. 머티리얼 출력이다.
    Result<void> BuildOutputs(JsonValue outputs,
                              const Array<exchange_material_graph::NodePins>& pins) noexcept {
        using namespace exchange_material_graph;
        const MaterialDomain domain = input.traits->domain;
        const bool attributes = input.traits->useMaterialAttributes;
        const DomainConversion* conversion = nullptr;
        for (const DomainConversion& entry : DomainConversions) {
            if (entry.domain == domain) {
                conversion = &entry;
            }
        }

        auto output = AddGeneratedNode(OutputRole, OutputType, Vec2(), StringView());
        if (!output) {
            return Result<void>::Failure(output.Error());
        }

        const Guid outputId = output.Value();
        // UE는 Decal을 DefaultLit으로 강제한다(Material.cpp:4085-4100).
        // shading model은 설정 번역의 traits 값이다(8.7절 7번 — 개정 38).
        const material::ShadingModelPreset effectiveShading =
            domain == MaterialDomain::DeferredDecal ? material::ShadingModelPreset::DefaultLit
                                                    : input.traits->shadingModel;
        // Substrate 모드는 표면·domain 변환 노드를 만들지 않는다(8.8절 8번 3).
        const bool surface = !substrateMode && !attributes &&
                             (conversion == nullptr || !conversion->surfacePin.IsEmpty());
        Guid surfaceId;
        Guid domainId;
        if (surface) {
            StringBuilder<128> properties(allocator);
            if (effectiveShading != material::ShadingModelPreset::FromMaterialExpression) {
                const StringView name = ShadingPresetName(effectiveShading);
                if (name.IsEmpty()) {
                    return Result<void>::Failure(ErrorCode::InvalidArgument);
                }

                JsonWriter writer(properties);
                if (auto written = WriteSingle(writer, ShadingOverrideKey, name); !written) {
                    return written;
                }
            }

            auto added = AddGeneratedNode(SurfaceRole, SurfaceType, Vec2(SurfaceColumn, 0.0f),
                                          properties.View());
            if (!added) {
                return Result<void>::Failure(added.Error());
            }

            surfaceId = added.Value();
        }

        if (conversion != nullptr && !attributes && !substrateMode) {
            const StringView properties =
                domain == MaterialDomain::Volume &&
                        effectiveShading == material::ShadingModelPreset::Unlit
                    ? EmissiveOnlyProperties
                    : StringView();
            auto added = AddGeneratedNode(DomainRole, conversion->type, Vec2(DomainColumn, 0.0f),
                                          properties);
            if (!added) {
                return Result<void>::Failure(added.Error());
            }

            domainId = added.Value();
            if (auto linked = Connect(domainId, ResultPin, outputId, OutputSurfacePin); !linked) {
                return linked;
            }

            if (surface) {
                if (auto linked = Connect(surfaceId, ResultPin, domainId, conversion->surfacePin);
                    !linked) {
                    return linked;
                }
            }
        } else if (surface) {
            if (auto linked = Connect(surfaceId, ResultPin, outputId, OutputSurfacePin); !linked) {
                return linked;
            }
        }

        // 속성 집합 + Substrate 모드: FrontMaterial 칸을 SetAttributes로 집합에 넣는다(8.8절 9번
        // 1).
        Guid frontAttributesId;
        Name frontAttributePin;
        if (substrateMode && attributes) {
            auto inserted = AddFrontAttributes(outputId, frontAttributePin);
            if (!inserted) {
                return Result<void>::Failure(inserted.Error());
            }

            frontAttributesId = inserted.Value();
        }

        usize constants = 0;
        for (usize index = 0; index < outputs.Size(); ++index) {
            const JsonValue item = outputs.At(index);
            const JsonValue name = exchange_detail::Member(item, "name");
            const JsonValue from = exchange_detail::Member(item, "from");
            const JsonValue constant = exchange_detail::Member(item, "constant");
            if (!item.IsObject() || !name.IsString()) {
                return Corrupt(ExchangeMaterialGraphOutputDetail);
            }

            const OutputSlot* slot = FindOutputSlot(name.GetString());
            if (slot == nullptr) {
                return Corrupt(ExchangeMaterialGraphOutputDetail);
            }

            // UE는 UseConstant면 상수가 연결보다 우선이고, 일부 칸은 상수를 쓰지 않는다.
            const bool linked = from.IsValid() && !from.IsNull();
            const bool useConstant =
                constant.IsValid() && !constant.IsNull() && !slot->constantIgnored;
            if (!linked && !useConstant) {
                continue;
            }

            // 그 모드에서 잇지 않는 칸(8.8절 8번 1·3): FrontMaterial은 DecideMode가 이미 알렸다.
            if (!ActiveSlot(slot->ueName)) {
                if (substrateMode && linked) {
                    if (auto warned = Warn(AssetDiagnosticCode::InactiveMaterialPin,
                                           ExchangeMaterialGraphOutputDetail, slot->ueName);
                        !warned) {
                        return warned;
                    }
                }

                continue;
            }

            // ShadingModel 핀은 설정이 FromMaterialExpression일 때만 쓴다(UE
            // Material.cpp:3984-4000).
            if (slot->ueName == ShadingModelSlot &&
                effectiveShading != material::ShadingModelPreset::FromMaterialExpression) {
                continue;
            }

            Guid targets[2];
            StringView targetPins[2];
            Name targetKeys[2];
            usize count = 0;
            auto add = [&](Guid id, StringView pin, Name key = Name()) noexcept {
                if (id != Guid{} && (!pin.IsEmpty() || !key.IsNone())) {
                    targets[count] = id;
                    targetPins[count] = pin;
                    targetKeys[count] = key;
                    ++count;
                }
            };

            // Substrate 모드: FrontMaterial → Output.Surface, 나머지는 Output 같은 핀(8.8절 8번 3).
            const bool front = slot->target == OutputTarget::Front;
            const bool toSurface = !substrateMode && (slot->target == OutputTarget::Surface ||
                                                      slot->target == OutputTarget::Both);
            const bool toOutput = substrateMode ? !front
                                                : slot->target == OutputTarget::Output ||
                                                      slot->target == OutputTarget::Both;
            const StringView domainPin = conversion != nullptr && !attributes && !substrateMode
                                             ? DomainPin(*conversion, slot->domainInput)
                                             : StringView();
            if (front && frontAttributesId != Guid{}) {
                add(frontAttributesId, StringView(), frontAttributePin);
            } else if (front) {
                add(outputId, OutputSurfacePin);
            }

            if (toSurface && surface) {
                add(surfaceId, slot->pin);
            } else if (!domainPin.IsEmpty()) {
                add(domainId, domainPin);
            }

            const bool attributeSlot = slot->ueName == AttributesSlot;
            if (attributeSlot && frontAttributesId != Guid{}) {
                add(frontAttributesId, SetAttributesInputPin);
            } else if (toOutput && attributes == attributeSlot &&
                       !(slot->domainInput == DomainInput::Occlusion && !domainPin.IsEmpty())) {
                add(outputId, slot->pin);
            }

            if (count == 0) {
                if (auto warned = Warn(AssetDiagnosticCode::UnsupportedSetting,
                                       ExchangeMaterialGraphOutputDetail, slot->ueName);
                    !warned) {
                    return warned;
                }

                continue;
            }

            Guid sourceNode;
            Name sourcePin;
            if (useConstant) {
                auto made = MakeConstant(constant, slot->ueName, constants++);
                if (!made) {
                    return Result<void>::Failure(made.Error());
                }

                if (made.Value() == Guid{}) {
                    continue;
                }

                auto result = Intern(ResultPin);
                if (!result) {
                    return Result<void>::Failure(result.Error());
                }

                sourceNode = made.Value();
                sourcePin = result.Value();
            } else {
                StringBuilder<128> role(allocator);
                if (auto built =
                        role.TryAppendFormat("{}{}:{}", MaskRole, OutputMaskTarget, slot->ueName);
                    !built) {
                    return built;
                }

                bool dropped = false;
                if (auto resolved = ResolveSource(
                        from, exchange_detail::Member(item, "mask"), role.View(), Vec2(),
                        ExchangeMaterialGraphOutputDetail, pins, sourceNode, sourcePin, dropped);
                    !resolved) {
                    return resolved;
                }

                if (dropped) {
                    continue;
                }
            }

            for (usize at = 0; at < count; ++at) {
                auto made = !targetKeys[at].IsNone()
                                ? Connect(sourceNode, sourcePin, targets[at], targetKeys[at])
                                : Connect(sourceNode, sourcePin, targets[at], targetPins[at]);
                if (!made) {
                    return made;
                }
            }
        }

        return Result<void>::Success();
    }

    // 출력 칸 상수 노드(1성분 → Constant, 2 → Constant2, 3·4 → Constant3 — 색 `{R,G,B,A}`, 벡터
    // `{X,Y,Z}`)를 만들어 id를 돌려준다. 받지 못하는 모양은 경고 뒤 0 id다.
    Result<Guid> MakeConstant(JsonValue constant, StringView slot, usize order) noexcept {
        using namespace exchange_material_graph;
        float values[MaskComponents] = {};
        const usize count = ReadComponents(constant, values);
        StringBuilder<256> properties(allocator);
        StringView type;
        Result<void> built = Result<void>::Success();
        if (count == 1) {
            type = ConstantType;
            built = properties.TryAppendFormat("{{\"r\": {}}}", values[0]);
        } else if (count == 2) {
            type = Constant2Type;
            built = properties.TryAppendFormat("{{\"r\": {}, \"g\": {}}}", values[0], values[1]);
        } else if (count == 3 || count == MaskComponents) {
            type = Constant3Type;
            built = properties.TryAppendFormat(
                "{{\"constant\": {{\"r\": {}, \"g\": {}, \"b\": {}, \"a\": 1}}}}", values[0],
                values[1], values[2]);
        } else {
            if (auto warned = Warn(AssetDiagnosticCode::UnsupportedSetting,
                                   ExchangeMaterialGraphOutputDetail, slot);
                !warned) {
                return Result<Guid>::Failure(warned.Error());
            }

            return Result<Guid>::Success(Guid{});
        }

        if (!built) {
            return Result<Guid>::Failure(built.Error());
        }

        StringBuilder<128> role(allocator);
        if (auto made = role.TryAppendFormat("{}{}", ConstRole, slot); !made) {
            return Result<Guid>::Failure(made.Error());
        }

        return AddGeneratedNode(
            role.View(), type,
            Vec2(ConstantColumn, ConstantNodeSpacing * static_cast<float>(order)),
            properties.View());
    }

    // 9. 주석과 노드 layout 부가 값이다(layout 번호 = 노드 slot — 임포터 노드보다 먼저 부른다).
    Result<void> BuildLayout() noexcept {
        using namespace exchange_material_graph;
        nodegraph::GraphLayout& graph = layout.graphs[0];
        for (const SourceNode& node : nodes) {
            if (node.comment) {
                nodegraph::CommentBox box(allocator);
                box.id = node.id;
                box.position = PositionOf(node);
                auto width =
                    exchange_detail::Member(node.properties, CommentWidthKey).TryGetDouble();
                auto height =
                    exchange_detail::Member(node.properties, CommentHeightKey).TryGetDouble();
                box.size = Vec2(width ? static_cast<float>(width.Value()) : 0.0f,
                                height ? static_cast<float>(height.Value()) : 0.0f);
                const JsonValue text = exchange_detail::Member(node.properties, CommentTextKey);
                if (text.IsString()) {
                    if (auto assigned = box.text.TryAssign(text.GetString()); !assigned) {
                        return assigned;
                    }
                }

                float color[MaskComponents] = {};
                if (ReadComponents(exchange_detail::Member(node.properties, CommentColorKey),
                                   color) == MaskComponents) {
                    box.color = LinearColor(color[0], color[1], color[2], color[3]);
                }

                auto font = exchange_detail::Member(node.properties, CommentFontKey).TryGetInt64();
                box.fontSize = font && font.Value() > 0 ? static_cast<uint32>(font.Value()) : 0;
                if (auto pushed = graph.comments.TryPushBack(Move(box)); !pushed) {
                    return pushed;
                }

                continue;
            }

            if (node.slot == NoIndex) {
                continue;
            }

            nodegraph::NodeLayout& placed = graph.nodes[node.slot];
            const JsonValue collapsed = exchange_detail::Member(node.properties, CollapsedKey);
            const JsonValue bubble = exchange_detail::Member(node.properties, DescriptionKey);
            const JsonValue visible = exchange_detail::Member(node.properties, BubbleVisibleKey);
            placed.collapsed = collapsed.IsBool() && collapsed.GetBool();
            placed.bubbleVisible = visible.IsBool() && visible.GetBool();
            if (bubble.IsString() && !bubble.GetString().IsEmpty()) {
                if (auto assigned = placed.bubble.TryAssign(bubble.GetString()); !assigned) {
                    return assigned;
                }
            }
        }

        return Result<void>::Success();
    }

    // 경계 핀 key다(UX4b1b4a 3 — None·빈 이름은 "Pin <번호>", 앞의 key와 겹치면 "_<n>").
    Result<Name> BoundaryKey(const exchange_material_graph::FoldComposite& composite,
                             JsonValue name, usize position) noexcept {
        using namespace exchange_material_graph;
        StringBuilder<256> base(allocator);
        if (auto built = IsEmptyName(name)
                             ? base.TryAppendFormat(DefaultPinNameFormat, position + PinNumberBase)
                             : base.TryAppend(name.GetString());
            !built) {
            return Result<Name>::Failure(built.Error());
        }

        const auto used = [&composite, this](StringView text) noexcept {
            auto found = names.TryFind(text);
            if (!found) {
                return false;
            }

            for (const nodegraph::GraphBoundaryPin& pin : composite.inputs) {
                if (pin.key == found.Value()) {
                    return true;
                }
            }

            for (const nodegraph::GraphBoundaryPin& pin : composite.outputs) {
                if (pin.key == found.Value()) {
                    return true;
                }
            }

            return false;
        };

        if (!used(base.View())) {
            return Intern(base.View());
        }

        for (usize suffix = FirstDuplicateSuffix;; ++suffix) {
            StringBuilder<256> candidate(allocator);
            if (auto built = candidate.TryAppendFormat(DuplicatePinFormat, base.View(), suffix);
                !built) {
                return Result<Name>::Failure(built.Error());
            }

            if (!used(candidate.View())) {
                return Intern(candidate.View());
            }
        }
    }

    // Composite 한쪽 PinBase와 그 핀 reroute를 읽는다(UX4b1b4a 2·3·5). PinBase가 null이면 핀 없는
    // 경계 노드다.
    Result<void> PlanBoundary(exchange_material_graph::FoldPlan& plan, usize index, bool input,
                              const Array<usize>& ownerOf, Array<bool>& claimed,
                              Name anyType) noexcept {
        using namespace exchange_material_graph;
        FoldComposite& composite = plan.composites[index];
        const SourceNode& source = nodes[composite.source];
        Guid& boundary = input ? composite.inputNode : composite.outputNode;
        Vec2& position = input ? composite.inputPosition : composite.outputPosition;
        const JsonValue reference = exchange_detail::Member(
            source.properties, input ? InputExpressionsKey : OutputExpressionsKey);
        // 덤프는 모든 UPROPERTY를 쓰므로 키가 없으면 손상이다.
        if (!reference.IsValid()) {
            return Corrupt(composite.source);
        }

        if (reference.IsNull()) {
            boundary = ContentGuid(this->owner, input ? BoundaryInputRole : BoundaryOutputRole,
                                   source.name);
            position = PositionOf(source);
            return Result<void>::Success();
        }

        const usize base = ReferencedNode(reference);
        if (base == NoIndex) {
            return Corrupt(composite.source);
        }

        const JsonValue direction =
            exchange_detail::Member(nodes[base].properties, PinDirectionKey);
        if (nodes[base].ueClass != PinBaseClass || ownerOf[base] != index || claimed[base] ||
            !direction.IsString() ||
            direction.GetString() != (input ? InputBaseDirection : OutputBaseDirection)) {
            return Corrupt(composite.source);
        }

        claimed[base] = true;
        boundary = nodes[base].id;
        position = PositionOf(nodes[base]);
        const JsonValue pins = exchange_detail::Member(nodes[base].properties, ReroutePinsKey);
        if (!pins.IsArray()) {
            return Corrupt(base);
        }

        for (usize at = 0; at < pins.Size(); ++at) {
            const JsonValue entry = pins.At(at);
            if (!entry.IsObject()) {
                return Corrupt(base);
            }

            const JsonValue expression = exchange_detail::Member(entry, ReroutePinExpressionKey);
            const JsonValue name = exchange_detail::Member(entry, ReroutePinNameKey);
            if (!name.IsString()) {
                return Corrupt(base);
            }

            // UE GetInputs·GetOutputs는 Expression이 null인 칸을 건너뛴다.
            if (!expression.IsValid() || expression.IsNull()) {
                continue;
            }

            const usize reroute = ReferencedNode(expression);
            if (reroute == NoIndex || nodes[reroute].ueClass != RerouteClass ||
                ownerOf[reroute] != index || claimed[reroute] || nodes[reroute].slot == NoIndex) {
                return Corrupt(base);
            }

            claimed[reroute] = true;
            auto key = BoundaryKey(composite, name, at);
            if (!key) {
                return Result<void>::Failure(key.Error());
            }

            nodegraph::GraphBoundaryPin pin;
            pin.key = key.Value();
            pin.kind = nodegraph::PinKind::Data;
            pin.type = anyType;
            pin.maxEdges = 1;
            if (auto pushed = (input ? composite.inputs : composite.outputs).TryPushBack(pin);
                !pushed) {
                return pushed;
            }

            FoldSlot& slot = plan.slots[nodes[reroute].slot];
            slot.kind = input ? FoldSlotKind::InputPin : FoldSlotKind::OutputPin;
            slot.composite = index;
            slot.key = key.Value();
        }

        return Result<void>::Success();
    }

    // 하위 그래프 계획이다(UX4b1b4a 2–5): Composite·소속·PinBase·핀 reroute를 읽는다.
    Result<void> PlanSubgraphs(exchange_material_graph::FoldPlan& plan) noexcept {
        using namespace exchange_material_graph;
        Array<usize> compositeOf(allocator);
        Array<usize> ownerOf(allocator);
        Array<bool> claimed(allocator);
        for (usize index = 0; index < nodes.Size(); ++index) {
            if (auto pushed = compositeOf.TryPushBack(NoIndex); !pushed) {
                return pushed;
            }

            if (auto pushed = ownerOf.TryPushBack(NoIndex); !pushed) {
                return pushed;
            }

            if (auto pushed = claimed.TryPushBack(false); !pushed) {
                return pushed;
            }
        }

        for (usize index = 0; index < nodes.Size(); ++index) {
            if (nodes[index].ueClass != CompositeClass) {
                continue;
            }

            compositeOf[index] = plan.composites.Size();
            FoldComposite composite(allocator);
            composite.source = index;
            if (auto pushed = plan.composites.TryPushBack(Move(composite)); !pushed) {
                return pushed;
            }
        }

        // 소속: SubgraphExpression이 가리키는 Composite다.
        for (usize index = 0; index < nodes.Size(); ++index) {
            const JsonValue reference =
                exchange_detail::Member(nodes[index].properties, SubgraphKey);
            if (!reference.IsValid() || reference.IsNull()) {
                continue;
            }

            const usize target = ReferencedNode(reference);
            if (target == NoIndex || compositeOf[target] == NoIndex) {
                return Corrupt(index);
            }

            ownerOf[index] = compositeOf[target];
        }

        // 평탄 노드의 종류(핀 reroute는 아래에서 바꾼다)다.
        if (auto sized = plan.slots.TryResize(Main().nodes.Size()); !sized) {
            return sized;
        }

        for (usize index = 0; index < nodes.Size(); ++index) {
            if (nodes[index].slot == NoIndex) {
                continue;
            }

            FoldSlot& slot = plan.slots[nodes[index].slot];
            slot.kind = FoldSlotKind::Node;
            slot.composite = ownerOf[index];
            slot.source = index;
        }

        auto anyType = Intern(material::MaterialPinTypeName(material::MaterialPinType::Any));
        if (!anyType) {
            return Result<void>::Failure(anyType.Error());
        }

        for (usize index = 0; index < plan.composites.Size(); ++index) {
            FoldComposite& composite = plan.composites[index];
            const SourceNode& source = nodes[composite.source];
            composite.parent = ownerOf[composite.source];
            // 소속 순환(Composite 수만큼 올라가면 주 그래프에 닿아야 한다).
            usize parent = composite.parent;
            for (usize step = 0; parent != NoIndex; ++step) {
                if (parent == index || step >= plan.composites.Size()) {
                    return Corrupt(composite.source);
                }

                parent = ownerOf[plan.composites[parent].source];
            }

            composite.node = source.id;
            composite.position = PositionOf(source);
            composite.graph = ContentGuid(this->owner, SubgraphRole, source.name);
            const JsonValue title = exchange_detail::Member(source.properties, SubgraphNameKey);
            if (!title.IsString()) {
                return Corrupt(composite.source);
            }

            composite.title = title.GetString();
            // Composite도 UE 노드라 layout 부가 값(9)을 Graph.Collapsed로 옮긴다.
            const JsonValue collapsed = exchange_detail::Member(source.properties, CollapsedKey);
            const JsonValue visible = exchange_detail::Member(source.properties, BubbleVisibleKey);
            const JsonValue bubble = exchange_detail::Member(source.properties, DescriptionKey);
            composite.collapsed = collapsed.IsBool() && collapsed.GetBool();
            composite.bubbleVisible = visible.IsBool() && visible.GetBool();
            composite.bubble = bubble.IsString() ? bubble.GetString() : StringView();
            if (auto planned = PlanBoundary(plan, index, true, ownerOf, claimed, anyType.Value());
                !planned) {
                return planned;
            }

            if (auto planned = PlanBoundary(plan, index, false, ownerOf, claimed, anyType.Value());
                !planned) {
                return planned;
            }
        }

        for (usize index = 0; index < nodes.Size(); ++index) {
            if (nodes[index].ueClass == PinBaseClass && !claimed[index]) {
                return Corrupt(index);
            }

            if (nodes[index].comment && ownerOf[index] != NoIndex) {
                FoldComment comment;
                comment.id = nodes[index].id;
                comment.composite = ownerOf[index];
                if (auto pushed = plan.comments.TryPushBack(comment); !pushed) {
                    return pushed;
                }
            }
        }

        return Result<void>::Success();
    }

    // 10 앞. 하위 그래프로 접는다(UX4b1b4a 2·4 — 두 끝이 다른 그래프인 간선은 CorruptBundle).
    Result<void> FoldSubgraphs() noexcept {
        using namespace exchange_material_graph;
        FoldPlan plan(allocator);
        if (auto planned = PlanSubgraphs(plan); !planned) {
            return planned;
        }

        usize corrupt = NoIndex;
        auto folded =
            FoldMaterialSubgraphs(plan, *input.nodeTypes, document, layout, allocator, corrupt);
        if (!folded && corrupt != NoIndex) {
            return Corrupt(corrupt);
        }

        return folded;
    }

    // 노드 읽기·구조 도달·파라미터 맞춤이다(문서를 만들기 전).
    Result<void> Prepare(JsonValue list, JsonValue outputs, bool align) noexcept {
        using namespace exchange_material_graph;

        if (auto read = ReadNodes(list); !read) {
            return read;
        }

        if (auto checked = CheckFunctionCalls(); !checked) {
            return checked;
        }

        if (!input.function) {
            if (auto decided = DecideMode(outputs); !decided) {
                return decided;
            }
        }

        if (auto reached = Reach(outputs); !reached) {
            return reached;
        }

        // 주 빌더는 판정 뒤에 맞춘다(판정 실패가 파라미터 진단보다 먼저 — 옛 순서).
        if (align) {
            if (auto aligned = AlignParameters(); !aligned) {
                return aligned;
            }
        }

        return Result<void>::Success();
    }

    // 평탄 문서다(주 그래프·노드·layout·연결·출력 — 판정 문서는 자리 노드를 더한다).
    Result<void> BuildFlat(JsonValue outputs) noexcept {
        using namespace exchange_material_graph;
        auto domainName =
            Intern(input.function ? material::MaterialFunctionDomainName : MaterialDomainName);
        if (!domainName) {
            return Result<void>::Failure(domainName.Error());
        }

        document.domain = domainName.Value();
        document.mainGraph = ContentGuid(owner, GraphRole, StringView());
        nodegraph::Graph graph(allocator);
        graph.id = document.mainGraph;
        if (auto pushed = document.graphs.TryPushBack(Move(graph)); !pushed) {
            return pushed;
        }

        nodegraph::GraphLayout placed(allocator);
        placed.graph = document.mainGraph;
        if (auto pushed = layout.graphs.TryPushBack(Move(placed)); !pushed) {
            return pushed;
        }

        for (usize index = 0; index < nodes.Size(); ++index) {
            SourceNode& node = nodes[index];
            if (IsPlaceholder(node)) {
                auto type = Intern(node.ueClass);
                if (!type) {
                    return Result<void>::Failure(type.Error());
                }

                auto placed =
                    AddNode(node.id, type.Value(), PlaceholderSchemaVersion, PositionOf(node));
                if (!placed) {
                    return Result<void>::Failure(placed.Error());
                }

                node.slot = placed.Value();
                continue;
            }

            if (node.comment || node.structural || !node.translatable) {
                continue;
            }

            const uint32 version = node.definition != nullptr ? node.definition->schemaVersion : 1;
            auto added = AddNode(node.id, node.type, version, PositionOf(node));
            if (!added) {
                return Result<void>::Failure(added.Error());
            }

            node.slot = added.Value();
            if (auto built = BuildProperties(index, Main().nodes[node.slot]); !built) {
                return built;
            }
        }

        if (auto built = BuildLayout(); !built) {
            return built;
        }

        Array<NodePins> pins(allocator);
        for (usize index = 0; index < nodes.Size(); ++index) {
            NodePins nodePins(allocator);
            if (IsPlaceholder(nodes[index])) {
                if (auto collected = PlaceholderPins(index, nodePins); !collected) {
                    return collected;
                }
            } else if (nodes[index].slot != NoIndex) {
                if (auto collected = CollectNodePins(nodes[index].slot, nodePins); !collected) {
                    return collected;
                }
            }

            if (auto pushed = pins.TryPushBack(Move(nodePins)); !pushed) {
                return pushed;
            }
        }

        for (usize index = 0; index < nodes.Size(); ++index) {
            if (nodes[index].slot == NoIndex) {
                continue;
            }

            if (auto connected = ConnectInputs(index, pins); !connected) {
                return connected;
            }
        }

        if (!input.function) {
            if (auto built = BuildOutputs(outputs, pins); !built) {
                return built;
            }
        }

        return Result<void>::Success();
    }

    // UX4b1b4b 2: 구조로 닿는 번역 못 한 노드를 자리 노드로 둔 판정 문서를 따로 만들어 판정
    // 번역이 닿는다고 본 노드 수를 reached에 둔다.
    Result<void> JudgeReach(JsonValue list, JsonValue outputs,
                            Array<material::MaterialReachedNode>& found) noexcept {
        using namespace exchange_material_graph;
        if (input.loadTargets == nullptr) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        Array<material::MaterialTranslationTarget> targets(allocator);
        if (auto loaded = input.loadTargets(input.targetState, targets); !loaded) {
            return loaded;
        }

        nodegraph::GraphDocument judgeDocument(allocator);
        nodegraph::GraphDocumentLayout judgeLayout(allocator);
        Array<ExchangeSettingWarning> scratch(allocator);
        ExchangeMaterialGraphBuilder judge{input,
                                           judgeDocument,
                                           judgeLayout,
                                           scratch,
                                           failure,
                                           allocator,
                                           names,
                                           owner,
                                           Array<SourceNode>(allocator),
                                           OrderedMap<String, usize>(allocator)};
        judge.placeholders = true;
        // 판정 문서의 덤프 오류(자리 노드로 들어가는 연결 포함)도 덤프 오류다(UX4b1b4b 1).
        if (auto prepared = judge.Prepare(list, outputs, true); !prepared) {
            return prepared;
        }

        if (auto built = judge.BuildFlat(outputs); !built) {
            return built;
        }

        material::MaterialTranslationInput translation{judgeDocument, *input.catalog, names,
                                                       *input.traits, Guid{}};
        translation.nodes = input.nodes;
        return material::FindReachingUnknownNodes(allocator, translation, targets.View(), found);
    }

    // 결과에 닿는 번역 못 한 노드 수다: 판정이 닿는다고 본 노드 ∪ 번역 못 한 custom output 쪽
    // 노드(UX4b1b4b 3·4 — 한 노드는 한 번).
    usize CountReached(Span<const material::MaterialReachedNode> found) const noexcept {
        usize count = 0;
        for (const exchange_material_graph::SourceNode& node : nodes) {
            if (node.comment || node.translatable) {
                continue;
            }

            bool judged = false;
            for (const material::MaterialReachedNode& item : found) {
                judged = judged || item.node == node.id;
            }

            count += judged || node.customReached || node.callReached ? 1 : 0;
        }

        return count;
    }

    // 임포터가 만드는 그래프(결과 2·3번)의 빈 주 그래프다.
    Result<void> BeginGenerated() noexcept {
        using namespace exchange_material_graph;
        auto domainName = Intern(MaterialDomainName);
        if (!domainName) {
            return Result<void>::Failure(domainName.Error());
        }

        document.domain = domainName.Value();
        document.mainGraph = ContentGuid(owner, GraphRole, StringView());
        nodegraph::Graph graph(allocator);
        graph.id = document.mainGraph;
        if (auto pushed = document.graphs.TryPushBack(Move(graph)); !pushed) {
            return pushed;
        }

        nodegraph::GraphLayout placed(allocator);
        placed.graph = document.mainGraph;
        return layout.graphs.TryPushBack(Move(placed));
    }

    // 임포터가 만든 그래프를 정규화하고 검증한다(위반은 변환 결함 — InvalidSource).
    Result<void> FinishGenerated() noexcept {
        if (auto canonical =
                nodegraph::CanonicalizeGraphDocument(document, &layout, names, allocator);
            !canonical) {
            return canonical;
        }

        nodegraph::GraphViolationList violations(allocator);
        if (auto valid = nodegraph::ValidateGraphDocument(document, &layout, *input.nodeTypes,
                                                          allocator, violations);
            !valid) {
            if (valid.Error() == ErrorCode::InvalidArgument && !violations.items.IsEmpty()) {
                return Fail(AssetDiagnosticCode::InvalidSource, ErrorCode::InvalidArgument,
                            static_cast<uint64>(violations.items[0].rule));
            }

            return valid;
        }

        return Result<void>::Success();
    }

    // 결과 2번 그래프다(8.9절 10번 UX6b2 3): 구운 텍스처 파라미터 → SurfaceFromShadingModel·Output.
    Result<void> BuildBaked(Span<const ExchangeBakedTexture> textures) noexcept {
        using namespace exchange_material_graph;
        if (auto begun = BeginGenerated(); !begun) {
            return begun;
        }

        auto output = AddGeneratedNode(OutputRole, OutputType, Vec2(), StringView());
        if (!output) {
            return Result<void>::Failure(output.Error());
        }

        const StringView shading = ShadingPresetName(input.traits->shadingModel);
        if (shading.IsEmpty()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        StringBuilder<128> surfaceProperties(allocator);
        JsonWriter surfaceWriter(surfaceProperties);
        if (auto written = WriteSingle(surfaceWriter, ShadingOverrideKey, shading); !written) {
            return written;
        }

        auto surface = AddGeneratedNode(SurfaceRole, SurfaceType, Vec2(SurfaceColumn, 0.0f),
                                        surfaceProperties.View());
        if (!surface) {
            return Result<void>::Failure(surface.Error());
        }

        if (auto linked = Connect(surface.Value(), ResultPin, output.Value(), OutputSurfacePin);
            !linked) {
            return linked;
        }

        for (usize property = 0; property < ExchangeBakedPropertyCount; ++property) {
            const StringView name = ExchangeBakedPropertyNames[property];
            StringBuilder<64> role(allocator);
            StringBuilder<256> properties(allocator);
            if (auto made = role.TryAppendFormat("{}{}", BakedRole, name); !made) {
                return made;
            }

            if (auto made = properties.TryAppendFormat(
                    R"({{"texture": {{"assetId": "{}", "expectedClass": "{}"}}, )"
                    R"("samplerType": "{}", "parameterName": "{}{}", "parameterId": "{}"}})",
                    textures[property].asset, BakedTextureClass,
                    BakedSamplerTypeName(property, textures[property].srgb), BakedParameterPrefix,
                    name, ExchangeBakedParameterId(property));
                !made) {
                return made;
            }

            const Vec2 position(BakedTextureColumn,
                                static_cast<float>(property) * BakedTextureSpacing);
            auto texture =
                AddGeneratedNode(role.View(), TextureParameterType, position, properties.View());
            if (!texture) {
                return Result<void>::Failure(texture.Error());
            }

            const BakedWire& wire = BakedWires[property];
            if (wire.surface) {
                if (auto linked = Connect(texture.Value(), wire.texturePin, surface.Value(), name);
                    !linked) {
                    return linked;
                }
            }

            if (wire.output) {
                if (auto linked = Connect(texture.Value(), wire.texturePin, output.Value(), name);
                    !linked) {
                    return linked;
                }
            }
        }

        return FinishGenerated();
    }

    // 결과 3번 그래프다(8.9절 10번 UX6b1 3): 엔진 기본 머티리얼 MaterialSample → Output.Surface.
    Result<void> BuildDefault(AssetId material) noexcept {
        using namespace exchange_material_graph;
        if (auto begun = BeginGenerated(); !begun) {
            return begun;
        }

        StringBuilder<256> properties(allocator);
        if (auto built = properties.TryAppendFormat(
                R"({{"materialReference": {{"assetId": "{}", "expectedClass": "{}"}}}})", material,
                DefaultMaterialClass);
            !built) {
            return built;
        }

        auto output = AddGeneratedNode(OutputRole, OutputType, Vec2(), StringView());
        if (!output) {
            return Result<void>::Failure(output.Error());
        }

        auto sample = AddGeneratedNode(DefaultRole, MaterialSampleType,
                                       Vec2(-DefaultSampleOffset, 0.0f), properties.View());
        if (!sample) {
            return Result<void>::Failure(sample.Error());
        }

        if (auto connected =
                Connect(sample.Value(), MaterialSampleOutputPin, output.Value(), OutputSurfacePin);
            !connected) {
            return connected;
        }

        return FinishGenerated();
    }

    // 전체 흐름이다.
    Result<void> Run() noexcept {
        using namespace exchange_material_graph;
        const JsonValue data = input.asset->data;
        const JsonValue list = exchange_detail::Member(data, "nodes");
        const JsonValue outputs = exchange_detail::Member(data, "outputs");
        // 함수 그래프에는 출력 칸이 없다(UX4b1b3a 3).
        if (!list.IsArray() || (!input.function && !outputs.IsArray())) {
            return Corrupt(ExchangeMaterialGraphOutputDetail);
        }

        if (auto prepared = Prepare(list, outputs, false); !prepared) {
            return prepared;
        }

        if (auto limited = CheckSubstrateLimits(outputs); !limited) {
            return limited;
        }

        // 결과 판정(UX4b1b4b): 번역 못 한 custom output 쪽은 구조 도달, 나머지는 판정 번역이다.
        // 함수 그래프는 구조 도달 그대로다(UX4b1b3a 3 — 판정 대상은 머티리얼 출력 기준).
        if (input.function && structuralUntranslated != 0) {
            return Fail(AssetDiagnosticCode::UntranslatedMaterialNode, ErrorCode::Unsupported,
                        structuralUntranslated);
        }

        if (structuralUntranslated != 0) {
            Array<material::MaterialReachedNode> found(allocator);
            if (structuralUntranslated != customUntranslated) {
                if (auto judged = JudgeReach(list, outputs, found); !judged) {
                    return judged;
                }
            }

            const usize reached = CountReached(found.View());
            if (reached != 0) {
                return Fail(AssetDiagnosticCode::UntranslatedMaterialNode, ErrorCode::Unsupported,
                            reached);
            }
        }

        if (auto checked = CheckCollections(); !checked) {
            return checked;
        }

        if (auto aligned = AlignParameters(); !aligned) {
            return aligned;
        }

        if (auto built = BuildFlat(outputs); !built) {
            return built;
        }

        if (auto folded = FoldSubgraphs(); !folded) {
            return folded;
        }

        if (auto canonical =
                nodegraph::CanonicalizeGraphDocument(document, &layout, names, allocator);
            !canonical) {
            return canonical;
        }

        nodegraph::GraphViolationList violations(allocator);
        if (auto valid = nodegraph::ValidateGraphDocument(document, &layout, *input.nodeTypes,
                                                          allocator, violations);
            !valid) {
            if (valid.Error() == ErrorCode::InvalidArgument && !violations.items.IsEmpty()) {
                return Fail(AssetDiagnosticCode::InvalidSource, ErrorCode::InvalidArgument,
                            static_cast<uint64>(violations.items[0].rule));
            }

            return valid;
        }

        return Result<void>::Success();
    }
};

Result<void> TranslateExchangeMaterialGraph(const ExchangeMaterialGraphInput& input,
                                            nodegraph::GraphDocument& document,
                                            nodegraph::GraphDocumentLayout& layout,
                                            Array<ExchangeSettingWarning>& warnings,
                                            ExchangeMaterialFailure& failure) noexcept {
    failure = ExchangeMaterialFailure();
    if (input.asset == nullptr || input.traits == nullptr || input.nodeTypes == nullptr ||
        input.catalog == nullptr || input.registry == nullptr || input.allocator == nullptr ||
        input.asset->exchangeClass !=
            (input.function ? ExchangeClass::MaterialFunction : ExchangeClass::Material)) {
        failure.code = AssetDiagnosticCode::InvalidSource;
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    document.graphs.Clear();
    document.domain = Name();
    document.mainGraph = Guid{};
    layout.graphs.Clear();
    ExchangeMaterialGraphBuilder builder{
        input,
        document,
        layout,
        warnings,
        failure,
        *input.allocator,
        input.nodeTypes->Names(),
        input.asset->objectPath,
        Array<exchange_material_graph::SourceNode>(*input.allocator),
        OrderedMap<String, usize>(*input.allocator)};
    return builder.Run();
}

Result<void> TranslateExchangeDefaultMaterialGraph(const ExchangeMaterialGraphInput& input,
                                                   AssetId material,
                                                   nodegraph::GraphDocument& document,
                                                   nodegraph::GraphDocumentLayout& layout,
                                                   ExchangeMaterialFailure& failure) noexcept {
    failure = ExchangeMaterialFailure();
    if (input.asset == nullptr || input.nodeTypes == nullptr || input.catalog == nullptr ||
        input.registry == nullptr || input.allocator == nullptr || material.IsNull()) {
        failure.code = AssetDiagnosticCode::InvalidSource;
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    document.graphs.Clear();
    document.domain = Name();
    document.mainGraph = Guid{};
    layout.graphs.Clear();
    Array<ExchangeSettingWarning> warnings(*input.allocator);
    ExchangeMaterialGraphBuilder builder{
        input,
        document,
        layout,
        warnings,
        failure,
        *input.allocator,
        input.nodeTypes->Names(),
        input.asset->objectPath,
        Array<exchange_material_graph::SourceNode>(*input.allocator),
        OrderedMap<String, usize>(*input.allocator)};
    return builder.BuildDefault(material);
}

Result<void> TranslateExchangeBakedMaterialGraph(const ExchangeMaterialGraphInput& input,
                                                 Span<const ExchangeBakedTexture> textures,
                                                 nodegraph::GraphDocument& document,
                                                 nodegraph::GraphDocumentLayout& layout,
                                                 ExchangeMaterialFailure& failure) noexcept {
    failure = ExchangeMaterialFailure();
    bool texturesValid = textures.Size() == ExchangeBakedPropertyCount;
    for (usize index = 0; texturesValid && index < textures.Size(); ++index) {
        texturesValid = !textures[index].asset.IsNull();
    }

    if (input.asset == nullptr || input.traits == nullptr || input.nodeTypes == nullptr ||
        input.catalog == nullptr || input.registry == nullptr || input.allocator == nullptr ||
        !texturesValid) {
        failure.code = AssetDiagnosticCode::InvalidSource;
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    document.graphs.Clear();
    document.domain = Name();
    document.mainGraph = Guid{};
    layout.graphs.Clear();
    Array<ExchangeSettingWarning> warnings(*input.allocator);
    ExchangeMaterialGraphBuilder builder{
        input,
        document,
        layout,
        warnings,
        failure,
        *input.allocator,
        input.nodeTypes->Names(),
        input.asset->objectPath,
        Array<exchange_material_graph::SourceNode>(*input.allocator),
        OrderedMap<String, usize>(*input.allocator)};
    return builder.BuildBaked(textures);
}

Guid ExchangeBakedParameterId(usize property) noexcept {
    using namespace exchange_material_graph;
    if (property >= ExchangeBakedPropertyCount) {
        return Guid{};
    }

    const StringView parts[] = {BakedParameterOwner, BakedRole,
                                ExchangeBakedPropertyNames[property]};
    return HashGuid<Sha256>(Span<const StringView>(parts));
}

TextureCompressionSettings ExchangeBakedCompression(usize property) noexcept {
    return property < ExchangeBakedPropertyCount
               ? exchange_material_graph::BakedWires[property].compression
               : TextureCompressionSettings::Default;
}

} // namespace rocks
