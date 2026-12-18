#pragma once

#include <Core/Containers/Span.h>
#include <Core/Math/Color.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>

namespace rocks::nodegraph {

class NodeTypeRegistry;

} // namespace rocks::nodegraph

namespace rocks::editor {

class GraphVisualRegistry;

// UE UMaterialGraphNode::GetNodeTitleColor의 판정 규칙이다(Docs/Design/MaterialEditor 5.8절
// ME1c2b 세부 1 — MaterialGraphNode.cpp 234–337행). 판정 순서대로다(먼저 맞는 규칙이 이긴다).
enum class MaterialTitleRule : uint8 {
    Bool,
    Float,
    Vector,
    Object,
    Event,
    FunctionCall,
    Result,
    Parameter,
    Substrate
};

// UE 클래스 하나의 제목색 규칙이다. unrealClass는 MaterialUnrealClassEntries 키(U 접두)다.
struct MaterialTitleRuleEntry {
    StringView unrealClass;
    MaterialTitleRule rule = MaterialTitleRule::Result;
};

// UE GraphEditorSettings·머티리얼 schema 기본 색이다(5.8절 ME1c2b 세부 1–3).
inline constexpr LinearColor MaterialPureFunctionTitleColor{0.4f, 0.85f, 0.35f, 1.0f};
inline constexpr LinearColor MaterialActivePinColor{1.0f, 1.0f, 1.0f, 1.0f};
inline constexpr LinearColor MaterialAlphaPinColor{0.5f, 0.5f, 0.5f, 1.0f};
// FSubstrateWidget::GetConnectionColor(0.16, 0.015, 0.24) × 4다.
inline constexpr LinearColor MaterialSubstrateColor{0.64f, 0.06f, 0.96f, 1.0f};
// 머티리얼 연결선 hover 약화 비율이다(MaterialGraphConnectionDrawingPolicy.cpp 41행).
inline constexpr float MaterialHoverDeemphasisDarkFraction = 0.4f;

// 규칙의 제목색이다.
LinearColor MaterialTitleRuleColor(MaterialTitleRule rule) noexcept;

// UE 클래스 → 제목색 규칙 테이블이다(UE 5.8 클래스 계층으로 판정한 결과 — 테이블에 없는 클래스는
// 기본 PureFunctionCall 색). Named reroute는 노드 값 색이라 테이블에 없다(남는 차이). 수명: 정적
// 테이블이다.
Span<const MaterialTitleRuleEntry> MaterialTitleRuleEntries() noexcept;

// UE에서 bShowMaskColorsOnPin을 끄는 클래스와 그 값을 물려받는 파생 클래스다(마스크 핀 색을 달지
// 않는다 — 세부 2).
Span<const StringView> MaterialMaskColorlessClasses() noexcept;

// 머티리얼 그래프 시각 등록 테이블을 만든다(5.8절 ME1c2b 세부 1–5): Material·MaterialFunction
// 도메인 색 테이블(핀 흰색·Surface Substrate 색·연결선 Fixed 흰색과 Surface Substrate 색·hover
// 0.4·제목 기본 PureFunctionCall 색), 등록부에 있는 종류의 제목색, 마스크 출력 핀(R·G·B·A Float1)
// 색.
//
// 사용 예:
//   auto visuals = MakeMaterialEditorVisuals(allocator, catalog.Registry());
//   if (visuals) { canvas->SetVisuals(visuals.Value()); }
//
// 오류: 등록부에 도메인 이름이나 schema가 없으면 NotFound, 할당 실패. 테이블의 UE 클래스가 클래스
// 테이블에 없거나 노드가 비었으면 Error 로그를 남기고 그 줄을 건너뛴다(테이블 오류 — 시험이
// 잡는다).
Result<SharedPtr<const GraphVisualRegistry>>
MakeMaterialEditorVisuals(Allocator& allocator,
                          const nodegraph::NodeTypeRegistry& registry) noexcept;

} // namespace rocks::editor
