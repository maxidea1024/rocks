#include <Core/Math/MathUtility.h>
#include <GraphView/GraphDomainVisuals.h>
#include <GraphView/GraphWireLook.h>
#include <TestSupport/Test.h>

// 연결선 모양 시험이다(Docs/Design/NodeGraph 11.4절 NG5b2·GD-V15): 종류별 두께, 고아 빨강, 비활성
// 끝(색 ×0.5·두께 0.5), hover 시간 비율(0·0.75·1.05·1.35초), 강조·약화 섞기.

using namespace rocks;

namespace graph_wire_look_tests_file {

using editor::ApplyWireEmphasis;
using editor::ComputeWireHoverFraction;
using editor::ComputeWireLook;
using editor::GraphWireLook;
using nodegraph::PinKind;

namespace {

constexpr float Tolerance = 1e-4f;
constexpr LinearColor Base{0.4f, 0.8f, 0.2f, 1.0f};

bool Near(float a, float b) noexcept {
    return math::Abs(a - b) <= Tolerance;
}

bool SameColor(LinearColor a, LinearColor b) noexcept {
    return Near(a.r, b.r) && Near(a.g, b.g) && Near(a.b, b.b) && Near(a.a, b.a);
}

} // namespace

TEST(GraphView_WireLook) {
    const GraphWireLook data = ComputeWireLook(Base, PinKind::Data, false, false);
    CHECK(SameColor(data.color, Base) && Near(data.thickness, editor::GraphDataWireThickness));
    const GraphWireLook flow = ComputeWireLook(Base, PinKind::Flow, false, false);
    CHECK(Near(flow.thickness, 2.5f));
    const GraphWireLook orphan = ComputeWireLook(Base, PinKind::Data, true, false);
    CHECK(SameColor(orphan.color, editor::GraphErrorColor));
    // 비활성 끝은 알파까지 반이다(UE FLinearColor *= 0.5).
    const GraphWireLook disabled = ComputeWireLook(Base, PinKind::Flow, false, true);
    CHECK(SameColor(disabled.color, {0.2f, 0.4f, 0.1f, 0.5f}));
    CHECK(Near(disabled.thickness, 0.5f));
    // 쓰이지 않는 핀에 닿은 선은 색만 흐리다(UE FMaterialGraphConnectionDrawingPolicy).
    const GraphWireLook inactive = ComputeWireLook(Base, PinKind::Data, false, false, true);
    CHECK(SameColor(inactive.color, editor::GraphInactiveWireColor));
    CHECK(Near(inactive.thickness, editor::GraphDataWireThickness));
}

// 시간 비율: 0.75초까지 0, 그 뒤 0.6초 동안 SmoothStep(가운데 0.5), 끝나면 1이다.
TEST(GraphView_WireHoverFraction) {
    CHECK(Near(ComputeWireHoverFraction(0.0), 0.0f));
    CHECK(Near(ComputeWireHoverFraction(0.75), 0.0f));
    CHECK(Near(ComputeWireHoverFraction(1.05), 0.5f));
    CHECK(Near(ComputeWireHoverFraction(1.35), 1.0f));
    CHECK(Near(ComputeWireHoverFraction(10.0), 1.0f));
}

// 강조: 얇은 선은 ×3.5, 두꺼운 선(≥ 2.5)은 ×2.5까지 시간 비율로 굵어지고 흰색 쪽으로 0.25 섞인다.
// 약화: (0, 0, 0, 0.5) 쪽으로 darkFraction × 시간 비율 섞인다.
TEST(GraphView_WireEmphasis) {
    const GraphWireLook data = ComputeWireLook(Base, PinKind::Data, false, false);
    const GraphWireLook full = ApplyWireEmphasis(data, true, 0.8f, 1.0f);
    // 데이터 선(2)은 얇은 선이라 ×3.5다.
    const float thin = editor::GraphDataWireThickness;
    CHECK(Near(full.thickness, thin * editor::GraphWireEmphasisThinScale));
    CHECK(SameColor(full.color, {0.55f, 0.85f, 0.4f, 1.0f}));
    const GraphWireLook half = ApplyWireEmphasis(data, true, 0.8f, 0.5f);
    CHECK(Near(half.thickness, thin + (thin * editor::GraphWireEmphasisThinScale - thin) * 0.5f));
    const GraphWireLook flow = ComputeWireLook(Base, PinKind::Flow, false, false);
    CHECK(Near(ApplyWireEmphasis(flow, true, 0.8f, 1.0f).thickness, 2.5f * 2.5f));

    const GraphWireLook dark = ApplyWireEmphasis(data, false, 0.8f, 1.0f);
    CHECK(Near(dark.thickness, thin));
    CHECK(SameColor(dark.color, {0.08f, 0.16f, 0.04f, 0.6f}));
    const GraphWireLook none = ApplyWireEmphasis(data, false, 0.8f, 0.0f);
    CHECK(SameColor(none.color, Base));
}

} // namespace graph_wire_look_tests_file
