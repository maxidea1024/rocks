#pragma once

#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Containers/HashSet.h>
#include <Core/Hash/TypeHash.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <MaterialCompiler/MaterialAttributeEntry.h>
#include <MaterialCompiler/MaterialReachedNode.h>
#include <MaterialCompiler/MaterialDiagnosticCode.h>
#include <MaterialCompiler/MaterialIrBuilder.h>
#include <MaterialCompiler/MaterialIrModule.h>
#include <MaterialCompiler/MaterialTranslation.h>
#include <MaterialCompiler/MaterialListedParameter.h>
#include <MaterialCompiler/MaterialTargetField.h>
#include <MaterialCompiler/MaterialTranslationInput.h>
#include <MaterialSchema/MaterialNodeDefinition.h>
#include <MaterialSchema/MaterialOutputPins.h>

#include "AggregateLayout.h"
#include "CustomOutputState.h"
#include "DeferredModelCondition.h"
#include <NodeGraph/GraphFlatten.h>
#include "FunctionOverrideHit.h"
#include "FunctionSignature.h"
#include "NodeLowering.h"
#include "ReachedNodes.h"
#include "SurfaceRecord.h"

// 그래프 → IR 번역기 본체다(Docs/Design/MaterialSystem 6.3·6.8절). 먼저 출력 노드의 활성 핀에서
// 간선을 거슬러 닿는 노드를 반복(스택 없는 재귀가 아닌) 깊이 우선으로 훑어 의존 후위 순서를 만든다.
// 그 순서로 노드마다 lowering 함수를 한 번 부르므로, 함수가 요청하는 입력은 늘 이미 번역된 값이다
// (그래프 깊이가 C++ 스택을 쓰지 않는다). 훑는 중 회색 노드를 다시 만나면 순환(V2)이고 그 간선은
// 끊긴 값(NoIrValue)이다. lowering 함수는 LoweringContext로 이 객체에 입력 값을 요청한다.
//
// 오류 전파: 그래프 오류는 진단으로 남기고 값 자리에 NoIrValue를 돌려준다. NoIrValue를 받은 연산은
// 다시 진단하지 않고 NoIrValue를 낸다(UE 번역기의 INDEX_NONE과 같다). Result 실패는 할당 같은
// 시스템 오류뿐이다.
//
// 평가 문맥(6.9절): 정점·이전 정점·픽셀 문맥마다 그 진입점의 활성 출력 핀에서 따로 번역한다. 노드
// 결과는 문맥마다 기억하고(UE 셰이더 단계별 함수 상태·이전 프레임 키와 같다), IR 값은 문맥 사이에
// 공유한다. 같은 (코드, 노드, 핀, 문구) 진단은 한 번만 남는다.
namespace rocks::material::detail {

struct SurfaceClosurePlan;

// 평가 문맥이다(6.9절 — 번역 순서와 같다).
enum class EvaluationContext : uint8 {
    // Vertex 진입점(UE SF_Vertex).
    Vertex = 0,
    // VertexPrevious 진입점(UE bCompilingPreviousFrame).
    VertexPrevious = 1,
    // 픽셀 진입점들(UE SF_Pixel).
    Pixel = 2
};

// 순서 계획 밖에서 노드를 재귀로 번역할 때(의존을 미리 알 수 없는 요청)의 깊이 상한이다(6.8절
// GraphTooDeep). 계획된 번역은 재귀하지 않는다.
inline constexpr uint32 MaxLoweringDepth = 256;

// 머티리얼 하나가 참조할 수 있는 파라미터 컬렉션 수다(9.7절 — UE
// MaxNumParameterCollectionsPerMaterial, RE/Public/ParameterCollection.h:13–18).
inline constexpr usize MaxMaterialCollections = 2;

// post process 머티리얼 하나가 읽을 수 있는 UserSceneTexture 수다(UE
// kPostProcessMaterialInputCountMax — Renderer/Public/PostProcess/PostProcessMaterialInputs.h:15).
inline constexpr usize MaxUserSceneTextures = 5;

// 첫 UserSceneTexture의 scene texture id다(UE PPI_UserSceneTexture0 — MaterialSceneTextureId.h:80).
inline constexpr uint32 MaterialUserSceneTextureFirstId = 32;

// 함수·MaterialSample을 펼친 그래프의 노드 수 상한이다(6.12절 MS2e2 — 넘으면 V9). 간선은
// nodegraph::MaxGraphEdges까지다.
inline constexpr usize MaxExpandedMaterialNodes = 65536;

// 함수 호출 깊이 상한이다(주 그래프 호출이 1 — 넘으면 V9).
inline constexpr uint32 MaxFunctionCallDepth = 64;

// 파라미터를 모을 때의 노드 수 상한이다(MaterialEditor 15.4절). 번역에는 들지 않는 숨긴 레이어와 끈
// 호출까지 펼치므로 번역의 상한보다 크다.
inline constexpr usize MaxListedMaterialNodes = MaxExpandedMaterialNodes * 4;

// ReportInFunction의 "안쪽 함수 없음" 마커다.
inline constexpr uint32 NoInnerFunction = NumericLimits<uint32>::Max();

// 레이어 노드 하나의 레이어 수 상한이다(6.12절 MS2e3 — UE에는 상한이 없다, 넘으면 V14).
inline constexpr usize MaxMaterialLayers = 32;

// 번역기가 펼친 그래프를 쓰는 일이다. Reach와 List는 파라미터 모으기다(MaterialEditor 15.4절).
enum class GraphUse : uint8 {
    Translate,
    // 결과에 닿는 노드를 찾는다. 부르는 쪽의 핀 사본과 함수의 용도는 검사하지 않는다.
    Reach,
    // 파라미터를 모은다. 끈 호출과 숨긴 레이어, 구성이 틀린 레이어까지 모두 펼치고 잇지는 않는다.
    List
};

class Translator {
public:
    Translator(Allocator& allocator, const MaterialTranslationInput& input,
               MaterialTranslation& out) noexcept;

    Translator(const Translator&) = delete;
    Translator& operator=(const Translator&) = delete;

    // 번역 전체다(색인 → V8 → 출력 핀 → 진입점 → V4 → 모듈).
    Result<void> Run() noexcept;

    // 지금 static 값과 레이어 표시로 결과에 닿는 노드(펼친 id)를 out에 더한다(MaterialEditor
    // 15.4절). Run 대신 한 번만 부른다. 오류: 문서 도메인이 다르거나 출력 노드가 없으면
    // InvalidArgument, 할당 실패.
    Result<void> CollectReachedNodes(ReachedNodes& out) noexcept;

    // 모두 펼친 그래프의 파라미터 노드를 out에 더한다(MaterialEditor 15.4절). reached는
    // CollectReachedNodes의 결과다. Run 대신 한 번만 부른다. 오류: CollectReachedNodes와 같다.
    Result<void> ListParameters(const ReachedNodes& reached,
                                Array<MaterialListedParameter>& out) noexcept;

    // consumer 노드 입력 pin에 연결된 값이다. 연결이 없으면(비활성 노드가 통과 쌍 없이 끊은 경우
    // 포함) connected가 거짓이고 NoIrValue다.
    Result<IrValueId> LowerConnection(const nodegraph::GraphNode& consumer, Name pin,
                                      bool& connected) noexcept;

    // node의 출력 pin 값이다(처음이면 노드를 lowering한다).
    Result<IrValueId> LowerNodeOutput(const nodegraph::GraphNode& node, Name pin) noexcept;

    // 주 그래프의 노드다. 없으면 nullptr이다.
    const nodegraph::GraphNode* FindNode(Guid id) const noexcept;

    // consumer 노드 입력 pin에 실제 연결이 있는가. 비활성 노드는 통과 쌍을 따라가고 쌍이 없으면
    // 끊긴 것이다(NodeGraph 6.5절).
    bool HasConnection(const nodegraph::GraphNode& consumer, Name pin) const noexcept;

    // (node, pin) 입력·의존이 계획 때 순환(V2)으로 끊겼는가(pin None은 간선 없는 의존 — 이름 있는
    // 재경유).
    bool IsCut(Guid node, Name pin) const noexcept;

    // 노드 출력 하나를 기록한다(같은 핀을 두 번 기록하면 InvalidArgument — lowering 함수의 잘못).
    Result<void> RecordOutput(Guid node, Name pin, IrValueId value) noexcept;

    // 노드 미리보기 번역에서 색으로 바꿔 받는 입력(출력 노드)인가다(MaterialEditor 12.5b절).
    bool IsPreviewInput(const nodegraph::GraphNode& consumer) const noexcept;
    // 미리보는 노드의 출력 value를 색(Float3)으로 바꾼다. 색이 없으면 진단하고 NoIrValue다.
    Result<IrValueId> PreviewInput(LoweringContext& context, IrValueId value) noexcept;

    // 진단 하나다. 오류면 번역이 실패로 끝난다.
    Result<void> Report(nodegraph::GraphDiagnosticSeverity severity, MaterialDiagnosticCode code,
                        Guid node, Name pin, StringView message) noexcept;

    IrBuilder& Builder() noexcept {
        return builder_;
    }

    NamePool& Names() noexcept {
        return input_.names;
    }

    Allocator& GetAllocator() noexcept {
        return allocator_;
    }

    const MaterialTranslationInput& Input() const noexcept {
        return input_;
    }

    // 도달 판정 모드의 static 선택에서 고르지 않은 값 alternative를 고른 값 chosen에 묶는다(5.4절
    // V12 개정 65): CheckPending이 chosen에 닿으면 alternative도 조건부로 따라간다. chosen이
    // NoIrValue면 alternative를 뿌리로 삼는다(위쪽 근사). alternative가 NoIrValue면 아무것도 하지
    // 않는다.
    Result<void> AddStaticAlternative(IrValueId chosen, IrValueId alternative) noexcept;

    // 번역이 읽은 다른 에셋을 의존 목록에 더한다(같은 (역할, 에셋)은 한 번 — 6.12절 MS2e2).
    // 오류: 할당 실패.
    Result<void> AddDependency(MaterialDependencyRole role, Guid asset) noexcept;

    // 번역 중인 주 그래프다(Run이 찾은 뒤).
    const nodegraph::Graph& Graph() const noexcept {
        return *graph_;
    }

    // RVT 출력 노드 입력을 번역하는 중인가(6.11절 MS2d3 RVT 범위 — 픽셀 문맥, 결과 캐시는 따로).
    bool VirtualTextureScope() const noexcept {
        return virtualTextureScope_;
    }

    // 지금 번역 중인 평가 문맥이다.
    EvaluationContext Context() const noexcept {
        return context_;
    }

    // context 문맥에서 consumer 노드 입력 pin의 값이다(VertexInterpolator가 입력을 정점 문맥으로
    // 번역한다 — 6.9절 MS2b4a). 끝나면 지금 문맥으로 돌아온다.
    Result<IrValueId> LowerInContext(EvaluationContext context,
                                     const nodegraph::GraphNode& consumer, Name pin,
                                     bool& connected) noexcept;

    // 번역 대상이다. field를 읽은 항목으로 기록한다(6.9절 MS2b3).
    const MaterialTranslationTarget& Target(MaterialTargetField field) noexcept {
        out_.consultedTarget |= ToMask(field);
        return input_.target;
    }

    // 자기 샘플러를 쓰는 텍스처 slot(출처, id)을 센다. samplers는 그 slot의 샘플러 수다(SVT slot은
    // tile 샘플러 둘 — 6.14절 7항). 이미 센 slot이면 그대로 참이고, 번역 대상 maxSamplers를 넘으면
    // 넣지 않고 거짓이다(6.10절 MS2c3 V9). count는 넣은 뒤의 샘플러 수다.
    Result<bool> ReferenceSampler(uint8 source, Guid id, uint32 samplers, uint32& count) noexcept;

    // UserSceneTexture 이름을 번호로 바꾼다(처음 참조 순). 상한을 넘으면 거짓이다(6.10절 MS2c4).
    Result<bool> ReferenceUserSceneTexture(StringView name, uint32& index) noexcept;

    // 표면 기록 하나를 더하고 그 표면 값(IR SurfaceRef)을 돌려준다(6.11절 MS2d1).
    Result<IrValueId> AddSurface(const SurfaceRecord& record) noexcept;
    // 속성 기록 하나를 더하고 그 속성 집합 값(IR AttributesRef)을 돌려준다(6.12절 MS2e1). 같은
    // Guid가 둘이면 뒤의 것이 이긴다.
    Result<IrValueId> AddAttributes(Span<const MaterialAttributeEntry> entries) noexcept;
    // 속성 집합 값의 칸을 out에 복사한다(아니면 false).
    Result<bool> CopyAttributes(IrValueId value, Array<MaterialAttributeEntry>& out) const noexcept;
    // 사용자 aggregate 배치다(6.12절 개정 88). 해석한 asset의 배치 번호(없으면
    // NoAggregateLayout)다.
    uint32 FindAggregateLayout(Guid asset) const noexcept;
    // 배치 하나를 더하고 그 번호를 돌려준다(slots는 번역기 칸 테이블 밖의 배열이어야 한다).
    Result<uint32> AddAggregateLayout(Guid asset, StringView name,
                                      Span<const AggregateSlot> slots) noexcept;
    const AggregateLayout& AggregateLayoutAt(uint32 layout) const noexcept {
        return aggregateLayouts_[layout];
    }

    // 배치의 칸 index번째다(index < slotCount).
    const AggregateSlot& AggregateSlotAt(uint32 layout, uint32 index) const noexcept {
        return aggregateSlots_[aggregateLayouts_[layout].firstSlot + index];
    }

    // aggregate 기록 하나를 더하고 그 값(IR AggregateRef)을 돌려준다. values는 칸마다 값이고 수가
    // 배치 칸 수와 같아야 한다(아니면 InvalidArgument).
    Result<IrValueId> AddAggregate(uint32 layout, Span<const IrValueId> values) noexcept;
    // 사용자 aggregate 표면 칸의 기본 표면이다(번역마다 하나 — 6.12절 개정 88, 아직 없으면
    // NoIrValue).
    IrValueId AggregateDefaultSurface() const noexcept {
        return aggregateDefaultSurface_;
    }

    void SetAggregateDefaultSurface(IrValueId value) noexcept {
        aggregateDefaultSurface_ = value;
    }

    // aggregate 값의 배치와 칸 값이다(아니면 false — layout은 NoAggregateLayout).
    Result<bool> CopyAggregate(IrValueId value, uint32& layout,
                               Array<IrValueId>& out) const noexcept;

    // 속성 정의다(내장 → 등록 테이블 순, 없으면 nullptr).
    const MaterialAttributeDefinition* FindAttribute(Guid id) const noexcept;
    const MaterialAttributeDefinition* FindAttributeByName(StringView name) const noexcept;
    // 표면 값의 기록이다. 표면 값이 아니면 nullptr이다.
    const SurfaceRecord* FindSurface(IrValueId value) const noexcept;

    // value가 결과에 닿고 models가 맞을 때만 낼 오류를 둔다(지연 진단 — 6.10절 MS2c4). message는
    // 번역이 끝날 때까지 살아 있어야 한다(문자열 상수).
    Result<void> DeferError(IrValueId value, MaterialDiagnosticCode code, Guid node,
                            StringView message, DeferredModelCondition models = {}) noexcept;

    // texcoord 조작 노드를 번역했다고 적는다(UE SetPotentiallyManipulateTexCoords — 결과
    // manipulatesTexCoords).
    void NoteTexCoordManipulation() noexcept {
        out_.manipulatesTexCoords = true;
    }

    // 컬렉션 asset을 참조 목록에 넣는다. 이미 있으면 그대로 참이고, 상한을 넘으면 넣지 않고
    // 거짓이다.
    Result<bool> ReferenceCollection(Guid asset) noexcept;

    // 종류 이름의 lowering 함수다. 없으면 nullptr이다.
    const NodeLowering* FindLowering(Name type) const noexcept;

    // consumer 입력 pin에 이어진 출력이 속성 집합인가다(UE IsResultMaterialAttributes — 지형
    // 14.6.1절). 노드를 lowering하지 않고 출력 핀 타입만 본다. 타입이 Any인 출력은 그 노드의 Any
    // 입력 가운데 하나라도 속성 집합이면 속성 집합이다. 연결이 없으면 거짓이다. 오류: 할당 실패.
    Result<bool> InputIsAttributes(const nodegraph::GraphNode& consumer, Name pin) const noexcept;

    // 펼친 FunctionInput 사본이 읽는 호출 노드 입력(call, pin = P_<입력 id>)이다(6.12절 MS2e2).
    // 사본이 아니면 false다.
    bool FunctionInputBinding(Guid node, Guid& call, Name& pin) const noexcept;

    // 파라미터 노드의 IR 정체 Guid다(6.12절 MS2e2 파라미터 scope): 주 그래프 노드는 parameterId
    // 그대로, 사본은 shared면 Hash(소유 에셋, parameterId), 아니면 Hash(소유 에셋, parameterId,
    // 호출 노드)다.
    Guid ParameterIdentity(Guid node, Guid parameterId, bool shared) const noexcept;

    // node 사본의 바깥 호출 사슬(안 → 바깥)에서 (parameterId, 그 호출부터의 상대 callPath — 공유는
    // 빈 경로, type) override를 찾는다. 가장 바깥 일치가 이긴다(UE 함수 스택 순서). static 종류의
    // 빈 경로 항목은 안쪽 함수의 모든 호출에 걸린다(경로가 맞는 항목이 먼저다). 레이어 합성 호출은
    // 건너뛰고 MaterialSample 경계에서 멈춘다. 찾았으면 true다. 오류: 할당 실패.
    Result<bool> FindFunctionOverride(Guid node, Guid parameterId, MaterialParameterType type,
                                      bool shared, FunctionOverrideHit& out) const noexcept;

    // node 사본의 가장 안쪽 레이어 합성 호출(layerId, 혼합인가)이다(레이어 밖이면 false — 파라미터
    // 출처 scope와 같은 규칙, 12.10절 MS7a0).
    bool LayerScope(Guid node, Guid& layer, bool& blend) const noexcept;

    // node가 MaterialSample로 펼친 사본(이나 그 안 함수 사본)인가.
    bool SampledCopy(Guid node) const noexcept {
        const ExpandedOrigin* origin = origins_.Find(node);
        return origin != nullptr && origin->sampled;
    }

    // 파라미터 노드 node(펼친 id)의 출처를 IR 빌더에 기록한다(12.8절 MS3d1): 소유 에셋, 원본 호출
    // 경로(바깥 → 안), 가장 안쪽 레이어 합성 호출의 레이어. 공유 파라미터는 경로·레이어 없이
    // Global이다(IR 정체가 호출·레이어를 섞지 않는다). override는 기본값을 덮은 함수
    // 인스턴스(FindFunctionOverride 결과 — entry가 null이면 없음)다. 오류: 할당 실패.
    Result<void> RecordParameterOrigin(Guid node, Guid identity, Guid parameterId, StringView name,
                                       bool shared, const FunctionOverrideHit& override) noexcept;
    // RecordParameterOrigin이 기록할 출처를 out에 채운다(out은 빈 채로 들어온다). 오류: 할당 실패.
    Result<void> DescribeParameterOrigin(Guid node, Guid identity, Guid parameterId,
                                         StringView name, bool shared,
                                         const FunctionOverrideHit& override,
                                         IrParameterOrigin& out) const noexcept;

    // consumer 사본 노드의 속성이 가리키는 원본 그래프 노드 id를 같은 호출의 사본 id로 바꾼다
    // (NamedRerouteUsage declaration — 6.12절 MS2e2 노드 id 속성). 주 그래프 노드면 그대로다.
    Guid CopiedNodeId(Guid consumer, Guid original) const noexcept;

    // MaterialSample로 펼친 사본(그 안의 함수 사본 포함)인가(custom 출력 제외 — 6.12절 MS2e2).
    bool IsSampledCopy(Guid node) const noexcept;

    // 레이어 노드(AttributeLayers·LayerStack)의 결과다(6.12절 MS2e3). 검사 오류는 여기서 진단하고
    // NoIrValue다. 활성 레이어가 없으면 passThrough가 참이고 NoIrValue다(lowering이 Input·빈 속성
    // 집합을 낸다).
    Result<IrValueId> LowerLayers(const nodegraph::GraphNode& node, bool& passThrough) noexcept;

private:
    struct PinKey {
        Guid node;
        Name pin;

        friend bool operator==(const PinKey& left, const PinKey& right) noexcept {
            return left.node == right.node && left.pin == right.pin;
        }
    };

    struct PinKeyHash {
        uint64 operator()(const PinKey& key) const noexcept {
            return HashCombine(Hash<Guid>{}(key.node), Hash<Name>{}(key.pin));
        }
    };

    enum class NodeState : uint8 {
        Visiting = 0,
        // 오류 없이 번역했다.
        Done = 1,
        // 번역 중 오류를 진단했다(없는 출력 핀 값을 다시 진단하지 않는다).
        Failed = 2,
        // 늦은 진단 노드다(TODO·모르는 노드 — 출력 핀마다 Pending 자리 값, 6.10절 MS2c1).
        Pending = 3
    };

    // 이름 있는 재경유 쓰임 노드가 가리키는 선언 노드의 색인이다. 그런 노드가 아니거나 속성을
    // 읽지 못하면 nullptr이다(진단은 lowering이 한다).
    const usize* NamedRerouteDeclaration(const nodegraph::GraphNode& consumer) const noexcept;
    // lowering 함수 하나를 테이블에 넣는다. type이 문서에 없는 이름이면 아무 일도 하지 않는다.
    Result<void> AddLowering(StringView type, const NodeLowering& lowering, bool lazyInputs,
                             Span<const StringView> eagerInputs) noexcept;

    // 의존 하나다: consumer 노드의 input 핀이 source 노드에 기댄다.
    struct Dependency {
        usize source = 0;
        PinKey input;
    };

    // 번역할 그래프를 정한다: 주 그래프를 찾아 하위 그래프를 평탄하게 하고, 노드 미리보기면 그
    // 상류를 고르고, 함수와 레이어를 펼쳐 색인한 뒤 출력 노드를 찾는다. 미리볼 노드의 문제를
    // 진단했으면 false다. 오류: 문서 도메인이 다르거나 출력 노드가 없으면 InvalidArgument, 할당
    // 실패.
    Result<bool> PrepareGraph() noexcept;
    // node의 종류 이름이 type인가다.
    bool IsNodeType(const nodegraph::GraphNode& node, StringView type) const noexcept;
    // consumer의 pin이 기대는 노드 색인을 out에 더한다(이어지지 않았으면 그대로).
    Result<void> AddReachSource(const nodegraph::GraphNode& consumer, StringView pin,
                                Array<usize>& out) noexcept;
    // node가 static 스위치면 지금 값의 쪽만 out에 더하고 true다.
    Result<bool> AddStaticSwitchSources(const nodegraph::GraphNode& node,
                                        Array<usize>& out) noexcept;
    // 노드가 결과에 닿을 때 함께 닿는 노드다(out을 비우고 채운다).
    Result<void> CollectReachSources(usize index, Array<usize>& out) noexcept;
    // 닿는 노드 찾기의 시작이다: 활성 출력 핀의 출발 노드와 custom 출력 노드.
    Result<void> CollectReachStarts(Array<usize>& out) noexcept;
    // 사본 node까지 부른 함수의 이름이다(바깥 → 안).
    Result<void> CollectCallNames(Guid node, Array<String>& out) const noexcept;
    // node가 인스턴스에 보일 파라미터면 out을 채우고 true다(reachesResult는 채우지 않는다).
    Result<bool> DescribeListedParameter(const nodegraph::GraphNode& node,
                                         MaterialListedParameter& out) noexcept;
    // 함수 호출·MaterialSample을 펼친 그래프를 만든다(6.12절 MS2e2 — BuildIndex 전, 펼칠 노드가
    // 없으면 주 그래프 그대로).
    Result<void> ExpandFunctions() noexcept;
    // snapshot 문서 주 그래프 main의 평탄한 그래프다(접힌 노드가 없으면 main 그대로 — 6.12절 개정
    // 56). 펼치지 못하면 문제를 snapshotProblems_에 적고 main을 돌려준다.
    Result<const nodegraph::Graph*> FlattenedSnapshotGraph(const nodegraph::GraphDocument& document,
                                                           const nodegraph::Graph& main) noexcept;
    // 펼치지 못한 snapshot 문서의 문제를 호출 노드 call의 오류로 남긴다. 안쪽 위치는 문제의
    // 노드다. snapshot은 snapshots_의 번호다.
    Result<void> ReportSnapshotProblems(Guid call, uint32 snapshot) noexcept;
    // 함수의 입출력을 읽다가 만난 중첩 함수의 문제에 자리로 쓸 호출 노드를 적는다. 그 함수를 끝내
    // 펼치지 않으면 ReportUnexpandedProblems가 이 자리에 알린다.
    void NoteProblemCall(Guid call) noexcept;
    Result<void> ReportUnexpandedProblems() noexcept;
    // 펼치지 못한 문서에 남은 접힌 노드이고 그 문서의 문제를 이미 알렸는가다. node는 펼친 id다.
    bool IsReportedCollapsed(Guid node) const noexcept;
    // 평탄화 문제를 접힌 노드와 재경유 위치의 오류 진단으로 남긴다(조용히 넘기지 않는다).
    Result<void> ReportFlattenProblems(Span<const nodegraph::FlattenProblem> problems) noexcept;
    // ThinTranslucent 머티리얼 규칙(UE 오류 넷 — 블렌드·조명 방식·단일 모델·pass)을
    // 진단한다(Renderer 32.12절 RS9d2).
    Result<void> CheckThinTranslucentRules() noexcept;
    // SingleLayerWater 머티리얼 규칙(UE 오류 둘 — 블렌드·단일 모델)을 진단한다(Renderer 32.13절
    // RS9d3a).
    Result<void> CheckSingleLayerWaterRules() noexcept;
    // AlphaHoldout 블렌드 규칙(UE 오류 둘 — Unlit 전용·BeforeDOF)을 진단한다(Renderer 46.7절 HO4).
    Result<void> CheckAlphaHoldoutRules() noexcept;
    // 영역·블렌드 모드·shading model과 traits의 조합(UE FinalCompileValidation — 6.8절 "머티리얼
    // 설정 규칙")을 진단한다. customOutputs를 채운 뒤에 부른다.
    Result<void> CheckMaterialSettings() noexcept;
    // id 노드가 reached에 들거나 그 안까지 닿는 것으로 본 노드 안에 있는가다.
    bool IsReached(Guid id, const ReachedNodes& reached) const noexcept;
    // index 노드(FunctionCall·MaterialSample) 하나를 펼친다(사본은 expanded_ 끝에 붙는다).
    Result<void> ExpandCall(usize index, bool sample) noexcept;
    // callId 호출(노드 또는 합성 호출)로 asset 그래프를 펼친다. signature가 있으면 함수 입출력을
    // 채운다.
    Result<void> ExpandAsset(Guid callId, Guid asset, bool sample, bool parentSampled,
                             FunctionSignature* signature) noexcept;
    // node 호출이 부르는 snapshot 함수에서 없어진 입력에 남은 연결을 경고한다(호출마다 한 번).
    Result<void> ReportStaleInputs(const nodegraph::GraphNode& node, uint32 snapshot) noexcept;
    // asset의 snapshot과 주 그래프다(없으면 nullptr). 처음이면 snapshots_·의존 목록에 넣는다.
    Result<const MaterialGraphSnapshot*>
    LoadSnapshot(Guid asset, bool sample, const nodegraph::Graph*& graph, uint32& index) noexcept;
    // 함수 그래프의 입출력 목록이다(정렬 순 — 6.12절 MS2e3).
    // classifyOutputs가 거짓이면 출력의 MaterialAttributes 판정을 하지 않는다(용도 검사가 없는 호출
    // — 판정은 중첩 호출을 따라 snapshot을 읽는다).
    Result<void> ReadSignature(const nodegraph::GraphDocument* document,
                               const nodegraph::Graph& source, FunctionSignature& out, uint32 depth,
                               bool classifyOutputs) noexcept;
    // 함수 그래프 node의 입력 pin에 들어오는 값이 MaterialAttributes 형인가(6.12절 MS2e3 —
    // 재경유·이름 있는 재경유·동적 핀·중첩 호출을 따라간다, depth는 호출 깊이).
    Result<bool> OutputIsAttributes(const nodegraph::GraphDocument* document,
                                    const nodegraph::Graph& source, Guid node, Name pin,
                                    uint32 depth) noexcept;
    // index 레이어 노드를 펼친다(합성 호출·간선 — 6.12절 MS2e3).
    Result<void> ExpandLayers(usize index, bool stack) noexcept;
    // 레이어 노드 owner의 합성 호출을 붙이고 펼친다(id = Hash(owner, layerId, role)).
    Result<Guid> AddLayerCall(Guid owner, Guid layerId, uint32 role, Guid asset, bool parentSampled,
                              FunctionSignature& signature) noexcept;
    // 펼친 그래프에 간선 하나를 더한다.
    Result<void> AddExpandedEdge(Guid fromNode, Name fromPin, Guid toNode, Name toPin) noexcept;
    // edge의 출발 노드다. 펼친 호출 노드면 그 출력 사본 입력의 출발 노드로 넘어간다(없으면
    // nullptr).
    const usize* ResolveSource(const nodegraph::GraphEdge& edge) const noexcept;
    // 호출 노드 출력 pin의 값이다(함수 출력 사본 입력 — 호출 오류는 여기서 진단한다).
    Result<IrValueId> LowerCallOutput(const nodegraph::GraphNode& node, Name pin,
                                      bool& connected) noexcept;
    // 호출 노드의 펼치기 오류를 진단한다.
    Result<void> ReportCallError(const nodegraph::GraphNode& node) noexcept;
    // 함수 용도(Layer·LayerBlend) 규칙 오류를 진단한다(6.12절 MS2e3 — UE ValidateFunctionUsage
    // 문구).
    Result<void> ReportUsageError(const nodegraph::GraphNode& node) noexcept;
    // 펼친 사본 node의 가장 바깥 호출 노드(outer)와 호출 경로 접두(path — 호출 경로가 없으면
    // 비었다)를 정한다. 사본이 아니면 outer는 node 자신이고 false다.
    Result<bool> DescribeOrigin(Guid node, uint32 innerSnapshot, Guid& outer,
                                String& path) const noexcept;
    // 전체 상주로 만든 텍스처와 그 까닭을 정보로 남긴다(TextureStreaming 5.8.1절, 모듈을 만든 뒤).
    Result<void> ReportWholeResidentTextures() noexcept;
    // 만든 module의 원인 위치 가운데 펼친 사본을 out_.expandedSites에 적는다.
    Result<void> CollectExpandedSites() noexcept;
    // node가 부른 함수 안의 사본이면 원본의 자리다. 레이어 합성 호출이면 그것을 만든 레이어 노드로
    // 본다. 머티리얼 그래프의 노드면 비었다.
    MaterialInnerSite InnerSiteOf(Guid node) const noexcept;
    // 함수 안에서 나는 호출 오류다(UE PushFunction 뒤 — 경로에 innerSnapshot 함수 이름까지 붙인다,
    // 6.12절 MS2e2 진단 위치). innerNode는 그 함수의 사본 노드다(0이면 함수 전체). innerSnapshot이
    // NoInnerFunction이면 Report와 같다.
    Result<void> ReportInFunction(nodegraph::GraphDiagnosticSeverity severity,
                                  MaterialDiagnosticCode code, Guid node, Name pin,
                                  StringView message, uint32 innerSnapshot,
                                  Guid innerNode) noexcept;
    // 진단을 그대로 남긴다(Report가 사본 위치를 바꾼 뒤). inner는 함수 안의 자리다.
    Result<void> ReportAt(nodegraph::GraphDiagnosticSeverity severity, MaterialDiagnosticCode code,
                          Guid node, Name pin, StringView message,
                          const MaterialInnerSite& inner) noexcept;
    Result<void> BuildIndex() noexcept;
    Result<void> CheckParameterNames() noexcept;
    // 지금 문맥의 진입점 결과를 출력 노드 핀에서 만든다(대기 핀·비활성 핀 진단은 문맥마다 같고
    // 한 번만 남는다).
    Result<void> TranslateOutputs(const nodegraph::GraphNode& output) noexcept;
    // 출력 노드 뿌리 단계다(5.6.1절 MS11 — 픽셀 문맥은 shading model 집합을 정한 뒤 그 집합에서
    // 활성인 핀만 번역한다, UE는 활성 속성만 컴파일한다).
    enum class RootPhase : uint8 {
        // 정점 문맥은 활성 핀 전부, 픽셀 문맥은 집합을 정하는
        // 핀(Surface·ShadingModel·Attributes)이다.
        Context,
        // 픽셀 문맥 고전 핀 모드: 고전 집합에서 활성인 고전 핀과 고전 기록이 읽는 Opacity다.
        Classic,
        // 픽셀 문맥: 표면 번역이 정한 집합에서 활성인 출력 슬롯이다(속성 집합이면 없다).
        Slots
    };

    // 지금 문맥·단계의 활성 출력 핀이다.
    Result<void> ContextRoots(RootPhase phase, Array<Name>& roots) const noexcept;
    // 지금 문맥·단계의 뿌리에서 닿는 노드를 의존 후위 순서로 번역한다.
    Result<void> LowerOutputRoots(const nodegraph::GraphNode& output, RootPhase phase) noexcept;
    // 고전 핀 모드의 shading model 집합을 정한다(ShadingModel 핀이 닿는 상수 — 5.6.1절 MS11).
    // 핀 값이 위쪽 오류면 집합을 정하지 않는다(관대한 판정이 남는다).
    Result<void> ResolveClassicModels(LoweringContext& context) noexcept;
    // 결과 노드 핀 key가 활성인가다(5.6.1절 MS11 — V5 판정은 IsMaterialOutputPinActive 하나).
    // exact가 있으면 그 집합, 없으면 지금 문맥에서 정한 집합(modelsKnown_)이다. 아직 모르면
    // 그래프가 정할 수 있는 집합(lit 전부 또는 Unlit) 가운데 하나라도 활성이면 활성이다.
    bool OutputPinActive(StringView key, const MaterialShadingModelSet* exact) const noexcept;
    // 비활성인 결과 노드 핀 key를 Masked로 바꾼 조합이 쓰는가다(5.6.1절 개정 209): 불투명 표면의
    // OpacityMask이고 위쪽에 MasksOpaqueVariant 노드가 있다. 진단은 내지 않는다. 오류: 할당 실패.
    Result<bool> MaskedVariantUsesPin(const nodegraph::GraphNode& output, StringView key) noexcept;
    // 표면 번역이 정한 shading model 집합이다(UE GetShadingModels — 영역 고정 포함).
    MaterialShadingModelSet ExactShadingModels() const noexcept;
    // V4(단계 — 미분·문맥 값 단계 집합)·V6(문맥 값 영역) 검사다(6.9절).
    Result<void> CheckContextValues() noexcept;
    // 출력 노드 Attributes 핀의 칸이다(연결이 없으면 비어 있다 — 6.12절 MS2e1).
    Result<void> AttributesFromOutput(LoweringContext& context,
                                      Array<MaterialAttributeEntry>& entries) noexcept;
    // 픽셀 진입점의 결과에서 닿는 TexCoord의 최대 상수 색인 + 1이다(CustomizedUv 수 — 6.9절
    // MS2b4a). 번역만 하고 결과에 쓰지 않은 값(BreakAttributes의 안 쓰는 출력 등)은 세지 않는다.
    Result<uint32> CountPixelTexCoords() noexcept;
    // CustomizedUv 출력 핀의 정점 결과다(픽셀 문맥 뒤 — 6.9절 MS2b4a).
    Result<void> TranslateCustomizedUvs(const nodegraph::GraphNode& output) noexcept;
    // 보간 성분 수 V9 검사다(모듈을 만든 뒤).
    Result<void> CheckInterpolantBudget() noexcept;
    // 출력 노드 Surface 핀(또는 숨은 변환)의 표면을 접고 shading model 집합을 정한다(6.11절
    // MS2d1 — 픽셀 문맥). 결과는 FinishSurface가 출력 슬롯 결과 뒤에 낸다.
    Result<void> TranslateSurface(LoweringContext& context) noexcept;
    // 다층 저장의 slab 표면을 plan의 closure 여럿으로 내보낸다(LayeredSurface 8.9절). 조건에 맞지
    // 않는 표면은 그대로 둔다.
    Result<void> TranslateLayeredSurface(LoweringContext& context, IrValueId surface,
                                         const MaterialTranslationTarget& target,
                                         const SurfaceClosurePlan& plan) noexcept;
    // 표면 뒤의 빛을 색으로 통과시키는 합성을 쓰는지 정하고 투과 색 결과를 낸다(LayeredSurface
    // 10.3절).
    Result<void> ComposeTransmittance(LoweringContext& context,
                                      const SurfaceRecord& exported) noexcept;
    // 접은 표면을 Surface·Normal·Opacity 결과로 내보낸다(출력 슬롯 결과 뒤 — 표면 AO가 출력 노드
    // AO 결과를 대신한다). 표면 번역이 위쪽 오류로 멈췄으면 아무것도 하지 않는다.
    Result<void> FinishSurface(LoweringContext& context) noexcept;
    // custom 출력 노드와 표면이 주는 custom 출력의 결과·정의다(6.11절 MS2d3 — 출력 노드 번역 뒤).
    Result<void> TranslateCustomOutputs() noexcept;
    // 노드 하나의 custom 출력 결과다(빈도의 문맥마다 그 입력을 번역한다).
    Result<void> TranslateCustomOutput(const nodegraph::GraphNode& node,
                                       CustomOutputState& state) noexcept;
    // 문맥 하나에서 정적 입력마다, 동적 입력 핀마다 결과를 낸다.
    Result<void> TranslateStaticOutputs(LoweringContext& context,
                                        const CustomOutputState& state) noexcept;
    Result<void> TranslateDynamicOutputs(LoweringContext& context,
                                         CustomOutputState& state) noexcept;
    // 출력마다의 물리 재질을 결과에 담는다(MaterialCustomOutputKind::assetField). 빈 재질과 상한을
    // 넘는 입력은 진단한다. TranslateDynamicOutputs 뒤에 부른다.
    Result<void> GatherPhysicalMaterials(LoweringContext& context,
                                         const CustomOutputState& state) noexcept;
    // 종류마다의 상태를 만든다(엔진 노드, 그다음 등록한 노드).
    Result<void> PrepareCustomOutputs() noexcept;
    // 지금 문맥의 결과 하나를 넣는다(float4로 맞춘다). node는 맞추는 값의 원인 위치다.
    Result<void> AddCustomOutput(const CustomOutputState& state, usize index, IrValueId value,
                                 Guid node) noexcept;
    // 번호 index의 결과 slot "<이름><번호>"이다. 번역기가 갖는다.
    Result<StringView> CustomOutputSlot(const CustomOutputState& state, usize index) noexcept;
    // 모듈에 결과가 있는 출력의 목록을 모듈에 적는다(BuildIrModule·AddDefines 뒤).
    Result<void> RecordCustomOutputs() noexcept;
    // 선행이 없어 번역하지 않는 출력 노드의 진단이다. 뿌리 노드라 자리 값이 결과에 닿지 않는다.
    Result<void> ReportMissingOutput(Guid node, MaterialPrerequisite prerequisite) noexcept;
    // 등록한 출력의 이름인가다.
    bool NamesRegisteredOutput(StringView name) const noexcept;
    // 종류를 모르고 아무도 읽지 않는 노드면 Warning을 남긴다. 모듈이 없는 출력 노드가 그렇게
    // 보인다(값 노드인지 출력 노드인지는 종류를 모르면 알 수 없다).
    Result<void> WarnUnknownEndNode(const nodegraph::GraphNode& node) noexcept;
    // 출력 노드 속성 집합의 custom 속성 칸이 주는 출력이다(6.12절 MS2e1).
    Result<void> AttributeCustomOutputs() noexcept;
    // 노드가 없는 종류에 뿌리 표면이 주는 출력이다.
    Result<void> SurfaceCustomOutputs() noexcept;
    // 노드 속성이 정하는 정의를 모은다(VolumetricAdvanced·EmptySpaceSkipping).
    Result<void> CustomOutputDefines(const nodegraph::GraphNode& node,
                                     const MaterialCustomOutputKind& kind) noexcept;
    // 대표 노멀 경로에 PixelNormal이 닿으면 순환 오류다(6.11절 — UE HT:11784–11787보다 넓다).
    Result<void> CheckNormalCycle() noexcept;
    // 결과에서 닿는 값에 묶인 지연 진단을 낸다(6.10절 MS2c4).
    Result<void> CheckDeferred() noexcept;
    // 결과에서 닿는 Pending 자리 값의 늦은 진단이다(6.10절 MS2c1 — DCE 뒤, 조건 값 가지는 경고).
    Result<void> CheckPending() noexcept;
    // 자리 노드(펼친 사본이면 원본)의 문서 위치다(도달 판정 결과).
    MaterialReachedNode ReachedLocation(Guid node) const noexcept;
    // node의 pin 출력 자리 값을 만든다(처음 요청 때).
    Result<IrValueId> PendingOutput(const nodegraph::GraphNode& node, Name pin) noexcept;

    HashMap<PinKey, IrValueId, PinKeyHash>& Outputs() noexcept {
        return context_ == EvaluationContext::Vertex           ? outputsVertex_
               : context_ == EvaluationContext::VertexPrevious ? outputsPrevious_
               : virtualTextureScope_                          ? outputsVirtualTexture_
                                                               : outputsPixel_;
    }

    HashMap<Guid, NodeState>& States() noexcept {
        return context_ == EvaluationContext::Vertex           ? statesVertex_
               : context_ == EvaluationContext::VertexPrevious ? statesPrevious_
               : virtualTextureScope_                          ? statesVirtualTexture_
                                                               : statesPixel_;
    }

    const HashMap<Guid, NodeState>& States() const noexcept {
        return context_ == EvaluationContext::Vertex           ? statesVertex_
               : context_ == EvaluationContext::VertexPrevious ? statesPrevious_
               : virtualTextureScope_                          ? statesVirtualTexture_
                                                               : statesPixel_;
    }

    // node가 기대는 노드들이다(들어오는 간선의 출발 노드, 이름 있는 재경유의 선언). isPlan이면 늦은
    // 입력(번역할 때 고르는 스위치의 가지)을 뺀다.
    Result<void> CollectDependencies(usize node, bool isPlan, Array<Dependency>& out) noexcept;
    // 이름 있는 재경유 usage가 가리키는 선언 노드의 id다(펼치기 전의 id). 읽지 못하면 0이다.
    Guid ReadRerouteDeclaration(const nodegraph::GraphNode& usage) const noexcept;
    // 노드 미리보기의 그래프를 만들어 graph_로 삼는다(MaterialEditor 12.5b절). problems는 하위
    // 그래프를 펼치지 못한 까닭이다. 고른 노드가 펼치지 못한 그래프에 있거나 그 상류가 접힌
    // 노드에 닿을 때, 그리고 출력이 없는 노드를 골랐을 때는 진단하고 false다. 오류: 문서에 없는
    // 노드이거나 머티리얼 출력 노드 InvalidArgument, 할당 실패.
    Result<bool> SelectPreviewNode(Span<const nodegraph::FlattenProblem> problems) noexcept;
    // 오류 없이 번역했는데 고른 노드의 값이 나오지 않았으면(비활성 노드) 그 노드에 진단한다.
    Result<void> CheckPreviewShown() noexcept;
    // node의 pin이 shading model을 내는가다. 재경유는 거슬러 본다. 함수 안까지는 보지 않는다.
    Result<bool> ShowsShadingModel(const nodegraph::GraphNode& node, Name pin) noexcept;
    // 문서의 어느 그래프에든 있는 노드인가다.
    bool IsNodeOfDocument(Guid id) const noexcept;
    // 함수나 레이어의 출력 노드인가다. 함수 미리보기의 문서에만 있다(MaterialEditor 15.6절).
    bool IsFunctionOutputNode(const nodegraph::GraphNode& node) const noexcept;
    // 아무것도 잇지 않은 함수 출력을 그 노드에 진단한다.
    Result<void> ReportEmptyFunctionOutput(const nodegraph::GraphNode& node) noexcept;
    // node의 첫 출력 핀이다(정적 핀 다음 동적 핀). 출력이 없으면 false다.
    Result<bool> FirstOutputPin(const nodegraph::GraphNode& node, Name& pin) noexcept;
    // 출력 노드 roots 핀(활성 핀)에 들어오는 간선의 출발 노드다(간선 저장 순서).
    Result<void> RootStarts(const nodegraph::GraphNode& output, Span<const Name> roots,
                            Array<usize>& starts) noexcept;
    // starts에서 닿는 노드의 의존 후위 순서를 만들고 순환 간선을 진단한다. 이미 번역한 노드는
    // 건너뛰고, 번역 중인 노드에 닿으면 순환이다(늦은 입력 계획 — 6.9절 MS2b3).
    Result<void> PlanOrder(Span<const usize> starts, Array<usize>& order) noexcept;
    // order대로 아직 번역하지 않은 노드를 번역한다.
    Result<void> LowerPlanned(Span<const usize> order) noexcept;
    // consumer 노드의 입력 pin이 계획에 들어가는가(늦은 입력이 아니다).
    bool IsEagerInput(const nodegraph::GraphNode& consumer, Name pin) const noexcept;
    Result<void> LowerNodeOnce(const nodegraph::GraphNode& node) noexcept;

    // 펼친 그래프 사본 노드의 출처다(6.12절 MS2e2).
    struct ExpandedOrigin {
        // 이 사본을 만든 호출 노드(FunctionCall·MaterialSample — 주 그래프 노드나 다른 사본)다.
        Guid call;
        // 원본 그래프의 노드 id다.
        Guid original;
        // 원본 snapshot 번호다(snapshots_).
        uint32 snapshot = 0;
        // MaterialSample로 펼친 사본(이나 그 안의 함수 사본)인가.
        bool sampled = false;
    };

    // 호출 노드 펼치기 결과다.
    enum class CallStatus : uint8 {
        Expanded = 0,
        // 함수(머티리얼) 참조가 비었다.
        MissingAsset = 1,
        // provider에 snapshot이 없다.
        Unavailable = 2,
        // 호출 경로에 같은 에셋이 다시 나온다(V3).
        Recursive = 3,
        // 펼친 그래프·호출 깊이 상한을 넘는다(V9).
        TooLarge = 4,
        // 호출 노드 속성을 읽지 못한다.
        Unreadable = 5,
        // 함수 용도(Layer·LayerBlend)의 입출력 규칙을 어긴다(6.12절 MS2e3 함수 용도 검사).
        InvalidUsage = 6,
        // MaterialSample 참조 머티리얼에 출력 노드가 없다.
        MissingSurface = 7
    };

    struct CallInfo {
        CallStatus status = CallStatus::Expanded;
        bool sample = false;
        // 펼친(또는 Recursive가 가리키는) snapshot 번호다.
        uint32 snapshot = 0;
        // InvalidUsage의 MaterialAttributes 입력·출력 수다.
        uint32 attributeInputs = 0;
        uint32 attributeOutputs = 0;
    };

    // 함수에서 없어진 입력에 남은 연결이다(MaterialEditor 15.3절 MED110). 값은 버리고, 그 호출을
    // 쓸 때 한 번 경고한다.
    struct StaleCallInput {
        Guid call;
        // 호출 사본에 적힌 입력 이름이다.
        Name name;
        bool reported = false;
    };

    // 레이어 노드 하나의 펼치기 결과다(6.12절 MS2e3).
    struct LayerResult {
        // 검사를 통과했는가(아니면 diagnostics 범위의 문구를 낸다).
        bool valid = true;
        // 활성 레이어가 없다(Input 또는 빈 속성 집합).
        bool passThrough = false;
        // 사슬 끝 합성 호출과 그 첫 출력 핀이다.
        PinKey output;
        uint32 firstDiagnostic = 0;
        uint32 diagnosticCount = 0;
    };

    // at의 바깥 사슬 한 칸이다(6.12절 MS2e2 진단 위치): 함수·MaterialSample 사본이면 origin이 그
    // 출처, at이 호출 노드가 되고, 레이어 합성 호출이면 origin이 nullptr, at이 레이어 노드가 된다.
    // 더 없으면 false다.
    bool ClimbOrigin(Guid& at, const ExpandedOrigin*& origin) const noexcept;

    Allocator& allocator_;
    const MaterialTranslationInput& input_;
    MaterialTranslation& out_;
    IrBuilder builder_;
    const nodegraph::Graph* graph_ = nullptr;
    GraphUse use_ = GraphUse::Translate;
    // 접힌 그래프 가운데 풀지 못한 것이 있었다.
    bool hasFlattenProblem_ = false;
    // 노드 미리보기의 그래프다(MaterialEditor 12.5b절 — previewNode가 있을 때만).
    nodegraph::Graph preview_;
    // 미리보는 출력의 핀 형이 ShadingModel인가다.
    bool previewIsShadingModel_ = false;
    // 하위 그래프(Graph.Collapsed)를 평탄하게 만든 주 그래프다(접힌 노드가 있을 때만 — 6.12절
    // 개정 56).
    nodegraph::Graph flattened_;
    // 평탄하게 만든 함수 그래프와 그 원래 그래프다(같은 번호 — snapshot 문서의 주 그래프마다 한
    // 번).
    Array<UniquePtr<nodegraph::Graph>> flattenedGraphs_;
    Array<const nodegraph::Graph*> flattenedSources_;
    // 펼치지 못한 snapshot 문서의 문제다.
    struct SnapshotProblem {
        const nodegraph::GraphDocument* document = nullptr;
        nodegraph::FlattenProblem problem;
        // 함수를 처음 읽게 한 호출 노드다(NoteProblemCall).
        Guid call{};
        bool isReported = false;
    };

    Array<SnapshotProblem> snapshotProblems_;
    // Loop로 알린 노드다(펼친 id). 이 노드들만 지나는 고리는 PlanOrder가 다시 알리지 않는다.
    HashSet<Guid> reportedLoops_;
    // 주 그래프의 문제를 알렸다(노드 미리보기는 고른 노드가 닿을 때만 알린다).
    bool hasReportedMainProblem_ = false;
    // 하위 그래프에서 옮긴 노드 → 원래 그래프 id다(진단 위치 — 주 그래프 평탄화).
    HashMap<Guid, Guid> collapsedOwners_;
    // 함수·MaterialSample을 펼친 그래프다(펼칠 노드가 있을 때만 — graph_가 가리킨다).
    nodegraph::Graph expanded_;
    HashMap<Guid, ExpandedOrigin> origins_;
    HashMap<Guid, CallInfo> calls_;
    Array<StaleCallInput> staleInputs_;
    // (호출 노드, 출력 핀) → (출력 사본, 그 입력 핀 — FunctionOutput A·출력 노드 Surface)이다.
    HashMap<PinKey, PinKey, PinKeyHash> callOutputs_;
    // FunctionInput 사본 → (호출 노드, P_<입력 id>)이다.
    HashMap<Guid, PinKey> functionInputs_;
    // 읽은 snapshot이다(처음 읽은 순).
    Array<const MaterialGraphSnapshot*> snapshots_;
    // 레이어 합성 호출 → 그 레이어 노드다(진단 위치).
    HashMap<Guid, Guid> syntheticOwners_;
    // 도달 판정 모드의 static 선택 묶음(고른 값, 고르지 않은 값)과 뿌리 값이다(5.4절 V12 개정 65).
    struct StaticAlternative {
        IrValueId chosen;
        IrValueId alternative;
    };
    Array<StaticAlternative> staticAlternatives_;
    Array<IrValueId> staticRoots_;
    // 레이어 합성 호출 → (layerId, 혼합 함수인가)다(파라미터 출처의 레이어 scope).
    struct SyntheticLayer {
        Guid layer;
        bool blend = false;
    };

    HashMap<Guid, SyntheticLayer> syntheticLayers_;
    HashMap<Guid, LayerResult> layers_;
    // 레이어 검사 문구다(LayerResult 범위).
    Array<String> layerDiagnostics_;
    Name attributeLayersType_;
    Name layerStackType_;
    Name functionCallType_;
    Name functionInputType_;
    Name functionOutputType_;
    Name materialSampleType_;
    HashMap<Guid, usize> nodes_;
    HashMap<PinKey, usize, PinKeyHash> edges_;
    // 노드 결과·상태는 평가 문맥마다다(6.9절 — 문맥을 바꿔도 지우지 않는다, MS2b4a).
    HashMap<PinKey, IrValueId, PinKeyHash> outputsVertex_;
    HashMap<PinKey, IrValueId, PinKeyHash> outputsPrevious_;
    HashMap<PinKey, IrValueId, PinKeyHash> outputsPixel_;
    HashMap<Guid, NodeState> statesVertex_;
    HashMap<Guid, NodeState> statesPrevious_;
    HashMap<Guid, NodeState> statesPixel_;
    // RVT 범위(픽셀 문맥)의 노드 결과·상태다(6.11절 MS2d3).
    HashMap<PinKey, IrValueId, PinKeyHash> outputsVirtualTexture_;
    HashMap<Guid, NodeState> statesVirtualTexture_;
    bool virtualTextureScope_ = false;
    // 엔진 노드와 등록한 모듈 노드(MaterialTranslationInput::nodes)의 lowering 함수다.
    HashMap<Name, NodeLowering> lowerings_;
    // 늦은 입력 노드 종류 → 계획에 넣는 입력 키 원문이다.
    HashMap<Name, Span<const StringView>> lazyNodes_;
    // 노드 색인마다 들어오는 간선 색인이다(CSR — incomingStart_[i]…incomingStart_[i + 1]).
    Array<usize> incomingStart_;
    Array<usize> incoming_;
    // 순환으로 끊은 (노드, 입력 핀)이다(V2는 계획 때 한 번 진단했다).
    HashMap<PinKey, bool, PinKeyHash> cutInputs_;
    Name namedRerouteUsage_;
    Array<IrResult> results_;
    // 참조한 파라미터 컬렉션이다(처음 참조 순 — 상한 검사용, 모듈 테이블은 asset id 순으로 따로
    // 만든다).
    Array<Guid> collections_;
    // 자기 샘플러를 쓰는 텍스처 slot이다(상한 검사용 — 출처 | id).
    struct SamplerSlot {
        uint8 source = 0;
        Guid id;
    };

    Array<SamplerSlot> samplers_;
    // samplers_ slot들의 샘플러 수 합이다.
    uint32 samplerCount_ = 0;

    // 지연 진단 하나다.
    struct DeferredError {
        IrValueId value = NoIrValue;
        MaterialDiagnosticCode code = MaterialDiagnosticCode::UnsupportedCapability;
        Guid node;
        StringView message;
        DeferredModelCondition models;
    };

    Array<DeferredError> deferred_;
    // 표면 기록이다(SurfaceRef 즉시값 [0]이 번호 — 6.11절 MS2d1).
    Array<SurfaceRecord> surfaces_;
    // 속성 기록이다(AttributesRef 즉시값 [0]이 번호 — 칸은 attributeEntries_[first, first + count),
    // 6.12절 MS2e1).
    struct AttributeRange {
        uint32 first = 0;
        uint32 count = 0;
    };

    Array<MaterialAttributeEntry> attributeEntries_;
    Array<AttributeRange> attributeRanges_;
    // 출력 노드 속성 집합의 픽셀 칸이다(useMaterialAttributes — 표면·custom 출력이 읽는다).
    Array<MaterialAttributeEntry> attributeOutputs_;
    // 사용자 aggregate 배치와 칸 테이블이다(6.12절 개정 88).
    Array<AggregateLayout> aggregateLayouts_;
    Array<AggregateSlot> aggregateSlots_;
    // aggregate 기록이다(AggregateRef 즉시값 [0]이 번호 — 칸 값은 aggregateValues_[first, first +
    // 배치 칸 수)).
    struct AggregateRecord {
        uint32 layout = NoAggregateLayout;
        uint32 first = 0;
    };

    Array<AggregateRecord> aggregateRecords_;
    Array<IrValueId> aggregateValues_;
    IrValueId aggregateDefaultSurface_ = NoIrValue;
    // 내보낸 shading model 집합 비트다(Renderer 14.2절 번호).
    uint32 shadingModels_ = 0;
    // 내보낸 뿌리 표면이다(추가 칸 — 표면이 주는 custom 출력, 6.11절 MS2d3).
    SurfaceRecord exportedSurface_;
    // closure 여럿으로 내보낸 모양이다(내보내지 않았으면 closureCount 0).
    IrLayeredSurface layered_;
    // FinishSurface가 낼 표면 칸이다(TranslateSurface가 끝까지 갔을 때만 surfacePending_).
    SurfaceRecord pendingSurface_;
    bool surfacePending_ = false;
    // 지금 문맥에서 정한 shading model 집합이다(5.6.1절 MS11 — 문맥마다 다시 시작).
    MaterialShadingModelSet knownModels_;
    bool modelsKnown_ = false;
    // 노드 속성이 정하는 생성 원문 정의다.
    Array<IrDefine> defines_;
    // 사용자 출력 종류마다의 상태와 결과 slot의 글이다.
    Array<CustomOutputState> customOutputs_;
    IrTextPool slotTexts_;
    // 출력 노드다(Run 동안).
    const nodegraph::GraphNode* outputNode_ = nullptr;
    // 출력 노드 Surface 핀이 연결됐는가다(UE FrontMaterial 연결 — 5.6.1절).
    bool surfaceConnected_ = false;
    Name rerouteType_;
    Name rerouteIn_;
    Name rerouteOut_;
    uint32 depth_ = 0;
    uint32 errorCount_ = 0;
    EvaluationContext context_ = EvaluationContext::Vertex;
    bool failed_ = false;
};

} // namespace rocks::material::detail
