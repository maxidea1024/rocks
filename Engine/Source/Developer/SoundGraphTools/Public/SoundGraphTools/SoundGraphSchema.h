#pragma once

#include <Core/Memory/Allocator.h>
#include <NodeGraph/GraphSchema.h>

// SoundGraph 문서 도메인 `Sound`의 schema다(Docs/Design/AudioSystem 3.57.17절).
//
// - 핀 타입 표: 색인 = SoundPinType 값(13개).
// - 연결 판정: 같은 타입은 공통 규칙(입력 하나 — 있으면 바꿈), Float·Int·Bool·Time 사이는 변환
//   노드(`Sound.Convert.<From>To<To>`)를 넣어 잇고(MakeWithConversion), wildcard(Reroute)는 공통
//   규칙, 그 밖은 거부(사유 TypeMismatch)다. 순환을 만들면 거부한다(사유 Cycle).
// - 기본 노드: 새 주 그래프에 `Sound.OnPlay`·`Sound.Output.Mono`(UE 새 MetaSound Source).
//
// SoundGraphCatalog가 만들고 등록한다(직접 만들지 않는다).
//
// 스레드: 판정은 여러 스레드에서 부를 수 있다(GraphSchema 계약). scratch는 thread-safe여야 한다.
// 수명: catalog·scratch는 schema보다 오래 산다.
namespace rocks::soundgraph {

class SoundGraphCatalog;

class ROCKS_SOUNDGRAPHTOOLS_API SoundGraphSchema final : public nodegraph::GraphSchema {
public:
    SoundGraphSchema(const SoundGraphCatalog& catalog, Allocator& scratch) noexcept;

    Name Domain() const noexcept override;
    const nodegraph::PinTypeTable& PinTypes() const noexcept override;
    nodegraph::ConnectVerdict
    CanConnect(const nodegraph::GraphReadView& view,
               const nodegraph::ConnectQuery& query) const noexcept override;
    Result<void> CreateDefaultNodes(nodegraph::GraphRole role, Guid graph,
                                    nodegraph::GraphIdSource& ids,
                                    nodegraph::GraphCommandList& out) const noexcept override;

private:
    const SoundGraphCatalog& catalog_;
    Allocator& scratch_;
};

} // namespace rocks::soundgraph
