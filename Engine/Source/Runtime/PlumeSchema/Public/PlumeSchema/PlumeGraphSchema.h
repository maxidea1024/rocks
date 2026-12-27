#pragma once

#include <Core/Memory/Allocator.h>
#include <NodeGraph/GraphSchema.h>
#include <PlumeSchema/PlumeConnectReason.h>
#include <PlumeSchema/PlumePinTypeRef.h>

// 스크립트 그래프 도메인 `Plume`의 schema다(Docs/Design/Plume/06-ScriptGraphAndCompile.ko.md
// 6.11절).
//
// - 핀 타입 표: PlumePinType 규칙(6.11.1절)의 PlumePinTypeCount 자리. PlumeSchemaCatalog가 등록 때
//   만든다.
// - 연결 판정(6.11.2절): UE 엄격 모드(PUD51) — 같은 노드·핀 종류 다름·연결 불가 핀(MapGet 기본값)
//   거부, 순환 거부, wildcard는 공통 규칙, 모르는 타입 거부, 매개변수 맵은 매개변수 맵끼리만, 대입
//   가능하면 연결(int↔float는 손실 경고), 대입 불가면 객체 입력·정적이 끼면 거부·아니면
//   Plume.AutoConvert를 끼운다. 입력 핀이 차 있으면 바꾸기(MakeReplacingInput)다.
// - 기본 노드(6.11.5절): 새 주 그래프에 Plume.Output 하나.
//
// PlumeSchemaCatalog가 만들고 등록한다(직접 만들지 않는다).
//
// 스레드: 판정은 여러 스레드에서 부를 수 있다(GraphSchema 계약). scratch는 thread-safe여야 한다.
// 수명: catalog·scratch는 schema보다 오래 산다.
namespace rocks {

class PlumeSchemaCatalog;

class ROCKS_PLUMESCHEMA_API PlumeGraphSchema final : public nodegraph::GraphSchema {
public:
    PlumeGraphSchema(const PlumeSchemaCatalog& catalog, Allocator& scratch) noexcept;

    Name Domain() const noexcept override;

    const nodegraph::PinTypeTable& PinTypes() const noexcept override;

    nodegraph::ConnectVerdict
    CanConnect(const nodegraph::GraphReadView& view,
               const nodegraph::ConnectQuery& query) const noexcept override;

    Result<void> CreateDefaultNodes(nodegraph::GraphRole role, uint32 domainRole, Guid graph,
                                    nodegraph::GraphIdSource& ids,
                                    nodegraph::GraphCommandList& out) const noexcept override;

    StringView ConnectReasonMessage(uint32 reasonCode) const noexcept override;

    // 저장 이름은 타입 등록표 이름이다(정적이면 앞에 "static "). 사용자 타입 번호는 등록 순서라
    // 저장하지 않는다(5.8.1절, NodeGraph 10장 경계 핀). 모르는 id는 빈 이름이다.
    Result<void> PinTypeStoredName(nodegraph::PinTypeId type, String& out) const noexcept override;

    // 저장 이름을 타입 등록표에서 찾는다. 등록되지 않았거나 정적이 될 수 없으면
    // UnresolvedPinType이다.
    nodegraph::PinTypeId FindPinTypeByStoredName(StringView name) const noexcept override;

    // 비활성 노드·지우고 다시 잇기의 통과 쌍이다(Docs/Design/Plume/06-ScriptGraphAndCompile.ko.md
    // 6.12.4절 순회).
    // - 매개변수 맵 입력과 출력을 하나씩 가진 종류(MapSet·MapFor·Assignment·OutputTag·ReadEvent·
    //   WriteEvent): Source → Dest.
    // - 모듈 Call: 첫 맵 입력 → 첫 맵 출력. EmitterRef: InputMap → OutputMap.
    // - 그 밖: NodeGraph 기본(재경유·Flow 한 쌍).
    // 오류: 핀 수집 실패.
    Result<bool> FindPassThroughPins(const nodegraph::GraphReadView& view,
                                     const nodegraph::Graph& graph,
                                     const nodegraph::GraphNode& node, Allocator& scratch,
                                     nodegraph::PassThroughPair& out) const noexcept override;

    // output(출력 핀 타입)을 input(입력 핀 타입)에 대입할 수 있는지다(UE
    // FNiagaraTypeDefinition::TypesAreAssignable 엄격 모드). 두 타입은 PlumeIsKnownPinType이어야
    // 한다.
    static bool Assignable(PlumePinTypeRef input, PlumePinTypeRef output) noexcept;

    // 연산 노드의 일반 수치 핀이 풀릴 수 있는 구체 타입인지다(UE IsValidNumericInput — 기반
    // 구조체가 수치 구조체: float·int·vec2–4·color·position·quat, enum은 int 기반이라 된다).
    // 정적 타입과 genericNumeric 자신은 아니다. 예: NumericInput({mode enum, false})는 참이다.
    static bool NumericInput(PlumePinTypeRef type) noexcept;

    // from → to 대입이 손실 변환인지다(UE IsLossyConversion — 정적 표지는 보지 않는다).
    static bool Lossy(PlumePinTypeRef from, PlumePinTypeRef to) noexcept;

private:
    const PlumeSchemaCatalog& catalog_;
    Allocator& scratch_;
};

} // namespace rocks
