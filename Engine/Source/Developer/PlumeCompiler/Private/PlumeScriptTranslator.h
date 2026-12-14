#pragma once

#include "PlumeFrontNone.h"
#include "PlumeFrontFrame.h"
#include "PlumeFrontValue.h"
#include "PlumeFrontMapEntry.h"
#include "PlumeFrontNodeOutput.h"
#include "PlumeFrontNodeState.h"
#include "PlumeFrontNode.h"
#include "PlumeFrontSource.h"
#include "PlumeFrontAttribute.h"
#include "PlumeOpDomainForms.h"
#include "PlumeOpLowering.h"

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/String.h>
#include <NodeGraph/GraphDocument.h>
#include <NodeGraph/GraphReadView.h>
#include <NodeGraph/NodeTypeDescriptor.h>
#include <Plume/PlumeDataSetLayout.h>
#include <Plume/PlumeTypeId.h>
#include <PlumeCompiler/PlumeCompileMessage.h>
#include <PlumeCompiler/PlumeCompiledUniform.h>
#include <PlumeCompiler/PlumeIrBuilder.h>
#include <PlumeCompiler/PlumeScriptCompileRequest.h>
#include <PlumeSchema/PlumeNodeKind.h>
#include <PlumeSchema/PlumeOp.h>
#include <PlumeSchema/PlumePinTypeRef.h>

// 단계 스크립트 그래프 번역기다(Docs/Design/Plume/06-ScriptGraphAndCompile.ko.md 6.12.4절). 한 번
// 번역(Translate)이 그래프 → IR 조립기 호출이다. CompilePlumeScript가 두 번 만든다: 처음은 쓰는
// 속성을 모으고(collect), 두 번째가 결과다.
//
// 낮추기 순서: 출력 노드부터 스택에 둔다. 맨 위 노드를 낮추려다 아직 낮추지 않은 근원 노드가
// 필요하면 그 노드 하나를 올리고 다시 돈다(스택이 늘 깊이 우선 경로라 "낮추는 중" 노드를 다시
// 만나면 순환이다). 노드 낮추기는 먼저 필요한 근원을 확인(Require)하고, 모두 준비된 뒤에만 값을
// 만든다(IR이 한 번만 나온다).
namespace rocks::plume_compiler_detail {

class PlumeScriptTranslator {
public:
    PlumeScriptTranslator(const PlumeScriptCompileRequest& request, Allocator& allocator,
                          bool collect) noexcept;

    // attributes(layout과 같은 순서)를 데이터셋 0으로 선언하고 번역한다. 오류: 할당 실패.
    Result<void> Translate(const PlumeDataSetLayout& layout,
                           Span<const PlumeScriptAttribute> attributes) noexcept;

    PlumeIrBuilder& Builder() noexcept {
        return builder_;
    }

    Array<PlumeCompileMessage>& Messages() noexcept {
        return messages_;
    }

    Array<PlumeCompiledUniform>& Uniforms() noexcept {
        return uniforms_;
    }

    // 커밋한 맵에 쓴 입자 속성·읽은 입자 속성이다(중복 없음, 순서 없음).
    Span<const PlumeScriptAttribute> Written() const noexcept {
        return written_.View();
    }

    Span<const Name> Read() const noexcept {
        return read_.View();
    }

    bool HasErrors() const noexcept;

    // 메시지를 남긴다(같은 code·node·pin·subject는 한 번).
    void Report(PlumeCompileMessageCode code, Guid node, Name pin, StringView subject) noexcept;

    // 이름 글이다(빌린 view — lease가 살아 있는 동안). 찾지 못하면 빈 문자열이다.
    StringView NameText(Name name, NameLease& lease) const noexcept;

private:
    void ReportName(PlumeCompileMessageCode code, Guid node, Name pin, Name subject) noexcept;
    void ReportType(PlumeCompileMessageCode code, Guid node, Name pin, PlumeTypeId type) noexcept;

    // 순회(PlumeScriptTranslator.cpp).
    bool LowerNode(uint32 node) noexcept;
    bool Require(uint32 node, Name pin) noexcept;
    bool RequireInputs(uint32 node) noexcept;
    bool PeekStatic(uint32 node, Name pin, int32& out) noexcept;
    FrontSource ResolveSource(uint32 node, Name pin) noexcept;
    uint32 InputValue(uint32 node, Name pin, PlumePinTypeRef type) noexcept;
    uint32 SourceValue(const FrontSource& source, PlumePinTypeRef type) noexcept;
    // 입력 핀의 저장 값을 찾는다(있으면 true). 값을 읽지 못하면 InvalidPinValue를 남기고 valid가
    // false다.
    bool FindStoredValue(uint32 node, Name pin, Span<const uint8>& bytes, bool& valid) noexcept;
    PlumeTypeId LinkedType(uint32 node, Name pin) noexcept;
    uint32 OpPinDefault(uint32 node, Name pin, PlumePinTypeRef type) noexcept;
    uint32 FindOutput(uint32 node, Name pin) const noexcept;
    bool AddOutput(uint32 node, Name pin, uint32 value) noexcept;
    // 틀 frame 안 id 노드의 전역 번호다. 없으면 -1.
    int32 NodeIndex(uint32 frame, Guid id) const noexcept;
    // 전역 노드 번호의 그래프 노드·그래프·읽기 view다.
    const nodegraph::GraphNode& GraphNodeOf(uint32 node) const noexcept;
    const nodegraph::Graph& GraphOf(uint32 node) const noexcept;
    nodegraph::GraphReadView ViewOf(uint32 node) const noexcept;
    // 문서 그래프의 틀을 열고 노드 상태를 더한다. 오류: 할당 실패(outOfMemory_).
    uint32 OpenFrame(const nodegraph::GraphDocument& document, const nodegraph::Graph& graph,
                     uint32 parent, uint32 caller, Name alias) noexcept;
    // 노드가 호출 틀 안이면 그 틀을 연 호출 노드다(아니면 FrontNone).
    uint32 CallerOf(uint32 node) const noexcept;
    Span<const nodegraph::PinDescriptor> Pins(uint32 node) noexcept;
    const nodegraph::PinDescriptor* FindPin(uint32 node, Name key) noexcept;
    bool KindOf(uint32 node, PlumeNodeKind& out) const noexcept;
    bool IsReroute(uint32 node) const noexcept;

    // 값(PlumeScriptTranslator.cpp). 값 번호 0은 늘 오류 값이다.
    uint32 ErrorValue() noexcept;
    uint32 ErrorValueIndex() noexcept;
    uint32 AddValue(const FrontValue& value) noexcept;
    uint32 MakeValue(PlumeTypeId type, Span<const PlumeIrValue> components) noexcept;
    uint32 MakeStatic(PlumeTypeId type, int32 value) noexcept;
    uint32 MakeMap(uint32 head) noexcept;
    uint32 ZeroValue(PlumePinTypeRef type, Guid node, Name pin) noexcept;
    uint32 BytesValue(PlumePinTypeRef type, Span<const uint8> bytes, Guid node, Name pin) noexcept;
    uint32 Retype(uint32 value, PlumePinTypeRef type, Guid node, Name pin) noexcept;
    uint32 FitValue(uint32 value, PlumeTypeId type, Guid node, Name pin) noexcept;
    Span<const PlumeIrValue> Components(uint32 value) noexcept;
    PlumeIrValue ConvertComponent(PlumeIrValue value, PlumeIrType to) noexcept;
    PlumeIrValue ConstantOf(PlumeIrType type, uint32 bits) noexcept;
    bool ComponentTypes(PlumeTypeId type, Array<PlumeIrType>& out) noexcept;
    bool AppendIntComponentTypes(PlumeTypeId type, Array<PlumeIrType>& out) noexcept;
    bool StaticOf(uint32 value, int32& out) const noexcept;

    // 매개변수 맵(PlumeScriptTranslatorMap.cpp).
    uint32 ReadParameter(Name name, PlumeTypeId type, uint32 head, uint32 defaultValue, Guid node,
                         Name pin) noexcept;
    // 기본값으로 정한 읽기 값을 암시 쓰기 표에 남기고 그 값을 돌려준다(오류 값은 남기지 않음).
    uint32 RecordImplicit(Name name, uint32 value) noexcept;
    // 떨어진 값 기록에서 name의 값을 찾는다(없으면 false).
    bool FindImplicit(Name name, uint32& value) const noexcept;
    // static 타입 맵 읽기다: 사슬의 static 쓰기, 없으면 단계 틀은 staticValues, 그다음 기본값
    // 입력, 없으면 0이다(6.12.7절 static 값 전파). node는 읽는 노드(틀을 정한다)다.
    uint32 ReadStaticParameter(uint32 node, Name name, PlumeTypeId type, uint32 head,
                               uint32 defaultValue, Guid id, Name pin) noexcept;
    uint32 ReadExternal(StringView text, PlumeTypeId type, Guid node, Name pin) noexcept;
    uint32 ReadAttribute(Name name, StringView text, PlumeTypeId type, uint32 defaultValue,
                         Guid node, Name pin) noexcept;
    uint32 AttributeInput(const FrontAttribute& attribute) noexcept;
    uint32 AttributeDefault(StringView text, PlumeTypeId type, Guid node, Name pin) noexcept;
    uint32 WriteParameter(uint32 head, Name name, uint32 value, Guid node, Name pin) noexcept;
    bool LatestWrite(uint32 head, Name name, uint32& value) const noexcept;
    int32 FindStatic(Name name, int32 fallback) const noexcept;
    const FrontAttribute* FindAttribute(Name name) const noexcept;
    bool Commit(uint32 head, Guid node) noexcept;

    // 호출(PlumeScriptTranslatorCalls.cpp — 6.12.7절).
    bool LowerCall(uint32 node) noexcept;
    // 호출 이름 검사다(빈 값·`.`·예약 이름공간·같은 틀의 다른 호출·Assignment와 겹침은
    // InvalidNodeProperties를 남기고 false).
    bool CheckCallName(uint32 node, StringView callName) noexcept;
    // 호출 노드의 피호출 틀을 연다(열지 못하면 메시지를 남기고 FrontNone).
    uint32 OpenCallFrame(uint32 node, StringView callName, AssetId script, Guid version) noexcept;
    // 피호출 그래프에서 모듈·함수·동적 입력 역할의 첫 출력 노드(틀 안 번호)다. 없으면 -1, 속성을
    // 읽지 못한 출력 노드가 있으면 그 노드에 InvalidNodeProperties를 남기고 -2다. module은 그
    // 역할이 모듈인지다.
    int32 FindCalleeOutput(const nodegraph::Graph& graph, bool& module) noexcept;
    // 피호출 틀의 노출된 매개변수 Plume.Input이다(6.12.7절 — 호출 핀 대응, required·optional,
    // 피호출 기본값).
    bool LowerFunctionInput(uint32 node, uint32 caller, Name name, PlumePinTypeRef type,
                            bool required, Span<const uint8> defaultBytes) noexcept;
    // 맵 이름의 별칭을 푼다(UE ResolveAliases — StackContext·Module). 오류면 None.
    Name AliasName(uint32 node, Name name, Guid id, Name pin) noexcept;

    // 노드(PlumeScriptTranslatorNodes.cpp).
    bool LowerReroute(uint32 node) noexcept;
    bool LowerInput(uint32 node) noexcept;
    bool LowerMapGet(uint32 node) noexcept;
    bool LowerMapSet(uint32 node) noexcept;
    bool LowerOutput(uint32 node) noexcept;
    bool LowerSelect(uint32 node) noexcept;
    bool LowerIf(uint32 node) noexcept;
    bool LowerStaticSwitch(uint32 node) noexcept;
    bool LowerConvert(uint32 node) noexcept;
    bool LowerAutoConvert(uint32 node) noexcept;
    bool LowerOp(uint32 node) noexcept;
    bool LowerUnsupported(uint32 node, StringView subject) noexcept;
    bool FailOutputs(uint32 node) noexcept;
    bool CasePins(uint32 node, Array<Name>& caseInputs, Array<Name>& outputs) noexcept;
    // chosenCase 경우를 그대로 넘긴다. resolveGeneric이면 일반 수치 출력은 모든 경우 입력 타입의
    // Largest다(UE StaticSwitch ResolveNumerics). 아니면 UnresolvedNumeric이다.
    bool PassCase(uint32 node, uint32 chosenCase, bool resolveGeneric) noexcept;
    // 경우 입력 output번째 출력의 타입이다: 선언 타입, 일반 수치면 연결된 타입의 Largest(모르면
    // genericNumeric).
    PlumeTypeId CaseOutputType(uint32 node, Span<const Name> caseInputs, usize outputCount,
                               usize output, PlumeTypeId declared) noexcept;
    // Select 경우 값(bool 참·거짓, 정수 0부터, enum 보이는 값 순서)이다. 경우 수가 맞지 않으면
    // false.
    bool CaseValues(PlumeTypeId selectorType, usize cases, Array<int32>& out) noexcept;
    uint32 SelectValues(uint32 condition, uint32 whenTrue, uint32 whenFalse, PlumeTypeId type,
                        Guid node, Name pin) noexcept;

    // 연산(PlumeScriptTranslatorOps.cpp — 6.12.5절).
    uint32 LowerOpForm(const PlumeOpLowering& lowering, Span<const uint32> inputs,
                       PlumeTypeId outputType, Guid node, Name pin) noexcept;
    // 출력 타입의 성분 형이다(하나 이상, 모두 같은 형). 아니면 UnsupportedType을 남기고 false.
    bool OpOutputComponents(PlumeTypeId type, Guid node, Name pin,
                            Array<PlumeIrType>& out) noexcept;
    // 입력들의 가장 큰 성분 수다.
    usize OpWidth(Span<const uint32> inputs) noexcept;
    // 입력 성분을 count개로 맞춰 out[입력 × count + 성분]에 둔다(성분 하나인 입력은 퍼진다). 성분
    // 수가 다른 입력은 IncompatibleOperandTypes를 남기고 false.
    bool OpOperands(Span<const uint32> inputs, usize count, Guid node, Name pin,
                    Array<PlumeIrValue>& out) noexcept;
    // 계산 꼴을 정하고(6.12.5절 공통 순서 6) 실수 꼴이면 피연산자를 Float로 바꾼다. 받지 않는
    // 성분 형이면 IncompatibleOperandTypes를 남기고 false.
    bool OpDomain(Span<const uint32> inputs, Array<PlumeIrValue>& operands, usize count,
                  const PlumeOpDomainForms& forms, PlumeIrType outComponent, Guid node, Name pin,
                  PlumeIrType& domain) noexcept;
    // 결과 성분을 출력 성분 형으로 바꿔 값을 만든다(결과가 하나면 모든 성분에 퍼진다).
    uint32 OpResult(PlumeTypeId outputType, Span<const PlumeIrType> outTypes,
                    Array<PlumeIrValue>& results) noexcept;
    uint32 OpElementwise(const PlumeOpLowering& lowering, Span<const uint32> inputs,
                         PlumeTypeId outputType, Guid node, Name pin) noexcept;
    uint32 OpConstant(const PlumeOpLowering& lowering, PlumeTypeId outputType, Guid node,
                      Name pin) noexcept;
    PlumeIrValue OpDot(Span<const PlumeIrValue> a, Span<const PlumeIrValue> b,
                       bool integer) noexcept;
    uint32 OpReduce(const PlumeOpLowering& lowering, Span<const uint32> inputs,
                    PlumeTypeId outputType, Guid node, Name pin) noexcept;
    uint32 OpCompare(const PlumeOpLowering& lowering, Span<const uint32> inputs,
                     PlumeTypeId outputType, Guid node, Name pin) noexcept;
    // UE rand3(width ≤ 3)·rand4(width 4)의 [0, 1) 성분들이다.
    void OpRand(PlumeIrValue seed1, PlumeIrValue seed2, PlumeIrValue seed3, int32 counter,
                usize width, PlumeIrValue (&out)[PlumeOpRandLanes]) noexcept;
    uint32 OpSeededRandom(const PlumeOpLowering& lowering, Span<const uint32> inputs,
                          PlumeTypeId outputType, Guid node, Name pin) noexcept;
    // UE hash(a, b)다.
    PlumeIrValue OpHashPair(PlumeIrValue a, PlumeIrValue b) noexcept;
    uint32 OpHash(const PlumeOpLowering& lowering, Span<const uint32> inputs,
                  PlumeTypeId outputType, Guid node, Name pin) noexcept;
    uint32 OpMatrix(const PlumeOpLowering& lowering, Span<const uint32> inputs,
                    PlumeTypeId outputType, Guid node, Name pin) noexcept;

    const PlumeScriptCompileRequest& request_;
    Allocator& allocator_;
    bool collect_ = false;
    bool spawn_ = false;
    PlumeIrBuilder builder_;
    Array<PlumeCompileMessage> messages_;
    Array<PlumeCompiledUniform> uniforms_;
    // uniforms_와 같은 자리의 값 번호다.
    Array<uint32> uniformValues_;
    Array<PlumeScriptAttribute> written_;
    Array<Name> read_;
    Array<FrontAttribute> attributes_;
    // 번역 틀(0번은 단계 틀 — 6.12.7절).
    Array<FrontFrame> frames_;
    Array<FrontNode> nodes_;
    Array<FrontNodeOutput> outputs_;
    Array<FrontValue> values_;
    Array<PlumeIrValue> components_;
    Array<FrontMapEntry> entries_;
    // 쓰지 않은 읽기가 기본값으로 정한 값이다(떨어진 값 기록 — PUD62, parent는 쓰지 않음).
    Array<FrontMapEntry> implicit_;
    Array<uint32> stack_;
    uint32 pendingNode_ = FrontNone;
    bool outOfMemory_ = false;
    // 인라인 노드 상태 상한을 넘었다(ScriptTooLarge는 한 번 — 6.12.7절).
    bool tooLarge_ = false;
    // 낮춘 seed 난수 연산 수다(UE RandomCounterDeterministic — 번역마다 0부터, PUD60).
    uint32 seededCalls_ = 0;
    // 고정 핀 이름(등록표 pool에서 찾는다 — 없으면 None).
    Name sourcePin_;
    Name destPin_;
    Name outputPin_;
    Name defaultPin_;
    Name conditionPin_;
    Name selectorPin_;
    Name inPin_;
    Name outPin_;
    Name dataInstanceAlive_;
    Name kindTypes_[PlumeNodeKindCount];
};

} // namespace rocks::plume_compiler_detail
