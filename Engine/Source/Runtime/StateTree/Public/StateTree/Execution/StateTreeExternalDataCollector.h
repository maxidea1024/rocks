#pragma once

#include <Core/Containers/Span.h>
#include <StateTree/Execution/StateTreeDataView.h>
#include <StateTree/StateTreeDataDesc.h>

namespace rocks {

class StateTreeExecutionContext;
class StateTreeTemplate;

// 외부 data 수집기다(UE FOnCollectStateTreeExternalData — Docs/Design/StateTree 6.5·6.6절). 실행
// 문맥이 Start·Stop·Tick 처음과 LinkedAsset 상태가 에셋을 부를 때, 문맥 하나에서 에셋마다 한 번
// 부른다(tree가 그 에셋이다). 컴포넌트가 subsystem·컴포넌트 등을 찾아
// view로 넘긴다.
//
// 사용 예:
//   class MyCollector final : public StateTreeExternalDataCollector {
//   public:
//       bool CollectExternalData(const StateTreeExecutionContext&, const StateTreeTemplate&,
//                                Span<const StateTreeDataDesc> descs,
//                                Span<StateTreeDataView> out) noexcept override {
//           for (usize i = 0; i < descs.Size(); ++i) {
//               if (descs[i].type == TypeIdOf<MySubsystem>()) {
//                   out[i] = StateTreeDataView::Object(subsystemType_, subsystem_);
//               }
//           }
//           return true;
//       }
//   };
class ROCKS_STATETREE_API StateTreeExternalDataCollector {
public:
    virtual ~StateTreeExternalDataCollector() noexcept = default;

    // descs 순서대로 out을 채운다(out 크기 = descs 크기, 처음은 모두 빈 view). 실패를 알리려면
    // 거짓이다 — 실행기는 따로 로그하지 않는다(UE: 오류 보고는 수집기 책임). 넘긴 view의 lease·
    // 값은 그 실행 문맥보다 오래 살아야 한다.
    virtual bool CollectExternalData(const StateTreeExecutionContext& context,
                                     const StateTreeTemplate& tree,
                                     Span<const StateTreeDataDesc> descs,
                                     Span<StateTreeDataView> out) noexcept = 0;
};

} // namespace rocks
