#include "../../ShaderCompiler/Tests/ShaderManagerTestSupport.h"

#include <Base/InitializerList.h>
#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <MaterialCompiler/MaterialColorCurveSnapshot.h>
#include <MaterialCompiler/MaterialContextSource.h>
#include <MaterialCompiler/MaterialSourceProvider.h>
#include <MaterialCompiler/MaterialSourceWriter.h>
#include <MaterialSchema/MaterialContextFeature.h>
#include <MaterialSchema/MaterialContextValue.h>
#include <MaterialSchema/MaterialSchemaModule.h>
#include <MaterialSchema/Nodes/Color/ColorRampProperties.generated.h>
#include <MaterialSchema/Nodes/Color/ColorRampProperties.h>
#include <MaterialSchema/Nodes/Constants/ViewPropertyProperties.generated.h>
#include <MaterialSchema/Nodes/Constants/ViewPropertyProperties.h>
#include <MaterialSchema/Nodes/Custom/CustomHlslProperties.generated.h>
#include <MaterialSchema/Nodes/Custom/CustomHlslProperties.h>
#include <MaterialSchema/Nodes/Noise/NoiseProperties.generated.h>
#include <MaterialSchema/Nodes/Noise/NoiseProperties.h>
#include <MaterialSchema/Nodes/Noise/VectorNoiseProperties.generated.h>
#include <MaterialSchema/Nodes/Noise/VectorNoiseProperties.h>
#include <MaterialSchema/Nodes/Parameters/CurveAtlasRowParameterProperties.generated.h>
#include <MaterialSchema/Nodes/Parameters/CurveAtlasRowParameterProperties.h>
#include <MaterialSchema/Nodes/Parameters/ScalarParameterProperties.generated.h>
#include <MaterialSchema/Nodes/Parameters/ScalarParameterProperties.h>
#include <MaterialSchema/Nodes/Particles/DynamicParameterProperties.generated.h>
#include <MaterialSchema/Nodes/Particles/DynamicParameterProperties.h>
#include <MaterialSchema/Nodes/Particles/ParticlePositionProperties.generated.h>
#include <MaterialSchema/Nodes/Particles/ParticlePositionProperties.h>
#include <MaterialSchema/Nodes/Surface/SurfaceFromShadingModelProperties.generated.h>
#include <MaterialSchema/Nodes/Surface/SurfaceFromShadingModelProperties.h>
#include <MaterialSchema/Nodes/Texture/SparseVolumeTextureObjectProperties.generated.h>
#include <MaterialSchema/Nodes/Texture/SparseVolumeTextureObjectProperties.h>
#include <MaterialSchema/Nodes/Texture/SparseVolumeTextureSampleProperties.generated.h>
#include <MaterialSchema/Nodes/Texture/SparseVolumeTextureSampleProperties.h>
#include <MaterialSchema/Nodes/VirtualTexture/RuntimeVirtualTextureSampleProperties.generated.h>
#include <MaterialSchema/Nodes/VirtualTexture/RuntimeVirtualTextureSampleProperties.h>
#include <MaterialSchema/Nodes/Texture/TextureObjectProperties.generated.h>
#include <MaterialSchema/Nodes/Texture/TextureObjectProperties.h>
#include <MaterialSchema/Nodes/Texture/TextureSampleProperties.generated.h>
#include <MaterialSchema/Nodes/Texture/TextureSampleProperties.h>
#include <MaterialSchema/Nodes/Vectors/TransformPositionProperties.generated.h>
#include <MaterialSchema/Nodes/Vectors/TransformPositionProperties.h>
#include <MaterialSchema/Nodes/Vectors/TransformVectorProperties.generated.h>
#include <MaterialSchema/Nodes/Vectors/TransformVectorProperties.h>
#include <Platform/File.h>
#include <RendererShaders/RendererShaderTypes.h>
#include <ShaderCompiler/ShaderCompileManager.h>
#include <ShaderCompiler/ShaderCompileOptions.h>
#include <ShaderCore/ShaderBindingLayout.h>
#include <ShaderCore/ShaderLibraryContents.h>
#include <ShaderCore/ShaderType.h>
#include <stdio.h>

#include "MaterialGraphFixture.h"
#include "MaterialMathGraph.h"
#include "MaterialSupplyStubs.h"

// MS2 완료 시험이다(Docs/Design/MaterialSystem 7.8절): 머티리얼 모음(구현 노드마다 만드는 노드 모음
// + 손 모음)의 생성 원문을 시험 pass 셰이더(Tests/Shaders/MaterialTestPass.rsf)의 엔트리 × 공급
// 퍼뮤테이션 둘(공급 없음·공급 전부)로 형식 정의 전부에 실제 ShaderCompileWorker로 컴파일한다. 공급
// 전부는 경고를 오류로 하고, 공급 없음은 머티리얼 job 정책대로 경고를 오류로 하지 않는다
// (warningsAsErrors false — 경고는 진단). 이 호스트가 만들 수 없는 형식은 형식마다 SKIP, 워커가
// 없거나 도구 저장소가 준비되지 않았으면 컴파일 부분이 SKIP이다(모음 번역·카탈로그 완전성 검사는 늘
// 돈다).
using namespace rocks;
using namespace rocks::material;
namespace material_shader_compile_tests_file {

using namespace material_graph_fixture;

namespace {

namespace shader = rocks::shader;
namespace manager_test = rocks::shader_manager_test;

// 시험 pass 셰이더 폴더(저장소 뿌리 기준)·가상 루트·엔트리다.
constexpr char PassFolder[] = "Engine/Source/Developer/MaterialCompiler/Tests/Shaders";
constexpr char PassRoot[] = "/Plugin/MaterialCompilerTests";
constexpr char PassEntry[] = "/Plugin/MaterialCompilerTests/MaterialTestPass.rsf";
constexpr char VertexEntry[] = "MaterialTestVertex";
constexpr char PixelEntry[] = "MaterialTestPixel";
// 실패한 job의 생성 원문을 쓰는 폴더다(작업 디렉터리 기준).
constexpr char FailureFolder[] = "out/MaterialCorpusFailures";

// 노드 모음에 들어가야 하는 최소 노드 수다(측정 192(2026-11-28)에서 작은 여유를 뺀 회귀 하한
// — 7.8절).
constexpr usize MaterialCompileCorpusMinimumNodes = 185;
// noise 시스템 텍스처 선언을 빼는 시험 pass 정의와 LUT 손 모음 이름, 그 판이 낼 #error 문구다.
constexpr char OmitNoiseTexturesDefine[] = "MATERIAL_TEST_OMIT_NOISE_TEXTURES";
constexpr StringView NoiseHandMaterial = "Noise";
// 기울기를 직접 계산하는 판의 pass 정의다(7.9절).
constexpr char AnalyticDerivativesDefine[] = "MATERIAL_ANALYTIC_DERIVATIVES";
// mip을 강제하는 판의 pass 정의(MaterialTexture.rsh)와, 그 판을 컴파일할 원문이 부르는 함수 이름의
// 앞부분이다(TextureStreaming 5.8.1절).
constexpr char ForcedMipDefine[] = "MATERIAL_FORCE_TEXTURE_MIP";
constexpr StringView ResidentMipFunctions = "MaterialResidentTexture";
// dynamic parameter 노드 번호의 개수다(UE ParameterIndex 0–3).
constexpr uint32 DynamicParameterNodeCount = 4;
constexpr StringView NoiseTexturesErrorText = "supplies the view without them";
// 형식마다 진단을 찍는 실패 job 수다.
constexpr usize FailureReportLimit = 8;
// sink 하나가 받는 출력 수 상한이다(Operator 연산 전부를 받는다).
constexpr usize MaxSinkInputs = 128;
// probe 스칼라 파라미터의 기본값이다(0·1이 아닌 값 — 특수값 접기를 피한다).
constexpr float ProbeDefaultValue = 0.37f;
// ColorRamp 시험 커브의 빨강 키 수(float4 묶음 하나 + 나머지 구간)와 키 간격·값 모양(값은 주기
// 셋으로 오르내린다)이다.
constexpr usize CorpusCurveRedKeys = 6;
constexpr float CorpusCurveKeySpacing = 0.2f;
constexpr usize CorpusCurveValuePeriod = 3;
constexpr float CorpusCurveValueStep = 0.4f;
constexpr float CorpusCurveGreenValue = 0.5f;
// 형 조사용 첫 번역의 sink 본문이다.
constexpr StringView ProvisionalSinkCode = "return 0.0;";

// Operator·ViewProperty 값 수다(MathNodeEnums·ConstantsNodeEnums의 마지막 값 + 1).
constexpr uint8 OperatorKindCount = static_cast<uint8>(OperatorKind::Smoothstep) + 1;
constexpr uint8 ExposedViewPropertyCount = static_cast<uint8>(ExposedViewProperty::NearPlane) + 1;
// 시험 입력 모양이 없는 Operator 연산이다(7.8절 — 행렬 입력, LWC 타일은 NotYetLowered).
constexpr OperatorKind OperatorKindsWithoutTestInputs[] = {
    OperatorKind::LWCTile, OperatorKind::Transpose, OperatorKind::MatrixMultiply};
// Operator 시험 노드의 입력 수다(셋째 입력이 필요한 Clamp·Lerp·Select·Smoothstep까지).
constexpr usize OperatorTestInputs = 3;
constexpr StringView OperatorInputKeys[OperatorTestInputs] = {"A", "B", "C"};

// 시험 텍스처·커브 id다.
constexpr Guid CorpusBrickId{0x434f5250ull, 1};
constexpr Guid CorpusSkyId{0x434f5250ull, 2};
constexpr Guid CorpusCurveId{0x434f5250ull, 3};
constexpr Guid CorpusAtlasId{0x434f5250ull, 4};
constexpr Guid CorpusVolumeId{0x434f5250ull, 5};
constexpr Guid CorpusArrayId{0x434f5250ull, 6};
constexpr Guid CorpusSolidId{0x434f5250ull, 7};
constexpr uint64 CorpusGroundIdHigh = 0x434f5247ull;
// 가상 텍스처 내용 종류의 수다.
constexpr uint8 CorpusGroundContents = static_cast<uint8>(VirtualTextureContent::Displacement) + 1;
// atlas 행 목록이다(ColorRamp 커브가 행 1 — CurveAtlasRowParameter가 찾는다).
const Guid CorpusAtlasRows[] = {Guid{}, CorpusCurveId};
// 시험 probe 파라미터 id의 상위 값이다("PROB").
constexpr uint64 ProbeIdHigh = 0x50524f42ull;

MaterialTextureFacts CorpusFacts(Guid asset, IrTextureKind kind) noexcept {
    MaterialTextureFacts facts;
    facts.asset = asset;
    facts.kind = kind;
    return facts;
}

const MaterialTextureFacts CorpusTextures[] = {
    CorpusFacts(CorpusBrickId, IrTextureKind::Texture2D),
    CorpusFacts(CorpusSkyId, IrTextureKind::TextureCube),
    CorpusFacts(CorpusAtlasId, IrTextureKind::Texture2D),
    CorpusFacts(CorpusArrayId, IrTextureKind::Texture2DArray),
    CorpusFacts(CorpusSolidId, IrTextureKind::Texture3D)};

// 축마다 주소 모드가 다른 sparse volume texture다.
const MaterialSparseVolumeTextureFacts CorpusVolumes[] = {
    {CorpusVolumeId, {TextureAddress::Clamp, TextureAddress::Wrap, TextureAddress::Mirror}}};

// 내용 종류마다 하나씩 있는 런타임 가상 텍스처와, 마지막의 adaptive인 것 하나다.
struct CorpusGroundFacts {
    CorpusGroundFacts() noexcept {
        for (uint8 content = 0; content < CorpusGroundContents; ++content) {
            facts[content].asset = Guid{CorpusGroundIdHigh, content};
            facts[content].content = static_cast<VirtualTextureContent>(content);
        }

        MaterialVirtualTextureFacts& adaptive = facts[CorpusGroundContents];
        adaptive.asset = Guid{CorpusGroundIdHigh, CorpusGroundContents};
        adaptive.content = VirtualTextureContent::BaseColorNormalRoughness;
        adaptive.isAdaptive = true;
    }

    MaterialVirtualTextureFacts facts[CorpusGroundContents + 1];
};

const CorpusGroundFacts CorpusGrounds;

// ColorRamp 커브 하나와 atlas 하나를 공급하는 provider다.
class CorpusSources final : public MaterialSourceProvider {
public:
    explicit CorpusSources(const MaterialColorCurveSnapshot& curve) noexcept : curve_(curve) {
    }

    const MaterialGraphSnapshot* FindFunction(Guid) const noexcept override {
        return nullptr;
    }

    const MaterialGraphSnapshot* FindMaterial(Guid) const noexcept override {
        return nullptr;
    }

    const MaterialColorCurveSnapshot* FindColorCurve(Guid asset) const noexcept override {
        return asset == CorpusCurveId ? &curve_ : nullptr;
    }

    const MaterialCurveAtlasSnapshot* FindCurveAtlas(Guid asset) const noexcept override {
        return asset == CorpusAtlasId ? &atlas_ : nullptr;
    }

private:
    const MaterialColorCurveSnapshot& curve_;
    MaterialCurveAtlasSnapshot atlas_{CorpusAtlasRows};
};

usize CountLines(StringView text) noexcept {
    usize lines = 0;
    for (usize at = 0; at < text.ByteCount(); ++at) {
        lines += text.Data()[at] == '\n' ? 1 : 0;
    }

    return lines;
}

// 그래프 입력 값이다(7.8절 probe). 픽셀이면 보간기를 거친 픽셀 값(그래프마다 Float4 하나)에
// 입력마다 다른 스칼라 파라미터를 더하고, 아니면 파라미터만(uniform)이다. 파라미터만이면 노드
// 연산이 상수 식 프로그램으로 올라가 픽셀 셰이더에 남지 않는다(6.10절).
class ProbeSource {
public:
    ProbeSource(GraphFixture& fixture, bool pixel) noexcept : fixture_(fixture), pixel_(pixel) {
    }

    // width 성분 값이다.
    Guid Add(uint8 width) noexcept {
        const Guid uniform = AddParameters(width);
        if (!pixel_) {
            return uniform;
        }

        if (!hasBase_) {
            base_ = fixture_.Add("Material.VertexInterpolator");
            fixture_.Connect(AddParameters(4), "Result", base_, "Input");
            hasBase_ = true;
        }

        ComponentMaskProperties mask;
        mask.r = true;
        mask.g = width > 1;
        mask.b = width > 2;
        mask.a = width > 3;
        const Guid masked = fixture_.Add("Material.ComponentMask", fixture_.env.Save(mask));
        fixture_.Connect(base_, "PS", masked, "Input");
        const Guid sum = fixture_.Add("Material.Add");
        fixture_.Connect(masked, "Result", sum, "A");
        fixture_.Connect(uniform, "Result", sum, "B");
        return sum;
    }

private:
    // 스칼라 파라미터 width개를 Append로 잇는다(번역기도 하위 컴파일러도 접지 못한다).
    Guid AddParameters(uint8 width) noexcept {
        Guid value = AddParameter();
        for (uint8 component = 1; component < width; ++component) {
            const Guid append = fixture_.Add("Material.Append");
            fixture_.Connect(value, "Result", append, "A");
            fixture_.Connect(AddParameter(), "Result", append, "B");
            value = append;
        }

        return value;
    }

    Guid AddParameter() noexcept {
        ScalarParameterProperties properties;
        const uint64 serial = ++fixture_.nextId;
        StringBuilder<> name(fixture_.env.allocator);
        name << "Probe" << serial;
        properties.parameterName = fixture_.env.Intern(name.View());
        properties.parameterId = Guid{ProbeIdHigh, serial};
        properties.defaultValue = ProbeDefaultValue;
        return fixture_.Add("Material.ScalarParameter", fixture_.env.Save(properties));
    }

    GraphFixture& fixture_;
    bool pixel_;
    bool hasBase_ = false;
    Guid base_{};
};

Guid AddTextureObject(GraphFixture& fixture, Guid asset) noexcept {
    TextureObjectProperties object;
    object.texture.assetId = AssetId{asset};
    return fixture.Add("Material.TextureObject", fixture.env.Save(object));
}

Guid AddSparseVolumeObject(GraphFixture& fixture) noexcept {
    SparseVolumeTextureObjectProperties object;
    object.sparseVolumeTexture.assetId = AssetId{CorpusVolumeId};
    return fixture.Add("Material.SparseVolumeTextureObject", fixture.env.Save(object));
}

// 핀 타입에 맞는 시험 값을 잇는다(잇지 못하는 타입이면 false).
bool ConnectProbe(GraphFixture& fixture, ProbeSource& probes, Guid node,
                  const MaterialPinDefinition& pin) noexcept {
    switch (pin.type) {
    case MaterialPinType::Numeric:
    case MaterialPinType::Any:
    case MaterialPinType::Float1:
        fixture.Connect(probes.Add(1), "Result", node, pin.key);
        return true;
    case MaterialPinType::Float2:
        fixture.Connect(probes.Add(2), "Result", node, pin.key);
        return true;
    case MaterialPinType::Float3:
        fixture.Connect(probes.Add(3), "Result", node, pin.key);
        return true;
    case MaterialPinType::Float4:
        fixture.Connect(probes.Add(4), "Result", node, pin.key);
        return true;
    case MaterialPinType::Texture2D:
    case MaterialPinType::TextureAny:
        fixture.Connect(AddTextureObject(fixture, CorpusBrickId), "Result", node, pin.key);
        return true;
    case MaterialPinType::TextureCube:
        fixture.Connect(AddTextureObject(fixture, CorpusSkyId), "Result", node, pin.key);
        return true;
    case MaterialPinType::SparseVolumeTexture:
        fixture.Connect(AddSparseVolumeObject(fixture), "Result", node, pin.key);
        return true;
    default:
        return false;
    }
}

// sink가 받는 출력 목록이다.
class SinkList {
public:
    // node의 출력 pin을 더한다. Numeric·Any는 ComponentMask R을 거치고, 행렬·표면·속성 집합·shading
    // model·정적·자원 없는 타입은 받지 않는다(Custom 인자가 될 수 없다). 받으면 true.
    bool Add(GraphFixture& fixture, Guid node, StringView pin, MaterialPinType type) noexcept {
        switch (type) {
        case MaterialPinType::Numeric:
        case MaterialPinType::Any: {
            ComponentMaskProperties red;
            red.r = true;
            const Guid mask = fixture.Add("Material.ComponentMask", fixture.env.Save(red));
            fixture.Connect(node, pin, mask, "Input");
            return Push(mask, "Result");
        }

        case MaterialPinType::Float1:
        case MaterialPinType::Float2:
        case MaterialPinType::Float3:
        case MaterialPinType::Float4:
        case MaterialPinType::Int1:
        case MaterialPinType::Int2:
        case MaterialPinType::Int3:
        case MaterialPinType::Int4:
        case MaterialPinType::UInt1:
        case MaterialPinType::UInt2:
        case MaterialPinType::UInt3:
        case MaterialPinType::UInt4:
        case MaterialPinType::Bool:
        case MaterialPinType::Double1:
        case MaterialPinType::Double2:
        case MaterialPinType::Double3:
        case MaterialPinType::Double4:
        case MaterialPinType::Texture2D:
        case MaterialPinType::Texture2DArray:
        case MaterialPinType::TextureCube:
        case MaterialPinType::TextureCubeArray:
        case MaterialPinType::Texture3D:
            return Push(node, pin);
        default:
            return false;
        }
    }

    // Custom sink를 더해 목록을 모두 잇고 결과를 AO(픽셀) 또는 WPO(정점)에 낸다.
    // pixelPin은 픽셀 단계의 값을 받을 출력 핀이다.
    Guid Connect(GraphFixture& fixture, StringView code, bool vertex,
                 StringView pixelPin = StringView("AmbientOcclusion"),
                 Guid pixelNode = OutputNodeId) const noexcept {
        CustomHlslProperties properties(fixture.env.allocator);
        (void)properties.code.TryAssign(code);
        (void)properties.description.TryAssign("Sink");
        properties.outputType = vertex ? CustomOutputType::Float3 : CustomOutputType::Float1;
        for (usize index = 0; index < count_; ++index) {
            StringBuilder<> name(fixture.env.allocator);
            name << "O" << index;
            CustomInput input;
            input.inputName = fixture.env.Intern(name.View());
            (void)properties.inputs.TryPushBack(input);
        }

        const Guid sink = fixture.Add("Material.CustomHlsl", fixture.env.Save(properties));
        for (usize index = 0; index < count_; ++index) {
            StringBuilder<> name(fixture.env.allocator);
            name << "O" << index;
            fixture.Connect(items_[index].node, items_[index].pin, sink, name.View());
        }

        fixture.Connect(sink, "Result", vertex ? OutputNodeId : pixelNode,
                        vertex ? StringView("WorldPositionOffset") : pixelPin);
        return sink;
    }

    usize Count() const noexcept {
        return count_;
    }

    // 목록이 상한을 넘었는가(넘은 출력은 버렸다 — 시험 구성 오류).
    bool Overflowed() const noexcept {
        return overflowed_;
    }

private:
    struct Item {
        Guid node;
        StringView pin;
    };

    bool Push(Guid node, StringView pin) noexcept {
        if (count_ == MaxSinkInputs) {
            overflowed_ = true;
            return false;
        }

        items_[count_++] = Item{node, pin};
        return true;
    }

    Item items_[MaxSinkInputs]{};
    usize count_ = 0;
    bool overflowed_ = false;
};

// sink 본문을 번역된 인자 형으로 만든다(7.8절 — 인자를 모두 읽어 하위 컴파일러가 계산을 지우지
// 않게): 수는 첫 성분(정수·Bool은 Custom이 float로 넘긴다), Double은 낮춘 첫 성분, 텍스처는 가운데
// 샘플링이다.
Result<void> AppendSinkCode(const IrCustomTable& table, const IrCustomFunction& function,
                            StringBuilder<>& out) noexcept {
    out << "float total = 0.0;\n";
    for (const IrCustomItem& argument : table.Arguments(function)) {
        const StringView name = table.Text(argument.name);
        const IrType type = argument.type;
        out << "total += ";
        if (type.IsTexture()) {
            StringView coordinate;
            switch (type.texture) {
            case IrTextureKind::Texture2D:
                coordinate = "float2(0.5, 0.5)";
                break;
            case IrTextureKind::TextureCube:
            case IrTextureKind::Texture2DArray:
            case IrTextureKind::Texture3D:
                coordinate = "float3(0.5, 0.5, 0.5)";
                break;
            case IrTextureKind::TextureCubeArray:
                coordinate = "float4(0.5, 0.5, 0.5, 0.0)";
                break;
            default:
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            out << name << ".SampleLevel(" << name << "Sampler, " << coordinate << ", 0.0).r";
        } else if (type.scalar == IrScalar::Double) {
            out << "MaterialDoubleDemote(" << name << ")" << (type.components > 1 ? ".x" : "");
        } else {
            out << name << (type.components > 1 ? ".x" : "");
        }

        out << ";\n";
    }

    // 반환 형은 sink의 출력 형이다(픽셀 Float1 → AO, 정점 Float3 → WPO).
    out << (function.returnType.components == 3 ? "return total.xxx;" : "return total;");
    return out.Status();
}

// 모음 그래프 만들기다. sink 본문 code로 그래프를 만들고 sink가 있으면 그 id를 sink에 쓴다(같은
// 만들기는 같은 id를 낸다 — fixture id는 순서대로다).
class CorpusRecipe {
public:
    virtual bool Build(GraphFixture& fixture, StringView code, Guid& sink,
                       bool& hasSink) const noexcept = 0;

protected:
    ~CorpusRecipe() = default;
};

// 모음 항목 하나다(생성 원문은 job이 가리키므로 컴파일이 끝날 때까지 산다).
struct CorpusMaterial {
    explicit CorpusMaterial(Allocator& allocator) noexcept
        : name(allocator), source(allocator), supplied(allocator) {
    }

    String name;
    MaterialGeneratedSource source;
    // 공급 전부 퍼뮤테이션 원문이다(pass 함수 stub + 생성 원문).
    String supplied;
    // 정점 엔트리도 컴파일하는가(손 모음·정점 판 노드).
    bool vertex = false;
    // 런타임 가상 텍스처를 읽는 원문인가. 쿠킹은 pixelStorage가 없는 형식에 이런 원문을 만들지
    // 않는다(MakeMaterialTranslationTarget).
    bool virtualTextures = false;
};

// 모음에 더한 결과다.
enum class CorpusOutcome : uint8 {
    Added,
    // 이미 더한 같은 원문이다(필수 입력만 이은 판이 전부 이은 판과 같을 때).
    Duplicate,
    // 번역 진단으로 실패했다(firstDiagnostic).
    NotTranslated,
    // 번역기 하드 실패·생성 실패·할당 실패다(시험 실패).
    Broken
};

// 모음 만들기 상태다.
struct Corpus {
    Corpus(TranslatorEnv& env, const MaterialSourceProvider& sources) noexcept
        : env(env), sources(sources), materials(env.allocator), firstDiagnostic(env.allocator) {
    }

    // 번역한다. 진단으로 실패하면 false(첫 진단을 firstDiagnostic에, NotYetLowered면 notLowered),
    // 번역기 하드 실패면 false와 broken이다.
    bool Translate(GraphFixture& fixture, const MaterialTraitsDesc& traits, StringView name,
                   MaterialTranslation& out) noexcept {
        MaterialTranslationInput input{fixture.document, env.catalog, env.names,
                                       traits,           TestAssetId, target};
        input.textures = CorpusTextures;
        input.sparseVolumeTextures = CorpusVolumes;
        input.virtualTextures = CorpusGrounds.facts;
        input.sources = &sources;
        firstDiagnostic.Clear();
        if (!fixture.ready || !TranslateMaterial(env.allocator, input, out).IsOk()) {
            printf("translator hard failure in %.*s\n", static_cast<int>(name.ByteCount()),
                   name.Data());
            broken = true;
            return false;
        }

        if (out.succeeded) {
            return true;
        }

        for (const nodegraph::GraphDiagnostic& diagnostic : out.diagnostics.items) {
            if (firstDiagnostic.IsEmpty()) {
                (void)firstDiagnostic.TryAssign(diagnostic.message.View());
            }

            if (diagnostic.code == ToDiagnosticCode(MaterialDiagnosticCode::NotYetLowered)) {
                printf("NotYetLowered in %.*s: %.*s\n", static_cast<int>(name.ByteCount()),
                       name.Data(), static_cast<int>(diagnostic.message.View().ByteCount()),
                       diagnostic.message.View().Data());
                notLowered = true;
            }
        }

        return false;
    }

    // recipe를 번역·생성해 name으로 더한다. sink가 있으면 임시 본문으로 한 번 번역해 인자 형을 읽고
    // 그 형의 본문으로 다시 만든다. sameAs와 원문이 같으면 Duplicate다.
    CorpusOutcome Add(const CorpusRecipe& recipe, StringView name, const MaterialTraitsDesc& traits,
                      bool vertex, const CorpusMaterial* sameAs) noexcept {
        StringBuilder<> code(env.allocator);
        {
            GraphFixture probe(env);
            Guid sink{};
            bool hasSink = false;
            // 만들지 못하면(sink가 읽을 출력이 없거나 핀이 없다) 번역하지 않은 것으로 센다.
            if (!recipe.Build(probe, ProvisionalSinkCode, sink, hasSink)) {
                (void)firstDiagnostic.TryAssign("test graph has no output the sink can read");
                return CorpusOutcome::NotTranslated;
            }

            MaterialTranslation out(env.allocator);
            if (!Translate(probe, traits, name, out)) {
                return broken ? CorpusOutcome::Broken : CorpusOutcome::NotTranslated;
            }

            const IrCustomTable& table = out.module.CustomFunctions();
            for (const IrCustomFunction& function : table.Functions()) {
                if (hasSink && function.node == sink && code.View().IsEmpty()) {
                    if (!AppendSinkCode(table, function, code)) {
                        broken = true;
                        return CorpusOutcome::Broken;
                    }
                }
            }

            // sink 함수가 없으면 본문을 형으로 만들 수 없다(임시 본문은 계산을 지운다 — 7.8절).
            if (hasSink && code.View().IsEmpty()) {
                printf("sink function missing in %.*s\n", static_cast<int>(name.ByteCount()),
                       name.Data());
                broken = true;
                return CorpusOutcome::Broken;
            }
        }

        GraphFixture fixture(env);
        Guid sink{};
        bool hasSink = false;
        const StringView body = code.View();
        MaterialTranslation out(env.allocator);
        if (!recipe.Build(fixture, body, sink, hasSink) || !Translate(fixture, traits, name, out)) {
            // 첫 번역이 된 그래프는 본문만 다르므로 두 번째 실패는 시험 구성 오류다.
            broken = true;
            return CorpusOutcome::Broken;
        }

        auto material = UniquePtr<CorpusMaterial>::TryMake(env.allocator, env.allocator);
        if (!material || !material.Value()->name.TryAssign(name)) {
            broken = true;
            return CorpusOutcome::Broken;
        }

        CorpusMaterial& item = *material.Value();
        item.vertex = vertex;
        item.virtualTextures = target.runtimeVirtualTextures;
        if (!WriteMaterialSource(env.allocator, out.module, traits, TestAssetId, MainGraphId,
                                 item.source)
                 .IsOk() ||
            !item.source.succeeded) {
            printf("generation failed for %.*s\n", static_cast<int>(name.ByteCount()), name.Data());
            for (const nodegraph::GraphDiagnostic& diagnostic : item.source.diagnostics.items) {
                printf("    %.*s\n", static_cast<int>(diagnostic.message.View().ByteCount()),
                       diagnostic.message.View().Data());
            }

            broken = true;
            return CorpusOutcome::Broken;
        }

        if (sameAs != nullptr && sameAs->source.text.View() == item.source.text.View()) {
            return CorpusOutcome::Duplicate;
        }

        if (!item.supplied.TryAssign(stubs) || !item.supplied.TryAppend(item.source.text.View()) ||
            !materials.TryPushBack(Move(material.Value()))) {
            broken = true;
            return CorpusOutcome::Broken;
        }

        return CorpusOutcome::Added;
    }

    TranslatorEnv& env;
    const MaterialSourceProvider& sources;
    // 번역 대상이다(다층 저장 손 모음만 바꾼다).
    MaterialTranslationTarget target;
    // 공급 전부 퍼뮤테이션 stub 원문이다.
    StringView stubs;
    Array<UniquePtr<CorpusMaterial>> materials;
    // 마지막 번역 실패의 첫 진단이다.
    String firstDiagnostic;
    bool notLowered = false;
    bool broken = false;
};

// 노드 하나의 모음 그래프다(allInputs면 수·텍스처 입력 전부, 아니면 필수 입력만; vertex면 sink를
// WPO에 잇고 uniform probe).
class NodeRecipe final : public CorpusRecipe {
public:
    NodeRecipe(const MaterialNodeDefinition& definition, bool allInputs, bool vertex) noexcept
        : definition_(definition), allInputs_(allInputs), vertex_(vertex) {
    }

    bool Build(GraphFixture& fixture, StringView code, Guid& sink,
               bool& hasSink) const noexcept override {
        ProbeSource probes(fixture, !vertex_);
        const Guid node = fixture.Add(definition_.type);
        SinkList outputs;
        for (const MaterialPinDefinition& pin : definition_.pins) {
            if (pin.direction == nodegraph::PinDirection::Output) {
                (void)outputs.Add(fixture, node, pin.key, pin.type);
                continue;
            }

            if (allInputs_ || HasPinFlag(pin.flags, MaterialPinFlags::Required)) {
                (void)ConnectProbe(fixture, probes, node, pin);
            }
        }

        if (outputs.Count() == 0 || outputs.Overflowed()) {
            return false;
        }

        sink = outputs.Connect(fixture, code, vertex_);
        hasSink = true;
        return fixture.ready;
    }

private:
    const MaterialNodeDefinition& definition_;
    bool allInputs_;
    bool vertex_;
};

// 노드 모음이 다루지 않는 노드다(sink 자체·에셋 그래프 펼침은 손 모음·다른 시험이 본다).
bool IsCorpusExcluded(StringView type) noexcept {
    const StringView excluded[] = {"Material.CustomHlsl", "Material.FunctionCall",
                                   "Material.FunctionOutput", "Material.LayerOutput",
                                   "Material.MaterialSample"};
    for (StringView name : excluded) {
        if (type == name) {
            return true;
        }
    }

    return false;
}

// 노드 모음의 traits다. AbsorptionMedium 출력은 IOR 굴절 방식을 요구한다(6.8절 "머티리얼 설정
// 규칙").
MaterialTraitsDesc CorpusNodeTraits(StringView type) noexcept {
    MaterialTraitsDesc traits = Traits();
    if (type == StringView("Material.AbsorptionMediumOutput")) {
        traits.refractionMethod = RefractionMethod::IndexOfRefraction;
    }

    return traits;
}

// 함수 하나로 만드는 손 모음 그래프다.
class HandRecipe final : public CorpusRecipe {
public:
    using BuildFunction = bool (*)(GraphFixture&, StringView, Guid&, bool&, const void*) noexcept;

    HandRecipe(BuildFunction build, const void* state = nullptr) noexcept
        : build_(build), state_(state) {
    }

    bool Build(GraphFixture& fixture, StringView code, Guid& sink,
               bool& hasSink) const noexcept override {
        return build_(fixture, code, sink, hasSink, state_) && fixture.ready;
    }

private:
    BuildFunction build_;
    const void* state_;
};

bool BuildDefaultSurface(GraphFixture&, StringView, Guid&, bool&, const void*) noexcept {
    return true;
}

// 7.7절 Math 골든 그래프(골든 시험과 같은 모양)다. 입력은 TexCoord 0 R + probe다(정점·픽셀 둘 다
// 실행 값 — uniform이면 cos·Append가 상수 식 프로그램으로 올라가고, WPO가 있어 보간기는 못 쓴다).
bool BuildMathGolden(GraphFixture& fixture, StringView, Guid&, bool&, const void*) noexcept {
    ProbeSource uniform(fixture, false);
    ComponentMaskProperties red;
    red.r = true;
    const Guid coordinate = fixture.Add("Material.ComponentMask", fixture.env.Save(red));
    fixture.Connect(fixture.Add("Material.TextureCoordinate"), "Result", coordinate, "Input");
    const Guid wave = fixture.Add("Material.Add");
    fixture.Connect(coordinate, "Result", wave, "A");
    fixture.Connect(uniform.Add(1), "Result", wave, "B");
    BuildMathGraph(fixture, wave);
    return true;
}

// 정점 결과: WPO(이전 프레임 판도)·customized UV 0(픽셀 TexCoord 0이 읽는다)·보간기다.
bool BuildVertexResults(GraphFixture& fixture, StringView, Guid&, bool&, const void*) noexcept {
    ProbeSource uniform(fixture, false);
    const Guid offset = fixture.Add("Material.Add");
    fixture.Connect(uniform.Add(3), "Result", offset, "A");
    fixture.Connect(fixture.Add("Material.WorldPosition"), "XYZ", offset, "B");
    fixture.Connect(offset, "Result", OutputNodeId, "WorldPositionOffset");
    fixture.Connect(uniform.Add(2), "Result", OutputNodeId, "CustomizedUv0");
    ComponentMaskProperties red;
    red.r = true;
    const Guid uv = fixture.Add("Material.ComponentMask", fixture.env.Save(red));
    fixture.Connect(fixture.Add("Material.TextureCoordinate"), "Result", uv, "Input");
    fixture.Connect(uv, "Result", OutputNodeId, "PixelDepthOffset");
    const Guid interpolator = fixture.Add("Material.VertexInterpolator");
    fixture.Connect(offset, "Result", interpolator, "Input");
    const Guid mask = fixture.Add("Material.ComponentMask", fixture.env.Save(red));
    fixture.Connect(interpolator, "PS", mask, "Input");
    fixture.Connect(mask, "Result", OutputNodeId, "AmbientOcclusion");
    return true;
}

// Custom HLSL(벡터·텍스처·Double 인자, 추가 출력, 정의 — WPO와 AO에서 정점·픽셀 두 판). 코드가
// 지역 변수 c를 쓰고 문맥을 Parameters로 읽는다.
bool BuildCustom(GraphFixture& fixture, StringView, Guid&, bool&, const void*) noexcept {
    TranslatorEnv& env = fixture.env;
    CustomHlslProperties properties(env.allocator);
    (void)properties.code.TryAssign("E = float2(A.x, T.SampleLevel(TSampler, A.xy, 0.0).r);\n"
                                    "float3 c = A * CORPUS_SCALE;\n"
                                    "c += MaterialContextTime(Parameters);\n"
                                    "return c + MaterialDoubleDemote(P);");
    (void)properties.description.TryAssign("Corpus");
    properties.outputType = CustomOutputType::Float3;
    const StringView inputs[] = {"A", "T", "P"};
    for (StringView name : inputs) {
        CustomInput input;
        input.inputName = env.Intern(name);
        (void)properties.inputs.TryPushBack(input);
    }

    CustomOutput extra;
    extra.outputName = env.Intern("E");
    extra.outputType = CustomOutputType::Float2;
    (void)properties.additionalOutputs.TryPushBack(extra);
    CustomDefine define(env.allocator);
    (void)define.defineName.TryAssign("CORPUS_SCALE");
    (void)define.defineValue.TryAssign("0.5");
    (void)properties.additionalDefines.TryPushBack(Move(define));
    const Guid custom = fixture.Add("Material.CustomHlsl", env.Save(properties));
    // 정점 판에서 쓰므로 uniform probe에 WorldPosition(정점 값)을 더한다.
    ProbeSource uniform(fixture, false);
    fixture.Connect(uniform.Add(3), "Result", custom, "A");
    fixture.Connect(AddTextureObject(fixture, CorpusBrickId), "Result", custom, "T");
    fixture.Connect(fixture.Add("Material.WorldPosition"), "XYZ", custom, "P");
    fixture.Connect(custom, "Result", OutputNodeId, "WorldPositionOffset");
    ComponentMaskProperties red;
    red.r = true;
    const Guid mask = fixture.Add("Material.ComponentMask", env.Save(red));
    fixture.Connect(custom, "E", mask, "Input");
    fixture.Connect(mask, "Result", OutputNodeId, "AmbientOcclusion");
    return true;
}

// Noise ALU 함수 셋 × quality 1–4, LUT 함수 셋(타일링 둘 — 6.13절 MS2f3), Double 위치(입력 없음 —
// 절대 world 위치), VectorNoise 다섯이다.
bool BuildNoise(GraphFixture& fixture, StringView code, Guid& sink, bool& hasSink,
                const void*) noexcept {
    TranslatorEnv& env = fixture.env;
    ProbeSource probes(fixture, true);
    SinkList outputs;
    const NoiseFunction functions[] = {NoiseFunction::GradientALU, NoiseFunction::ValueALU,
                                       NoiseFunction::VoronoiALU};
    for (NoiseFunction function : functions) {
        for (int32 quality = 1; quality <= 4; ++quality) {
            NoiseProperties properties;
            properties.noiseFunction = function;
            properties.quality = quality;
            properties.tiling = quality == 2;
            const Guid noise = fixture.Add("Material.Noise", env.Save(properties));
            fixture.Connect(probes.Add(3), "Result", noise, "Position");
            (void)outputs.Add(fixture, noise, "Result", MaterialPinType::Float1);
        }
    }

    const NoiseFunction textures[] = {NoiseFunction::SimplexTex, NoiseFunction::GradientTex,
                                      NoiseFunction::GradientTex3D};
    for (NoiseFunction function : textures) {
        for (bool tiling : {false, true}) {
            NoiseProperties properties;
            properties.noiseFunction = function;
            properties.tiling = tiling;
            const Guid noise = fixture.Add("Material.Noise", env.Save(properties));
            fixture.Connect(probes.Add(3), "Result", noise, "Position");
            (void)outputs.Add(fixture, noise, "Result", MaterialPinType::Float1);
        }
    }

    NoiseProperties wide;
    wide.noiseFunction = NoiseFunction::GradientALU;
    (void)outputs.Add(fixture, fixture.Add("Material.Noise", env.Save(wide)), "Result",
                      MaterialPinType::Float1);
    const VectorNoiseFunction vectors[] = {
        VectorNoiseFunction::CellnoiseALU, VectorNoiseFunction::VectorALU,
        VectorNoiseFunction::GradientALU, VectorNoiseFunction::CurlALU,
        VectorNoiseFunction::VoronoiALU};
    for (VectorNoiseFunction function : vectors) {
        VectorNoiseProperties properties;
        properties.noiseFunction = function;
        const Guid noise = fixture.Add("Material.VectorNoise", env.Save(properties));
        fixture.Connect(probes.Add(3), "Result", noise, "Position");
        (void)outputs.Add(fixture, noise, "Result", MaterialPinType::Numeric);
    }

    sink = outputs.Connect(fixture, code, false);
    hasSink = true;
    return !outputs.Overflowed();
}

// ColorRamp 연결 입력(커브 공급)과 텍스처 샘플(자기·공유 샘플러)이다.
bool BuildRampAndTextures(GraphFixture& fixture, StringView code, Guid& sink, bool& hasSink,
                          const void*) noexcept {
    TranslatorEnv& env = fixture.env;
    ProbeSource probes(fixture, true);
    ColorRampProperties ramp;
    ramp.colorCurve.assetId = AssetId{CorpusCurveId};
    const Guid curve = fixture.Add("Material.ColorRamp", env.Save(ramp));
    fixture.Connect(probes.Add(1), "Result", curve, "Input");
    TextureSampleProperties own(env.allocator);
    own.texture.assetId = AssetId{CorpusBrickId};
    const Guid ownSample = fixture.Add("Material.TextureSample", env.Save(own));
    fixture.Connect(probes.Add(2), "Result", ownSample, "Coordinates");
    TextureSampleProperties shared(env.allocator);
    shared.texture.assetId = AssetId{CorpusBrickId};
    shared.samplerSource = SamplerSourceMode::WrapWorldGroupSettings;
    const Guid sharedSample = fixture.Add("Material.TextureSample", env.Save(shared));
    SinkList outputs;
    (void)outputs.Add(fixture, curve, "Result", MaterialPinType::Float4);
    (void)outputs.Add(fixture, ownSample, "RGBA", MaterialPinType::Float4);
    (void)outputs.Add(fixture, sharedSample, "RGBA", MaterialPinType::Float4);
    sink = outputs.Connect(fixture, code, false);
    hasSink = true;
    return true;
}

// 노드가 mip을 정한 표본이다. 종류마다 하나고, 2D는 공유 샘플러로도 읽는다.
bool BuildResidentMips(GraphFixture& fixture, StringView code, Guid& sink, bool& hasSink,
                       const void*) noexcept {
    TranslatorEnv& env = fixture.env;
    ProbeSource probes(fixture, true);
    SinkList outputs;
    const auto add = [&](Guid texture, uint8 components, SamplerSourceMode sampler) noexcept {
        TextureSampleProperties properties(env.allocator);
        properties.texture.assetId = AssetId{texture};
        properties.mipValueMode = TextureMipValueMode::MipLevel;
        properties.samplerSource = sampler;
        const Guid sample = fixture.Add("Material.TextureSample", env.Save(properties));
        fixture.Connect(probes.Add(components), "Result", sample, "Coordinates");
        fixture.Connect(probes.Add(1), "Result", sample, "MipValue");
        (void)outputs.Add(fixture, sample, "RGBA", MaterialPinType::Float4);
    };
    add(CorpusBrickId, 2, SamplerSourceMode::FromTextureAsset);
    add(CorpusBrickId, 2, SamplerSourceMode::WrapWorldGroupSettings);
    add(CorpusArrayId, 3, SamplerSourceMode::FromTextureAsset);
    add(CorpusSolidId, 3, SamplerSourceMode::FromTextureAsset);
    sink = outputs.Connect(fixture, code, false);
    hasSink = true;
    return !outputs.Overflowed();
}

// 볼륨 머티리얼의 2D 표본에 mip bias를 준다(bias를 mip으로 읽는 셰이더가 있다).
bool BuildVolumeMipBias(GraphFixture& fixture, StringView, Guid&, bool&, const void*) noexcept {
    TranslatorEnv& env = fixture.env;
    ProbeSource probes(fixture, true);
    TextureSampleProperties properties(env.allocator);
    properties.texture.assetId = AssetId{CorpusBrickId};
    properties.mipValueMode = TextureMipValueMode::MipBias;
    const Guid sample = fixture.Add("Material.TextureSample", env.Save(properties));
    fixture.Connect(probes.Add(2), "Result", sample, "Coordinates");
    fixture.Connect(probes.Add(1), "Result", sample, "MipValue");
    fixture.Connect(sample, "RGB", OutputNodeId, "SubsurfaceColor");
    return true;
}

// sparse volume texture 표본의 mip 방식 넷과 보통 텍스처를 함께 쓴다(6.14절 7항 — slot 선언이 섞인
// 원문). None은 연결 없는 기본 좌표를 쓴다.
bool BuildSparseVolume(GraphFixture& fixture, StringView code, Guid& sink, bool& hasSink,
                       const void*) noexcept {
    TranslatorEnv& env = fixture.env;
    ProbeSource probes(fixture, true);
    SinkList outputs;
    for (TextureMipValueMode mode :
         {TextureMipValueMode::None, TextureMipValueMode::MipLevel, TextureMipValueMode::MipBias,
          TextureMipValueMode::Derivative}) {
        SparseVolumeTextureSampleProperties properties;
        properties.sparseVolumeTexture.assetId = AssetId{CorpusVolumeId};
        properties.mipValueMode = mode;
        const Guid sample = fixture.Add("Material.SparseVolumeTextureSample", env.Save(properties));
        if (mode != TextureMipValueMode::None) {
            fixture.Connect(probes.Add(3), "Result", sample, "Coordinates");
        }

        if (mode == TextureMipValueMode::Derivative) {
            fixture.Connect(probes.Add(3), "Result", sample, "CoordinatesDX");
            fixture.Connect(probes.Add(3), "Result", sample, "CoordinatesDY");
        } else if (mode != TextureMipValueMode::None) {
            fixture.Connect(probes.Add(1), "Result", sample, "MipValue");
        }

        (void)outputs.Add(fixture, sample, "Attributes A", MaterialPinType::Float4);
        (void)outputs.Add(fixture, sample, "Attributes B", MaterialPinType::Float4);
    }

    TextureSampleProperties flat(env.allocator);
    flat.texture.assetId = AssetId{CorpusBrickId};
    const Guid flatSample = fixture.Add("Material.TextureSample", env.Save(flat));
    (void)outputs.Add(fixture, flatSample, "RGBA", MaterialPinType::Float4);
    sink = outputs.Connect(fixture, code, false);
    hasSink = true;
    return !outputs.Overflowed();
}

// 읽는 내용 종류의 구간이다. 모두 읽으면 텍스처가 스물둘이라 GLES의 열여섯을 넘는다.
struct VirtualTextureRecipeState {
    uint8 begin = 0;
    uint8 end = 0;
};

// 런타임 가상 텍스처를 내용 종류마다 읽어 출력 전부를 모은다(Docs/Design/VirtualTexture 7.6절).
// mip 방식 다섯, 좌표와 세계 위치, 주소 방식 둘, 피드백 켬과 끔이 섞인다. 마지막은 읽은 값으로 다른
// 가상 텍스처의 좌표를 비튼다(이웃 자리에서도 읽는다). state는 VirtualTextureRecipeState다.
bool BuildVirtualTextures(GraphFixture& fixture, StringView code, Guid& sink, bool& hasSink,
                          const void* state) noexcept {
    const VirtualTextureRecipeState& range = *static_cast<const VirtualTextureRecipeState*>(state);
    using Mode = RuntimeVirtualTextureMipValueMode;
    constexpr Mode Modes[] = {Mode::None, Mode::MipLevel, Mode::MipBias, Mode::DerivativeUV,
                              Mode::DerivativeWorld};
    constexpr usize ModeCount = sizeof(Modes) / sizeof(Modes[0]);
    constexpr StringView Outputs[] = {"Specular", "Roughness",    "Normal", "WorldHeight",
                                      "Mask",     "Displacement", "Mask4"};
    ProbeSource probes(fixture, true);
    SinkList outputs;
    Guid previous{};
    for (uint8 content = range.begin; content < range.end; ++content) {
        const Mode mode = Modes[content % ModeCount];
        const bool isLast = content + 1 == range.end;
        RuntimeVirtualTextureSampleProperties properties;
        properties.virtualTexture.assetId = AssetId{Guid{CorpusGroundIdHigh, content}};
        properties.materialType = static_cast<VirtualTextureContent>(content);
        properties.mipValueMode = mode;
        properties.enableFeedback = mode != Mode::MipLevel;
        properties.textureAddressMode = content % 2 == 0 ? RuntimeVirtualTextureAddressMode::Clamp
                                                         : RuntimeVirtualTextureAddressMode::Wrap;
        properties.worldPositionOriginType =
            content % 4 == 2 ? PositionOrigin::CameraRelative : PositionOrigin::Absolute;
        const Guid sample =
            fixture.Add("Material.RuntimeVirtualTextureSample", fixture.env.Save(properties));
        if (isLast) {
            fixture.Connect(previous, "BaseColor", sample, "Coordinates");
        } else if (content % 2 == 1) {
            fixture.Connect(probes.Add(2), "Result", sample, "Coordinates");
        } else if (content != 0) {
            fixture.Connect(probes.Add(3), "Result", sample, "WorldPosition");
        }

        if (mode == Mode::DerivativeUV || mode == Mode::DerivativeWorld) {
            const uint8 width = mode == Mode::DerivativeUV ? 2 : 3;
            fixture.Connect(probes.Add(width), "Result", sample, "DDX");
            fixture.Connect(probes.Add(width), "Result", sample, "DDY");
        } else if (mode != Mode::None) {
            fixture.Connect(probes.Add(1), "Result", sample, "MipValue");
        }

        (void)outputs.Add(fixture, sample, "BaseColor", MaterialPinType::Float3);
        for (StringView output : Outputs) {
            (void)outputs.Add(fixture, sample, output, MaterialPinType::Numeric);
        }

        previous = content == range.begin ? sample : previous;
    }

    sink = outputs.Connect(fixture, code, false);
    hasSink = true;
    return !outputs.Overflowed();
}

// adaptive인 런타임 가상 텍스처 하나를 mip 방식 다섯으로 읽는다(Docs/Design/VirtualTexture 11.4절).
// 좌표와 세계 위치, 주소 방식 둘이 섞이고 마지막은 읽은 값으로 좌표를 비튼다.
bool BuildAdaptiveVirtualTextures(GraphFixture& fixture, StringView code, Guid& sink, bool& hasSink,
                                  const void*) noexcept {
    using Mode = RuntimeVirtualTextureMipValueMode;
    constexpr Mode Modes[] = {Mode::MipBias, Mode::MipLevel, Mode::DerivativeUV,
                              Mode::DerivativeWorld, Mode::None};
    constexpr usize ReadCount = sizeof(Modes) / sizeof(Modes[0]);
    ProbeSource probes(fixture, true);
    SinkList outputs;
    Guid previous{};
    for (usize index = 0; index < ReadCount; ++index) {
        const Mode mode = Modes[index];
        RuntimeVirtualTextureSampleProperties properties;
        properties.virtualTexture.assetId = AssetId{Guid{CorpusGroundIdHigh, CorpusGroundContents}};
        properties.materialType = VirtualTextureContent::BaseColorNormalRoughness;
        properties.adaptive = true;
        properties.mipValueMode = mode;
        properties.textureAddressMode = index % 2 == 0 ? RuntimeVirtualTextureAddressMode::Clamp
                                                       : RuntimeVirtualTextureAddressMode::Wrap;
        const Guid sample =
            fixture.Add("Material.RuntimeVirtualTextureSample", fixture.env.Save(properties));
        if (index + 1 == ReadCount) {
            fixture.Connect(previous, "BaseColor", sample, "Coordinates");
        } else if (index % 2 == 1) {
            fixture.Connect(probes.Add(2), "Result", sample, "Coordinates");
        } else if (index != 0) {
            fixture.Connect(probes.Add(3), "Result", sample, "WorldPosition");
        }

        if (mode == Mode::DerivativeUV || mode == Mode::DerivativeWorld) {
            const uint8 width = mode == Mode::DerivativeUV ? 2 : 3;
            fixture.Connect(probes.Add(width), "Result", sample, "DDX");
            fixture.Connect(probes.Add(width), "Result", sample, "DDY");
        } else if (mode != Mode::None) {
            fixture.Connect(probes.Add(1), "Result", sample, "MipValue");
        }

        (void)outputs.Add(fixture, sample, "BaseColor", MaterialPinType::Float3);
        (void)outputs.Add(fixture, sample, "Normal", MaterialPinType::Float3);
        (void)outputs.Add(fixture, sample, "Roughness", MaterialPinType::Numeric);
        previous = sample;
    }

    sink = outputs.Connect(fixture, code, false);
    hasSink = true;
    return !outputs.Overflowed();
}

// CurveAtlasRowParameter(행 파라미터·실행 값 시간 — 공유 Clamp 샘플)의 출력 전부다.
bool BuildCurveAtlasRow(GraphFixture& fixture, StringView code, Guid& sink, bool& hasSink,
                        const void*) noexcept {
    ProbeSource probes(fixture, true);
    CurveAtlasRowParameterProperties properties;
    properties.parameterName = fixture.env.Intern("AtlasRow");
    properties.parameterId = Guid{ProbeIdHigh, ++fixture.nextId};
    properties.curve.assetId = AssetId{CorpusCurveId};
    properties.atlas.assetId = AssetId{CorpusAtlasId};
    const Guid row = fixture.Add("Material.CurveAtlasRowParameter", fixture.env.Save(properties));
    fixture.Connect(probes.Add(1), "Result", row, "InputTime");
    SinkList outputs;
    (void)outputs.Add(fixture, row, "Result", MaterialPinType::Float3);
    const StringView channels[] = {"R", "G", "B", "A"};
    for (StringView key : channels) {
        (void)outputs.Add(fixture, row, key, MaterialPinType::Float1);
    }

    sink = outputs.Connect(fixture, code, false);
    hasSink = true;
    return true;
}

// Operator 연산 하나의 입력 모양이다(번역되는 첫 모양을 고른다).
enum class OperatorInputs : uint8 {
    // 실수 Float3 셋.
    Float = 0,
    // 부호 없는 정수 스칼라 셋(비트 연산).
    UInt = 1,
    // Bool 셋(논리 연산 — 실행 값 비교 결과).
    Bool = 2,
    // 번역되는 모양이 없다.
    None = 3
};

// Operator 그래프 상태다(연산마다 입력 모양 — 하나만 시험하면 only).
struct OperatorPlan {
    OperatorInputs inputs[OperatorKindCount]{};
    bool single = false;
    uint8 only = 0;
};

Guid AddOperator(GraphFixture& fixture, ProbeSource& probes, OperatorKind kind,
                 OperatorInputs inputs) noexcept {
    OperatorProperties properties(fixture.env.allocator);
    properties.operatorKind = kind;
    for (usize index = 0; index < OperatorTestInputs; ++index) {
        (void)properties.dynamicInputs.TryPushBack(OperatorInput{});
    }

    const Guid node = fixture.Add("Material.Operator", fixture.env.Save(properties));
    for (StringView key : OperatorInputKeys) {
        if (inputs == OperatorInputs::UInt) {
            const Guid toUInt = fixture.Add("Material.FloatToUInt");
            fixture.Connect(probes.Add(1), "Result", toUInt, "Input");
            fixture.Connect(toUInt, "Result", node, key);
        } else if (inputs == OperatorInputs::Bool) {
            OperatorProperties less(fixture.env.allocator);
            less.operatorKind = OperatorKind::LessThan;
            (void)less.dynamicInputs.TryPushBack(OperatorInput{});
            (void)less.dynamicInputs.TryPushBack(OperatorInput{});
            const Guid test = fixture.Add("Material.Operator", fixture.env.Save(less));
            fixture.Connect(probes.Add(1), "Result", test, "A");
            fixture.Connect(probes.Add(1), "Result", test, "B");
            fixture.Connect(test, "Result", node, key);
        } else {
            fixture.Connect(probes.Add(3), "Result", node, key);
        }
    }

    return node;
}

// Operator 연산 전부(번역되는 모양이 있는 것)를 sink 하나로 모은다.
bool BuildOperators(GraphFixture& fixture, StringView code, Guid& sink, bool& hasSink,
                    const void* state) noexcept {
    const OperatorPlan& plan = *static_cast<const OperatorPlan*>(state);
    ProbeSource probes(fixture, true);
    SinkList outputs;
    for (uint8 kind = 0; kind < OperatorKindCount; ++kind) {
        if ((plan.single && kind != plan.only) || plan.inputs[kind] == OperatorInputs::None) {
            continue;
        }

        const Guid node =
            AddOperator(fixture, probes, static_cast<OperatorKind>(kind), plan.inputs[kind]);
        (void)outputs.Add(fixture, node, "Result", MaterialPinType::Numeric);
    }

    sink = outputs.Connect(fixture, code, false);
    hasSink = true;
    return outputs.Count() > 0 && !outputs.Overflowed();
}

// ViewProperty 속성 전부의 Property·InvProperty다.
bool BuildViewProperties(GraphFixture& fixture, StringView code, Guid& sink, bool& hasSink,
                         const void*) noexcept {
    SinkList outputs;
    for (uint8 property = 0; property < ExposedViewPropertyCount; ++property) {
        ViewPropertyProperties properties;
        properties.property = static_cast<ExposedViewProperty>(property);
        const Guid node = fixture.Add("Material.ViewProperty", fixture.env.Save(properties));
        (void)outputs.Add(fixture, node, "Property", MaterialPinType::Numeric);
        (void)outputs.Add(fixture, node, "InvProperty", MaterialPinType::Numeric);
    }

    sink = outputs.Connect(fixture, code, false);
    hasSink = true;
    return !outputs.Overflowed();
}

// custom 출력 BentNormal(시험 pass가 EvaluateMaterialCustomOutput_BentNormal0을 부른다)이다.
bool BuildBentNormal(GraphFixture& fixture, StringView, Guid&, bool&, const void*) noexcept {
    ProbeSource probes(fixture, true);
    const Guid output = fixture.Add("Material.BentNormalOutput");
    fixture.Connect(probes.Add(3), "Result", output, "Input");
    return true;
}

// slab 하나다. features면 단어를 쓰는 기능을 모두 켠다.
Guid AddCorpusSlab(GraphFixture& fixture, ProbeSource& probes, bool features) noexcept {
    const Guid slab = fixture.Add("Material.SurfaceSlab");
    fixture.Connect(probes.Add(3), "Result", slab, "DiffuseAlbedo");
    fixture.Connect(probes.Add(1), "Result", slab, "Roughness");
    if (features) {
        const StringView colors[] = {"F0", "F90", "SSSMFP", "EmissiveColor", "FuzzColor", "Normal"};
        for (StringView key : colors) {
            fixture.Connect(probes.Add(3), "Result", slab, key);
        }

        const StringView scalars[] = {"Anisotropy", "SecondRoughness", "SecondRoughnessWeight",
                                      "FuzzAmount", "FuzzRoughness"};
        for (StringView key : scalars) {
            fixture.Connect(probes.Add(1), "Result", slab, key);
        }
    }

    return slab;
}

// closure 여럿을 연산 넷(가로·세로·더하기·무게)으로 이은 표면이다(LayeredSurface 8.9절).
bool BuildLayeredClosures(GraphFixture& fixture, StringView, Guid&, bool&, const void*) noexcept {
    ProbeSource probes(fixture, true);
    const Guid layer = fixture.Add("Material.SurfaceVerticalLayer");
    fixture.Connect(AddCorpusSlab(fixture, probes, true), "Result", layer, "Top");
    fixture.Connect(AddCorpusSlab(fixture, probes, true), "Result", layer, "Base");
    fixture.Connect(probes.Add(1), "Result", layer, "Thickness");
    const Guid weight = fixture.Add("Material.SurfaceWeight");
    fixture.Connect(AddCorpusSlab(fixture, probes, false), "Result", weight, "A");
    fixture.Connect(probes.Add(1), "Result", weight, "Weight");
    const Guid sum = fixture.Add("Material.SurfaceAdd");
    fixture.Connect(layer, "Result", sum, "A");
    fixture.Connect(weight, "Result", sum, "B");
    const Guid mix = fixture.Add("Material.SurfaceHorizontalMix");
    fixture.Connect(sum, "Result", mix, "Background");
    fixture.Connect(AddCorpusSlab(fixture, probes, false), "Result", mix, "Foreground");
    fixture.Connect(probes.Add(1), "Result", mix, "Mix");
    fixture.Connect(mix, "Result", OutputNodeId, "Surface");
    return true;
}

// closure 하나라 연산 함수가 없는 표면이다.
bool BuildLayeredSlab(GraphFixture& fixture, StringView, Guid&, bool&, const void*) noexcept {
    ProbeSource probes(fixture, true);
    fixture.Connect(AddCorpusSlab(fixture, probes, false), "Result", OutputNodeId, "Surface");
    return true;
}

// 투과 색을 내는 Unlit 표면이다(LayeredSurface 10.3절).
bool BuildUnlitTransmittance(GraphFixture& fixture, StringView, Guid&, bool&,
                             const void*) noexcept {
    ProbeSource probes(fixture, true);
    const Guid unlit = fixture.Add("Material.SurfaceUnlit");
    fixture.Connect(probes.Add(3), "Result", unlit, "EmissiveColor");
    fixture.Connect(probes.Add(3), "Result", unlit, "TransmittanceColor");
    fixture.Connect(unlit, "Result", OutputNodeId, "Surface");
    return true;
}

// 출력 핀 하나뿐인 입자 노드다(핀 이름은 비었거나 Result다).
constexpr StringView ParticleResultNodes[] = {
    "Material.ParticleDirection", "Material.ParticleMotionBlurFade", "Material.ParticleRadius",
    "Material.ParticleRandom",    "Material.ParticleRelativeTime",   "Material.ParticleSize",
    "Material.ParticleSpeed"};

// 입자 머티리얼의 판이다. 투명은 불투명도에 구형 불투명도를 잇는다. 마스크는 장면 깊이를 읽을 수
// 없어(UE도 같다) 마스크 핀에 ParticleRandom을 잇는다.
struct ParticleRecipeState {
    bool vertex = false;
    BlendMode blendMode = BlendMode::Translucent;
};

// 입자 값을 모두 읽는 머티리얼이다(6.9절 "입자 공급 함수"). state는 ParticleRecipeState다. 정점
// 판은 픽셀 전용 값(MacroUV·구형 불투명도)을 뺀다.
bool BuildParticle(GraphFixture& fixture, StringView code, Guid& sink, bool& hasSink,
                   const void* state) noexcept {
    const ParticleRecipeState& recipe = *static_cast<const ParticleRecipeState*>(state);
    const bool vertex = recipe.vertex;
    TranslatorEnv& env = fixture.env;
    SinkList outputs;
    for (uint32 index = 0; index < DynamicParameterNodeCount; ++index) {
        DynamicParameterProperties properties(env.allocator);
        properties.parameterIndex = index;
        const Guid node = fixture.Add("Material.DynamicParameter", env.Save(properties));
        (void)outputs.Add(fixture, node, "RGBA", MaterialPinType::Float4);
    }

    for (StringView type : ParticleResultNodes) {
        (void)outputs.Add(fixture, fixture.Add(type), "Result", MaterialPinType::Numeric);
    }

    (void)outputs.Add(fixture, fixture.Add("Material.ParticleColor"), "RGBA",
                      MaterialPinType::Float4);
    const Guid rotation = fixture.Add("Material.ParticleSpriteRotation");
    (void)outputs.Add(fixture, rotation, "Rad", MaterialPinType::Float1);
    (void)outputs.Add(fixture, rotation, "Deg", MaterialPinType::Float1);
    const Guid subUv = fixture.Add("Material.ParticleSubUvProperties");
    (void)outputs.Add(fixture, subUv, "TextureCoordinate0", MaterialPinType::Float2);
    (void)outputs.Add(fixture, subUv, "TextureCoordinate1", MaterialPinType::Float2);
    (void)outputs.Add(fixture, subUv, "Blend", MaterialPinType::Numeric);

    // 위치 원점 둘과 입자 공간 변환(위치·벡터, 두 방향)이다.
    Guid positions[2]{};
    for (uint8 origin = 0; origin < 2; ++origin) {
        ParticlePositionProperties properties;
        properties.originType = static_cast<PositionOrigin>(origin);
        positions[origin] = fixture.Add("Material.ParticlePosition", env.Save(properties));
        (void)outputs.Add(fixture, positions[origin], "Result", MaterialPinType::Numeric);
    }

    for (uint8 origin = 0; origin < 2; ++origin) {
        for (bool toParticle : {false, true}) {
            const PositionTransformSpace world = origin == 0
                                                     ? PositionTransformSpace::World
                                                     : PositionTransformSpace::TranslatedWorld;
            TransformPositionProperties transform;
            transform.transformSourceType = toParticle ? world : PositionTransformSpace::Particle;
            transform.transformType = toParticle ? PositionTransformSpace::Particle : world;
            const Guid node = fixture.Add("Material.TransformPosition", env.Save(transform));
            fixture.Connect(positions[toParticle ? origin : 1], "Result", node, "Input");
            (void)outputs.Add(fixture, node, "Result", MaterialPinType::Numeric);
        }
    }

    // World는 world 벡터 변환을, View는 translated world를 거치는 벡터 변환을 쓴다.
    constexpr VectorTransformSource Sources[] = {VectorTransformSource::World,
                                                 VectorTransformSource::View};
    constexpr VectorTransformDestination Destinations[] = {VectorTransformDestination::World,
                                                           VectorTransformDestination::View};
    for (usize space = 0; space < 2; ++space) {
        for (bool toParticle : {false, true}) {
            TransformVectorProperties transform;
            transform.transformSourceType =
                toParticle ? Sources[space] : VectorTransformSource::ParticleWorld;
            transform.transformType =
                toParticle ? VectorTransformDestination::ParticleWorld : Destinations[space];
            const Guid node = fixture.Add("Material.TransformVector", env.Save(transform));
            fixture.Connect(positions[1], "Result", node, "Input");
            (void)outputs.Add(fixture, node, "Result", MaterialPinType::Numeric);
        }
    }

    if (!vertex) {
        (void)outputs.Add(fixture, fixture.Add("Material.ParticleMacroUv"), "Result",
                          MaterialPinType::Numeric);
        if (recipe.blendMode == BlendMode::Masked) {
            fixture.Connect(fixture.Add("Material.ParticleRandom"), "Result", OutputNodeId,
                            "OpacityMask");
        } else {
            const Guid sphere = fixture.Add("Material.SphericalParticleOpacity");
            (void)outputs.Add(fixture, sphere, "Result", MaterialPinType::Numeric);
            fixture.Connect(sphere, "Result", OutputNodeId, "Opacity");
        }
    }

    sink = outputs.Connect(fixture, code, vertex);
    hasSink = true;
    return !outputs.Overflowed();
}

// render target에 그리는 머티리얼의 판이다(Docs/Design/RenderTargetTexture 7.2절).
struct TargetQuadRecipeState {
    bool vertex = false;
    // 불투명도 핀을 잇는다.
    bool opacity = false;
    // ThinTranslucent 표면이다.
    bool thinTranslucent = false;
};

// 물체 행을 읽는 노드다. 이 pass에서는 GPU Scene 대신 셰이더가 만드는 행을 읽는다.
constexpr StringView ObjectRowNodes[] = {"Material.ObjectPosition", "Material.ObjectBounds",
                                         "Material.ObjectRadius", "Material.PerInstanceRandom"};

// 물체 행과 화면 값을 읽는 머티리얼이다. state는 TargetQuadRecipeState다.
bool BuildTargetQuad(GraphFixture& fixture, StringView code, Guid& sink, bool& hasSink,
                     const void* state) noexcept {
    const TargetQuadRecipeState& recipe = *static_cast<const TargetQuadRecipeState*>(state);
    TranslatorEnv& env = fixture.env;
    SinkList outputs;
    for (StringView type : ObjectRowNodes) {
        const MaterialNodeDefinition* definition = env.catalog.Find(env.Intern(type));
        if (definition == nullptr) {
            return false;
        }

        const Guid node = fixture.Add(type);
        for (const MaterialPinDefinition& pin : definition->pins) {
            if (pin.direction == nodegraph::PinDirection::Output) {
                (void)outputs.Add(fixture, node, pin.key, pin.type);
            }
        }
    }

    (void)outputs.Add(fixture, fixture.Add("Material.TextureCoordinate"), "Result",
                      MaterialPinType::Float2);
    // Surface 핀을 이으면 출력 노드의 표면 핀은 쓰이지 않는다.
    Guid surface = OutputNodeId;
    if (recipe.thinTranslucent) {
        SurfaceFromShadingModelProperties properties;
        properties.shadingModelOverride = ShadingModelPreset::ThinTranslucent;
        surface = fixture.Add("Material.SurfaceFromShadingModel", env.Save(properties));
        fixture.Connect(surface, "Result", OutputNodeId, "Surface");
    }

    // 이 pass가 내보내는 값에 이어야 컴파일러가 읽기를 지우지 않는다.
    sink = outputs.Connect(fixture, code, recipe.vertex, StringView("EmissiveColor"), surface);
    if (recipe.opacity && !recipe.vertex) {
        fixture.Connect(sink, "Result", surface, "Opacity");
    }

    hasSink = true;
    return !outputs.Overflowed();
}

bool IsHostUnsupported(const shader::ShaderCompileJobResult& result) noexcept {
    return result.status == shader::ShaderCompileStatus::UnsupportedCapability;
}

bool IsOperatorWithoutTestInputs(uint8 kind) noexcept {
    for (OperatorKind item : OperatorKindsWithoutTestInputs) {
        if (static_cast<uint8>(item) == kind) {
            return true;
        }
    }

    return false;
}

// 공급 퍼뮤테이션이다(7.8절).
enum class SupplyPermutation : uint8 {
    // 공급 표지 없음(UE 기본값 경로 — 경고 허용).
    None = 0,
    // 공급 표지 전부(경고는 오류).
    All = 1,
    // 공급 표지 전부에서 noise 시스템 텍스처만 뺀 판이다(LUT 머티리얼은 #error로 실패해야 한다 —
    // 6.13절 MS2f3, view만 공급하는 pass).
    AllWithoutNoiseTextures = 2,
    // 공급 표지 전부에 기울기를 직접 계산하는 판이다(7.9절 — 두 판을 내는 원문의 픽셀 엔트리만).
    AllWithDerivatives = 3,
    // 공급 표지 전부에 mip을 강제하는 판이다(상주 mip으로 바꾸는 원문의 픽셀 엔트리만).
    AllWithForcedMip = 4
};

StringView PermutationName(SupplyPermutation permutation) noexcept {
    return permutation == SupplyPermutation::All ? StringView("supply-all")
           : permutation == SupplyPermutation::AllWithDerivatives
               ? StringView("supply-all-with-derivatives")
           : permutation == SupplyPermutation::AllWithForcedMip
               ? StringView("supply-all-with-forced-mip")
           : permutation == SupplyPermutation::AllWithoutNoiseTextures
               ? StringView("supply-all-without-noise-textures")
               : StringView("supply-none");
}

// 실패 원문 폴더 경로다(작업 디렉터리 기준 — 넘치면 false).
bool FailureFolderPath(StringView working, char (&folder)[manager_test::ManagerPathBytes],
                       usize& bytes) noexcept {
    const int written =
        snprintf(folder, sizeof(folder), "%.*s/%s", static_cast<int>(working.ByteCount()),
                 working.Data(), FailureFolder);
    if (written <= 0 || static_cast<usize>(written) >= sizeof(folder)) {
        return false;
    }

    bytes = static_cast<usize>(written);
    return true;
}

// 전 실행의 실패 원문을 지운다(없으면 그대로).
void ClearFailureFolder(StringView working) noexcept {
    char folder[manager_test::ManagerPathBytes];
    usize bytes = 0;
    if (!FailureFolderPath(working, folder, bytes)) {
        return;
    }

    const platform::FileStatus removed =
        platform::DeleteDirectoryTree(platform::PhysicalFileSystem(), folder, bytes);
    if (!removed && removed.code != platform::FileCode::NotFound) {
        fprintf(stderr, "    cannot clear %s\n", folder);
    }
}

// 실패 job의 원문을 <working>/out/MaterialCorpusFailures/<job>.rsh에 쓰고 경로를 찍는다.
void DumpFailure(StringView working, usize job, StringView text) noexcept {
    char folder[manager_test::ManagerPathBytes];
    char path[manager_test::ManagerPathBytes];
    usize folderBytes = 0;
    const bool named = FailureFolderPath(working, folder, folderBytes);
    const int pathBytes = named ? snprintf(path, sizeof(path), "%s/%zu.rsh", folder, job) : 0;
    if (!named || pathBytes <= 0 || static_cast<usize>(pathBytes) >= sizeof(path)) {
        fprintf(stderr, "    source not written: path too long\n");
        return;
    }

    platform::File file;
    if (!platform::MakeDirectoryTree(platform::PhysicalFileSystem(), folder, folderBytes) ||
        !file.Open(path, platform::FileOpenMode::CreateAlways)) {
        fprintf(stderr, "    source not written: cannot create %s\n", path);
        return;
    }

    const platform::FileTransfer written = file.WriteAll(text.Data(), text.ByteCount());
    const platform::FileStatus closed = file.Close();
    if (written.status && closed) {
        fprintf(stderr, "    source: %s\n", path);
    } else {
        fprintf(stderr, "    source not written: write failed %s\n", path);
    }
}

// 모음을 컴파일할 준비다(시험 pass·엔진 셰이더 트리, 형식 정의, 워커).
struct CompileBench {
    CompileBench() noexcept
        : tree(shader_source_test::TestAllocator()),
          snapshots(shader_source_test::TestAllocator()) {
    }

    // 준비한다. 워커나 도구 저장소가 없으면 성공이고 skip에 까닭을 쓴다. tag는 임시 폴더 이름이다.
    bool Open(const char* tag, const char*& skip) noexcept {
        skip = nullptr;
        if (!manager_test::WorkerExecutable(worker)) {
            skip = "ShaderCompileWorker is not next to the test executable";
            return true;
        }

        if (!work.Make(tag)) {
            return false;
        }

        if (!manager_test::ToolsReady(worker, work)) {
            skip = "shader tool store is not bootstrapped";
            return true;
        }

        char engine[manager_test::ManagerPathBytes];
        char passes[manager_test::ManagerPathBytes];
        if (!shader_source_test::RepositoryShaderDirectory(engine, sizeof(engine)) ||
            !platform::GetStandardDirectory(platform::StandardDirectory::Working, working,
                                            sizeof(working), workingBytes)) {
            return false;
        }

        const int bytes = snprintf(passes, sizeof(passes), "%s/%s", working, PassFolder);
        if (bytes <= 0 || static_cast<usize>(bytes) >= sizeof(passes) ||
            !tree.Mount("/Engine", StringView(engine)) ||
            !tree.Mount(PassRoot, StringView(passes)) || !keys.registered) {
            return false;
        }

        Allocator& allocator = shader_source_test::TestAllocator();
        for (const StringView id : manager_test::ShaderFormatIds) {
            auto snapshot = UniquePtr<shader::ShaderFormatSnapshot>::TryMake(allocator, allocator);
            if (!snapshot ||
                !shader::LoadShaderFormatSnapshot(shader::ShaderFormatDirectory, id,
                                                  *snapshot.Value()) ||
                !snapshots.TryPushBack(Move(snapshot.Value()))) {
                return false;
            }
        }

        return true;
    }

    // jobs를 컴파일한다(결과는 jobs 순서). 결과의 전처리한 글을 읽는 시험은 retainedBytes로 상한을
    // 푼다(넘긴 job은 글을 버린다).
    bool Compile(Span<const shader::ShaderCompileJob> jobs,
                 Array<shader::ShaderCompileJobResult>& results,
                 usize retainedBytes = shader::MaxRetainedShaderSourceBytes) noexcept {
        char workRoot[manager_test::ManagerPathBytes];
        const int bytes = snprintf(workRoot, sizeof(workRoot), "%s/Work", work.Path());
        if (bytes <= 0 || static_cast<usize>(bytes) >= sizeof(workRoot)) {
            return false;
        }

        shader::ShaderCompileManagerConfig config;
        config.allocator = &shader_source_test::TestAllocator();
        config.tree = &tree;
        config.reflection = keys.Reflection();
        config.workerExecutable = StringView(worker);
        config.workRoot = StringView(workRoot);
        config.maxRetainedSourceBytes = retainedBytes;
        shader::ShaderCompileManager manager(config);
        return manager.Start() && manager.Compile(jobs, results);
    }

    StringView Working() const noexcept {
        return StringView(working, workingBytes);
    }

    char worker[manager_test::ManagerPathBytes]{};
    char working[manager_test::ManagerPathBytes]{};
    usize workingBytes = 0;
    shader_source_test::Fixture work;
    shader::ShaderSourceTree tree;
    manager_test::KeyEnv keys;
    Array<UniquePtr<shader::ShaderFormatSnapshot>> snapshots;
};

} // namespace

TEST(MaterialShaders_CompileCorpus) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    TangentCurve r(env.allocator);
    TangentCurve g(env.allocator);
    TangentCurve b(env.allocator);
    TangentCurve a(env.allocator);
    for (usize at = 0; at < CorpusCurveRedKeys; ++at) {
        REQUIRE(
            r.TryAddKey(static_cast<float>(at) * CorpusCurveKeySpacing,
                        static_cast<float>(at % CorpusCurveValuePeriod) * CorpusCurveValueStep));
    }

    REQUIRE(g.TryAddKey(0.0f, CorpusCurveGreenValue));
    const MaterialColorCurveSnapshot curve{&r, &g, &b, &a, ColorCurveAdjustments{}};
    const CorpusSources sources(curve);
    Corpus corpus(env, sources);
    StringBuilder<> stubs(env.allocator);
    REQUIRE(material_supply_stubs::AppendMaterialSupplyStubs(stubs));
    corpus.stubs = stubs.View();
    const usize stubLines = CountLines(stubs.View());

    // 노드 모음이다: 전부 이은 판·필수만 이은 판, 픽셀에서 번역되지 않으면 정점 판.
    usize nodeMaterials = 0;
    usize skippedNodes = 0;
    for (const Span<const MaterialNodeDefinition> group : BuiltinMaterialNodeGroups()) {
        for (const MaterialNodeDefinition& definition : group) {
            if (definition.status != MaterialNodeStatus::Implemented ||
                IsCorpusExcluded(definition.type)) {
                continue;
            }

            bool included = false;
            const CorpusMaterial* first = nullptr;
            // 첫 시도(전부 이은 픽셀 판)의 진단이다.
            String reason(env.allocator);
            for (bool allInputs : {true, false}) {
                for (bool vertex : {false, true}) {
                    StringBuilder<> name(env.allocator);
                    name << definition.type << (allInputs ? " all" : " required")
                         << (vertex ? " vertex" : "");
                    const NodeRecipe recipe(definition, allInputs, vertex);
                    const CorpusOutcome outcome = corpus.Add(
                        recipe, name.View(), CorpusNodeTraits(definition.type), vertex, first);
                    if (outcome == CorpusOutcome::Added) {
                        first = corpus.materials[corpus.materials.Size() - 1].Get();
                    } else if (reason.IsEmpty()) {
                        (void)reason.TryAssign(corpus.firstDiagnostic.View());
                    }

                    if (outcome == CorpusOutcome::Added || outcome == CorpusOutcome::Duplicate) {
                        included = true;
                        break;
                    }
                }
            }

            if (included) {
                ++nodeMaterials;
            } else {
                ++skippedNodes;
                printf("    skipped %.*s: %.*s\n", static_cast<int>(definition.type.ByteCount()),
                       definition.type.Data(), static_cast<int>(reason.View().ByteCount()),
                       reason.View().Data());
            }
        }
    }

    printf("  MaterialShaders_CompileCorpus: %zu nodes in %zu materials, %zu nodes skipped\n",
           nodeMaterials, corpus.materials.Size(), skippedNodes);
    CHECK(!corpus.notLowered);
    CHECK(nodeMaterials >= MaterialCompileCorpusMinimumNodes);

    // Operator 연산마다 번역되는 입력 모양을 고른다(혼자 번역해 본다). 번역되지 않는 연산은 기대
    // 목록과 같아야 하고, NotYetLowered는 LWC 타일만이다.
    OperatorPlan operators;
    for (uint8 kind = 0; kind < OperatorKindCount; ++kind) {
        operators.inputs[kind] = OperatorInputs::None;
        corpus.notLowered = false;
        for (OperatorInputs inputs :
             {OperatorInputs::Float, OperatorInputs::UInt, OperatorInputs::Bool}) {
            OperatorPlan single;
            single.single = true;
            single.only = kind;
            single.inputs[kind] = inputs;
            GraphFixture fixture(env);
            Guid sink{};
            bool hasSink = false;
            MaterialTranslation out(env.allocator);
            if (BuildOperators(fixture, ProvisionalSinkCode, sink, hasSink, &single) &&
                corpus.Translate(fixture, Traits(), "Operator", out)) {
                operators.inputs[kind] = inputs;
                break;
            }
        }

        if (operators.inputs[kind] == OperatorInputs::None) {
            printf("    operator kind %u not compiled: %.*s\n", static_cast<uint32>(kind),
                   static_cast<int>(corpus.firstDiagnostic.View().ByteCount()),
                   corpus.firstDiagnostic.View().Data());
        }

        CHECK((operators.inputs[kind] == OperatorInputs::None) ==
              IsOperatorWithoutTestInputs(kind));
        CHECK(!corpus.notLowered || static_cast<OperatorKind>(kind) == OperatorKind::LWCTile);
    }

    corpus.notLowered = false;

    // 손 모음이다(두 엔트리).
    MaterialTraitsDesc customizedUv = Traits();
    customizedUv.customizedUvCount = 1;
    const VirtualTextureRecipeState firstGrounds{0, CorpusGroundContents / 2};
    const VirtualTextureRecipeState otherGrounds{CorpusGroundContents / 2, CorpusGroundContents};
    struct HandItem {
        StringView name;
        HandRecipe recipe;
        MaterialTraitsDesc traits;
        bool layered = false;
        bool virtualTextures = false;
    };

    const HandItem hand[] = {
        {"DefaultSurface", HandRecipe(&BuildDefaultSurface), Traits()},
        {"MathGolden", HandRecipe(&BuildMathGolden), Traits(BlendMode::Masked)},
        {"VertexResults", HandRecipe(&BuildVertexResults), customizedUv},
        {"Custom", HandRecipe(&BuildCustom), Traits()},
        {"Noise", HandRecipe(&BuildNoise), Traits()},
        {"RampAndTextures", HandRecipe(&BuildRampAndTextures), Traits()},
        {"SparseVolume", HandRecipe(&BuildSparseVolume), Traits()},
        {"ResidentMips", HandRecipe(&BuildResidentMips), Traits()},
        {"VolumeMipBias", HandRecipe(&BuildVolumeMipBias),
         Traits(BlendMode::Additive, MaterialDomain::Volume)},
        {"VirtualTextures", HandRecipe(&BuildVirtualTextures, &firstGrounds), Traits(), false,
         true},
        {"VirtualTexturesRest", HandRecipe(&BuildVirtualTextures, &otherGrounds), Traits(), false,
         true},
        {"AdaptiveVirtualTextures", HandRecipe(&BuildAdaptiveVirtualTextures), Traits(), false,
         true},
        {"Operators", HandRecipe(&BuildOperators, &operators), Traits()},
        {"ViewProperties", HandRecipe(&BuildViewProperties), Traits()},
        {"CurveAtlasRow", HandRecipe(&BuildCurveAtlasRow), Traits()},
        {"BentNormal", HandRecipe(&BuildBentNormal), Traits()},
        {"LayeredClosures", HandRecipe(&BuildLayeredClosures), Traits(), true},
        {"LayeredSlab", HandRecipe(&BuildLayeredSlab), Traits(), true},
        {"LayeredTranslucent", HandRecipe(&BuildLayeredClosures), Traits(BlendMode::Translucent),
         true},
        {"UnlitTransmittance", HandRecipe(&BuildUnlitTransmittance),
         Traits(BlendMode::TranslucentColoredTransmittance)}};
    for (const HandItem& item : hand) {
        corpus.target = MaterialTranslationTarget{};
        corpus.target.runtimeVirtualTextures = item.virtualTextures;
        if (item.layered) {
            corpus.target.surfaceStorage = MaterialSurfaceStorage::Adaptive;
            corpus.target.surfaceBytesPerPixel = 256;
            corpus.target.surfaceClosuresPerPixel = 8;
        }

        const CorpusOutcome outcome =
            corpus.Add(item.recipe, item.name, item.traits, true, nullptr);
        if (outcome != CorpusOutcome::Added) {
            printf("    hand material %.*s failed: %.*s\n", static_cast<int>(item.name.ByteCount()),
                   item.name.Data(), static_cast<int>(corpus.firstDiagnostic.View().ByteCount()),
                   corpus.firstDiagnostic.View().Data());
        }

        CHECK(outcome == CorpusOutcome::Added);
    }

    CHECK(!corpus.notLowered);
    CHECK(!corpus.broken);

    // 공급 전부 퍼뮤테이션 정의다(기능 표에서 — 표와 늘 맞는다).
    Array<String> supplyNames(env.allocator);
    Array<shader::ShaderDefine> supplyAll(env.allocator);
    for (uint32 feature = 0; feature < MaterialContextFeatureCount; ++feature) {
        String define(env.allocator);
        REQUIRE(define.TryAssign("MATERIAL_SUPPLY_"));
        REQUIRE(define.TryAppend(
            MaterialContextFeatureDefineName(static_cast<MaterialContextFeature>(feature))));
        REQUIRE(supplyNames.TryPushBack(Move(define)));
    }

    for (const String& define : supplyNames) {
        REQUIRE(supplyAll.TryPushBack(shader::ShaderDefine{define.View(), "1"}));
    }

    // view만 공급하는 pass 흉내(noise 시스템 텍스처 선언 없음)다.
    Array<shader::ShaderDefine> supplyWithoutNoise(env.allocator);
    for (const shader::ShaderDefine& define : supplyAll) {
        REQUIRE(supplyWithoutNoise.TryPushBack(define));
    }

    REQUIRE(supplyWithoutNoise.TryPushBack(
        shader::ShaderDefine{StringView(OmitNoiseTexturesDefine), "1"}));

    // 기울기를 직접 계산하는 pass다.
    Array<shader::ShaderDefine> supplyWithDerivatives(env.allocator);
    for (const shader::ShaderDefine& define : supplyAll) {
        REQUIRE(supplyWithDerivatives.TryPushBack(define));
    }

    REQUIRE(supplyWithDerivatives.TryPushBack(
        shader::ShaderDefine{StringView(AnalyticDerivativesDefine), "1"}));

    // mip을 강제하는 pass다(볼륨 구름 추적).
    Array<shader::ShaderDefine> supplyWithForcedMip(env.allocator);
    REQUIRE(
        (supplyWithForcedMip.TryAppend(supplyAll.View()) &&
         supplyWithForcedMip.TryPushBack(shader::ShaderDefine{StringView(ForcedMipDefine), "1"})));

    // 컴파일이다(워커·도구 저장소가 없으면 SKIP).
    CompileBench bench;
    const char* skip = nullptr;
    REQUIRE(bench.Open("materialcorpus", skip));
    if (skip != nullptr) {
        printf("[SKIP] MaterialShaders_CompileCorpus compile: %s\n", skip);
        return;
    }

    Allocator& allocator = shader_source_test::TestAllocator();
    const Array<UniquePtr<shader::ShaderFormatSnapshot>>& snapshots = bench.snapshots;

    // job: 형식 × 머티리얼 × 엔트리(노드 모음 픽셀 판은 픽셀만) × 공급 퍼뮤테이션이다.
    Array<shader::ShaderCompileJob> jobs(allocator);
    Array<usize> owners(allocator);
    Array<SupplyPermutation> permutations(allocator);
    Array<usize> formatBegins(allocator);
    for (const UniquePtr<shader::ShaderFormatSnapshot>& snapshot : snapshots) {
        REQUIRE(formatBegins.TryPushBack(jobs.Size()));
        for (usize index = 0; index < corpus.materials.Size(); ++index) {
            const CorpusMaterial& material = *corpus.materials[index];
            if (material.virtualTextures &&
                (snapshot->definition.features & shader::ShaderFeaturePixelStorage) == 0) {
                continue;
            }

            for (SupplyPermutation permutation :
                 {SupplyPermutation::None, SupplyPermutation::All,
                  SupplyPermutation::AllWithoutNoiseTextures, SupplyPermutation::AllWithDerivatives,
                  SupplyPermutation::AllWithForcedMip}) {
                const bool omitted = permutation == SupplyPermutation::AllWithoutNoiseTextures;
                // 텍스처를 뺀 판은 LUT 손 모음의 픽셀 엔트리만이다.
                if (omitted && material.name.View() != NoiseHandMaterial) {
                    continue;
                }

                const bool derivatives = permutation == SupplyPermutation::AllWithDerivatives;
                if (derivatives &&
                    !material.source.text.View().Contains(StringView(AnalyticDerivativesDefine),
                                                          StringComparison::CaseSensitive)) {
                    continue;
                }

                const bool forced = permutation == SupplyPermutation::AllWithForcedMip;
                if (forced && !material.source.text.View().Contains(
                                  ResidentMipFunctions, StringComparison::CaseSensitive)) {
                    continue;
                }

                const bool all = permutation != SupplyPermutation::None;
                for (bool vertex : {false, true}) {
                    if (vertex && (!material.vertex || omitted || derivatives || forced)) {
                        continue;
                    }

                    shader::ShaderCompileJob job;
                    job.format = snapshot.Get();
                    job.entryPath = StringView(PassEntry);
                    job.entryPoint = vertex ? StringView(VertexEntry) : StringView(PixelEntry);
                    job.stage = vertex ? shader::ShaderStageVertex : shader::ShaderStagePixel;
                    job.defines = omitted       ? supplyWithoutNoise.View()
                                  : derivatives ? supplyWithDerivatives.View()
                                  : forced      ? supplyWithForcedMip.View()
                                  : all         ? supplyAll.View()
                                                : Span<const shader::ShaderDefine>();
                    job.options = shader::DefaultShaderCompileOptions(snapshot->definition);
                    // 공급 없음은 머티리얼 job 정책대로 경고를 오류로 하지 않는다(MD15 0 기본값의
                    // 상수 접기 — 7.8절 판정). 공급 전부는 기본(경고는 오류 — 생성기 경고를
                    // 잡는다).
                    job.options.warningsAsErrors = all;
                    job.materialSource =
                        all ? material.supplied.View() : material.source.text.View();
                    REQUIRE(jobs.TryPushBack(job));
                    REQUIRE(owners.TryPushBack(index));
                    REQUIRE(permutations.TryPushBack(permutation));
                }
            }
        }
    }

    REQUIRE(formatBegins.TryPushBack(jobs.Size()));
    const StringView workingView = bench.Working();
    ClearFailureFolder(workingView);
    Array<shader::ShaderCompileJobResult> results(allocator);
    REQUIRE(bench.Compile(jobs.View(), results));
    REQUIRE(results.Size() == jobs.Size());

    for (usize format = 0; format < snapshots.Size(); ++format) {
        const StringView id = manager_test::ShaderFormatIds[format];
        const usize begin = formatBegins[format];
        const usize end = formatBegins[format + 1];
        if (snapshots[format]->definition.stages == 0) {
            printf("[SKIP] MaterialShaders_CompileCorpus %.*s: placeholder format without stages\n",
                   static_cast<int>(id.ByteCount()), id.Data());
            continue;
        }

        usize compiled = 0;
        usize skipped = 0;
        usize warned = 0;
        usize refused = 0;
        const char* reason = "";
        usize reported = 0;
        for (usize index = begin; index < end; ++index) {
            const shader::ShaderCompileJobResult& result = results[index];
            if (permutations[index] == SupplyPermutation::AllWithoutNoiseTextures &&
                !IsHostUnsupported(result)) {
                // view만 공급하는 pass에서 LUT 머티리얼은 #error로 실패해야 한다(조용히 0이
                // 아니다).
                const StringView diagnostics(result.diagnostics.Data(),
                                             result.diagnostics.ByteCount());
                const bool rejected =
                    result.status != shader::ShaderCompileStatus::Success &&
                    diagnostics.Contains(NoiseTexturesErrorText, StringComparison::CaseSensitive);
                if (!rejected) {
                    fprintf(stderr, "%.*s Noise without noise textures: %s\n%.*s\n",
                            static_cast<int>(id.ByteCount()), id.Data(),
                            shader::ShaderCompileStatusName(result.status),
                            static_cast<int>(diagnostics.ByteCount()), diagnostics.Data());
                }

                CHECK(rejected);
                ++refused;
                continue;
            }

            if (result.status == shader::ShaderCompileStatus::Success) {
                ++compiled;
                // 경고는 진단으로 남는다(공급 없음 — 캐시 적중 job은 비어 있다).
                warned += result.diagnostics.IsEmpty() ? 0 : 1;
                continue;
            }

            if (IsHostUnsupported(result)) {
                ++skipped;
                reason = shader::ShaderCompileStatusName(result.status);
                continue;
            }

            // 실패마다 머티리얼·엔트리·퍼뮤테이션과 진단을 찍고 원문을 쓴다(형식마다 앞 몇 개).
            if (reported++ < FailureReportLimit) {
                const CorpusMaterial& material = *corpus.materials[owners[index]];
                const bool all = permutations[index] != SupplyPermutation::None;
                const StringView permutation = PermutationName(permutations[index]);
                fprintf(
                    stderr, "%.*s %.*s %.*s %.*s: %s (stub lines %zu)\n%.*s\n",
                    static_cast<int>(id.ByteCount()), id.Data(),
                    static_cast<int>(material.name.View().ByteCount()), material.name.View().Data(),
                    static_cast<int>(jobs[index].entryPoint.ByteCount()),
                    jobs[index].entryPoint.Data(), static_cast<int>(permutation.ByteCount()),
                    permutation.Data(), shader::ShaderCompileStatusName(result.status),
                    all ? stubLines : usize{0}, static_cast<int>(result.diagnostics.ByteCount()),
                    result.diagnostics.Data());
                DumpFailure(workingView, index,
                            all ? material.supplied.View() : material.source.text.View());
            }

            CHECK(result.status == shader::ShaderCompileStatus::Success);
        }

        // 텍스처를 뺀 판은 전처리 #error라 만들 수 없는 형식에서도 먼저 거부된다(SKIP 판정에서
        // 뺀다).
        if (skipped != 0 && skipped + refused == end - begin) {
            printf("[SKIP] MaterialShaders_CompileCorpus %.*s: this host cannot build the format "
                   "(%s)\n",
                   static_cast<int>(id.ByteCount()), id.Data(), reason);
            continue;
        }

        // 한 형식 안에서 일부만 지원하지 않으면 원문·도구 문제다(전부가 아니면 SKIP이 아니다).
        for (usize index = begin; skipped != 0 && index < end; ++index) {
            const shader::ShaderCompileJobResult& result = results[index];
            if (IsHostUnsupported(result)) {
                const CorpusMaterial& material = *corpus.materials[owners[index]];
                fprintf(
                    stderr, "%.*s %.*s %.*s: %s\n%.*s\n", static_cast<int>(id.ByteCount()),
                    id.Data(), static_cast<int>(material.name.View().ByteCount()),
                    material.name.View().Data(),
                    static_cast<int>(jobs[index].entryPoint.ByteCount()),
                    jobs[index].entryPoint.Data(), shader::ShaderCompileStatusName(result.status),
                    static_cast<int>(result.diagnostics.ByteCount()), result.diagnostics.Data());
            }
        }

        CHECK(skipped == 0);
        CHECK(refused == 1);
        printf("  MaterialShaders_CompileCorpus %.*s: %zu jobs compiled, %zu with warnings, %zu "
               "refused as expected\n",
               static_cast<int>(id.ByteCount()), id.Data(), compiled, warned, refused);
    }
}

// 입자 공급 시험이 컴파일하는 렌더러 pass다. 장면 공급이 있는 pass(반투명, Forward+ 불투명), 없는
// pass(깊이), 그림자 깊이 pass, 편집 보기 모드 pass(Lightmap Density)다.
struct ParticlePass {
    shader::ShaderTypeName vertex;
    shader::ShaderTypeName pixel;
    BlendMode blendMode;
};

constexpr ParticlePass ParticlePasses[] = {
    {render::TranslucentVertexType, render::TranslucentPixelType, BlendMode::Translucent},
    {render::ForwardOpaqueVertexType, render::ForwardOpaquePixelType, BlendMode::Masked},
    {render::DepthPassVertexType, render::DepthPassPixelType, BlendMode::Masked},
    {render::ShadowDepthVertexType, render::ShadowDepthPixelType, BlendMode::Masked},
    {render::LightmapDensityMaterialVertexType, render::LightmapDensityMaterialPixelType,
     BlendMode::Masked}};

// 시험하는 정점 입력이다. 입자가 아닌 StaticMesh는 물체의 구로 본 불투명도를 쓴다(6.9절).
constexpr shader::ShaderTypeName ParticleTestInputs[] = {
    render::PlumeSpriteVertexInputName, render::PlumeRibbonVertexInputName,
    render::PlumeMeshVertexInputName, render::StaticMeshVertexInputName};

// 벡터 변환 노드는 World를 거치므로 입자 벡터 → TranslatedWorld는 생성 원문에 나오지 않는다(UE도
// 같다). 부르는 함수를 생성 원문 앞에 붙여 매크로가 풀리는지 본다.
constexpr char ParticleDirectCall[] =
    "#ifndef MATERIAL_TEST_PARTICLE_DIRECT_CALL\n"
    "#define MATERIAL_TEST_PARTICLE_DIRECT_CALL 1\n"
    "float3 MaterialTestParticleVectorToTranslatedWorld(MaterialInputs c, float3 value) {\n"
    "    return MaterialContextTransformParticleVectorToTranslatedWorld(c, value);\n"
    "}\n"
    "#endif\n";

// 물체의 구로 본 불투명도 함수다. 정의 하나는 모든 메시 pass 원문에 있다.
constexpr StringView ObjectSphereFunction = "MaterialPassSphericalObjectOpacityAt(";
constexpr StringView ParticleSphereFunction = "MaterialPassSphericalParticleOpacityAt(";

usize CountText(StringView text, StringView needle) noexcept {
    usize count = 0;
    for (usize at = 0; at + needle.ByteCount() <= text.ByteCount(); ++at) {
        count += text.SliceBytes(at, needle.ByteCount()) == needle ? 1 : 0;
    }

    return count;
}

const shader::ShaderTypeDesc* FindRendererType(shader::ShaderTypeName name) noexcept {
    for (const shader::ShaderTypeDesc* type : render::RendererShaderTypes()) {
        if (type->nameHash == name.hash) {
            return type;
        }
    }

    return nullptr;
}

const shader::ShaderVertexInputType* FindRendererInput(shader::ShaderTypeName name) noexcept {
    for (const shader::ShaderVertexInputType& input : render::RendererVertexInputTypes()) {
        if (input.id == name.hash) {
            return &input;
        }
    }

    return nullptr;
}

// 입자 공급 함수(BasePass/MaterialPassParticleSupply.rsh)를 렌더러의 실제 메시 pass로
// 컴파일한다(6.9절 "입자 공급 함수"). 입자 값을 모두 읽는 머티리얼을 pass 다섯 × 정점 입력 넷으로
// 만들고, 입자 정점 입력은 입자의 구, StaticMesh는 물체의 구를 부르는지도 본다.
TEST(MaterialParticleSupply_Compile) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    TangentCurve empty(env.allocator);
    const MaterialColorCurveSnapshot curve{&empty, &empty, &empty, &empty, ColorCurveAdjustments{}};
    const CorpusSources sources(curve);
    Corpus corpus(env, sources);
    corpus.stubs = StringView(ParticleDirectCall);

    // 블렌드마다 픽셀 판·정점 판 차례다.
    constexpr BlendMode Blends[] = {BlendMode::Translucent, BlendMode::Masked};
    constexpr usize StageCount = 2;
    for (const BlendMode blendMode : Blends) {
        MaterialTraitsDesc traits = Traits();
        traits.blendMode = blendMode;
        for (usize stage = 0; stage < StageCount; ++stage) {
            const ParticleRecipeState state{stage != 0, blendMode};
            const CorpusOutcome outcome = corpus.Add(HandRecipe(&BuildParticle, &state),
                                                     state.vertex ? StringView("Particle vertex")
                                                                  : StringView("Particle pixel"),
                                                     traits, state.vertex, nullptr);
            if (outcome != CorpusOutcome::Added) {
                printf("    particle material failed: %.*s\n",
                       static_cast<int>(corpus.firstDiagnostic.View().ByteCount()),
                       corpus.firstDiagnostic.View().Data());
            }

            REQUIRE(outcome == CorpusOutcome::Added);
        }
    }

    // 함수형 입자 값이 정말 원문에 남았는가(지워지면 컴파일이 아무것도 보이지 않는다).
    for (usize blend = 0; blend < Span<const BlendMode>(Blends).Size(); ++blend) {
        const StringView pixelText = corpus.materials[blend * StageCount]->source.text.View();
        const StringView vertexText = corpus.materials[blend * StageCount + 1]->source.text.View();
        for (StringView name :
             {StringView("MaterialContextDynamicParameter("),
              StringView("MaterialContextParticlePositionAbsolute("),
              StringView("MaterialContextParticleRadius("),
              StringView("MaterialContextParticleSpriteRotation("),
              StringView("MaterialContextTransformWorldPositionToParticle("),
              StringView("MaterialContextTransformParticlePositionToWorld("),
              StringView("MaterialContextTransformTranslatedWorldPositionToParticle("),
              StringView("MaterialContextTransformParticlePositionToTranslatedWorld("),
              StringView("MaterialContextTransformWorldVectorToParticle("),
              StringView("MaterialContextTransformParticleVectorToWorld("),
              StringView("MaterialContextTransformTranslatedWorldVectorToParticle(")}) {
            CHECK(pixelText.Contains(name, StringComparison::CaseSensitive));
            CHECK(vertexText.Contains(name, StringComparison::CaseSensitive));
        }

        CHECK(
            pixelText.Contains("MaterialContextParticleMacroUv(", StringComparison::CaseSensitive));
        CHECK(pixelText.Contains("MaterialContextSphericalParticleOpacity(",
                                 StringComparison::CaseSensitive) ==
              (Blends[blend] == BlendMode::Translucent));
        for (StringView name :
             {StringView("MaterialContextPreviousParticlePositionAbsolute("),
              StringView("MaterialContextPreviousTransformTranslatedWorldPositionToParticle("),
              StringView("MaterialContextPreviousTransformParticlePositionToTranslatedWorld(")}) {
            CHECK(vertexText.Contains(name, StringComparison::CaseSensitive));
        }
    }

    CompileBench bench;
    const char* skip = nullptr;
    REQUIRE(bench.Open("materialparticle", skip));
    if (skip != nullptr) {
        printf("[SKIP] MaterialParticleSupply_Compile: %s\n", skip);
        return;
    }

    struct ParticleJob {
        const shader::ShaderTypeDesc* type;
        const shader::ShaderVertexInputType* input;
        const CorpusMaterial* material;
        // 구형 불투명도를 부르는 머티리얼(투명의 픽셀 판)인가다.
        bool sphere;
    };

    Allocator& allocator = shader_source_test::TestAllocator();
    Array<shader::ShaderCompileJob> jobs(allocator);
    Array<ParticleJob> infos(allocator);
    Array<usize> formatBegins(allocator);
    for (const UniquePtr<shader::ShaderFormatSnapshot>& snapshot : bench.snapshots) {
        REQUIRE(formatBegins.TryPushBack(jobs.Size()));
        shader::ShaderFormatFacts facts = shader::MakeShaderFormatFacts(snapshot->definition);
        facts.renderPaths =
            shader::ShaderRenderPathsForFormat(shader::AllShaderRenderPaths, facts.features);
        for (const ParticlePass& pass : ParticlePasses) {
            for (const shader::ShaderTypeName& name : {pass.vertex, pass.pixel}) {
                const shader::ShaderTypeDesc* type = FindRendererType(name);
                REQUIRE(type != nullptr);
                // 쿠킹도 만들지 않는 타입이다.
                if (!shader::ShaderTypeAvailableInFormat(*type, facts)) {
                    continue;
                }

                for (const shader::ShaderTypeName& inputName : ParticleTestInputs) {
                    const shader::ShaderVertexInputType* input = FindRendererInput(inputName);
                    REQUIRE(input != nullptr);
                    REQUIRE(input->shouldCompile == nullptr ||
                            input->shouldCompile(*type, 0, facts));
                    for (usize stage = 0; stage < StageCount; ++stage) {
                        const usize blend = pass.blendMode == Blends[0] ? 0 : 1;
                        const CorpusMaterial& material =
                            *corpus.materials[blend * StageCount + stage];
                        shader::ShaderCompileJob job;
                        job.format = snapshot.Get();
                        job.entryPath = type->sourcePath;
                        job.entryPoint = type->entryPoint;
                        job.stage = type->stage;
                        job.options = shader::DefaultShaderCompileOptions(snapshot->definition);
                        job.options.warningsAsErrors = true;
                        job.parameterLayouts = type->parameterLayouts;
                        // 그림자의 픽셀 셰이더처럼 형식에 따라 더 요구하는 기능도 쿠킹처럼 넣는다.
                        job.requiredFeatures = type->requiredFeatures;
                        if (type->materialFeatures != nullptr) {
                            job.requiredFeatures |= type->materialFeatures({}, input->id, 0, facts);
                        }

                        job.vertexInputSource = input->sourcePath;
                        job.materialSource = material.supplied.View();
                        REQUIRE(jobs.TryPushBack(job));
                        const bool sphere =
                            pass.blendMode == BlendMode::Translucent && !material.vertex;
                        REQUIRE(infos.TryPushBack(ParticleJob{type, input, &material, sphere}));
                    }
                }
            }
        }
    }

    REQUIRE(formatBegins.TryPushBack(jobs.Size()));
    Array<shader::ShaderCompileJobResult> results(allocator);
    REQUIRE(bench.Compile(jobs.View(), results, NumericLimits<usize>::Max()));
    REQUIRE(results.Size() == jobs.Size());
    for (usize format = 0; format < bench.snapshots.Size(); ++format) {
        const StringView id = manager_test::ShaderFormatIds[format];
        if (bench.snapshots[format]->definition.stages == 0) {
            continue;
        }

        const usize begin = formatBegins[format];
        const usize end = formatBegins[format + 1];
        REQUIRE(begin != end);
        usize compiled = 0;
        usize unsupported = 0;
        for (usize index = begin; index < end; ++index) {
            const shader::ShaderCompileJobResult& result = results[index];
            const ParticleJob& info = infos[index];
            if (IsHostUnsupported(result)) {
                ++unsupported;
                continue;
            }

            if (result.status != shader::ShaderCompileStatus::Success) {
                fprintf(stderr, "%.*s %.*s %.*s %.*s: %s\n%.*s\n", static_cast<int>(id.ByteCount()),
                        id.Data(), static_cast<int>(info.type->name.ByteCount()),
                        info.type->name.Data(), static_cast<int>(info.input->name.ByteCount()),
                        info.input->name.Data(),
                        static_cast<int>(info.material->name.View().ByteCount()),
                        info.material->name.View().Data(),
                        shader::ShaderCompileStatusName(result.status),
                        static_cast<int>(result.diagnostics.ByteCount()),
                        result.diagnostics.Data());
            }

            CHECK(result.status == shader::ShaderCompileStatus::Success);
            ++compiled;
            // 투명의 픽셀 판만 구형 불투명도를 부른다. 정의가 아닌 호출이 있는지로 가린다.
            const StringView text = result.preprocessed.text.View();
            const bool mesh = info.input->id == render::StaticMeshVertexInputName.hash;
            CHECK((CountText(text, ObjectSphereFunction) > 1) == (mesh && info.sphere));
            CHECK((CountText(text, ParticleSphereFunction) > 1) == (!mesh && info.sphere));
        }

        // 한 형식 안에서 일부만 만들 수 없으면 원문 문제다.
        CHECK((unsupported == 0 || unsupported == end - begin));
        printf("  MaterialParticleSupply_Compile %.*s: %zu jobs%s\n",
               static_cast<int>(id.ByteCount()), id.Data(), compiled,
               unsupported != 0 ? " [SKIP] this host cannot build the format" : "");
    }
}

// 머티리얼을 render target에 그리는 pass(BasePass/RenderTargetQuadPass.rsf)를 블렌드마다, 물체 행을
// 읽는 머티리얼로 컴파일한다(Docs/Design/RenderTargetTexture 7.2·7.3절). 투과 색을 내는 표면과
// closure를 내는 표면도 블렌드마다 본다. AlphaHoldout은 Unlit만 받는다. 얇은 투명과 색 투과는 dual
// source 블렌드가 있는 형식의 판과 없는 판이 다르다.
TEST(MaterialRenderTargetQuad_Compile) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    TangentCurve empty(env.allocator);
    const MaterialColorCurveSnapshot curve{&empty, &empty, &empty, &empty, ColorCurveAdjustments{}};
    const CorpusSources sources(curve);
    Corpus corpus(env, sources);

    enum class QuadSurface : uint8 {
        // 결과 노드의 핀이다.
        Pins,
        ThinTranslucent,
        // 투과 색을 내는 Unlit 표면이다.
        Transmittance,
        // 위의 표면을 closure로 낸다.
        TransmittanceClosure,
        Slab,
        Closures
    };

    struct QuadCase {
        const char* name;
        BlendMode blendMode;
        QuadSurface surface = QuadSurface::Pins;
        bool dualSource = false;
    };
    constexpr BlendMode Colored = BlendMode::TranslucentColoredTransmittance;
    constexpr QuadCase Cases[] = {
        {"Opaque", BlendMode::Opaque},
        {"Masked", BlendMode::Masked},
        {"Translucent", BlendMode::Translucent},
        {"Additive", BlendMode::Additive},
        {"Modulate", BlendMode::Modulate},
        {"AlphaComposite", BlendMode::AlphaComposite},
        {"AlphaHoldout", BlendMode::AlphaHoldout},
        {"ThinTranslucent", BlendMode::Translucent, QuadSurface::ThinTranslucent},
        {"ThinTranslucentDual", BlendMode::Translucent, QuadSurface::ThinTranslucent, true},
        {"TransmittanceTranslucent", BlendMode::Translucent, QuadSurface::Transmittance},
        {"TransmittanceAdditive", BlendMode::Additive, QuadSurface::Transmittance},
        {"TransmittanceModulate", BlendMode::Modulate, QuadSurface::Transmittance},
        {"TransmittanceAlphaComposite", BlendMode::AlphaComposite, QuadSurface::Transmittance},
        {"TransmittanceColored", Colored, QuadSurface::Transmittance},
        {"TransmittanceColoredDual", Colored, QuadSurface::Transmittance, true},
        {"SlabOpaque", BlendMode::Opaque, QuadSurface::Slab},
        {"SlabTranslucent", BlendMode::Translucent, QuadSurface::Slab},
        {"ClosuresOpaque", BlendMode::Opaque, QuadSurface::Closures},
        {"ClosuresMasked", BlendMode::Masked, QuadSurface::Closures},
        {"ClosuresTranslucent", BlendMode::Translucent, QuadSurface::Closures},
        {"ClosuresAdditive", BlendMode::Additive, QuadSurface::Closures},
        {"ClosuresModulate", BlendMode::Modulate, QuadSurface::Closures},
        {"ClosuresAlphaComposite", BlendMode::AlphaComposite, QuadSurface::Closures},
        {"ClosureAlphaHoldout", BlendMode::AlphaHoldout, QuadSurface::TransmittanceClosure},
        {"ClosuresColored", Colored, QuadSurface::Closures},
        {"ClosuresColoredDual", Colored, QuadSurface::Closures, true}};
    constexpr usize StageCount = 2;
    for (const QuadCase& item : Cases) {
        MaterialTraitsDesc traits = Traits(item.blendMode);
        const bool thin = item.surface == QuadSurface::ThinTranslucent;
        const bool unlit = item.surface == QuadSurface::Transmittance ||
                           item.surface == QuadSurface::TransmittanceClosure;
        const bool layered = item.surface == QuadSurface::TransmittanceClosure ||
                             item.surface == QuadSurface::Slab ||
                             item.surface == QuadSurface::Closures;
        if (thin) {
            traits.translucency.lightingMode = TranslucencyLightingMode::SurfacePerPixelLighting;
        }

        if (item.blendMode == BlendMode::AlphaHoldout) {
            traits.translucency.pass = TranslucencyPass::BeforeDepthOfField;
            traits.shadingModel = ShadingModelPreset::Unlit;
        }

        corpus.target = MaterialTranslationTarget{};
        corpus.target.dualSourceBlending = item.dualSource;
        if (layered) {
            corpus.target.surfaceStorage = MaterialSurfaceStorage::Adaptive;
            corpus.target.surfaceBytesPerPixel = 256;
            corpus.target.surfaceClosuresPerPixel = 8;
        }

        const bool opacity =
            item.blendMode != BlendMode::Opaque && item.blendMode != BlendMode::Masked;
        for (usize stage = 0; stage < StageCount; ++stage) {
            const TargetQuadRecipeState state{stage != 0, opacity, thin};
            const HandRecipe recipe =
                unlit                                   ? HandRecipe(&BuildUnlitTransmittance)
                : item.surface == QuadSurface::Slab     ? HandRecipe(&BuildLayeredSlab)
                : item.surface == QuadSurface::Closures ? HandRecipe(&BuildLayeredClosures)
                                                        : HandRecipe(&BuildTargetQuad, &state);
            const CorpusOutcome outcome =
                corpus.Add(recipe, StringView(item.name), traits, state.vertex, nullptr);
            if (outcome != CorpusOutcome::Added) {
                printf("    %s material failed: %.*s\n", item.name,
                       static_cast<int>(corpus.firstDiagnostic.View().ByteCount()),
                       corpus.firstDiagnostic.View().Data());
            }

            REQUIRE(outcome == CorpusOutcome::Added);
        }
    }

    CompileBench bench;
    const char* skip = nullptr;
    REQUIRE(bench.Open("materialtargetquad", skip));
    if (skip != nullptr) {
        printf("[SKIP] MaterialRenderTargetQuad_Compile: %s\n", skip);
        return;
    }

    const shader::ShaderVertexInputType* input =
        FindRendererInput(render::RenderTargetQuadVertexInputName);
    REQUIRE(input != nullptr);
    Allocator& allocator = shader_source_test::TestAllocator();
    Array<shader::ShaderCompileJob> jobs(allocator);
    Array<const CorpusMaterial*> owners(allocator);
    Array<usize> formatBegins(allocator);
    for (const UniquePtr<shader::ShaderFormatSnapshot>& snapshot : bench.snapshots) {
        REQUIRE(formatBegins.TryPushBack(jobs.Size()));
        const shader::ShaderFormatFacts facts = shader::MakeShaderFormatFacts(snapshot->definition);
        for (const shader::ShaderTypeName& name :
             {render::RenderTargetQuadVertexType, render::RenderTargetQuadPixelType}) {
            const shader::ShaderTypeDesc* type = FindRendererType(name);
            REQUIRE(type != nullptr);
            REQUIRE(shader::ShaderTypeAvailableInFormat(*type, facts));
            for (usize index = 0; index < corpus.materials.Size(); ++index) {
                // 쿠킹은 형식의 dual source 판만 만든다.
                if (Cases[index / StageCount].dualSource && !facts.dualSourceBlending) {
                    continue;
                }

                const CorpusMaterial& material = *corpus.materials[index];
                shader::ShaderCompileJob job;
                job.format = snapshot.Get();
                job.entryPath = type->sourcePath;
                job.entryPoint = type->entryPoint;
                job.stage = type->stage;
                job.options = shader::DefaultShaderCompileOptions(snapshot->definition);
                job.options.warningsAsErrors = true;
                job.parameterLayouts = type->parameterLayouts;
                job.requiredFeatures = type->requiredFeatures;
                job.vertexInputSource = input->sourcePath;
                job.materialSource = material.supplied.View();
                REQUIRE(jobs.TryPushBack(job));
                REQUIRE(owners.TryPushBack(&material));
            }
        }
    }

    REQUIRE(formatBegins.TryPushBack(jobs.Size()));
    Array<shader::ShaderCompileJobResult> results(allocator);
    REQUIRE(bench.Compile(jobs.View(), results));
    REQUIRE(results.Size() == jobs.Size());
    for (usize format = 0; format < bench.snapshots.Size(); ++format) {
        const StringView id = manager_test::ShaderFormatIds[format];
        if (bench.snapshots[format]->definition.stages == 0) {
            continue;
        }

        const usize begin = formatBegins[format];
        const usize end = formatBegins[format + 1];
        usize compiled = 0;
        usize unsupported = 0;
        for (usize index = begin; index < end; ++index) {
            const shader::ShaderCompileJobResult& result = results[index];
            if (IsHostUnsupported(result)) {
                ++unsupported;
                continue;
            }

            if (result.status != shader::ShaderCompileStatus::Success) {
                const StringView name = owners[index]->name.View();
                fprintf(stderr, "%.*s %.*s %.*s: %s\n%.*s\n", static_cast<int>(id.ByteCount()),
                        id.Data(), static_cast<int>(jobs[index].entryPoint.ByteCount()),
                        jobs[index].entryPoint.Data(), static_cast<int>(name.ByteCount()),
                        name.Data(), shader::ShaderCompileStatusName(result.status),
                        static_cast<int>(result.diagnostics.ByteCount()),
                        result.diagnostics.Data());
            }

            CHECK(result.status == shader::ShaderCompileStatus::Success);
            ++compiled;
            // 장면의 물체 행을 읽는 자리가 남지 않았다.
            shader::ShaderBindingLayout layout(allocator);
            CHECK(static_cast<bool>(
                shader::DecodeShaderBindingLayout(result.values.bindingLayout.View(), layout)));
            for (const shader::ShaderBindingResource& resource : layout.resources) {
                const bool reads = resource.name == StringView("sceneResources_instanceData") ||
                                   resource.name == StringView("sceneResources_instanceIndices");
                CHECK(!reads);
            }
        }

        CHECK((unsupported == 0 || unsupported == end - begin));
        printf("  MaterialRenderTargetQuad_Compile %.*s: %zu jobs%s\n",
               static_cast<int>(id.ByteCount()), id.Data(), compiled,
               unsupported != 0 ? " [SKIP] this host cannot build the format" : "");
    }
}

} // namespace material_shader_compile_tests_file
