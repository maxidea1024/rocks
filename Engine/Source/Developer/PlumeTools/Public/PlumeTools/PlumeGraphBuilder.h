#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Guid.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/StringView.h>
#include <Meta/GeneratedType.h>
#include <NodeGraph/GraphDocument.h>
#include <Object/AssetId.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectRegistry.h>
#include <ObjectSerialization/StructRecord.h>
#include <Plume/PlumeScriptRole.h>
#include <PlumeSchema/PlumeGraphPin.h>
#include <PlumeSchema/PlumeInputUsage.h>
#include <PlumeSchema/PlumeNodeKind.h>
#include <PlumeTools/PlumeGraphPinSpec.h>

namespace rocks {

class NamePool;

namespace nodegraph {
class NodeTypeRegistry;
}

// Plume 그래프 문서(시스템·이미터·스크립트 그래프)를 노드 단위로 조립한다(Docs/Design/Plume/
// 10-Renderers/10.20-Pu6eSandboxScene.ko.md 10.20.3절 PUD452). 편집기 없이 장면을 만드는 도구
// (Sandbox 쇼케이스)와 시험 틀(PlumeTestFixtures ScriptDoc)이 같은 구현을 쓴다. 문서는 주 그래프
// 하나이고, 노드 속성은 PlumeSchema 속성 Record로 저장한다. 연결 규칙은 검사하지 않는다 —
// 컴파일러가 그래프를 읽을 때 진단한다(잘못 이은 그래프도 시험이 만들 수 있어야 한다).
//
// 사용 예(입자 생성 단계에 모듈 하나):
//   nodegraph::GraphDocument document(allocator);
//   PlumeGraphBuilder graph(allocator, document, names, registry, access, 0x5053ull);
//   if (auto begun = graph.Begin(mainGraphId); !begun) { return begun; }
//   auto map = graph.Input("Map", "parameterMap", PlumeInputUsage::Parameter);
//   auto output = graph.Output(PlumeScriptRole::ParticleSpawn);
//   auto call = graph.CallModule("AddVelocity", addVelocity.id, addVelocity.versionId);
//   (void)graph.Connect(map.Value(), "Output", call.Value(), "Source");
//   (void)graph.Connect(call.Value(), "Dest", output.Value(), "Source");
//   (void)graph.Canonicalize();
//
// 오류: 이름 pool·배열 할당 실패 OutOfMemory, 속성 Record 저장 실패는 그 오류, 없는 노드 id
// NotFound, Begin 전 호출 InvalidArgument. 실패한 호출은 문서에 반쯤 만든 노드를 남기지
// 않는다(노드는 속성을 다 만든 뒤 더한다).
//
// 수명: document·names·registry는 이 객체보다 오래 산다. registry는 PlumeSchema 타입을 등록한 타입
// 표를 쓴다(속성 Record 저장). 스레드: registry 소유 스레드에서만 쓴다.
class ROCKS_PLUMETOOLS_API PlumeGraphBuilder final {
public:
    // nodeIdHigh는 새 노드 id의 위 64 bit다(아래는 1부터 차례 — 같은 문서를 두 조립이 채우면 서로
    // 달라야 한다).
    PlumeGraphBuilder(Allocator& allocator, nodegraph::GraphDocument& document, NamePool& names,
                      ObjectRegistry& registry, const ObjectAccessContext& access,
                      uint64 nodeIdHigh) noexcept;

    PlumeGraphBuilder(const PlumeGraphBuilder&) = delete;
    PlumeGraphBuilder& operator=(const PlumeGraphBuilder&) = delete;

    // 빈 문서에 Plume 도메인과 주 그래프(mainGraph)를 둔다. 문서에 그래프가 이미 있으면
    // InvalidArgument다.
    Result<void> Begin(Guid mainGraph) noexcept;

    // 주 그래프다(Begin 뒤 — 전이면 platform::Fatal, 계약 위반).
    nodegraph::Graph& Main() noexcept;

    // 노드 하나를 더한다: kind의 종류 이름("Plume.<이름>"), 속성 Record byte. 새 노드 id다.
    Result<Guid> Add(PlumeNodeKind kind, Span<const uint8> properties) noexcept;

    // 속성 struct 값을 Record로 저장해 노드를 더한다(S는 PlumeSchema 노드 속성 struct).
    template <class S>
    Result<Guid> AddRecord(PlumeNodeKind kind, const S& properties) noexcept {
        auto saved = SaveRecord(GeneratedType<S>::Id(), &properties);
        if (!saved) {
            return Result<Guid>::Failure(saved.Error());
        }

        return Add(kind, saved.Value().View());
    }

    // reroute 노드다(종류는 registry의 reroute 종류).
    Result<Guid> AddReroute(const nodegraph::NodeTypeRegistry& types) noexcept;

    // 단계 출력 노드다(role, 처리기 단계면 stageId).
    Result<Guid> Output(PlumeScriptRole role, Guid stageId = Guid()) noexcept;

    // 입력 노드다(맵 입력이면 name "Map", type "parameterMap", usage Parameter). defaultValue는
    // 값 기본 byte다(비면 없음).
    Result<Guid> Input(StringView name, StringView type, PlumeInputUsage usage,
                       bool isStatic = false, Span<const uint8> defaultValue = {}) noexcept;

    // 맵 읽기(출력 핀 outputs)·쓰기(입력 핀 inputs) 노드다. 둘 다 Source 맵 입력이 있고 쓰기는
    // Dest 맵 출력이 있다(PlumeSchema 규칙).
    Result<Guid> MapGet(Span<const PlumeGraphPinSpec> outputs) noexcept;
    Result<Guid> MapSet(Span<const PlumeGraphPinSpec> inputs) noexcept;

    // 이벤트 쓰기·읽기 노드다(kind WriteEvent·ReadEvent, payload 핀 variables).
    Result<Guid> Event(PlumeNodeKind kind, StringView eventType,
                       Span<const PlumeGraphPinSpec> variables) noexcept;

    // 연산 노드다(op 이름 — PlumeOpTable).
    Result<Guid> Op(StringView name) noexcept;
    // 핀 타입을 정한 연산 노드다(PlumeOpNodeProperties pinTypes — 편집기에서 숫자 핀의 타입을 고른
    // 것과 같다, UE UNiagaraNodeOp의 핀 타입 변경). 잇지 않는 GenericNumeric 입력은 컴파일러가
    // 타입을 정하지 못해 UnresolvedNumeric이므로, 값만 두는 숫자 입력은 여기서 타입을 준다.
    // 타입을 정한 핀은 연산 표의 기본값 문자열을 쓰지 않고 그 타입의 0이다(Plume 6.12.5절) —
    // 값이 따로 필요하면 SetFloats 등으로 둔다.
    // 예: Op("Numeric::Rand Float", {{"Max", "float"}}) 뒤 SetFloats(id, "Max", {1.0f}) — 결과
    // float. 오류: Op(name)과 같다(핀 이름·타입 검사는 컴파일러가 한다 — InvalidNodeProperties).
    Result<Guid> Op(StringView name, Span<const PlumeGraphPinSpec> pinTypes) noexcept;

    // 피호출 그래프 callee에서 모듈 호출 노드의 입력 핀을 만든다(편집기 호출 노드 규칙 — UE
    // NiagaraNodeFunctionCall이 노출 입력마다 핀을 만듦): callee 주 그래프의 Input 노드 가운데
    // usage Parameter·노출(exposed)이고 맵이 아니며 아는 이름(엔진 상수·흔한 입자 속성 — 컴파일러가
    // 호출 핀을 보지 않는 이름)이 아닌 것마다 같은 이름·타입·static 핀 하나(이름이 겹치면 처음 것).
    // 값 입력(모듈 맵 읽기)은 핀이 아니다 — 사슬 쓰기 `<호출 이름>.<입력>`으로 덮는다. static 핀의
    // 저장 값은 두지 않는다(피호출 static 기본값 — 바꾸려면 SetInts). callee의 Name은 이 조립의
    // 이름 pool 것이어야 한다(같은 Registry로 읽은 패키지). 핀을 out 끝에 더한다.
    //
    // 오류: callee에 주 그래프가 없거나 Input 속성 Record를 읽지 못하면 CorruptData, 할당 실패.
    Result<void> AppendModuleInputPins(const nodegraph::GraphDocument& callee,
                                       Array<PlumeGraphPin>& out) noexcept;

    // 모듈 호출 노드다: Source, callee의 노출 입력 핀(AppendModuleInputPins), Dest. 이름 name은
    // 맵 별칭이다(`<name>.<입력>` 덮기).
    Result<Guid> CallModuleFor(StringView name, AssetId script, Guid version,
                               const nodegraph::GraphDocument& callee) noexcept;

    // 시스템 그래프의 이미터 참조 노드다(emitterId의 role 단계 — 핀 InputMap·OutputMap).
    Result<Guid> EmitterRef(Guid emitterId, PlumeScriptRole role) noexcept;

    // 스크립트 호출 노드다: 이름 name, 대상 script·version, 입력 핀 inputs·출력 핀 outputs 그대로
    // (함수 호출 — 인터페이스 핀을 부르는 쪽이 고른다).
    Result<Guid> Call(StringView name, AssetId script, Guid version,
                      Span<const PlumeGraphPinSpec> inputs,
                      Span<const PlumeGraphPinSpec> outputs) noexcept;

    // 모듈 호출 노드다: 이름 name(맵 별칭 `<name>.` — 모듈 입력 덮기 이름의 앞), 대상
    // script·version, Source 맵 입력 다음 inputs(static 핀, 피호출의 포트 Input 핀 — 빠지면
    // 컴파일이 CallInterfaceMismatch), Dest 맵 출력.
    Result<Guid> CallModule(StringView name, AssetId script, Guid version,
                            Span<const PlumeGraphPinSpec> inputs = {}) noexcept;

    // from 노드의 fromPin 출력을 to 노드의 toPin 입력에 잇는다.
    Result<void> Connect(Guid from, StringView fromPin, Guid to, StringView toPin) noexcept;

    // node의 입력 핀 pin에 저장 값을 둔다(PlumePinValue Record — 값 byte는 매개변수 저장소 형식:
    // float·int32 성분을 차례로).
    Result<void> SetValue(Guid node, StringView pin, Span<const uint8> bytes) noexcept;
    Result<void> SetFloats(Guid node, StringView pin, Span<const float> values) noexcept;
    Result<void> SetInts(Guid node, StringView pin, Span<const int32> values) noexcept;

    // 입력 핀 값 자리에 Record가 아닌 byte를 그대로 둔다(읽기 실패를 시험하는 그래프).
    Result<void> SetRawValue(Guid node, StringView pin, Span<const uint8> bytes) noexcept;

    // 노드를 끈다(enableState Disabled).
    Result<void> Disable(Guid node) noexcept;

    // 문서를 정규 순서로 둔다(저장·컴파일 요청 전 — nodegraph CanonicalizeGraphDocument).
    Result<void> Canonicalize() noexcept;

    // 주 그래프의 노드다(없으면 nullptr).
    nodegraph::GraphNode* Find(Guid id) noexcept;

    // 이름을 pool에 넣는다.
    Result<Name> Intern(StringView text) noexcept;

    // 핀 서술을 Plume 핀으로 바꿔 out 끝에 더한다.
    Result<void> AppendPins(Array<PlumeGraphPin>& out, Span<const PlumeGraphPinSpec> pins) noexcept;

    nodegraph::GraphDocument& Document() noexcept {
        return document_;
    }

    Allocator& GetAllocator() noexcept {
        return allocator_;
    }

private:
    Result<Array<uint8>> SaveRecord(TypeId type, const void* value) noexcept;
    Result<Guid> AddNode(Name type, uint32 schemaVersion, Span<const uint8> properties) noexcept;

    Allocator& allocator_;
    nodegraph::GraphDocument& document_;
    NamePool& names_;
    ObjectRegistry& registry_;
    ObjectAccessContext access_;
    uint64 nodeIdHigh_;
    uint64 nextId_ = 0;
};

} // namespace rocks
