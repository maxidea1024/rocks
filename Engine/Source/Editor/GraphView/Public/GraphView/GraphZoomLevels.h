#pragma once

#include <Base/Types.h>
#include <Core/Text/StringView.h>

namespace rocks::editor {

// 그래프 화면의 그리기 상세 등급이다(Docs/Design/NodeGraph 11.4절 GD-V7 — UE EGraphRenderingLOD).
// 확대 단계가 정한다. Low 이하는 핀 이름·핀 적중을 끄고, Lowest는 제목 글자 대신 색 막대를 그리고
// 그림자를 끈다. 노드 크기는 등급과 무관하다.
enum class GraphDetail : uint8 {
    Lowest,
    Low,
    Medium,
    Default,
    Full
};

// 확대 단계 하나다(배율·표시·상세 등급).
struct GraphZoomLevel {
    float amount = 1.0f;
    // 확대 표시 글이다(UE 표기 — 숫자·부호라 번역하지 않는다).
    StringView label;
    GraphDetail detail = GraphDetail::Default;
};

// UE 고정 확대 단계 20개다(SNodePanel.cpp FFixedZoomLevelsContainer 59–78행 값 그대로 —
// 0.675·1.675도 UE 표기 그대로다).
inline constexpr GraphZoomLevel GraphZoomLevels[] = {
    {0.100f, "-12", GraphDetail::Lowest},  {0.125f, "-11", GraphDetail::Lowest},
    {0.150f, "-10", GraphDetail::Lowest},  {0.175f, "-9", GraphDetail::Lowest},
    {0.200f, "-8", GraphDetail::Lowest},   {0.225f, "-7", GraphDetail::Low},
    {0.250f, "-6", GraphDetail::Low},      {0.375f, "-5", GraphDetail::Medium},
    {0.500f, "-4", GraphDetail::Medium},   {0.675f, "-3", GraphDetail::Medium},
    {0.750f, "-2", GraphDetail::Default},  {0.875f, "-1", GraphDetail::Default},
    {1.000f, "1:1", GraphDetail::Default}, {1.250f, "+1", GraphDetail::Default},
    {1.375f, "+2", GraphDetail::Default},  {1.500f, "+3", GraphDetail::Full},
    {1.675f, "+4", GraphDetail::Full},     {1.750f, "+5", GraphDetail::Full},
    {1.875f, "+6", GraphDetail::Full},     {2.000f, "+7", GraphDetail::Full},
};

inline constexpr int32 GraphZoomLevelCount =
    static_cast<int32>(sizeof(GraphZoomLevels) / sizeof(GraphZoomLevels[0]));

// 기본 단계(1:1)다. Ctrl 없이 휠로 이 단계를 넘어 확대하지 않는다(GD-V3).
inline constexpr int32 GraphDefaultZoomLevel = 12;

static_assert(GraphZoomLevelCount == 20, "UE has twenty fixed graph zoom levels");
static_assert(GraphZoomLevels[GraphDefaultZoomLevel].amount == 1.0f,
              "the default graph zoom level is 1:1");

} // namespace rocks::editor
