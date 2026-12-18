#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/MaterialEditorVisuals.h"

#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/NamePool.h>
#include <GraphView/GraphVisualRegistry.h>
#include <MaterialCook/MaterialCookCatalog.h>
#include <MaterialSchema/MaterialGraphTypes.h>
#include <MaterialSchema/MaterialPinType.h>
#include <NodeGraph/NodeTypeRegistry.h>
#include <TestSupport/Test.h>

// 머티리얼 그래프 색 시험이다(Docs/Design/MaterialEditor 5.8절 ME1c2b 세부 1–5, 5.10절 ME1c2b1):
// 제목색은 UE GetNodeTitleColor 규칙(판정 순서 — ScalarParameter는 Parameter보다 Float이 먼저,
// StaticSwitchParameter는 Bool이 아니라 Parameter), 핀은 흰색·마스크 출력 R·G·B·A 색·Surface
// Substrate 색, 연결선은 고정 흰색·Surface Substrate 색, hover 0.4, 도메인 둘이다.
namespace material_editor_visuals_tests_file {

using namespace rocks;
using editor::GraphVisualRegistry;
using editor::MaterialTitleRule;
using editor::MaterialTitleRuleColor;

namespace {

constexpr float ColorTolerance = 1e-4f;
constexpr LinearColor White{1.0f, 1.0f, 1.0f, 1.0f};

bool SameColor(LinearColor left, LinearColor right) noexcept {
    return math::Abs(left.r - right.r) <= ColorTolerance &&
           math::Abs(left.g - right.g) <= ColorTolerance &&
           math::Abs(left.b - right.b) <= ColorTolerance &&
           math::Abs(left.a - right.a) <= ColorTolerance;
}

// 따로 계산한 sRGB decode 값과 비교한다(소수 여섯 자리 값이라 허용 오차가 크다).
constexpr float DecodeTolerance = 1e-3f;

bool SameColorLoose(LinearColor left, LinearColor right) noexcept {
    return math::Abs(left.r - right.r) <= DecodeTolerance &&
           math::Abs(left.g - right.g) <= DecodeTolerance &&
           math::Abs(left.b - right.b) <= DecodeTolerance &&
           math::Abs(left.a - right.a) <= DecodeTolerance;
}

// 종류의 정적 핀 중 방향·열쇠가 맞는 것이다(없으면 nullptr).
const nodegraph::PinDescriptor* FindStaticPin(const nodegraph::RegisteredNodeType& node,
                                              nodegraph::PinDirection direction,
                                              Name key) noexcept {
    for (const nodegraph::PinDescriptor& pin : node.descriptor.staticPins) {
        if (pin.direction == direction && pin.key == key) {
            return &pin;
        }
    }

    return nullptr;
}

// 이름 목록에 같은 이름이 두 번 있으면 참이다.
bool HasDuplicateNodeType(Span<const StringView> nodeTypes) noexcept {
    for (usize i = 0; i < nodeTypes.Size(); ++i) {
        for (usize j = i + 1; j < nodeTypes.Size(); ++j) {
            if (nodeTypes[i] == nodeTypes[j]) {
                return true;
            }
        }
    }

    return false;
}

// 머티리얼 catalog와 색 테이블이다.
struct VisualsBench {
    // schema가 생성 때 이름을 intern하므로 pool을 먼저 초기화한다(멤버 선언 순서).
    VisualsBench() noexcept
        : names(allocator), namesReady(static_cast<bool>(names.Initialize())),
          catalog(allocator, names) {
    }

    bool MakeVisuals() noexcept {
        auto made = editor::MakeMaterialEditorVisuals(allocator, catalog.Registry());
        if (!made) {
            return false;
        }

        visuals = made.Value();
        return true;
    }

    bool FindDomains() noexcept {
        domain = Find(material::MaterialDomainName);
        functionDomain = Find(material::MaterialFunctionDomainName);
        return !domain.IsNone() && !functionDomain.IsNone();
    }

    Name Find(StringView text) const noexcept {
        auto found = names.TryFind(text);
        return found ? found.Value() : Name();
    }

    LinearColor Title(StringView type) const noexcept {
        return visuals->NodeTitleColor(domain, Find(type));
    }

    // type 노드의 key 데이터 핀 색이다(connected — 연결 상태).
    LinearColor Pin(StringView type, StringView key, material::MaterialPinType pinType,
                    bool connected = false) const noexcept {
        return visuals->PinColor(domain, Find(type), Find(key), nodegraph::PinKind::Data,
                                 static_cast<nodegraph::PinTypeId>(pinType), connected);
    }

    // 두 끝 타입의 연결선 색이다.
    LinearColor Wire(material::MaterialPinType outputType,
                     material::MaterialPinType inputType) const noexcept {
        return visuals->WireColor(domain, nodegraph::PinKind::Data,
                                  static_cast<nodegraph::PinTypeId>(outputType),
                                  static_cast<nodegraph::PinTypeId>(inputType));
    }

    SystemAllocator allocator;
    NamePool names;
    bool namesReady = false;
    MaterialCookCatalog catalog;
    SharedPtr<const GraphVisualRegistry> visuals;
    Name domain;
    Name functionDomain;
};

} // namespace

TEST(MaterialEditor_VisualsFollowUnrealRules) {
    // 테이블의 종류 이름은 모두 대응표의 노드 종류이고 겹치지 않는다(테이블 오류는 시험이 잡는다).
    const Span<const editor::MaterialTitleRuleEntry> titleRules =
        editor::MaterialTitleRuleEntries();
    for (usize i = 0; i < titleRules.Size(); ++i) {
        CHECK(editor::MaterialIsCatalogNodeType(titleRules[i].nodeType));
        for (usize j = i + 1; j < titleRules.Size(); ++j) {
            CHECK(titleRules[i].nodeType != titleRules[j].nodeType);
        }
    }

    for (const StringView nodeType : editor::MaterialMaskColorlessNodeTypes()) {
        CHECK(editor::MaterialIsCatalogNodeType(nodeType));
    }

    CHECK(!HasDuplicateNodeType(editor::MaterialMaskColorlessNodeTypes()));

    VisualsBench bench;
    REQUIRE(bench.namesReady);
    REQUIRE(bench.catalog.Initialize());
    REQUIRE(bench.MakeVisuals());
    REQUIRE(bench.FindDomains());
    const GraphVisualRegistry& visuals = *bench.visuals;
    CHECK(visuals.DomainCount() == 2);

    // 제목색: UE 판정 순서.
    CHECK(SameColor(bench.Title(material::MaterialOutputNodeTypeName),
                    MaterialTitleRuleColor(MaterialTitleRule::Result)));
    CHECK(SameColor(bench.Title("Material.Constant"),
                    MaterialTitleRuleColor(MaterialTitleRule::Float)));
    CHECK(SameColor(bench.Title("Material.ScalarParameter"),
                    MaterialTitleRuleColor(MaterialTitleRule::Float)));
    CHECK(SameColor(bench.Title("Material.Constant3"),
                    MaterialTitleRuleColor(MaterialTitleRule::Vector)));
    CHECK(SameColor(bench.Title("Material.TextureSample"),
                    MaterialTitleRuleColor(MaterialTitleRule::Object)));
    CHECK(SameColor(bench.Title("Material.TextureSampleParameter2D"),
                    MaterialTitleRuleColor(MaterialTitleRule::Object)));
    CHECK(SameColor(bench.Title("Material.TextureCoordinate"),
                    MaterialTitleRuleColor(MaterialTitleRule::Event)));
    CHECK(SameColor(bench.Title("Material.FunctionCall"),
                    MaterialTitleRuleColor(MaterialTitleRule::FunctionCall)));
    CHECK(SameColor(bench.Title("Material.StaticBool"),
                    MaterialTitleRuleColor(MaterialTitleRule::Bool)));
    CHECK(SameColor(bench.Title("Material.StaticSwitchParameter"),
                    MaterialTitleRuleColor(MaterialTitleRule::Parameter)));
    CHECK(SameColor(bench.Title("Material.Add"), editor::MaterialPureFunctionTitleColor));
    // UE는 바이트 색을 sRGB decode한다(0·128·128 → 0·0.2158·0.2158).
    const LinearColor parameter = MaterialTitleRuleColor(MaterialTitleRule::Parameter);
    CHECK(math::Abs(parameter.r) <= ColorTolerance);
    CHECK(math::Abs(parameter.g - 0.2158605f) <= 1e-3f);
    CHECK(math::Abs(parameter.b - 0.2158605f) <= 1e-3f);
    // Substrate(바이트 181·29·230 → 0.4621·0.0123·0.7913 — sRGB decode).
    const LinearColor substrate = MaterialTitleRuleColor(MaterialTitleRule::Substrate);
    CHECK(math::Abs(substrate.r - 0.462077f) <= 1e-3f);
    CHECK(math::Abs(substrate.g - 0.012286f) <= 1e-3f);
    CHECK(math::Abs(substrate.b - 0.791298f) <= 1e-3f);
    CHECK(SameColor(bench.Title("Material.SurfaceUnlit"), substrate));

    // 함수 도메인도 같은 테이블이다(제목색·마스크 핀).
    CHECK(SameColor(visuals.NodeTitleColor(bench.functionDomain, bench.Find("Material.Constant")),
                    MaterialTitleRuleColor(MaterialTitleRule::Float)));
    CHECK(SameColor(
        visuals.NodeTitleColor(bench.functionDomain, bench.Find("Material.FunctionOutput")),
        MaterialTitleRuleColor(MaterialTitleRule::Result)));
    CHECK(SameColor(visuals.NodeTitleColor(bench.functionDomain, bench.Find("Material.Add")),
                    editor::MaterialPureFunctionTitleColor));
    CHECK(SameColor(
        visuals.PinColor(bench.functionDomain, bench.Find("Material.Constant3"), bench.Find("R"),
                         nodegraph::PinKind::Data,
                         static_cast<nodegraph::PinTypeId>(material::MaterialPinType::Float1),
                         false),
        LinearColor{1.0f, 0.0f, 0.0f, 1.0f}));

    // 핀: 일반 입력 흰색, 마스크 출력 R·G·B 색, A 회색, 그 밖 출력 흰색, Surface 타입 흰색(연결 안
    // 된 Surface 핀 색은 ME1c2b1b 시험).
    const Name add = bench.Find("Material.Add");
    CHECK(SameColor(
        visuals.PinColor(bench.domain, add, bench.Find("A"), nodegraph::PinKind::Data,
                         static_cast<nodegraph::PinTypeId>(material::MaterialPinType::Numeric),
                         false),
        White));
    using material::MaterialPinType;
    CHECK(SameColor(bench.Pin("Material.Constant3", "R", MaterialPinType::Float1),
                    LinearColor{1.0f, 0.0f, 0.0f, 1.0f}));
    CHECK(SameColor(bench.Pin("Material.Constant3", "G", MaterialPinType::Float1),
                    LinearColor{0.0f, 1.0f, 0.0f, 1.0f}));
    CHECK(SameColor(bench.Pin("Material.Constant3", "B", MaterialPinType::Float1),
                    LinearColor{0.0f, 0.0f, 1.0f, 1.0f}));
    CHECK(SameColor(bench.Pin("Material.TextureSample", "A", MaterialPinType::Float1),
                    editor::MaterialAlphaPinColor));
    CHECK(SameColor(bench.Pin("Material.TextureSample", "RGB", MaterialPinType::Float3), White));
    CHECK(SameColor(visuals.PinColor(bench.domain, nodegraph::PinKind::Data,
                                     static_cast<nodegraph::PinTypeId>(MaterialPinType::Surface)),
                    White));
    CHECK(SameColor(
        visuals.PinColor(bench.domain, nodegraph::PinKind::Data, nodegraph::UnresolvedPinType),
        White));

    // 마스크 색 제외 종류의 등록된 노드는 출력마다 핀별 색 없이 타입 색만 쓴다(R·G·B·A 이름의
    // 출력도 마스크 색이 아니다 — 연결된 상태로 보아 연결 안 된 Surface 색을 빼고 비교한다). 확인한
    // 핀이 없으면 시험이 빈 채로 통과하므로 센다.
    uint32 colorlessPins = 0;
    for (const StringView nodeType : editor::MaterialMaskColorlessNodeTypes()) {
        const Name type = bench.Find(nodeType);
        const nodegraph::RegisteredNodeType* registered =
            !type.IsNone() ? bench.catalog.Registry().FindNodeType(bench.domain, type) : nullptr;
        if (registered == nullptr) {
            continue;
        }

        for (const nodegraph::PinDescriptor& pin : registered->descriptor.staticPins) {
            if (pin.direction != nodegraph::PinDirection::Output) {
                continue;
            }

            CHECK(SameColor(visuals.PinColor(bench.domain, type, pin.key, pin.kind, pin.type, true),
                            visuals.PinColor(bench.domain, pin.kind, pin.type)));
            ++colorlessPins;
        }
    }

    CHECK(colorlessPins > 0);

    // 연결선: 고정 흰색, Surface 출력은 Substrate 색, hover 0.4(도메인 둘).
    CHECK(SameColor(bench.Wire(MaterialPinType::Float1, MaterialPinType::Numeric), White));
    CHECK(SameColor(bench.Wire(MaterialPinType::Surface, MaterialPinType::Surface),
                    editor::MaterialSubstrateColor));
    CHECK(visuals.HoverDeemphasisDarkFraction(bench.domain) ==
          editor::MaterialHoverDeemphasisDarkFraction);
    CHECK(visuals.HoverDeemphasisDarkFraction(bench.functionDomain) ==
          editor::MaterialHoverDeemphasisDarkFraction);
    CHECK(SameColor(visuals.WireColor(bench.functionDomain, nodegraph::PinKind::Data,
                                      static_cast<nodegraph::PinTypeId>(MaterialPinType::Surface),
                                      nodegraph::UnresolvedPinType),
                    editor::MaterialSubstrateColor));
}

// 출력 마스크 테이블과 Substrate 핀 규칙(5.8절 ME1c2b1b 세부 2–4, 5.10절 ME1c2b1b).
TEST(MaterialEditor_VisualsFollowUnrealMasksAndSubstrate) {
    using material::MaterialPinType;
    VisualsBench bench;
    REQUIRE(bench.namesReady);
    REQUIRE(bench.catalog.Initialize());
    REQUIRE(bench.MakeVisuals());
    REQUIRE(bench.FindDomains());
    const nodegraph::NodeTypeRegistry& registry = bench.catalog.Registry();
    const GraphVisualRegistry& visuals = *bench.visuals;

    // 테이블 줄마다 종류가 대응표에 있다. 노드가 등록됐으면 정적 줄은 그 열쇠의 정적 출력 핀이 있고
    // (노드에 동적 핀 함수가 있어도 — TextureSample·SceneDepth), 동적 줄은 노드에 동적 핀 함수가
    // 있고 그 열쇠가 정적 출력이 아니다(열쇠는 MaterialSchema
    // MaterialDynamicPins_DynamicParameterOutputs가 본다). 그 핀은 채널 색이다. 확인한 줄이 없으면
    // 빈 채로 통과하므로 센다(5.8절 개정 16).
    uint32 checkedRows = 0;
    uint32 dynamicRows = 0;
    for (const editor::MaterialOutputMaskEntry& mask : editor::MaterialOutputMaskEntries()) {
        CHECK(editor::MaterialIsCatalogNodeType(mask.nodeType));
        const Name type = bench.Find(mask.nodeType);
        const nodegraph::RegisteredNodeType* registered =
            !type.IsNone() ? registry.FindNodeType(bench.domain, type) : nullptr;
        if (registered == nullptr) {
            continue;
        }

        const Name key = bench.Find(mask.outputKey);
        CHECK(!key.IsNone());
        const nodegraph::PinDescriptor* output =
            FindStaticPin(*registered, nodegraph::PinDirection::Output, key);
        if (mask.dynamicPin) {
            CHECK(registered->descriptor.dynamicPins != nullptr);
            CHECK(output == nullptr);
            CHECK(SameColor(visuals.PinColor(bench.domain, type, key, nodegraph::PinKind::Data,
                                             nodegraph::UnresolvedPinType, false),
                            editor::MaterialMaskChannelColor(mask.channel)));
            ++dynamicRows;
            continue;
        }

        CHECK(output != nullptr);
        if (output == nullptr) {
            continue;
        }

        CHECK(
            SameColor(visuals.PinColor(bench.domain, type, key, output->kind, output->type, false),
                      editor::MaterialMaskChannelColor(mask.channel)));
        ++checkedRows;
    }

    CHECK(checkedRows > 0);
    CHECK(dynamicRows > 0);
    // (종류, 열쇠) 쌍은 겹치지 않는다(뒤 줄이 앞 줄을 덮으므로).
    const Span<const editor::MaterialOutputMaskEntry> masks = editor::MaterialOutputMaskEntries();
    for (usize i = 0; i < masks.Size(); ++i) {
        for (usize j = i + 1; j < masks.Size(); ++j) {
            CHECK(masks[i].nodeType != masks[j].nodeType ||
                  masks[i].outputKey != masks[j].outputKey);
        }
    }

    const LinearColor substrate = editor::MaterialSubstrateColor;
    const nodegraph::PinTypeId surfaceType =
        static_cast<nodegraph::PinTypeId>(MaterialPinType::Surface);
    const bool states[] = {true, false};
    // Substrate BSDF 종류는 대응표에 있고 겹치지 않는다. 등록된 종류마다 정적 Surface 출력이 하나
    // 이상이고 두 연결 상태 모두 Substrate 색이다.
    uint32 bsdfOutputs = 0;
    for (const StringView nodeType : editor::MaterialSubstrateBsdfNodeTypes()) {
        CHECK(editor::MaterialIsCatalogNodeType(nodeType));
        const Name type = bench.Find(nodeType);
        const nodegraph::RegisteredNodeType* registered =
            !type.IsNone() ? registry.FindNodeType(bench.domain, type) : nullptr;
        if (registered == nullptr) {
            continue;
        }

        uint32 surfaceOutputs = 0;
        for (const nodegraph::PinDescriptor& pin : registered->descriptor.staticPins) {
            if (pin.direction != nodegraph::PinDirection::Output || pin.type != surfaceType) {
                continue;
            }

            for (const bool connected : states) {
                CHECK(SameColor(
                    visuals.PinColor(bench.domain, type, pin.key, pin.kind, pin.type, connected),
                    substrate));
            }

            ++surfaceOutputs;
        }

        CHECK(surfaceOutputs > 0);
        bsdfOutputs += surfaceOutputs;
    }

    CHECK(bsdfOutputs > 0);
    CHECK(!HasDuplicateNodeType(editor::MaterialSubstrateBsdfNodeTypes()));
    // 함수 종류 테이블은 대응표에 있고 겹치지 않는다.
    for (const StringView nodeType : editor::MaterialSubstrateFunctionNodeTypes()) {
        CHECK(editor::MaterialIsCatalogNodeType(nodeType));
    }

    CHECK(!HasDuplicateNodeType(editor::MaterialSubstrateFunctionNodeTypes()));
    // 연산 입력 줄마다 종류가 대응표에 있고, 등록된 노드의 그 열쇠가 Surface 정적 입력 핀이다.
    uint32 operatorRows = 0;
    for (const editor::MaterialSubstrateOperatorInput& operatorInput :
         editor::MaterialSubstrateOperatorInputs()) {
        CHECK(editor::MaterialIsCatalogNodeType(operatorInput.nodeType));
        const Name type = bench.Find(operatorInput.nodeType);
        const nodegraph::RegisteredNodeType* registered =
            !type.IsNone() ? registry.FindNodeType(bench.domain, type) : nullptr;
        REQUIRE(registered != nullptr);
        const nodegraph::PinDescriptor* input = FindStaticPin(
            *registered, nodegraph::PinDirection::Input, bench.Find(operatorInput.inputKey));
        REQUIRE(input != nullptr);
        CHECK(input->type == surfaceType);
        ++operatorRows;
    }

    CHECK(operatorRows > 0);
    // 마스크 색 제외 종류는 테이블에 없다.
    for (const editor::MaterialOutputMaskEntry& mask : editor::MaterialOutputMaskEntries()) {
        for (const StringView colorless : editor::MaterialMaskColorlessNodeTypes()) {
            CHECK(mask.nodeType != colorless);
        }
    }

    // 리뷰가 든 출력과 기존 대표다(이름이 R·G·B·A가 아닌 마스크 출력 포함).
    const LinearColor red = editor::MaterialRedPinColor;
    const LinearColor green = editor::MaterialGreenPinColor;
    const LinearColor blue = editor::MaterialBluePinColor;
    const LinearColor alpha = editor::MaterialAlphaPinColor;
    CHECK(SameColor(bench.Pin("Material.PixelDepth", "Result", MaterialPinType::Float1), red));
    CHECK(SameColor(bench.Pin("Material.SceneDepth", "Result", MaterialPinType::Float1), red));
    CHECK(SameColor(bench.Pin("Material.WorldPosition", "Z", MaterialPinType::Float1), blue));
    CHECK(
        SameColor(bench.Pin("Material.DoubleVectorParameter", "X", MaterialPinType::Float1), red));
    CHECK(SameColor(bench.Pin("Material.DoubleVectorParameter", "Y", MaterialPinType::Float1),
                    green));
    CHECK(
        SameColor(bench.Pin("Material.DoubleVectorParameter", "Z", MaterialPinType::Float1), blue));
    CHECK(SameColor(bench.Pin("Material.DoubleVectorParameter", "W", MaterialPinType::Float1),
                    alpha));
    CHECK(SameColor(bench.Pin("Material.Constant3", "R", MaterialPinType::Float1), red));
    CHECK(SameColor(bench.Pin("Material.Constant3", "G", MaterialPinType::Float1), green));
    CHECK(SameColor(bench.Pin("Material.Constant3", "B", MaterialPinType::Float1), blue));
    CHECK(SameColor(bench.Pin("Material.TextureSample", "A", MaterialPinType::Float1), alpha));
    // 마스크가 RGBA 전체인 출력은 흰색이다.
    CHECK(SameColor(bench.Pin("Material.Constant3", "Result", MaterialPinType::Float3), White));
    // 동적 핀(DynamicParameter 출력 0–3 → Param1–4)도 색이 있다.
    CHECK(
        SameColor(bench.Pin("Material.DynamicParameter", "Param1", MaterialPinType::Float1), red));
    CHECK(SameColor(bench.Pin("Material.DynamicParameter", "Param4", MaterialPinType::Float1),
                    alpha));

    // Substrate accent: UE AccentBlue #26BBFF·AccentGreen #8BC24A의 sRGB decode다.
    const LinearColor color0 = editor::MaterialSubstrateOperatorColor0();
    const LinearColor color1 = editor::MaterialSubstrateOperatorColor1();
    CHECK(SameColorLoose(color0, LinearColor{0.019382f, 0.496933f, 1.0f, 1.0f}));
    CHECK(SameColorLoose(color1, LinearColor{0.258183f, 0.539479f, 0.068478f, 1.0f}));

    // 연산 입력: 연결되면 accent, 안 되면 Substrate 색이다.
    struct OperatorCase {
        StringView type;
        StringView first;
        StringView second;
    };

    const OperatorCase operators[] = {{"Material.SurfaceVerticalLayer", "Top", "Base"},
                                      {"Material.SurfaceHorizontalMix", "Background", "Foreground"},
                                      {"Material.SurfaceSelect", "A", "B"},
                                      {"Material.SurfaceAdd", "A", "B"}};
    for (const OperatorCase& operatorCase : operators) {
        CHECK(SameColor(
            bench.Pin(operatorCase.type, operatorCase.first, MaterialPinType::Surface, true),
            color0));
        CHECK(SameColor(
            bench.Pin(operatorCase.type, operatorCase.second, MaterialPinType::Surface, true),
            color1));
        CHECK(SameColor(
            bench.Pin(operatorCase.type, operatorCase.first, MaterialPinType::Surface, false),
            substrate));
        CHECK(SameColor(
            bench.Pin(operatorCase.type, operatorCase.second, MaterialPinType::Surface, false),
            substrate));
        // 연산 출력(BSDF 파생)은 연결 상태와 상관없이 Substrate 색이다.
        CHECK(SameColor(bench.Pin(operatorCase.type, "Result", MaterialPinType::Surface, true),
                        substrate));
    }

    // BSDF Surface 출력: 연결 상태와 상관없이 Substrate 색이다.
    CHECK(SameColor(bench.Pin("Material.SurfaceUnlit", "Result", MaterialPinType::Surface, true),
                    substrate));
    CHECK(SameColor(bench.Pin("Material.SurfaceUnlit", "Result", MaterialPinType::Surface, false),
                    substrate));
    // 그 밖의 Surface 입력: 연결되면 흰색, 안 되면 Substrate 색이다(SurfaceWeight A).
    CHECK(
        SameColor(bench.Pin("Material.SurfaceWeight", "A", MaterialPinType::Surface, true), White));
    CHECK(SameColor(bench.Pin("Material.SurfaceWeight", "A", MaterialPinType::Surface, false),
                    substrate));
    // 함수 호출·입력·출력: Surface 핀(동적 핀 열쇠 — P_<id>)은 언제나 Substrate 색이다(함수
    // 도메인도).
    auto dynamicKey = bench.names.TryIntern("P_00000000000000000000000000000001");
    REQUIRE(dynamicKey);
    for (const bool connected : states) {
        CHECK(SameColor(visuals.PinColor(bench.functionDomain, bench.Find("Material.FunctionInput"),
                                         dynamicKey.Value(), nodegraph::PinKind::Data, surfaceType,
                                         connected),
                        substrate));
        CHECK(SameColor(visuals.PinColor(bench.domain, bench.Find("Material.FunctionCall"),
                                         dynamicKey.Value(), nodegraph::PinKind::Data, surfaceType,
                                         connected),
                        substrate));
        CHECK(SameColor(visuals.PinColor(bench.functionDomain,
                                         bench.Find("Material.FunctionOutput"), dynamicKey.Value(),
                                         nodegraph::PinKind::Data, surfaceType, connected),
                        substrate));
    }
    // 결과 노드 Surface 입력: 두 상태 모두 흰색이다(UE 결과 노드 핀은 PC_MaterialInput).
    CHECK(SameColor(
        bench.Pin(material::MaterialOutputNodeTypeName, "Surface", MaterialPinType::Surface, true),
        White));
    CHECK(SameColor(
        bench.Pin(material::MaterialOutputNodeTypeName, "Surface", MaterialPinType::Surface, false),
        White));
    // Surface 입력으로 들어가는 연결선은 Substrate 색이다(출력이 Surface가 아니어도).
    CHECK(SameColor(bench.Wire(MaterialPinType::Numeric, MaterialPinType::Surface), substrate));
    CHECK(SameColor(bench.Wire(MaterialPinType::Surface, MaterialPinType::Surface), substrate));
    CHECK(SameColor(bench.Wire(MaterialPinType::Float3, MaterialPinType::Float3), White));
}

} // namespace material_editor_visuals_tests_file

#endif
