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
#include <MaterialSchema/MaterialUnrealClassEntry.h>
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

    LinearColor OutputPin(StringView type, StringView key,
                          material::MaterialPinType pinType) const noexcept {
        return visuals->PinColor(domain, Find(type), Find(key), nodegraph::PinKind::Data,
                                 static_cast<nodegraph::PinTypeId>(pinType));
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
    // 테이블의 UE 클래스는 모두 클래스 테이블에 있고 노드가 있다(테이블 오류는 시험이 잡는다).
    for (const editor::MaterialTitleRuleEntry& rule : editor::MaterialTitleRuleEntries()) {
        const material::MaterialUnrealClassEntry* entry =
            material::FindMaterialNodeForUnrealClass(rule.unrealClass);
        CHECK(entry != nullptr && !entry->node.IsEmpty());
    }

    for (const StringView unrealClass : editor::MaterialMaskColorlessClasses()) {
        CHECK(material::FindMaterialNodeForUnrealClass(unrealClass) != nullptr);
    }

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
                         static_cast<nodegraph::PinTypeId>(material::MaterialPinType::Float1)),
        LinearColor{1.0f, 0.0f, 0.0f, 1.0f}));

    // 핀: 일반 입력 흰색, 마스크 출력 R·G·B 색, A 회색, 그 밖 출력 흰색, Surface Substrate 색.
    const Name add = bench.Find("Material.Add");
    CHECK(SameColor(
        visuals.PinColor(bench.domain, add, bench.Find("A"), nodegraph::PinKind::Data,
                         static_cast<nodegraph::PinTypeId>(material::MaterialPinType::Numeric)),
        White));
    using material::MaterialPinType;
    CHECK(SameColor(bench.OutputPin("Material.Constant3", "R", MaterialPinType::Float1),
                    LinearColor{1.0f, 0.0f, 0.0f, 1.0f}));
    CHECK(SameColor(bench.OutputPin("Material.Constant3", "G", MaterialPinType::Float1),
                    LinearColor{0.0f, 1.0f, 0.0f, 1.0f}));
    CHECK(SameColor(bench.OutputPin("Material.Constant3", "B", MaterialPinType::Float1),
                    LinearColor{0.0f, 0.0f, 1.0f, 1.0f}));
    CHECK(SameColor(bench.OutputPin("Material.TextureSample", "A", MaterialPinType::Float1),
                    editor::MaterialAlphaPinColor));
    CHECK(SameColor(bench.OutputPin("Material.TextureSample", "RGB", MaterialPinType::Float3),
                    White));
    CHECK(SameColor(visuals.PinColor(bench.domain, nodegraph::PinKind::Data,
                                     static_cast<nodegraph::PinTypeId>(MaterialPinType::Surface)),
                    editor::MaterialSubstrateColor));
    CHECK(SameColor(
        visuals.PinColor(bench.domain, nodegraph::PinKind::Data, nodegraph::UnresolvedPinType),
        White));

    // 마스크 색 제외 클래스의 등록된 노드는 출력마다 핀별 색 없이 타입 색만 쓴다(R·G·B·A 이름의
    // 출력도 마스크 색이 아니다). 확인한 핀이 없으면 시험이 빈 채로 통과하므로 센다.
    uint32 colorlessPins = 0;
    for (const StringView unrealClass : editor::MaterialMaskColorlessClasses()) {
        const material::MaterialUnrealClassEntry* entry =
            material::FindMaterialNodeForUnrealClass(unrealClass);
        if (entry == nullptr || entry->node.IsEmpty()) {
            continue;
        }

        const Name type = bench.Find(entry->node);
        const nodegraph::RegisteredNodeType* registered =
            !type.IsNone() ? bench.catalog.Registry().FindNodeType(bench.domain, type) : nullptr;
        if (registered == nullptr) {
            continue;
        }

        for (const nodegraph::PinDescriptor& pin : registered->descriptor.staticPins) {
            if (pin.direction != nodegraph::PinDirection::Output) {
                continue;
            }

            CHECK(SameColor(visuals.PinColor(bench.domain, type, pin.key, pin.kind, pin.type),
                            visuals.PinColor(bench.domain, pin.kind, pin.type)));
            ++colorlessPins;
        }
    }

    CHECK(colorlessPins > 0);

    // 연결선: 고정 흰색, Surface 출력은 Substrate 색, hover 0.4(도메인 둘).
    CHECK(SameColor(visuals.WireColor(bench.domain, nodegraph::PinKind::Data,
                                      static_cast<nodegraph::PinTypeId>(MaterialPinType::Float1)),
                    White));
    CHECK(SameColor(visuals.WireColor(bench.domain, nodegraph::PinKind::Data,
                                      static_cast<nodegraph::PinTypeId>(MaterialPinType::Surface)),
                    editor::MaterialSubstrateColor));
    CHECK(visuals.HoverDeemphasisDarkFraction(bench.domain) ==
          editor::MaterialHoverDeemphasisDarkFraction);
    CHECK(visuals.HoverDeemphasisDarkFraction(bench.functionDomain) ==
          editor::MaterialHoverDeemphasisDarkFraction);
    CHECK(SameColor(visuals.WireColor(bench.functionDomain, nodegraph::PinKind::Data,
                                      static_cast<nodegraph::PinTypeId>(MaterialPinType::Surface)),
                    editor::MaterialSubstrateColor));
}

} // namespace material_editor_visuals_tests_file

#endif
