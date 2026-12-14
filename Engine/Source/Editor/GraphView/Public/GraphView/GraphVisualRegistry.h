#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <GraphView/GraphDomainVisuals.h>
#include <NodeGraph/GraphDocument.h>

namespace rocks::editor {

// 도메인별 그래프 색 표다(Docs/Design/NodeGraph 11.4절 NG5b·GD-V16 — UE FGraphPanelPinFactory·
// 연결선 정책의 색 부분). 도메인 편집기가 핀 타입 색·노드 제목색·연결선 색 방식을 등록하고 그래프
// 화면(GraphCanvas::SetVisuals)이 조회한다. 조회 순서는 노드 종류 → 도메인 기본 → 공통 기본(UE
// 값 — GraphDomainVisuals.h 상수)이다. 소유 스레드 전용이다.
//
// 사용 예:
//   GraphVisualRegistry visuals(allocator);
//   (void)visuals.RegisterDomain(materialVisuals);
//   (void)visuals.SetNodeTitleColor(materialDomain, multiplyType, {0.2f, 0.6f, 0.2f, 1});
//   canvas->SetVisuals(sharedVisuals);
class ROCKS_GRAPHVIEW_API GraphVisualRegistry {
public:
    explicit GraphVisualRegistry(Allocator& allocator) noexcept;

    GraphVisualRegistry(const GraphVisualRegistry&) = delete;
    GraphVisualRegistry& operator=(const GraphVisualRegistry&) = delete;

    // 도메인 색 표를 복사해 등록한다. 오류: 빈 domain·범위 밖 섞기 비율 InvalidArgument, 같은
    // domain AlreadyExists, 할당 실패 OutOfMemory(표는 그대로).
    Result<void> RegisterDomain(const GraphDomainVisuals& visuals) noexcept;

    // 노드 종류별 제목색이다(다시 주면 바꾼다). 오류: 도메인 미등록 NotFound, 빈 type
    // InvalidArgument, 할당 실패.
    Result<void> SetNodeTitleColor(Name domain, Name type, LinearColor color) noexcept;

    // 핀 색이다: 흐름은 흐름 색, UnresolvedPinType은 wildcard 색, 표 안의 타입은 그 색, 그 밖은
    // 기본색(도메인 미등록이면 공통 기본).
    LinearColor PinColor(Name domain, nodegraph::PinKind kind,
                         nodegraph::PinTypeId type) const noexcept;
    // 도메인 기본 핀 색이다(자리 노드 핀 — 타입을 모른다).
    LinearColor DefaultPinColor(Name domain) const noexcept;
    // 노드 제목색이다(종류 → 도메인 기본 → 공통 기본).
    LinearColor NodeTitleColor(Name domain, Name type) const noexcept;
    // 출력 핀(kind·type)에서 나가는 연결선 색이다(도메인 연결선 색 방식).
    LinearColor WireColor(Name domain, nodegraph::PinKind kind,
                          nodegraph::PinTypeId type) const noexcept;
    // hover 약화 섞기 비율이다.
    float HoverDeemphasisDarkFraction(Name domain) const noexcept;

    usize DomainCount() const noexcept {
        return domains_.Size();
    }

private:
    struct DomainEntry {
        explicit DomainEntry(Allocator& allocator) noexcept
            : pinColors(allocator), titleColors(allocator) {
        }

        GraphDomainVisuals visuals;
        Array<LinearColor> pinColors;
        HashMap<Name, LinearColor> titleColors;
    };

    const DomainEntry* Find(Name domain) const noexcept;

    Allocator& allocator_;
    Array<DomainEntry> domains_;
};

} // namespace rocks::editor
