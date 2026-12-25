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

// 노드 종류 하나의 제목색 규칙이다. nodeType은 Rocks 노드 종류 이름(Material.*·플러그인 접두)이다.
struct MaterialTitleRuleEntry {
    StringView nodeType;
    MaterialTitleRule rule = MaterialTitleRule::Result;
};

// UE 출력 마스크의 단일 채널이다(UMaterialGraphNode::CreateOutputPins — PC_Mask 하위 종류).
enum class MaterialMaskChannel : uint8 {
    Red,
    Green,
    Blue,
    Alpha
};

// 출력 하나의 마스크 색 줄이다(5.8절 ME1c2b1b 세부 2). nodeType은 Rocks 노드 종류 이름, outputKey는
// 출력 핀 열쇠다. dynamicPin이 참이면 열쇠가 동적 핀 함수가 만드는 출력이다(정적 출력이 아니다 —
// DynamicParameter Param1–4). 거짓이면 노드에 동적 핀 함수가 있어도 정적 출력 핀이다.
struct MaterialOutputMaskEntry {
    StringView nodeType;
    StringView outputKey;
    MaterialMaskChannel channel = MaterialMaskChannel::Red;
    bool dynamicPin = false;
};

// Substrate 연산 입력 하나다(5.8절 ME1c2b1b 세부 3 — UE FSubstrateWidget::GetPinColor, 입력 0은
// Color0, 1은 Color1). inputKey는 Surface 타입 정적 입력 핀 열쇠다.
struct MaterialSubstrateOperatorInput {
    StringView nodeType;
    StringView inputKey;
    bool second = false;
};

// UE GraphEditorSettings·머티리얼 schema 기본 색이다(5.8절 ME1c2b 세부 1–3).
inline constexpr LinearColor MaterialPureFunctionTitleColor{0.4f, 0.85f, 0.35f, 1.0f};
inline constexpr LinearColor MaterialActivePinColor{1.0f, 1.0f, 1.0f, 1.0f};
inline constexpr LinearColor MaterialAlphaPinColor{0.5f, 0.5f, 0.5f, 1.0f};
// UE 마스크 핀 색이다(MaterialGraphSchema — Red·Green·BluePinColor). 파랑은 UE의 순수한 파랑이
// 어두운 바탕에서 거의 보이지 않아 밝힌다.
inline constexpr LinearColor MaterialRedPinColor{1.0f, 0.0f, 0.0f, 1.0f};
inline constexpr LinearColor MaterialGreenPinColor{0.0f, 1.0f, 0.0f, 1.0f};
inline constexpr LinearColor MaterialBluePinColor{0.07f, 0.2f, 1.0f, 1.0f};
// FSubstrateWidget::GetConnectionColor(0.16, 0.015, 0.24) × 4다.
inline constexpr LinearColor MaterialSubstrateColor{0.64f, 0.06f, 0.96f, 1.0f};
// 머티리얼 연결선 hover 약화 비율이다(MaterialGraphConnectionDrawingPolicy.cpp 41행).
inline constexpr float MaterialHoverDeemphasisDarkFraction = 0.4f;

// 규칙의 제목색이다.
LinearColor MaterialTitleRuleColor(MaterialTitleRule rule) noexcept;

// 이름이 대응표(MaterialUnrealClassEntries)의 노드 종류면 참이다(색 테이블 키 확인 — 5.8절 개정
// 16). 플러그인 노드도 대응표에 있다. 빈 이름은 거짓이다. 대응표를 처음부터 훑는다.
bool MaterialIsCatalogNodeType(StringView nodeType) noexcept;

// 노드 종류 → 제목색 규칙 테이블이다(UE 5.8 클래스 계층으로 판정해 대응표로 Rocks 종류로 옮긴 생성
// 결과 — 테이블에 없는 종류는 기본 PureFunctionCall 색). 이름이 겹치지 않는다. Named reroute는 노드
// 값 색이라 테이블에 없다(남는 차이). 수명: 정적 테이블이다.
Span<const MaterialTitleRuleEntry> MaterialTitleRuleEntries() noexcept;

// 마스크 핀 색을 달지 않는 노드 종류다(UE에서 bShowMaskColorsOnPin을 끄는 식과 그 값을 물려받는
// 파생 식에 대응 — 세부 2). 출력 마스크 테이블은 이 종류를 뺀 것이다.
Span<const StringView> MaterialMaskColorlessNodeTypes() noexcept;

// 마스크 채널의 핀 색이다(Alpha는 회색 MaterialAlphaPinColor).
LinearColor MaterialMaskChannelColor(MaterialMaskChannel channel) noexcept;

// 단일 채널 출력 마스크 테이블이다(ME1c2b1b 세부 2 — UE 5.8 생성자 출력 마스크를 부모 생성자부터
// 따라가 만든 생성 결과, 마스크 색 제외 종류는 뺌). 수명: 정적 테이블이다.
Span<const MaterialOutputMaskEntry> MaterialOutputMaskEntries() noexcept;

// Surface 출력이 언제나 Substrate 색인 BSDF 노드 종류다(ME1c2b1b 세부 3 — UE SubstrateBSDF 파생
// 식에 대응). 수명: 정적 테이블이다.
Span<const StringView> MaterialSubstrateBsdfNodeTypes() noexcept;

// Substrate 타입 핀(동적 핀 포함)이 연결 상태와 상관없이 Substrate 색인 함수 노드 종류다(ME1c2b1b
// 세부 3 — UE FunctionCall·FunctionInput·FunctionOutput). 수명: 정적 테이블이다.
Span<const StringView> MaterialSubstrateFunctionNodeTypes() noexcept;

// 연결됐을 때 accent 색인 Substrate 연산 입력 테이블이다(ME1c2b1b 세부 3). 수명: 정적 테이블이다.
Span<const MaterialSubstrateOperatorInput> MaterialSubstrateOperatorInputs() noexcept;

// Substrate 연산 입력 accent 색이다(UE FSubstrateWidget — AccentBlue #26BBFF·AccentGreen #8BC24A의
// sRGB decode). Color0은 위·배경·A, Color1은 아래·전경·B 입력이다.
LinearColor MaterialSubstrateOperatorColor0() noexcept;
LinearColor MaterialSubstrateOperatorColor1() noexcept;

// 머티리얼 그래프 시각 등록 테이블을 만든다(5.8절 ME1c2b 세부 1–5, ME1c2b1b 세부 2–4):
// Material·MaterialFunction 도메인 색 테이블(핀 흰색·연결 안 된 Surface 핀 Substrate 색·연결선
// Fixed 흰색과 한쪽 끝이 Surface면 Substrate 색·hover 0.4·제목 기본 PureFunctionCall 색), 등록부에
// 있는 종류의 제목색, 출력 마스크 테이블의 핀 색, Substrate 핀 규칙(연산 입력 accent·함수 노드·
// BSDF 출력·결과 노드 흰색).
//
// 사용 예:
//   auto visuals = MakeMaterialEditorVisuals(allocator, catalog.Registry());
//   if (visuals) { canvas->SetVisuals(visuals.Value()); }
//
// 오류: 등록부에 도메인 이름이나 schema가 없으면 NotFound, 할당 실패. 테이블의 종류 이름이
// 대응표(MaterialUnrealClassEntries)의 노드 종류가 아니거나, 마스크 줄의 등록된 노드에 그 열쇠의
// 출력 핀이 없으면(정적 핀만 본다 — 동적 핀 노드는 건너뜀) Error 로그를 한 번 남기고 그 줄을
// 건너뛴다 (테이블 오류 — 시험이 잡는다).
Result<SharedPtr<const GraphVisualRegistry>>
MakeMaterialEditorVisuals(Allocator& allocator,
                          const nodegraph::NodeTypeRegistry& registry) noexcept;

} // namespace rocks::editor
