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
#include "PlumeFrontModifier.h"
#include "PlumeFrontCodeContext.h"
#include "PlumeFrontGatheredTable.h"
#include "PlumeFrontCodeFunction.h"
#include "PlumeFrontCodeMapName.h"
#include "PlumeFrontCodeSnapshot.h"
#include "PlumeFrontCodeTarget.h"
#include "PlumeFrontCodeType.h"
#include "PlumeFrontCodeValue.h"
#include "PlumeFrontCodeVariable.h"
#include "PlumeFrontCodeWork.h"
#include "PlumeFrontDefaultSite.h"
#include "PlumeFrontDefaultUse.h"
#include "PlumeFrontEmitterFlag.h"
#include "PlumeFrontEntryTable.h"
#include "PlumeFrontEventWrite.h"
#include "PlumeFrontWalkStep.h"
#include "PlumeFrontWalkTouch.h"
#include "PlumeFrontSeedCounter.h"
#include "PlumeOpDomainForms.h"
#include "PlumeOpLowering.h"

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <NodeGraph/GraphDocument.h>
#include <NodeGraph/GraphReadView.h>
#include <NodeGraph/NodePropertyReader.h>
#include <NodeGraph/NodeTypeDescriptor.h>
#include <Plume/PlumeDataSetLayout.h>
#include <Plume/PlumePortArgument.h>
#include <Plume/PlumePortClassDesc.h>
#include <Plume/PlumePortFunction.h>
#include <Plume/PlumePortSpecifierValue.h>
#include <Plume/PlumeScriptRole.h>
#include <Plume/PlumeTypeId.h>
#include <PlumeCompiler/PlumeLinkSlotEntry.h>
#include <PlumeCompiler/PlumeCompileMessage.h>
#include <PlumeCompiler/PlumeCompileTag.h>
#include <PlumeCompiler/PlumeCompiledExternal.h>
#include <PlumeCompiler/PlumeCompiledParameter.h>
#include <PlumeCompiler/PlumeCompiledPort.h>
#include <PlumeCompiler/PlumeCompiledScriptEvent.h>
#include <PlumeCompiler/PlumeCompiledUniform.h>
#include <PlumeCompiler/PlumeIrBuilder.h>
#include <PlumeCompiler/PlumeScriptCompileRequest.h>
#include <PlumeCompiler/PlumeStaticVariableWrite.h>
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

    // link 문맥이 낸 link 자리 uniform이다(08.18.3절 — None 문맥은 비어 있다).
    Array<PlumeLinkSlotEntry>& LinkSlots() noexcept {
        return linkSlots_;
    }

    // 시스템 단계 인스턴스 매개변수다(데이터셋 1 입력 열 — 처음 읽은 차례, 8.15절 PUD130).
    Array<PlumeCompiledParameter>& Parameters() noexcept {
        return parameters_;
    }

    // 커밋한 맵에 쓴 입자 속성·읽은 입자 속성이다(중복 없음, 순서 없음).
    Span<const PlumeScriptAttribute> Written() const noexcept {
        return written_.View();
    }

    Span<const Name> Read() const noexcept {
        return read_.View();
    }

    // 미룬 갱신 읽기(요청 deferMissingAttributes — 6.12.13절 PU4f1b)다(같은 이름은 처음 것, 순서
    // 없음).
    Array<PlumeMissingAttribute>& Missing() noexcept {
        return missing_;
    }

    // 입자 생성 단계가 맵 사슬 쓰기로 커밋한 속성이다(중복 없음, 순서 없음 — 06.12.20절 PUD116).
    Span<const Name> ChainWritten() const noexcept {
        return chainWritten_.View();
    }

    // 커밋한 맵 사슬의 static 변수 쓰기다(주 데이터셋 이름, 이름마다 하나, 순서 없음 — 10.17.2절).
    Array<PlumeStaticVariableWrite>& StaticWritten() noexcept {
        return staticWritten_;
    }

    // 이 스크립트가 쓴 이벤트(데이터셋 번호 차례)와 읽은 이벤트(0개 또는 1개)다(08.21.3절).
    Array<PlumeCompiledScriptEvent>& EventsWritten() noexcept {
        return eventsWritten_;
    }

    Array<PlumeCompiledScriptEvent>& EventsRead() noexcept {
        return eventsRead_;
    }

    // 컴파일 태그다(OutputTag 노드 — 06.12.20절 PUD118). editorOnly 노드의 태그는 따로다.
    Array<PlumeCompileTag>& CompileTags() noexcept {
        return compileTags_;
    }

    Array<PlumeCompileTag>& CompileTagsEditorOnly() noexcept {
        return compileTagsEditorOnly_;
    }

    // 계산 값이 지운 태그 이름·타입이다(값·근원은 빈다 — 보간 생성 link가 생성 쪽에 적용, PUD338).
    Array<PlumeCompileTag>& CompileTagsErased() noexcept {
        return compileTagsErased_;
    }

    Array<PlumeCompileTag>& CompileTagsEditorOnlyErased() noexcept {
        return compileTagsEditorOnlyErased_;
    }

    // 그래프가 다룬 맵 이름·타입·저장 기본값이다(6.12.9절 PU4d4c1 — 모은 표). 다음 번역에 넘긴다.
    const FrontGatheredTable& Gathered() const noexcept {
        return gathered_;
    }

    // 앞선 번역의 모은 표를 받는다(Translate 전). 할당 실패면 false다.
    bool SetGathered(const FrontGatheredTable& gathered) noexcept;

    // 모으기 번역이 걸은 맵 히스토리 표다(06.12.17 PU4f2d1b). 마지막 모으기 번역의 표를 마지막
    // 번역에 넘긴다.
    const FrontEntryTable& History() const noexcept {
        return history_;
    }

    // 모으기 번역의 히스토리 표를 받는다(Translate 전 — 호출 입구 평가). 할당 실패면 false다.
    bool SetHistory(const FrontEntryTable& history) noexcept;

    // 모으기 번역에서 코드 노드가 타입을 모른 맵 이름(별칭을 푼 이름)이다. 그중 하나가 모은 표나
    // 쓴 속성에 생기면 모으기를 다시 한다(6.12.9절 PU4d4c1).
    Span<const Name> CodeUnknownNames() const noexcept {
        return codeUnknownNames_.View();
    }

    bool HasErrors() const noexcept;
    // 커밋이 남김 mask를 쓴 값으로 정했는가(단계 결과 정보 — 08.32.6절).
    bool WritesAlive() const noexcept {
        return writesAlive_;
    }

    // first번째 메시지부터 Error가 있는가(Warning으로 버린 쓰기와 실패를 가른다).
    bool HasErrorsSince(usize first) const noexcept;

    // 메시지를 남긴다(같은 메시지 — PlumeSameCompileMessage — 는 한 번). Report는 위치 없음(0)이다.
    // emitter가 0이 아니면 틀 대신 그 이미터 id를 쓴다(이미터 이름이 subject인 시스템 틀
    // 메시지 — EmitterRef 출력 없음·EmitterRefMissing, 06.12.11 PU4e5).
    void Report(PlumeCompileMessageCode code, Guid node, Name pin, StringView subject,
                Guid emitter = Guid()) noexcept;
    void ReportAt(PlumeCompileMessageCode code, Guid node, Name pin, StringView subject,
                  uint32 line, uint32 column, Guid emitter = Guid()) noexcept;
    // 테이블 수준 대신 severity로 남긴다(노드가 수준을 고르는 메시지 — OutputTagNotConstant).
    void ReportSeverityAt(PlumeCompileMessageCode code, PlumeCompileSeverity severity, Guid node,
                          Name pin, StringView subject, uint32 line, uint32 column,
                          Guid emitter = Guid()) noexcept;
    // 문구 틀의 {Detail}·{Suggestion}도 채워 남긴다(위치 없음 — 폐기 호출 ScriptDeprecated).
    void ReportDetail(PlumeCompileMessageCode code, Guid node, StringView subject,
                      StringView detail, StringView suggestion) noexcept;
    // 메시지 틀·위치를 정하고 같은 메시지가 없으면 더한다(Report 갈래의 공통 끝).
    void AddMessage(PlumeCompileMessage&& message, Guid emitter) noexcept;
    // node Guid가 있는 메시지 틀이다: 지금 낮추는 노드의 틀 → 그 노드가 연 틀 → 조상 틀 순으로
    // 찾고, 없으면 지금 틀이다(틀이 없으면 FrontNone). 같은 모듈을 두 곳에서 부르면 Guid가 겹쳐
    // Guid만으로는 틀을 모른다(06.12.11 PU4e5).
    uint32 MessageFrame(Guid node) const noexcept;
    // message에 틀의 role·emitter·callPath를 채운다. false는 할당 실패뿐이다.
    bool PlaceMessage(PlumeCompileMessage& message) noexcept;

    // 이름 글이다(빌린 view — lease가 살아 있는 동안). 찾지 못하면 빈 문자열이다.
    StringView NameText(Name name, NameLease& lease) const noexcept;

    // 데이터 포트 원소 테이블(값이 처음 생긴 차례)과 외부 함수 선언 테이블(IR 선언 차례)이다
    // (Docs/Design/Plume/09-DataPorts/09.8-Pu8bPortCompile.ko.md 9.8.3·9.8.6절).
    Array<PlumeCompiledPort>& Ports() noexcept {
        return ports_;
    }

    Array<PlumeCompiledExternal>& Externals() noexcept {
        return externals_;
    }

private:
    void ReportName(PlumeCompileMessageCode code, Guid node, Name pin, Name subject) noexcept;
    void ReportType(PlumeCompileMessageCode code, Guid node, Name pin, PlumeTypeId type) noexcept;

    // 맵 히스토리 걷기(PlumeScriptTranslatorHistory.cpp — 06.12.17 PU4f2d1b).
    // 스택이 floor 크기로 돌아올 때까지 메인 반복을 돈다(Translate·걷기의 그 자리 낮추기).
    void RunStack(usize floor) noexcept;
    // 아직 낮추지 않은 노드면 그 자리에서 낮춘다(걷기가 연 틀·고른 경우를 본다). 할당 실패면
    // false다.
    bool EnsureLowered(uint32 node) noexcept;
    bool Walked(uint32 node) const noexcept;
    bool MarkWalked(uint32 node) noexcept;
    // frame을 연 노드 Guid 차례(바깥 틀부터 — 호출 노드·EmitterRef 노드)다. 할당 실패면 false다.
    bool FramePath(uint32 frame, Array<Guid>& out) noexcept;
    // 단계 그래프를 UE 히스토리 순회 차례로 걸어 history_를 채운다(모으기 번역 끝). 할당 실패면
    // false다.
    bool WalkHistory() noexcept;
    // 걷기 항목 step의 다음 방문 노드를 next에 둔다(FrontNone이면 그 노드가 끝났다). 할당 실패면
    // false다.
    bool WalkStep(FrontWalkStep& step, uint32& next) noexcept;
    // 걷는 입력 핀이다(스위치는 선택자와 고른 경우, 그 밖은 입력 핀 차례).
    bool WalkPins(uint32 node, Array<Name>& out) noexcept;
    // 입력 핀 근원을 차례로 방문한다(다 보았으면 finished).
    bool WalkInputs(FrontWalkStep& step, uint32& next, bool& finished) noexcept;
    bool WalkMapGet(FrontWalkStep& step, uint32& next) noexcept;
    // MapGet 출력 하나의 읽기 등록이다(새 이름이면 기본값 핀 근원을 먼저 next에 둔다).
    bool WalkMapGetOutput(FrontWalkStep& step, Name key, PlumePinTypeRef type, Name defaultPin,
                          uint32& next) noexcept;
    // 새 변수의 첫 접촉 핀(틀 경로·노드·출력·연결·숨김·저장 값)을 채운다.
    bool HistoryPin(uint32 node, Name key, PlumePinTypeRef type, Name defaultPin,
                    FrontEntryVariable& variable) noexcept;
    // 별칭 전 이름을 UE ConditionalUpdateAliasedVariable대로 고친다.
    void UpdateHistoryOriginal(FrontEntryVariable& variable, Name original) const noexcept;
    bool WalkMapSet(uint32 node) noexcept;
    // 쓰기 하나를 등록한다(새 이름이면 첫 접촉 핀 없이).
    bool HistoryWrite(Name name, Name original, PlumePinTypeRef type) noexcept;
    // 호출·EmitterRef의 피호출 출력 노드다(맵 입력이 연결된 호출은 그동안 구간을 연다).
    bool WalkCallee(FrontWalkStep& step, bool call, uint32& next) noexcept;
    // 코드 노드·Assignment가 낮출 때 남긴 이름을 등록한다.
    bool WalkTouches(uint32 node, bool code) noexcept;
    // 모으기 번역에서 코드 노드가 푼 알려진 이름을 남긴다.
    void NoteCodeTouch(uint32 node, const FrontCodeMapName& name) noexcept;
    // 모으기 번역에서 Assignment 읽기 이름(write 거짓)·대상 쓰기(write 참)를 남긴다. 할당 실패면
    // false다.
    bool NoteAssignmentTouch(uint32 node, Name name, Name original, PlumePinTypeRef type,
                             bool write) noexcept;

    // 호출 입구 평가(PlumeScriptTranslatorEntry.cpp — 06.12.17 PU4f2d1b). 마지막 번역만 한다.
    // 기본값 그래프를 기다리면 false다(pendingNode_ — 호출 낮추기가 다시 들어와 이어서 한다).
    bool EvaluateEntry(uint32 node, uint32 child) noexcept;
    // 히스토리 변수가 이 입구에서 평가할 변수인가(규칙 5 거르기와 차례가 결과를 바꾸지 않는 이름).
    bool EntryNeedsValue(const FrontEntryVariable& variable, uint32 child, uint32 head) noexcept;
    // 지금 자리(entryCursor) 변수 하나를 평가한다. 기본값 그래프를 기다리면 false다.
    bool EntryVariable(uint32 node, uint32 child, uint32 entryMap,
                       const FrontEntryRange& range) noexcept;
    // 첫 접촉 핀이 피호출 틀 MapGet(mapGet의 pin 출력)인 변수를 읽는 자리 규칙 그대로 읽는다.
    // 기본값 그래프가 아직 낮춰지지 않았으면 false다(호출 낮추기가 다시 들어온다).
    bool EntryMapGetValue(uint32 node, uint32 mapGet, const nodegraph::PinDescriptor& pin,
                          const FrontEntryVariable& variable, uint32 entryMap) noexcept;
    // 첫 접촉 핀이 피호출 틀 MapGet이 아닌 변수(더 깊은 틀 핀의 저장 값, 핀 없음)를 읽는다.
    void EntryReadWithoutNode(uint32 node, uint32 child, const FrontEntryVariable& variable,
                              uint32 head) noexcept;

    // 순회(PlumeScriptTranslator.cpp).
    bool LowerNode(uint32 node) noexcept;
    bool Require(uint32 node, Name pin) noexcept;
    bool RequireInputs(uint32 node) noexcept;
    bool PeekStatic(uint32 node, Name pin, int32& out) noexcept;
    // node의 pin에 연결된 근원이다. throughDisabled면 비활성 노드를 통과 쌍으로 건너고(값 낮추기),
    // 아니면 비활성 노드에서 멈춰 그 노드를 돌려준다(맵 히스토리 걷기 — UE는 비활성 노드도 입력을
    // 먼저 방문한다).
    FrontSource ResolveSource(uint32 node, Name pin, bool throughDisabled = true) noexcept;
    // 노드가 비활성인가.
    bool NodeDisabled(uint32 node) const noexcept;
    // 입력 핀 값이다. 막힌 포트 마커는 이 핀이 소비하는 자리라 UnsupportedFeature(subject 마커
    // 이름)를 내고 오류 값이 된다(06.12.19절 PUD112). 값을 그대로 넘기는 자리는 ForwardValue다.
    uint32 InputValue(uint32 node, Name pin, PlumePinTypeRef type) noexcept;
    // InputValue와 같되 막힌 포트 마커를 그대로 넘긴다(StaticSwitch·사용 선택이 고른 경우).
    uint32 ForwardValue(uint32 node, Name pin, PlumePinTypeRef type) noexcept;
    // 근원이 일반 수치 출력 핀이고 값이 float·int 스칼라이며 type이 벡터(vec2–4·color·quat·
    // position)라 HLSL 스칼라 확장으로 퍼지는가(06.12.4절 PUD408).
    bool BroadcastsFromNumeric(const FrontSource& source, uint32 value,
                               PlumePinTypeRef type) noexcept;
    // 근원이 일반 수치 출력 핀이고 값과 type이 position·vec3 짝이라 성분을 그대로 받는가(06.12.4절
    // PUD410 — UE는 일반 수치 핀 연결을 허용하고 시뮬레이션 타입이 둘 다 float3다).
    bool RelabelsFromNumeric(const FrontSource& source, uint32 value,
                             PlumePinTypeRef type) noexcept;
    uint32 SourceValue(const FrontSource& source, PlumePinTypeRef type) noexcept;
    // 입력 핀의 저장 값을 찾는다(있으면 true). 값을 읽지 못하면 InvalidPinValue를 남기고 valid가
    // false다.
    bool FindStoredValue(uint32 node, Name pin, Span<const uint8>& bytes, bool& valid) noexcept;
    PlumeTypeId LinkedType(uint32 node, Name pin) noexcept;
    // 연결·저장 값이 없는 입력 핀의 노드 표 기본값이다(Op 표 기본값, WriteEvent Condition은 참 —
    // 08.21.3절). 없으면 FrontNone이다.
    uint32 OpPinDefault(uint32 node, Name pin, PlumePinTypeRef type) noexcept;
    uint32 FindOutput(uint32 node, Name pin) const noexcept;
    bool AddOutput(uint32 node, Name pin, uint32 value) noexcept;
    // 틀 frame 안 id 노드의 전역 번호다. 없으면 -1.
    int32 NodeIndex(uint32 frame, Guid id) const noexcept;
    // 전역 노드 번호의 그래프 노드·그래프·읽기 view다.
    const nodegraph::GraphNode& GraphNodeOf(uint32 node) const noexcept;
    const nodegraph::Graph& GraphOf(uint32 node) const noexcept;
    nodegraph::GraphReadView ViewOf(uint32 node) const noexcept;
    // 문서 그래프의 틀을 열고 노드 상태를 더한다. variables는 그 그래프의 변수 기본값 모드다.
    // 오류: 할당 실패(outOfMemory_).
    uint32 OpenFrame(const nodegraph::GraphDocument& document,
                     Span<const PlumeCompileVariable> variables, const nodegraph::Graph& graph,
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
    // PU8 전 dataPort 값이다(막힌 포트 마커 — subject는 변수·입력 이름, 06.12.19절 PUD112).
    uint32 MakeBlockedPort(PlumeTypeId type, Name subject) noexcept;

    // 데이터 포트(PlumeScriptTranslatorPorts.cpp — 09.8.2–9.8.6절).
    // type이 구체 포트 타입(포트 등록표에 class가 있음)인가. 내장 dataPort는 아니다.
    static bool IsPortType(PlumeTypeId type) noexcept;
    // 포트 값(원소 번호 port)과 Missing 마커(subject 변수 이름)다.
    uint32 MakePortValue(PlumeTypeId type, uint32 port) noexcept;
    uint32 MakeMissingPort(PlumeTypeId type, Name subject) noexcept;
    // 마커를 소비한 자리의 메시지 하나다(Blocked → UnsupportedFeature, Missing → PortValueMissing).
    void ReportPortMarker(Guid node, Name pin, const FrontValue& value) noexcept;
    // 포트 값을 받는 통로다(9.8.2절): 연결 값이 같은 타입 포트 값이면 그 값, 마커면 메시지와 오류
    // 값, 연결이 없으면 member(포트 함수 호출 멤버 핀)는 PortCallUnbound, 아니면 PortValueMissing.
    uint32 InputPortValue(uint32 node, Name pin, PlumeTypeId type, bool member) noexcept;
    // 원소를 붙인다(상한이면 ScriptTooLarge 한 번 — FrontNone). baseName이 겹치면 "#n"을 붙인다.
    uint32 AddPort(PlumeCompiledPort&& port, StringView baseName, Guid node, Name pin) noexcept;
    bool PortNameTaken(StringView text) const noexcept;
    // node 틀의 이미터 이름(sourceEmitter)이다(없으면 None).
    Name FrameEmitterName(uint32 node) noexcept;
    // Plume.Input 노드 node(이름 name)의 Node 원소 값이다(같은 근원이면 그 원소 — 9.8.3절).
    uint32 NodePortValue(uint32 node, Name name, PlumeTypeId type) noexcept;
    // text가 Parameter 원소의 mapRead인가(숫자 외부 읽기와의 TypeMismatch 검사).
    bool PortParameterNamed(StringView text) const noexcept;
    // 외부 이름 읽기 mapRead의 Parameter 원소 값이다.
    uint32 ParameterPortValue(uint32 node, Name mapRead, PlumeTypeId type, Guid id,
                              Name pin) noexcept;
    // 외부 이름 포트 읽기(9.8.4절 읽기 2)면 참이고 out이 값이다.
    bool PortExternalRead(uint32 node, Name name, PlumeTypeId type, Guid id, Name pin,
                          uint32& out) noexcept;
    // 사슬 쓰기 값을 포트 읽기 값으로 받는다(타입 검사 — 9.8.4절 읽기 3).
    uint32 PortChainValue(uint32 value, PlumeTypeId type, Guid id, Name pin, Name name) noexcept;
    // 포트 타입 MapGet 출력 값이다(9.8.4절 읽기 1–5).
    uint32 PortMapRead(uint32 node, Name key, PlumeTypeId type, Name defaultPin,
                       FrontDefaultUse use, uint32 map) noexcept;
    uint32 PortBindingRead(uint32 node, uint32 frame, const PlumeCompileVariable& variable,
                           PlumeTypeId type, uint32 head, Guid id, Name pin) noexcept;
    // 포트 타입 MapGet 출력의 기본값 분류다(9.8.4절 기본값 분류 2–5).
    FrontDefaultUse ClassifyPortDefault(uint32 node, Name key, Name name, StringView text,
                                        uint32 head, bool mapFailed) noexcept;
    // 포트 함수 호출 노드 핀 대조(9.8.5절 검사 9)다. 어긋나면 메시지를 남기고 거짓이다. 가변
    // flag가 있는 방향의 남은 핀은 가변 핀으로 노드 핀 차례대로 variadicInputs·variadicOutputs와
    // 그 노드 key(inputKeys·outputKeys)에 담는다(12.15.3절).
    bool PortPinsMatch(uint32 node, const PlumePortClassDesc& desc,
                       const PlumePortFunction& function, PlumeTypeId portType,
                       Array<PlumeCompiledVariadicName>& variadicInputs,
                       Array<PlumeCompiledVariadicName>& variadicOutputs, Array<Name>& inputKeys,
                       Array<Name>& outputKeys) noexcept;
    // 선언 열쇠(원소·함수·specifier·가변 핀)의 선언 번호다(상한이면 ScriptTooLarge 한 번 —
    // FrontNone).
    uint32 FindOrAddExternal(uint32 port, const PlumePortFunction& function,
                             Span<const PlumePortSpecifierValue> specifiers,
                             Span<const PlumeCompiledVariadicName> variadicInputs,
                             Span<const PlumeCompiledVariadicName> variadicOutputs,
                             Span<const PlumeIrType> inputs, Span<const PlumeIrType> outputs,
                             Guid node) noexcept;
    bool ReadPortSpecifiers(uint32 node, const PlumePortFunction& function,
                            nodegraph::NodePropertyList& list,
                            Array<PlumePortSpecifierValue>& out) noexcept;
    // 연결 없는 서명 입력 값이다(저장 값 → 서술 기본값 → 0 — 9.8.5절 검사 11).
    uint32 PortArgumentValue(uint32 node, const PlumePortArgument& argument, PlumeTypeId type,
                             Name key) noexcept;
    // 포트 함수 호출 노드를 낮춘다(9.8.5절 검사 1–14).
    // 태그 생성 포트 함수의 접두·CompilerTagKey·입력 태그다(09.19.3절). values는 서명 입력 차례
    // 값이다. 접두가 비면 PortCompileTagPrefixMissing을 남기고 false다(할당 실패면 outOfMemory_).
    bool PortCompileTags(uint32 node, const PlumePortFunction& function, Span<const uint32> values,
                         Array<PlumePortSpecifierValue>& specifiers) noexcept;
    bool LowerPortCall(uint32 node) noexcept;
    // 커밋한 사슬의 주 이름공간 포트 쓰기를 원소 mapWrites에 담는다(9.8.4절 쓰기). 할당 실패면
    // 거짓.
    bool NotePortWrites(uint32 head) noexcept;
    // 데이터 포트 타입 class인가(내장 dataPort와 구체 포트 모두). 구체 포트(IsPortType)는 먼저 포트
    // 값 길로 가므로 이 판정에 남는 것은 내장 dataPort의 막힌 포트 마커 길이다(PUD112·9.8.2절).
    static bool IsDataPort(PlumeTypeId type) noexcept;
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

    // 스크립트 변수 기본값 모드(PlumeScriptTranslatorDefaultModes.cpp — 06.12.16 PU4f2c1).
    // 맵 읽기 출력 key의 기본값을 푸는 틀이다(UE 함수 호출 입구 처리): 깊이 2 이상 틀의 모듈 별칭
    // 없는 이름(첫 마디 Module도, 엔진 이름이 아닌 둘째 마디 Module도 아님)은 깊이 1 조상 틀, 그
    // 밖은 노드 틀이다.
    uint32 DefaultsFrame(uint32 node, Name key) const noexcept;
    // frame 문서의 변수 가운데 이름(별칭 전 핀 이름 — byte 비교)과 타입이 같은 첫 항목이다.
    const PlumeCompileVariable* FindVariable(uint32 frame, Name key, PlumeTypeId type) noexcept;
    // 맵 읽기 출력의 실효 모드다: 항목 없음·빈 binding은 Value, static 읽기는 Binding·Custom을
    // 보지 않고, 규칙 1–6이 정하는 이름(외부 상수·남김 mask — 별칭 뒤)은 Binding을 보지 않는다
    // (UE 그 길이 binding보다 먼저다).
    PlumeDefaultMode MapGetMode(const PlumeCompileVariable* variable, PlumePinTypeRef type,
                                Name name, StringView aliased) const noexcept;
    // Value가 아닌 모드를 지금 컴파일할 수 있으면 참, 아니면 UnsupportedFeature(subject = 변수
    // 이름)를 남기고 거짓이다(속성 이름 변수·Custom·진단이 필요한 FailIfPreviouslyNotSet, 깊이 2
    // 이상 함수 자기 표의 별칭 없는 이름 모드). mode는 frame(기본값 틀) 표의 모드, ownMode는 노드
    // 틀 표의 모드다. rapid는 즉시 상수 후보 읽기, head는 MapGet 맵이다.
    bool ModeSupported(uint32 node, uint32 frame, PlumeDefaultMode mode, PlumeDefaultMode ownMode,
                       Name key, Name name, StringView aliased, PlumePinTypeRef type, bool rapid,
                       uint32 head, Guid id) noexcept;
    // FailIfPreviouslyNotSet 읽기가 앞선 설정을 찾는 이름이다: 수식 속성(Particles.Initial.X·
    // Particles.Previous.X)은 원본 X, 그 밖은 name이다(UE ValidateFailIfPreviouslyNotSet —
    // GetSourceForInitialValue·GetSourceForPreviousValue). text는 별칭 뒤 이름이다. 원본 이름을
    // 만들지 못하면 None이다(ModifierOf가 알렸거나 메모리 부족).
    Name FailIfNotSetSearchName(Name name, StringView text, Guid id, Name pin) noexcept;
    // Binding 모드 맵 읽기다: 사슬 쓰기·떨어진 값 기록, 아니면 binding 이름이 컴파일 상수면 그 값,
    // 아니면 binding 이름(frame 문맥으로 별칭을 푼다) 읽기를 떨어진 값 기록에 남긴다. 읽는 맵은
    // frame이 호출 틀이면 그 호출이 받은 맵(입구), 아니면 MapGet 맵 head다. 생성 단계에서 아무도
    // 쓰지 않은 속성은 타입 0이다(UE GetConstant). binding 이름 읽기가 오류면 CannotFindBinding을
    // 더한다.
    uint32 ReadBound(uint32 node, uint32 frame, const PlumeCompileVariable& variable, Name name,
                     PlumeTypeId type, uint32 head, Guid id, Name pin) noexcept;
    // ReadBound의 binding 이름 읽기다(frame 문맥 별칭, 입구 맵). 입구 맵이 오류면 FrontNone이다
    // (이미 보고했다).
    uint32 ReadBindingName(uint32 frame, Name binding, PlumeTypeId type, uint32 head, Guid id,
                           Name pin) noexcept;
    // MapGet 출력 key의 기본값 핀이 숨는가(UE SynchronizeDefaultInputPin): `Engine.` 이름이거나
    // variable(노드 틀 표 항목)의 원래 모드가 Binding·FailIfPreviouslyNotSet이다. 빈 binding 등으로
    // Value처럼 읽어도 숨는다(MapGetMode의 실효 모드가 아니다). variable이 없으면 표 항목이 없다.
    bool DefaultPinHidden(Name key, const PlumeCompileVariable* variable) const noexcept;
    // binding 이름 읽기 타입이다(UE GetOldPositionTypeVariables — vec3가 옛 위치 이름에 묶이면
    // position).
    PlumeTypeId BindingReadType(Name binding, PlumeTypeId type) const noexcept;

    // 매개변수 맵(PlumeScriptTranslatorMap.cpp).
    uint32 ReadParameter(Name name, PlumeTypeId type, uint32 head, uint32 defaultValue, Guid node,
                         Name pin) noexcept;
    // ReadParameter가 이 이름(별칭 뒤)을 속성 길(규칙 5·6 — 기본값 인자를 속성 기본값으로 쓴다)로
    // 읽는가.
    bool ReadsAttribute(StringView text) const noexcept;
    // 읽기 규칙 1·2(사슬의 쓰기, 떨어진 값 기록)다. 찾으면 true이고 타입이 다르면 TypeMismatch를
    // 남기고 value는 오류 값이다. 보이는 기본값 핀 노드 맵 읽기(recordHidden_ 거짓, 코드 읽기
    // 아님)가 떨어진 값 기록을 읽으면 그 이름 기록의 숨은 마커를 내린다(UE 7896 — 읽기마다 기록,
    // bDefaultExplicit |=).
    bool ReadWritten(Name name, PlumeTypeId type, uint32 head, Guid node, Name pin,
                     uint32& value) noexcept;
    // 기본값으로 정한 읽기 값을 암시 쓰기 표에 남기고 그 값을 돌려준다(오류 값은 남기지 않음).
    uint32 RecordImplicit(Name name, uint32 value) noexcept;
    // 연결 기본값 값을 떨어진 값 기록에 남긴다: 같은 이름 기록(기본값 그래프 안 읽기)이 있으면
    // 덮는다 (06.12.17 규칙 2 — UE 7812·7830–7846).
    uint32 RecordDefault(Name name, uint32 value) noexcept;
    // 떨어진 값 기록에서 name의 값을 찾는다(없으면 false).
    bool FindImplicit(Name name, uint32& value) const noexcept;
    // static 타입 맵 읽기다: 사슬의 static 쓰기, 없으면 즉시 상수 후보(rapidName이 빈 값이
    // 아님)는 staticValues의 rapidName, 후보가 아닌 단계 틀 읽기는 staticValues의 name, 그다음
    // 기본값 입력, 없으면 0이다(6.12.7절 static 값 전파). node는 읽는 노드(틀을 정한다)다.
    uint32 ReadStaticParameter(uint32 node, Name name, PlumeTypeId type, uint32 head,
                               uint32 defaultValue, StringView rapidName, Guid id,
                               Name pin) noexcept;
    uint32 ReadExternal(StringView text, PlumeTypeId type, Guid node, Name pin) noexcept;
    // 이름 text의 uniform 값이다(같은 이름은 하나 — 타입이 다르면 TypeMismatch). rapid면 새
    // uniform의 defaultValue를 defaultBytes(비면 타입 0)로 둔다.
    uint32 UniformValue(StringView text, PlumeTypeId type, bool rapid,
                        Span<const uint8> defaultBytes, Guid node, Name pin) noexcept;
    // 보간 생성 link 자리(PlumeScriptTranslatorLink.cpp — 08.18.3절). LinkSlotNamed는 Spawn 문맥의
    // 맵 읽기 Interpolation.* 이름이면 그 자리를 kind에 둔다. LinkSlotRead는 타입을 검사하고
    // (다르면 TypeMismatch) 자리 값을 낸다. LinkSlotValue는 자리 uniform(종류마다 하나)이다.
    bool LinkSlotNamed(StringView text, PlumeLinkSlot& kind) const noexcept;
    uint32 LinkSlotRead(PlumeLinkSlot kind, PlumeTypeId type, Guid node, Name pin) noexcept;
    uint32 LinkSlotValue(PlumeLinkSlot kind) noexcept;
    // 시스템 단계에서 text가 인스턴스 매개변수 이름인가(User.·Engine.Owner.·Engine.System.·
    // Engine.Emitter.·Engine.<이미터>. — UE bIsPerInstanceBulkSystemParam, 8.15.2절).
    // 타입은 데이터셋 열이 될 수 있고 half 성분이 없어야 한다(아니면 uniform 그대로).
    bool IsInstanceParameter(StringView text, PlumeTypeId type) const noexcept;
    // 이름 text의 매개변수 값이다(데이터셋 1 입력 — 같은 이름은 하나, 타입이 다르면
    // TypeMismatch). 첫 매개변수면 데이터셋 1을 선언하고 열 수를 늘린다(8.15.3절).
    uint32 ParameterValue(StringView text, PlumeTypeId type, Guid node, Name pin) noexcept;
    uint32 ReadAttribute(Name name, StringView text, PlumeTypeId type, uint32 defaultValue,
                         Guid node, Name pin) noexcept;
    // 갱신 단계 데이터셋 입력 값이다(clearEachFrame 구조체는 타입 0 — PUD124).
    uint32 AttributeInput(const FrontAttribute& attribute) noexcept;
    // 갱신 단계의 쓰기보다 먼저인 일반 속성 읽기를 요청이 미루기를 바라면 참이다(6.12.13절
    // PU4f1b — 수식 읽기·모으기 첫 번역·if 합치기 읽기는 부르는 쪽이 거른다).
    bool DefersMissing(StringView text) const noexcept;
    // 처음 읽은 이름이면 생성 기본값(bindings·저장 byte — UE HandleReadUnknownMissingDefault)을
    // missing_에 남긴다. 타입이 다른 다음 읽기는 TypeMismatch를 남기고 false다(할당 실패도 false —
    // outOfMemory_). defaultValue는 읽기의 기본값 입력 값이고, 맵 읽기 기본값 핀은
    // readDefaultNode_·readDefaultPin_이다.
    bool RecordMissing(Name name, StringView text, PlumeTypeId type, uint32 defaultValue, Guid node,
                       Name pin) noexcept;
    // 맵 읽기 node의 출력 output의 기본값 핀 pin부터 핀마다 그 그래프의 변수 모드로 missing의
    // bindings를 채우고(Binding은 binding 이름에서 멈추고, Custom은 연결된 맵 읽기를 따라
    // 되풀이한다 — 06.12.20절 PUD116 규칙 4), 외부 상수에서 멈추지 않았으면 안쪽 핀부터 타입이
    // type과 같은 첫 저장 값을 defaultValue에 둔다. 할당 실패·깊이가 노드 수를 넘음(GraphCycle —
    // 검증이 막는 계약 위반)이면 false다.
    bool MissingDefaultFrom(uint32 node, Name output, Name pin, PlumeTypeId pinType,
                            PlumeTypeId type, uint32 depth,
                            PlumeMissingAttribute& missing) noexcept;
    // 맵 읽기 node의 출력 output이 있는 그래프 테이블의 원래 모드다(변수가 없으면 Value —
    // MapGetMode의 빈 binding·static 바꾸기 전, UE GetGraphDefaultMode). variable은 찾은
    // 변수다(없으면 null).
    PlumeDefaultMode GraphModeOf(uint32 node, Name output, PlumePinTypeRef type,
                                 const PlumeCompileVariable*& variable) noexcept;
    // 입자 생성 단계가 속성 name에 처음 닿은 읽기를 남긴다(deferred는 UE 미룸 묶음 — PUD116 규칙
    // 5). 앞선 쓰기·떨어진 값 기록·남긴 닿음이 있으면 그대로다. 할당 실패면 false다.
    bool NoteSpawnTouch(Name name, uint32 head, bool deferred) noexcept;
    // 입자 생성 커밋에서 미룬 속성 binding 이름 bound를 즉시 묶음 속성으로 푼다(PUD116 규칙 5 —
    // 생성 쓰기 → 떨어진 값 기록 → 즉시 원소 값 → 속성 기본값). 즉시 묶음 속성이 아니면 false다.
    bool ImmediateValue(Name bound, uint32 head, Guid node, uint32& value) noexcept;
    // 미룬 원소의 마지막 기본값이다: 저장 byte, 비면 hasPin이면 읽기 규칙 5 기본값, 아니면 UE 타입
    // 기본값(PUD116 규칙 6).
    uint32 MissingFallback(const PlumeMissingAttribute& missing, StringView text,
                           Guid node) noexcept;
    // UE 타입 기본값이다(GetConstant → GetHlslDefaultForType — 색 (1,1,1,1), quat (0,0,0,1), 그
    // 밖 0(행렬·enum 포함)).
    uint32 TypeDefaultValue(PlumeTypeId type, Guid node, Name pin) noexcept;
    // 맵 읽기 노드 node의 출력 output에 짝인 기본값 입력 핀이다(Source 밖 입력의 같은 차례 —
    // 6.11.3절). 없으면 None.
    Name MapGetDefaultPin(uint32 node, Name output) noexcept;
    // 미룬 갱신 읽기다(attributes에 없고 쓰지 않은 속성): RecordMissing 뒤 값은 기본값 입력
    // 값(속성 타입으로), 없으면 읽기 규칙 5 기본값이다.
    uint32 ReadMissing(Name name, StringView text, PlumeTypeId type, uint32 defaultValue, Guid node,
                       Name pin) noexcept;
    // 입자 생성 커밋의 요청 missingDefaults 값이다: bindings 차례로 즉시 묶음 속성의 생성 커밋
    // 값·외부 상수, 그다음 MissingFallback(06.12.20절 PUD116 규칙 5·6). 원소가 없으면 false다.
    // head는 커밋 맵이다.
    bool MissingDefault(const FrontAttribute& attribute, StringView text, uint32 head, Guid node,
                        uint32& value) noexcept;
    // 입자 단계 읽기 규칙 4의 외부 상수 이름(Engine.·User.·NPC.·Array., 입자 단계의 바깥 값
    // 이름)인가.
    bool IsExternalName(StringView text) const noexcept;
    // 입자 생성 단계의 엔진 배정 값이다(06.12.11 PU4e2 — UE DefineMain): UniqueID =
    // TotalSpawnedParticles + ExecIndex, ID = AcquireId(데이터셋 0)의 index·tag. 처음 쓸 때 한 번
    // 만든다. 타입이 다르면 TypeMismatch다.
    uint32 SpawnIdentity(Name name, StringView text, PlumeTypeId type, Guid node,
                         Name pin) noexcept;
    // 입자 단계가 Particles.ID를 읽는데 영속 ID가 꺼졌으면(layout에 없음) PersistentIdsRequired를
    // 남기고 true다(UE ValidateParticleIDUsage).
    bool PersistentIdsMissing(StringView text, Guid node, Name pin) noexcept;
    uint32 AttributeDefault(StringView text, PlumeTypeId type, Guid node, Name pin) noexcept;
    // at은 쓰는 노드(틀 문맥 — 쓰기 이름공간 규칙)다.
    // original은 별칭 전 이름이다(입자 단계 외부 상수 쓰기 검사 — UE는 별칭 전 이름으로 본다).
    // staticWrite는 쓰는 핀 타입이 static인가다(같은 이름의 static·static 아닌 쓰기가 섞이면
    // TypeMismatch — UE는 다른 타입, 10.17.2절).
    uint32 WriteParameter(uint32 at, uint32 head, Name name, Name original, uint32 value, Guid node,
                          Name pin, bool staticWrite) noexcept;
    bool LatestWrite(uint32 head, Name name, uint32& value) const noexcept;
    // 사슬의 static 변수 쓰기를 staticWritten_에 더한다(주 데이터셋 이름 — 값이 다르면
    // StaticVariableInconsistent, 자리 node). 할당 실패면 false다.
    bool CommitStatics(uint32 head, Guid node) noexcept;
    int32 FindStatic(Name name, int32 fallback) const noexcept;
    const FrontAttribute* FindAttribute(Name name) const noexcept;
    // 요청 discardedAttributes에 있는가(다듬기가 버린 속성 — 06.12.11 PU4e2b).
    bool Discarded(Name name) const noexcept;
    // 다듬기가 버린 속성(이름·타입)이다. 없으면 null이다.
    const PlumeScriptAttribute* FindDiscarded(Name name) const noexcept;
    bool Commit(uint32 head, Guid node) noexcept;

    // 이벤트(PlumeScriptTranslatorEvents.cpp — 08.21.3절 PU5g2).
    // 입자 생성·갱신의 Plume.WriteEvent다: 조건·payload 값을 기억하고 이벤트 데이터셋을 선언한다
    // (출력은 CommitEvents). 맵은 그대로 넘긴다.
    bool LowerWriteEvent(uint32 node) noexcept;
    // 처리기의 Plume.ReadEvent다: payload 출력마다 데이터셋 1 noadvance 입력이다.
    bool LowerReadEvent(uint32 node) noexcept;
    // 이벤트 노드 속성(eventType·variables)을 읽어 eventType 글과 payload 이름(핀 key — 등록표
    // pool)·타입을 둔다. direction은 payload 핀 방향(쓰기 입력, 읽기 출력)이다. 속성을 읽지
    // 못함·빈 eventType·빈 이름·겹친 이름·핀과 어긋남은 InvalidNodeProperties, 데이터셋 타입이
    // 아닌 payload(static 포함)는 UnsupportedType을 남기고 false다(할당 실패도 false —
    // outOfMemory_).
    bool ReadEventNode(uint32 node, nodegraph::PinDirection direction, String& eventType,
                       Array<PlumeScriptAttribute>& variables) noexcept;
    // payload 변수의 이벤트 데이터셋 layout이다(선언 타입 그대로 — 압축 없음). 할당 실패면
    // false다.
    bool EventLayout(Span<const PlumeScriptAttribute> variables,
                     PlumeDataSetLayout& layout) noexcept;
    // 기억한 이벤트 쓰기마다 acquireindex(데이터셋, 조건)와 payload 출력이다(커밋의 데이터셋 0
    // 앞).
    void CommitEvents() noexcept;

    // 수식 속성(PlumeScriptTranslatorModifiers.cpp — 6.12.9절 PU4d2).
    // text가 Particles.<Initial|Previous>.<꼬리>면 수식어를 돌려주고 source에 원본 이름
    // (Particles.<꼬리>)을 둔다. 원본 이름을 만들지 못하면 메시지를 남기고 source는 None이다.
    FrontModifier ModifierOf(StringView text, Name& source, Guid node, Name pin) noexcept;
    // 엔진이 값을 정하는 속성 이름인가(수식 속성 Particles.Initial.·Previous., Particles.ID·
    // UniqueID — 기본값 모드·입구 평가가 다루지 않는다, PUD108).
    bool EngineManagedAttribute(StringView text) const noexcept;
    // 처리기 스크립트가 끝에 이 수식 열을 덮어쓰는가(Previous는 eventSpawn, Initial은 eventSpawn과
    // updateInitialValues — 08.21.3절).
    bool EventOverwritesModifier(FrontModifier modifier) const noexcept;
    // 읽은 속성 목록(attributesRead)에 name을 더한다(이미 있으면 그대로). 할당 실패면 false.
    bool NoteRead(Name name) noexcept;
    // 이 단계가 커밋하는 속성 목록(written_ — layout 모으기·attributesWritten)에 더한다.
    bool NoteCommitted(Name name, PlumeTypeId type) noexcept;
    // 원본 속성의 알려진 타입이다(사슬 쓰기·떨어진 값 기록·layout·속성 기본값 표 순, 모르면
    // 무효 타입).
    PlumeTypeId ModifierSourceType(Name source, StringView sourceText, uint32 head) const noexcept;
    // 수식 속성 읽기다(생성은 그 시점 원본 읽기 — defaultValue는 그 원본 읽기의 기본값 입력,
    // 갱신 Previous는 원본 입력, Initial은 자기 입력, 처리기는 둘 다 자기 입력 — 08.21.3절).
    uint32 ReadModified(Name name, StringView text, FrontModifier modifier, Name source,
                        PlumeTypeId type, uint32 head, uint32 defaultValue, Guid node,
                        Name pin) noexcept;
    // 원본이 수식 원본이 될 수 없으면(이중 수식 — subject text, 생성 단계 id 속성 — subject
    // 원본) UnsupportedFeature를 한 번 남기고 true다.
    bool ModifierSourceUnsupported(StringView text, StringView sourceText, Guid node,
                                   Name pin) noexcept;
    // layout의 수식 속성의 커밋 값이다(내지 않으면 FrontNone — 메시지는 남겼다). 값을 내는
    // 생성 단계 수식·갱신 Previous는 attributesWritten에도 넣는다.
    uint32 CommitModified(const FrontAttribute& attribute, FrontModifier modifier, Name source,
                          uint32 head, Guid node) noexcept;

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
    // 맵 이름의 별칭을 푼다(UE ResolveAliases — 엔진 이름은 둘째 마디 Emitter만, 그 밖은
    // StackContext → Emitter(아니면 Module) → 둘째 마디 Module — 06.12.11 PU4e1). 오류면 None.
    Name AliasName(uint32 node, Name name, Guid id, Name pin) noexcept;
    // frame 문맥(별칭·이미터 이름·문맥)으로 푸는 AliasName이다(기본값 틀의 binding 이름 — PU4f2c1).
    Name AliasNameIn(uint32 frame, Name name, Guid id, Name pin) noexcept;
    // 노드 틀 별칭 글이다(단계 틀은 빈 값).
    StringView FrameAlias(uint32 node, NameLease& lease) const noexcept;
    // 들어온 맵 사슬에 "<alias>.<P>" 쓰기가 있고 P가 노드의 static 입력 핀이면
    // StaticSwitchSetDirectly를 남긴다(UE SwitchPinFoundForSetPin). 할당 실패면 false.
    bool CheckStaticSetDirectly(uint32 node, StringView alias) noexcept;

    // 즉시 상수·Assignment·번역기 상수(PlumeScriptTranslatorRapid.cpp — 6.12.7절).
    // 즉시 상수 타입인가(UE IsRapidIterationType — bool·enum·parameterMap·객체·포트가 아님).
    static bool IsRapidIterationType(PlumeTypeId type) noexcept;
    // 별칭 전 이름이 Module. 이름공간인가(UE IsAliasedModuleParameter — 대소문자 무시).
    bool IsModuleInputName(Name name) const noexcept;
    // 노드 틀의 호출 깊이다(단계 틀 0).
    uint32 DepthOf(uint32 node) const noexcept;
    // 즉시 상수 이름: at 틀에 이미터 이름이 있으면 "Constants.<이미터>.<aliased>", 시스템 틀은
    // "Constants.<aliased>", 그 밖은 aliased(06.12.11 PU4e1).
    bool RapidName(uint32 at, StringView aliased, StringBuilderBase& out) const noexcept;
    // 즉시 상수 값이다: rapidIteration이면 uniform(defaultBytes가 기본값), 아니면
    // rapidIterationValues의 이름·타입 같은 값, 없으면 defaultBytes 값, 없으면 0. defaultBytes
    // 길이가 타입 크기와 다르면 InvalidPinValue다(기본값 상수는 굽기 때만 만든다).
    uint32 RapidConstant(StringView text, PlumeTypeId type, Span<const uint8> defaultBytes,
                         Guid node, Name pin) noexcept;
    // 즉시 상수 후보 맵 읽기다: 읽기 규칙 1·2, 아니면 즉시 상수(떨어진 값 기록에 남김).
    uint32 ReadRapidParameter(uint32 at, Name name, PlumeTypeId type, uint32 head,
                              Span<const uint8> defaultBytes, Guid node, Name pin) noexcept;
    // RapidIterationParameter usage Plume.Input 값이다.
    uint32 RapidInputValue(uint32 node, StringView text, PlumePinTypeRef type,
                           Span<const uint8> defaultBytes, Guid id, Name pin) noexcept;
    // TranslatorConstant usage Plume.Input 값이다(Translator.CallID, Begin Defaults — node는 그
    // Input 노드).
    uint32 TranslatorConstantValue(uint32 node, StringView text, PlumePinTypeRef type, Guid id,
                                   Name pin) noexcept;
    bool LowerAssignment(uint32 node) noexcept;
    // Assignment 대상 하나의 기본값(PlumeAssignmentDefault의 value·binding)이다: binding이면
    // 들어온 맵(head)에서 그 엔진 상수 읽기, 아니면 value 값(비면 FrontNone — 읽기 규칙이 0).
    uint32 AssignmentDefault(Span<const uint8> value, StringView binding, PlumePinTypeRef type,
                             uint32 head, Guid id, Name pin) noexcept;

    // Assignment 대상 읽기 이름의 꼬리(별칭 다음 마디 — StackContext는 틀 문맥, Emitter는 이미터
    // 이름 — UE AliasAssignmentInputNamespace)를 out에 붙인다. 할당 실패면 false.
    bool AppendAssignmentTarget(uint32 node, StringView target, StringBuilderBase& out) noexcept;

    // 시스템·이미터 단계(PlumeScriptTranslatorStage.cpp — 06.12.11 PU4e1).
    // 인스턴스 데이터셋 이름(System.·활성 이미터 이름·emitterName 이름공간)인가.
    bool IsInstanceName(StringView text) const noexcept;
    // 데이터셋 0 속성 이름인가(입자 단계 Particles., 시스템·이미터 단계 인스턴스 이름).
    bool IsDataSetName(StringView text) const noexcept;
    // 입자 단계의 바깥 값 이름(System.·Emitter.·emitterName 이름공간)인가.
    bool IsParentName(StringView text) const noexcept;
    // 별칭 뒤 엔진 이름 Engine.<이미터 이름>.X의 엔진 상수 표 이름 Engine.Emitter.X를 out에
    // 둔다(표 타입 검사는 별칭 전 이름 — 06.12.11 PU4e1). 그 꼴이 아니거나 할당
    // 실패(outOfMemory_)면 false.
    bool EngineTableName(StringView text, StringBuilderBase& out) noexcept;
    // at 틀에서 text 쓰기가 막혔는가(InvalidWriteNamespace Warning — PUD86).
    bool WriteForbidden(uint32 at, StringView text) const noexcept;
    // Plume.UsageSelect 경우 번호(틀 문맥 — Particle·Emitter·System)다.
    uint32 UsageCase(uint32 node) const noexcept;
    bool FrameFlag(uint32 at, FrontEmitterFlag flag) const noexcept;
    // 엔진 타입(RegisterPlumeEngineTypes) 번호다. 등록 실패면 무효다.
    PlumeTypeId EngineTypeNamed(StringView typeName) noexcept;
    // 성분 하나 타입의 상수 값(static이면 static 값)이다.
    uint32 ConstantValue(PlumePinTypeRef type, int32 constant) noexcept;
    // 별칭 전 이름 original이 컴파일 상수면 value에 두고 true다(UE GetLiteralConstantVariable).
    // mapRead는 맵 읽기(MapGet·코드 노드)이고 거짓은 단계 틀 Input 노드다(로컬 공간이 아닌
    // SimulationPosition은 상수가 아니다).
    bool ReadCompileConstant(uint32 at, Name original, PlumePinTypeRef type, Guid id, Name pin,
                             bool mapRead, uint32& value) noexcept;
    // 별칭 전 이름 original이 at 틀의 컴파일 상수면 그 상수 타입, 아니면 무효다. switchOnly면 UE
    // static switch 상수 목록(FNiagaraConstants::GetStaticSwitchConstants)만 본다.
    PlumeTypeId CompileConstantType(uint32 at, StringView original, bool switchOnly) noexcept;
    // switchConstant StaticSwitch의 선택자 값이다(UE IsSetByCompiler). 못 정하면 메시지를 남기고
    // false.
    bool SwitchConstantSelector(uint32 node, StringView name, int32& selector) noexcept;
    // 호출 static 핀에 연결도 저장 값도 없을 때 피호출 틀 StaticSwitch node의 선택자 값이다
    // (06.12.7절 — UE 호출 핀에 넣는 StaticSwitchDefaultValue): 이름이 parameter이고 출력이 type
    // static인 노출된 Parameter Input의 Default 핀 저장 값, 그다음 defaultValue. 그런 Input이나
    // 값이 없으면 0이다. 값이 오류면 메시지를 남기고 false.
    bool CalleeStaticDefault(uint32 node, Name parameter, PlumeTypeId type,
                             int32& selector) noexcept;
    // 시스템·이미터 단계의 Particles. 읽기면 InvalidReadNamespace를 남기고 true다.
    bool InstanceReadsParticles(StringView text, Guid node, Name pin) noexcept;
    // 이미터 틀 입구의 맵 기록 Engine.<이미터 이름>.ID다(UE History.AddVariable). 새 사슬 머리다.
    uint32 PushEmitterId(uint32 head, StringView emitterName, int32 slot, Guid id) noexcept;
    // 호출·Assignment 별칭의 첫 마디를 만난 모듈 이름에 남긴다(이미터 경계 가리기). 할당 실패면
    // false.
    bool NoteCalled(StringView alias) noexcept;
    // 이미터 경계에서 가릴 이름인가: 첫 마디 Module이거나 Module.로 별칭된 적이 있는 이름(UE
    // IsAliasedModuleParameter — 원래 별칭이 Module.이면 그 뒤로도 모듈 매개변수다), closing이면
    // Transient와 틀 안에서 만난 모듈 이름공간도 가린다.
    bool MaskedAtBoundary(Name name, bool closing, usize calledStart) const noexcept;
    // 이미터 경계의 맵 쓰기 가리기다(closing이 거짓이면 틀 입구 — Module.만). 가린 사슬 머리다.
    uint32 MaskBoundary(uint32 head, bool closing, usize calledStart) noexcept;
    bool ReadOutputRole(const nodegraph::GraphNode& node, int64& role) noexcept;
    bool ReadOutputStageId(const nodegraph::GraphNode& node, Guid& stageId) noexcept;
    // 단계 그래프의 같은 역할 다른 출력 노드마다 DuplicateOutputNode Warning이다(PUD91). 처리기·
    // 시뮬레이션 단계 역할은 (역할, stageId)로 비교한다(08.21.2절).
    void CheckDuplicateOutputs(Guid output) noexcept;
    bool IsSystemStage() const noexcept;
    bool ReadEmitterRef(const nodegraph::GraphNode& node, Guid& emitterId, int64& role) noexcept;
    bool LowerEmitterRef(uint32 node) noexcept;
    // 컴파일 태그 노드다(PlumeScriptTranslatorOutputTag.cpp — 06.12.20절 PUD118). 맵을 넘기고 맵
    // 밖 입력마다 태그를 남긴다. 값이 상수·uniform이 아니면 emitMessage일 때 OutputTagNotConstant
    // (severity)를 낸다. false는 할당 실패뿐이다.
    bool LowerOutputTag(uint32 node) noexcept;
    // 태그 하나를 남긴다. prefix가 있으면 이름은 "<prefix>.<pinText>"(태그 생성 포트 함수 —
    // 09.19.3절), 없으면 이미터 별칭(시스템·이미터 단계) + pinText다. 계산 값이면 앞의 같은
    // 이름·타입 태그를 지우고 지운 목록에 더한다(PUD338). pin은 메시지 자리다. false는 할당
    // 실패뿐이다.
    bool WriteCompileTag(uint32 node, StringView prefix, StringView pinText, Name pin, uint32 value,
                         bool editorOnly, bool emitMessage, PlumeCompileSeverity severity) noexcept;
    // tags에서 tag와 같은 이름·타입을 지우고 erased에 (이름, 타입)을 한 번 더한다.
    bool EraseCompileTag(Array<PlumeCompileTag>& tags, Array<PlumeCompileTag>& erased,
                         PlumeCompileTag&& tag) noexcept;
    // 값의 태그 값(상수 byte 또는 uniform 이름)이다. 상수·uniform이 아니면 found 거짓이다.
    bool CompileTagValue(uint32 value, PlumeCompileTag& tag, bool& found) noexcept;
    // 이미터 slot의 이미터 틀을 연다(열지 못하면 메시지를 남기고 FrontNone).
    uint32 OpenEmitterFrame(uint32 node, uint32 slot, PlumeScriptRole emitterRole) noexcept;
    // 낮추지 않은 활성 이미터마다 EmitterRefMissing이다(PUD82).
    void ReportMissingEmitterRefs() noexcept;

    // 노드(PlumeScriptTranslatorNodes.cpp).
    bool LowerReroute(uint32 node) noexcept;
    bool LowerInput(uint32 node) noexcept;
    bool LowerMapGet(uint32 node) noexcept;
    // MapGet 출력 key 하나의 값이다(LowerMapGet·호출 입구 평가 — 06.12.17 PU4f2d1b). map은 읽는
    // 맵 값(입구 평가는 입구 맵), use는 그 출력의 기본값 핀 쓰임이다. entry면 입구 평가다
    // (FailIfPreviouslyNotSet을 진단 없이 Value로 읽는다 — UE bIgnoreDefaultSetFirst). 메모리가
    // 모자라면 FrontNone이다(outOfMemory_).
    uint32 MapGetOutputValue(uint32 node, Name key, PlumePinTypeRef type, Name defaultPin,
                             FrontDefaultUse use, uint32 map, bool entry) noexcept;
    // node의 기본값 자리를 올린다(이미 올렸으면 그대로 — 호출 틀은 입구 맵, 아니면 head). 메모리가
    // 모자라면 false다.
    bool PushDefaultSite(uint32 node, uint32 head) noexcept;
    // MapGet 출력마다 기본값 핀 쓰임을 정해 defaultUses에 둔다(06.12.17 PU4f2d1a — 맵 오류여도
    // 정한다). 메모리가 모자라면 거짓이다(outOfMemory_).
    bool PrepareDefaults(uint32 node, uint32 map) noexcept;
    // 연결된 기본값 핀 하나의 쓰임이다(읽기 규칙 차례 그대로 — 사슬·떨어진 값 기록·실행 행 번호·
    // 남김 mask·단계 static 값은 Unused, 외부 상수·uniform으로 읽는 인스턴스 이름은 Ignored, 그
    // 밖은 Needed). Needed만 맵 근원을 검사한다(UE 7790–7810).
    FrontDefaultUse ClassifyDefault(uint32 node, Name key, PlumePinTypeRef type, Name defaultPin,
                                    uint32 head, bool mapFailed) noexcept;
    // 속성 이름(ReadsAttribute) 읽기의 연결 기본값 쓰임이다(앞 규칙을 지난 뒤 — 생성 단계·입자 이름
    // 막음은 Unused, uniform으로 읽는 인스턴스 이름은 Ignored, 미루는 갱신 속성만 Needed).
    FrontDefaultUse AttributeDefaultUse(Name name, StringView text) const noexcept;
    // 기본값 핀 연결 사슬의 parameterMap 근원이 모두 Begin Defaults면 참이다(위로 같은 그래프
    // 연결을 따라간다). 단계 틀에서 맵 머리(head)가 다른 자리가 이미 쓴 Begin Defaults를 만나면
    // shared를 참으로 하고 거짓이다.
    bool DefaultMapSourceValid(uint32 node, Name defaultPin, uint32 head, bool& shared) noexcept;
    // 기본값 그래프를 낮추는 동안 올린 기본값 자리를 내린다(node가 올렸으면).
    void PopDefaultSite(uint32 node) noexcept;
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
    void OpRand(PlumeIrValue seed1, PlumeIrValue seed2, PlumeIrValue seed3,
                const FrontSeedCounter& counter, usize width,
                PlumeIrValue (&out)[PlumeOpRandLanes]) noexcept;
    uint32 OpSeededRandom(const PlumeOpLowering& lowering, Span<const uint32> inputs,
                          PlumeTypeId outputType, Guid node, Name pin) noexcept;
    // UE hash(a, b)다.
    PlumeIrValue OpHashPair(PlumeIrValue a, PlumeIrValue b) noexcept;
    uint32 OpHash(const PlumeOpLowering& lowering, Span<const uint32> inputs,
                  PlumeTypeId outputType, Guid node, Name pin) noexcept;
    uint32 OpMatrix(const PlumeOpLowering& lowering, Span<const uint32> inputs,
                    PlumeTypeId outputType, Guid node, Name pin) noexcept;

    // Plume 코드 노드(PlumeScriptTranslatorCode.cpp — 6.12.9절 PU4d4 노드 틀·문장).
    bool LowerCustomCode(uint32 node) noexcept;
    // 핀을 이름으로 둔다(입력 핀 사본·출력 핀 0). 출력 핀 변수 자리는 outputs에, 맵 출력 핀
    // 값은 mapValue에 둔다. 식 꼴 검사(첫 입력이 맵 핀인지·출력 수)를 위해 firstInputIsMap·
    // outputCount를 센다. 할당 실패면 false.
    bool CodeBindPins(uint32 node, FrontCodeContext& context, Array<int32>& outputs,
                      uint32& mapValue, bool& firstInputIsMap, uint32& outputCount) noexcept;
    // 노드 출력 핀 값을 낸다(결함이 있으면 모두 오류 값).
    void CodeFinishOutputs(uint32 node, const FrontCodeContext& context, Span<const int32> outputs,
                           uint32 mapValue) noexcept;
    void CodeStatement(FrontCodeContext& context, uint32 statement) noexcept;
    void CodeBlock(FrontCodeContext& context, uint32 block) noexcept;
    void CodeDeclaration(FrontCodeContext& context, uint32 declaration) noexcept;
    void CodeAssign(FrontCodeContext& context, uint32 assign) noexcept;
    void CodeStep(FrontCodeContext& context, uint32 step) noexcept;
    // 분기·루프(PlumeScriptTranslatorCodeFlow.cpp — 6.12.9절 PU4d4d).
    void CodeIf(FrontCodeContext& context, uint32 statement) noexcept;
    void CodeFor(FrontCodeContext& context, uint32 statement) noexcept;
    // 한 쪽 몸을 새 블록 깊이에서 낮춘다(블록 아닌 한 문장의 선언도 그 안에서 끝난다).
    void CodeBranch(FrontCodeContext& context, uint32 statement) noexcept;
    // 지금 상태를 out에 담는다(할당 실패면 false).
    bool CodeSave(const FrontCodeContext& context, FrontCodeSnapshot& out) noexcept;
    // 담은 상태로 되돌린다(이름 수·값·맵 사슬·seed 번호). dropWrites면 코드 맵 쓰기 기록도
    // 되돌린다(버리는 몸).
    void CodeRestore(FrontCodeContext& context, const FrontCodeSnapshot& state,
                     bool dropWrites) noexcept;
    // 지금 상태(else 끝)와 whenTrue(then 끝)를 mask로 합친다(before는 if 앞).
    void CodeMergeBranches(FrontCodeContext& context, const PlumeCodeNode& at, PlumeIrValue mask,
                           const FrontCodeSnapshot& before,
                           const FrontCodeSnapshot& whenTrue) noexcept;
    // for 머리를 푼다(루프 변수 이름·시작·비교·상한·걸음). 꼴이 아니면 메시지를 남기고 false.
    bool CodeLoopHead(FrontCodeContext& context, uint32 statement, StringView& name, int32& start,
                      PlumeCodeOperator& compare, int32& bound, int32& step) noexcept;
    // seed 난수 호출 번호를 하나 늘리고 돌려준다(PUD60).
    FrontSeedCounter NextSeedCounter() noexcept;
    // seed 호출 번호의 IR 값이다(컴파일 때 수면 상수).
    PlumeIrValue SeedCounterValue(const FrontSeedCounter& counter) noexcept;
    // 대입 대상(Name·Member·Index 사슬)을 푼다. 실패면 메시지를 남기고 false. assigned는 단순
    // 대입(=)의 값이다(새 맵 이름의 타입 — 복합 대입·증감은 nullptr).
    bool CodeTarget(FrontCodeContext& context, uint32 target, const FrontCodeValue* assigned,
                    FrontCodeTarget& out) noexcept;
    // chain(바깥부터)의 앞 limit개 고리를 안쪽부터 성분 고르기(swizzle·index)로 out에 건다.
    bool CodeTargetSelect(FrontCodeContext& context, Span<const uint32> chain, usize limit,
                          FrontCodeTarget& out) noexcept;
    FrontCodeValue CodeTargetValue(const FrontCodeTarget& target) noexcept;
    void CodeWriteTarget(FrontCodeContext& context, const FrontCodeTarget& target,
                         const FrontCodeValue& value) noexcept;
    // 안쪽 범위부터 찾은 이름의 codeVariables_ 자리다(없으면 -1).
    int32 CodeFindVariable(StringView name) const noexcept;
    // 마디 자리에 메시지를 남긴다(subject — 마디 text, 없으면 연산자 글). 자리는 연산 기호
    // 자리(symbolLine·symbolColumn)가 있으면 그것, 없으면 마디 첫 낱말이다. Error면 failed다.
    void CodeReport(FrontCodeContext& context, PlumeCompileMessageCode code,
                    const PlumeCodeNode& at) noexcept;
    void CodeReportSubject(FrontCodeContext& context, PlumeCompileMessageCode code,
                           const PlumeCodeNode& at, StringView subject) noexcept;
    const PlumeCodeNode& CodeNode(const FrontCodeContext& context, uint32 node) const noexcept;
    // 식 전체(첫 낱말)를 가리키는 마디 사본이다(연산 기호 자리를 지운다 — 값 식 변환 결함).
    static PlumeCodeNode CodeStartOf(const PlumeCodeNode& node) noexcept;
    uint32 CodeChild(const FrontCodeContext& context, uint32 node, uint32 index) const noexcept;

    // Plume 코드 식(PlumeScriptTranslatorCodeExpr.cpp — 명시 stack 후위 순회).
    FrontCodeValue CodeEvaluate(FrontCodeContext& context, uint32 expression) noexcept;
    // 펼친 마디 하나의 값을 자식 값(children)으로 만든다.
    FrontCodeValue CodeCombine(FrontCodeContext& context, uint32 node,
                               Span<const FrontCodeValue> children) noexcept;
    FrontCodeValue CodeName(FrontCodeContext& context, const PlumeCodeNode& node) noexcept;
    // 맵 이름 읽기(PlumeScriptTranslatorCodeMap.cpp — 6.12.9절 PU4d4c1). index가 맵 경로(뿌리가
    // 지역·값 핀이 아닌 멤버 사슬, 맵 핀이 있는 노드)인가.
    bool CodeIsMapPath(const FrontCodeContext& context, uint32 index) const noexcept;
    // 맵 경로 값이다(가장 긴 알려진 앞부분 이름과 남은 마디의 차례 swizzle).
    FrontCodeValue CodeMapRead(FrontCodeContext& context, uint32 index) noexcept;
    // 경로 이름 text의 타입을 알면 읽어 out에 두고 true(읽기 결함은 오류 값), 모르면 false다.
    bool CodeMapReadPath(FrontCodeContext& context, const PlumeCodeNode& at, StringView text,
                         FrontCodeValue& out) noexcept;
    // 경로 이름 text를 풀어 out에 둔다(별칭·타입 근원). 결함이면 메시지를 남기고 false, 타입
    // 근원이 없으면 true이고 out.type이 무효다.
    bool CodeMapResolve(FrontCodeContext& context, const PlumeCodeNode& at, StringView text,
                        FrontCodeMapName& out) noexcept;
    // 모으기 번역에서 코드가 타입을 모른 이름을 남긴다.
    void CodeMapNoteUnknown(Name name) noexcept;
    // 푼 이름을 읽기 규칙으로 읽은 값이다(모은 표 기본값, 떨어진 값은 기록하지 않음 — PUD80).
    uint32 CodeMapReadValue(FrontCodeContext& context, const FrontCodeMapName& name) noexcept;
    uint32 CodeMapReadRule(FrontCodeContext& context, const FrontCodeMapName& name) noexcept;
    // 맵 이름 쓰기 대상이다(PlumeScriptTranslatorCodeMap.cpp — 6.12.9절 PU4d4c2). chain은 뿌리
    // root 위 고리(바깥부터)이고 안쪽 고리는 Member다.
    bool CodeMapTarget(FrontCodeContext& context, Span<const uint32> chain,
                       const PlumeCodeNode& root, const FrontCodeValue* assigned,
                       FrontCodeTarget& out) noexcept;
    // 맵 이름의 타입 근원(사슬 쓰기·수식·속성·모은 표·남김 mask·엔진 상수·매개변수 컬렉션 순)이다.
    // 모르면 무효 타입, 근원 값이 오류면 erroneous가 참이다.
    PlumeTypeId CodeMapKnownType(FrontCodeContext& context, Name name, StringView text,
                                 bool& isStatic, bool& erroneous) noexcept;
    // first부터 새로 남은 이 노드의 위치 없는 메시지에 at의 시작 자리를 붙인다(읽기 규칙 메시지).
    void CodeMapPlaceMessages(const FrontCodeContext& context, usize first, uint32 line,
                              uint32 column) noexcept;
    // 맵 이름을 모은 표에 더한다(같은 이름은 처음 것 — defaultBytes는 저장 기본값).
    bool NoteGathered(Name name, PlumePinTypeRef type, Span<const uint8> defaultBytes,
                      int32 staticFallback) noexcept;
    FrontCodeValue CodeSwizzle(FrontCodeContext& context, const PlumeCodeNode& at,
                               const FrontCodeValue& value) noexcept;
    // swizzle 글자를 성분 번호로 바꾼다(width 안). 결함이면 메시지를 남기고 0개다.
    uint32 CodeSwizzleIndices(FrontCodeContext& context, const PlumeCodeNode& at,
                              FrontCodeType type, uint8 (&out)[FrontCodeMaxComponents]) noexcept;
    FrontCodeValue CodeIndex(FrontCodeContext& context, const PlumeCodeNode& at,
                             const FrontCodeValue& value, const FrontCodeValue& index) noexcept;
    // index 값의 성분 번호들이다(벡터는 하나, 행렬은 행 넷). 결함이면 메시지를 남기고 0개다.
    uint32 CodeIndexIndices(FrontCodeContext& context, const PlumeCodeNode& at, FrontCodeType type,
                            const FrontCodeValue& index,
                            uint8 (&out)[FrontCodeMaxComponents]) noexcept;
    FrontCodeValue CodeConstruct(FrontCodeContext& context, const PlumeCodeNode& at,
                                 Span<const FrontCodeValue> arguments) noexcept;

    // Plume 코드 내장 함수(PlumeScriptTranslatorCodeCalls.cpp — 6.12.9절 내장 함수 표, PU4d4b1·
    // PU4d4b2).
    // 표에 없으면 CodeUnknownFunction, 인자가 맞지 않으면 CodeArgumentMismatch(오류 값)다.
    FrontCodeValue CodeCall(FrontCodeContext& context, const PlumeCodeNode& at,
                            Span<const FrontCodeValue> arguments) noexcept;
    // 인자들의 공통 모양이다(스칼라가 아닌 인자끼리 같아야 한다 — 아니면 오류 타입).
    static FrontCodeType CodeCallShape(Span<const FrontCodeValue> arguments) noexcept;
    // 코드 타입의 Plume 타입이다(float 스칼라·벡터, int·bool 스칼라, float4x4 — 없으면 무효).
    static PlumeTypeId CodePlumeTypeOf(FrontCodeType type) noexcept;
    FrontCodeValue CodeCallDot(FrontCodeFunction kind, Span<const FrontCodeValue> arguments,
                               FrontCodeType shape, PlumeIrType base) noexcept;
    FrontCodeValue CodeCallMul(FrontCodeContext& context, const PlumeCodeNode& at,
                               Span<const FrontCodeValue> arguments) noexcept;
    // 난수 rand·rand_float·rand_int(seed 없는 판은 성분마다, seed 판은 그래프 SeededRand
    // 낮추기 — 호출 번호 c가 는다)다.
    FrontCodeValue CodeCallRandom(FrontCodeContext& context, const PlumeCodeNode& at,
                                  FrontCodeFunction kind, StringView opName,
                                  Span<const FrontCodeValue> arguments,
                                  FrontCodeType shape) noexcept;
    // 시뮬레이션 단계 반복 정보 SimulationStage_Get*()다(which는 함수 표 op 칸 — 08.32.6절):
    // 엔진 상수 넷·Engine.ExecutionCount 읽기와 정규화(n ≥ 2면 i / (n − 1), 아니면 0 — PUD505).
    // 단계 스크립트 밖이면 UnsupportedFeature(subject 함수 이름)다.
    FrontCodeValue CodeCallSimStage(FrontCodeContext& context, const PlumeCodeNode& at,
                                    StringView which) noexcept;
    // 해시 hash·hash_float(인자 2–8개를 왼쪽부터 접는 그래프 Hash 낮추기)다.
    FrontCodeValue CodeCallHash(FrontCodeContext& context, const PlumeCodeNode& at,
                                FrontCodeFunction kind, StringView opName,
                                Span<const FrontCodeValue> arguments) noexcept;
    // 4×4 행렬의 전치다(성분 재배치 — 성분 형 그대로).
    FrontCodeValue CodeTranspose(const FrontCodeValue& matrix) noexcept;
    // 연산 표 줄 opName을 성분마다 스칼라 값(성분 형 base, 결과 result)으로 부른다.
    FrontCodeValue CodeCallEach(FrontCodeContext& context, const PlumeCodeNode& at,
                                StringView opName, Span<const FrontCodeValue> arguments,
                                FrontCodeType shape, PlumeIrType base, PlumeIrType result) noexcept;
    // 연산 표 줄 opName을 값 그대로(float 벡터·행렬) 부른다. 결과 타입은 result다.
    FrontCodeValue CodeCallWhole(FrontCodeContext& context, const PlumeCodeNode& at,
                                 StringView opName, Span<const FrontCodeValue> arguments,
                                 FrontCodeType result) noexcept;
    // 연산 표를 부르지 않는 성분 함수(step·smoothstep·asint·asfloat·isnan·isinf·isfinite)다.
    FrontCodeValue CodeCallComponents(FrontCodeContext& context, const PlumeCodeNode& at,
                                      FrontCodeFunction kind, Span<const FrontCodeValue> arguments,
                                      FrontCodeType shape) noexcept;
    PlumeIrValue CodeSmoothstep(PlumeIrValue lower, PlumeIrValue upper,
                                PlumeIrValue input) noexcept;
    // isnan·isinf·isfinite 한 성분이다(fasi 뒤 지수·가수 mask).
    PlumeIrValue CodeFloatClass(FrontCodeFunction kind, PlumeIrValue value) noexcept;

    // Plume 코드 타입·연산(PlumeScriptTranslatorCodeTypes.cpp — HLSL 규칙, PUD76).
    // 타입 낱말("float3"·"half"·"float4x4")의 타입이다(모르면 오류 타입).
    static FrontCodeType CodeTypeOfWord(StringView word) noexcept;
    // 핀 타입의 코드 타입이다(6.12.9절 핀 타입 대응, 없으면 오류 타입).
    static FrontCodeType CodeTypeOfPin(PlumeTypeId type) noexcept;
    FrontCodeValue CodeMake(FrontCodeType type, Span<const PlumeIrValue> components) noexcept;
    FrontCodeValue CodeConstantInt(int32 value) noexcept;
    FrontCodeValue CodeZero(FrontCodeType type) noexcept;
    PlumeIrValue CodeComponent(const FrontCodeValue& value, uint32 index) const noexcept;
    // 성분 형 변환(HLSL — bool로는 0이 아니면 참)이다.
    PlumeIrValue CodeConvertBase(PlumeIrValue value, PlumeIrType to) noexcept;
    // 값을 type으로 바꾼다. cast면 줄임에 Warning이 없다. 어긋나면 CodeTypeMismatch.
    FrontCodeValue CodeConvert(FrontCodeContext& context, const FrontCodeValue& value,
                               FrontCodeType type, const PlumeCodeNode& at, bool cast) noexcept;
    FrontCodeValue CodeUnary(FrontCodeContext& context, const PlumeCodeNode& at,
                             const FrontCodeValue& value) noexcept;
    FrontCodeValue CodeBinary(FrontCodeContext& context, const PlumeCodeNode& at,
                              PlumeCodeOperator operation, const FrontCodeValue& left,
                              const FrontCodeValue& right) noexcept;
    FrontCodeValue CodeConditional(FrontCodeContext& context, const PlumeCodeNode& at,
                                   const FrontCodeValue& condition, const FrontCodeValue& whenTrue,
                                   const FrontCodeValue& whenFalse) noexcept;
    // 두 모양을 맞춘 결과 모양이다(스칼라 퍼짐, 다른 길이 벡터는 짧은 쪽 + Warning). 행렬과
    // 벡터는 CodeTypeMismatch이고 오류 타입이다.
    FrontCodeType CodeShape(FrontCodeContext& context, const PlumeCodeNode& at, FrontCodeType left,
                            FrontCodeType right) noexcept;
    // 값을 모양 shape(성분 형은 base)으로 맞춘다(퍼짐·줄임 — 모양은 CodeShape가 정했다).
    FrontCodeValue CodeFit(const FrontCodeValue& value, FrontCodeType shape,
                           PlumeIrType base) noexcept;
    PlumeIrValue CodeOperate(PlumeCodeOperator operation, PlumeIrType base, PlumeIrValue left,
                             PlumeIrValue right) noexcept;

    const PlumeScriptCompileRequest& request_;
    Allocator& allocator_;
    bool collect_ = false;
    // 모은 표·모으기 번역에서 코드가 모른 맵 이름(PU4d4c1).
    FrontGatheredTable gathered_;
    Array<Name> codeUnknownNames_;
    // 생성 단계(입자·시스템·이미터 생성)다.
    bool spawn_ = false;
    // 시스템·이미터 단계(데이터셋 0이 인스턴스 데이터셋 — 06.12.11 PU4e1)다.
    bool instance_ = false;
    // 처리기 스크립트(ParticleEvent — 갱신을 바탕으로 한다, 08.21.3절)다.
    bool event_ = false;
    // 시뮬레이션 단계 스크립트(ParticleSimulationStage — 갱신을 바탕으로 하고 수식 열은 저장된 값
    // 그대로, 08.32.6절)다.
    bool stage_ = false;
    // 입자 속성을 읽고 쓰지 못하는 단계(DirectSet 원천 — PUD507)다.
    bool stageBlocksParticles_ = false;
    // 커밋이 남김 mask(DataInstance.Alive)를 쓴 값으로 정했다(단계 결과 정보 writesAlive).
    bool writesAlive_ = false;
    // 만난 모듈 이름(호출·Assignment 별칭 첫 마디 — 이미터 경계 가리기)이다.
    Array<Name> calledNames_;
    // 이 단계에서 낮춘 이미터 slot이다(DuplicateEmitterRef·EmitterRefMissing).
    Array<int32> loweredEmitters_;
    // EmitterRef 노드가 속성 오류를 냈다(EmitterRefMissing을 겹쳐 내지 않는다).
    bool emitterRefFailed_ = false;
    PlumeIrBuilder builder_;
    Array<PlumeCompileMessage> messages_;
    Array<PlumeCompiledUniform> uniforms_;
    // uniforms_와 같은 자리의 값 번호다.
    Array<uint32> uniformValues_;
    // link 자리 uniform(uniforms_ 번호)이다.
    Array<PlumeLinkSlotEntry> linkSlots_;
    Array<PlumeCompiledParameter> parameters_;
    // 데이터 포트 원소·외부 함수 선언 테이블과 상한을 알렸는가(9.8.3·9.8.6절).
    Array<PlumeCompiledPort> ports_;
    Array<PlumeCompiledExternal> externals_;
    bool portsTooLarge_ = false;
    bool externalsTooLarge_ = false;
    // parameters_와 같은 자리의 값 번호다.
    Array<uint32> parameterValues_;
    // 데이터셋 1에 늘린 float·int32 입력 수다(다음 매개변수 열의 시작).
    uint16 parameterFloats_ = 0;
    uint16 parameterInts_ = 0;
    // 데이터셋 1을 선언했는가다(첫 매개변수 때 한 번).
    bool parameterSetDeclared_ = false;
    Array<PlumeScriptAttribute> written_;
    Array<Name> read_;
    Array<PlumeMissingAttribute> missing_;
    // 핀 저장 값으로 만든 값의 byte다(FrontValue::stored — 6.12.13절 PU4f1b).
    Array<uint8> storedBytes_;
    // 지금 낮추는 맵 읽기 출력과 그 기본값 핀이다(LowerMapGet이 ReadParameter 동안 둔다 — 없으면
    // readDefaultNode_가 FrontNone, 6.12.13절 PU4f1b·06.12.20절 PUD116).
    uint32 readDefaultNode_ = FrontNone;
    Name readDefaultOutput_;
    Name readDefaultPin_;
    // 입자 생성 단계가 맵 사슬 쓰기로 커밋한 속성 이름이다(attributesChainWritten — PUD116 규칙 7).
    Array<Name> chainWritten_;
    // 커밋한 static 변수 쓰기다(StaticWritten).
    Array<PlumeStaticVariableWrite> staticWritten_;
    // 컴파일 태그(같은 이름·타입은 마지막 값 — PUD118)다.
    Array<PlumeCompileTag> compileTags_;
    Array<PlumeCompileTag> compileTagsEditorOnly_;
    Array<PlumeCompileTag> compileTagsErased_;
    Array<PlumeCompileTag> compileTagsEditorOnlyErased_;
    // 이벤트 쓰기·읽기(08.21.3절)다. eventWrites_는 eventsWritten_와 같은 차례이고 eventValues_가
    // payload 값 번호를 차례로 가진다. eventWriteNames_는 값 결함으로 남기지 않은 쓰기까지 본
    // 이름이다(DuplicateEventWrite를 값 결함과 따로 알린다). readEventNode_는 처음 본 ReadEvent
    // 노드(전역 번호 — 속성이 틀려도 둔다, 없으면 FrontNone)다.
    Array<PlumeCompiledScriptEvent> eventsWritten_;
    Array<Name> eventWriteNames_;
    Array<PlumeCompiledScriptEvent> eventsRead_;
    Array<FrontEventWrite> eventWrites_;
    Array<uint32> eventValues_;
    uint32 readEventNode_ = FrontNone;
    // 입자 생성 단계가 처음 닿은 속성 이름(처음 닿음이 쓰기·binding 안쪽 읽기·떨어진 값 기록이
    // 있는 읽기면 남기지 않는다)과 그중 첫 읽기가 UE 미룸 묶음인 것이다(PUD116 규칙 5 — 연결된
    // 기본값 핀, 그래프 모드 Binding·FailIfPreviouslyNotSet).
    Array<Name> spawnTouched_;
    Array<Name> spawnDeferred_;
    // 참이면 지금 읽기가 숨은 기본값 핀 읽기다: RecordImplicit이 남기는 기록이 숨은 기록이고
    // ReadWritten이 기록 마커를 내리지 않는다(FrontMapEntry::hidden — LowerMapGet이
    // DefaultPinHidden으로 둔다, 06.12.16 PU4f2c1).
    bool recordHidden_ = false;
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
    // Module.로 별칭된 이름들이다(이미터 경계 가리기 — UE VariablesWithOriginalAliasesIntact).
    Array<Name> moduleAliased_;
    // 기본값 그래프를 낮추는 자리들이다(위가 지금 자리 — Begin Defaults 값, 06.12.17 PU4f2d1a).
    Array<FrontDefaultSite> defaultSites_;
    // DefaultPinLinkIgnored를 낸 변수 이름이다(이름마다 한 번).
    Array<Name> ignoredDefaults_;
    Array<uint32> stack_;
    // Plume 코드 노드 낮추기 상태(노드마다 비운다 — 6.12.9절 PU4d4).
    Array<FrontCodeVariable> codeVariables_;
    // 노드 코드가 쓴 맵 이름 기록이다(쓴 차례 — if 합치기가 쓴다, PU4d4d).
    Array<FrontCodeMapName> codeMapWrites_;
    Array<FrontCodeWork> codeWork_;
    Array<FrontCodeValue> codeValues_;
    // 노드 낮추기 동안의 핀 이름 글(FrontCodeVariable::name이 빌린다 — 미리 크기를 잡아 옮기지
    // 않는다).
    String codePinNames_;
    uint32 pendingNode_ = FrontNone;
    // 메인 반복이 지금 낮추는 노드(전역 번호)다. 반복 밖이면 FrontNone이다(메시지 틀 찾기 —
    // 06.12.11 PU4e5).
    uint32 lowering_ = FrontNone;
    // 호출 입구가 피호출 틀 MapGet을 읽는 동안 메시지 틀이다(그 노드 id가 호출자 틀에도 있을 수
    // 있어 낮추는 노드 틀부터 찾으면 자리가 틀린다). 아니면 FrontNone이다.
    uint32 messageFrame_ = FrontNone;
    bool outOfMemory_ = false;
    // 인라인 노드 상태 상한을 넘었다(ScriptTooLarge는 한 번 — 6.12.7절).
    bool tooLarge_ = false;
    // seed 난수 호출 번호다(UE RandomCounterDeterministic — 번역마다 0부터, PUD60. 코드 if 뒤에는
    // 실행 값일 수 있다 — PU4d4d).
    FrontSeedCounter seedCounter_;
    // 바깥 for 반복 수의 곱이다(중첩 펼침 상한 — 노드 밖에서는 1, PU4d4d).
    uint32 codeLoopScale_ = 1;
    // if 합치기의 쓰지 않은 쪽 읽기 중이다(갱신 단계의 쓰지 않은 속성은 0 — PU4d4d).
    bool codeMergeRead_ = false;
    // 코드 노드 맵 읽기 중이다(떨어진 값을 기록하지 않는다 — UE 코드는 Context 값을 읽을 뿐 사슬
    // 기본값을 정하지 않는다, PUD80).
    bool codeRead_ = false;
    // 낮춘 Translator.CallID 읽기 수다(UE GetUniqueCallerID — 번역마다 0부터, PUD63).
    uint32 callIds_ = 0;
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
    Name particleIdName_;
    // 생성 단계 엔진 배정 값(SpawnIdentity — 없으면 FrontNone)이다.
    uint32 spawnUniqueId_ = FrontNone;
    uint32 spawnId_ = FrontNone;
    Name inputMapPin_;
    Name outputMapPin_;
    Name kindTypes_[PlumeNodeKindCount];
    // 맵 히스토리 표(모으기 번역이 걷고 마지막 번역이 받는다), 걷기가 방문한 노드(전역 노드 번호
    // 자리 — 0이 아니면 방문), 걷기가 노드에서 등록할 이름(06.12.17 PU4f2d1b)이다.
    FrontEntryTable history_;
    Array<uint8> walked_;
    Array<FrontWalkTouch> walkTouches_;
};

} // namespace rocks::plume_compiler_detail
