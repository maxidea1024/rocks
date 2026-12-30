#pragma once

#include <Core/Containers/Span.h>
#include <WorldIntegration/Components/InstanceIndexUpdate.h>

namespace rocks {

class InstancedStaticMeshComponent;

// 인스턴스 번호 알림을 받는 쪽이다(UE OnInstanceIndexUpdated 구독 — Docs/Design/EngineRuntime
// 43.5절). InstancedStaticMeshComponent::AddInstanceIndexListener로 붙인다. 구독자는 컴포넌트보다
// 오래 살거나 먼저 해지해야 한다(컴포넌트는 포인터만 쥔다).
//
// 규칙: 콜백 안에서 컴포넌트를 읽으면 그 변경 단계까지 적용한 상태다. 같은 컴포넌트의 인스턴스를
// 바꾸면 Fatal이다. 해지(자기 포함)는 된다 — 해지한 구독자는 같은 통지의 남은 차례에서도 불리지
// 않는다.
//
// 사용 예:
//   class BodyTable final : public InstanceIndexListener {
//   public:
//       void OnInstanceIndicesUpdated(const InstancedStaticMeshComponent&,
//                                     Span<const InstanceIndexUpdate> updates) noexcept override {
//           for (const InstanceIndexUpdate& update : updates) { /* 번호대로 옮긴다 */ }
//       }
//   };
class InstanceIndexListener {
public:
    virtual ~InstanceIndexListener() noexcept = default;

    // 한 변경 단계의 항목들이다(순서대로 적용하면 된다).
    virtual void OnInstanceIndicesUpdated(const InstancedStaticMeshComponent& component,
                                          Span<const InstanceIndexUpdate> updates) noexcept = 0;
};

} // namespace rocks
