#pragma once

#include "MaterialGraphChoice.h"

#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <GraphView/GraphViewModelListener.h>

namespace rocks::material {

class MaterialNodeCatalog;

} // namespace rocks::material

namespace rocks::editor {

class GraphCanvas;
class GraphViewModel;

// 고른 품질·기능 등급·정적 스위치 값에서 결과에 쓰이지 않는 노드를 흐리게 한다
// (Docs/Design/MaterialEditor 14.3절 — UE Preview State). 그래프와 셰이더는 바꾸지 않는다. 고른
// 값은 저장하지 않는다.
//
// 사용 예(창 짓기):
//   if (auto started = state.Start(canvas, catalog); !started) { return started; }
//   state.SetQuality(material::MaterialQualityLevel::Low);
//   state.Update();   // 프레임마다
//   state.Stop();     // 모델을 놓기 전
//
// 수명: 캔버스를 약하게 잡고, Start부터 Stop까지 그 모델을 구독한다. catalog는 Stop까지 산다.
// 스레드: UI 스레드 전용이다.
class MaterialPreviewState final : public GraphViewModelListener {
public:
    explicit MaterialPreviewState(Allocator& allocator) noexcept;
    ~MaterialPreviewState() noexcept;

    MaterialPreviewState(const MaterialPreviewState&) = delete;
    MaterialPreviewState& operator=(const MaterialPreviewState&) = delete;

    // canvas의 지금 모델을 따른다. 오류: 모델 없음 NotReady, 이미 시작함 AlreadyExists, 구독 실패.
    Result<void> Start(const SharedPtr<GraphCanvas>& canvas,
                       const material::MaterialNodeCatalog& catalog) noexcept;
    // 구독을 끊고 흐린 노드를 모두 되돌린다(여러 번 불러도 된다).
    void Stop() noexcept;

    const MaterialGraphChoice& Choice() const noexcept {
        return choice_;
    }

    // None이면 모든 품질이다.
    void SetQuality(material::MaterialQualityLevel quality) noexcept;
    void SetTier(MaterialPreviewTier tier) noexcept;
    void SetHidesDisabled(bool isHiding) noexcept;

    // 고른 값이나 그래프가 바뀌었으면 다시 계산한다. 몸짓 중이면 끝난 뒤에 한다. 프레임마다 부른다.
    // 실패는 Warning이고 다음 변경에 다시 한다.
    void Update() noexcept;

    void OnModelChanged(const nodegraph::GraphChangeBatch& batch, bool own) noexcept override;
    void OnModelClosed() noexcept override;

private:
    void Choose(const MaterialGraphChoice& choice) noexcept;
    Result<void> Refresh(GraphCanvas& canvas) const noexcept;

    Allocator& allocator_;
    WeakPtr<GraphCanvas> canvas_;
    SharedPtr<GraphViewModel> model_;
    const material::MaterialNodeCatalog* catalog_ = nullptr;
    MaterialGraphChoice choice_;
    // 다음 Update가 다시 계산한다.
    bool isStale_ = false;
};

} // namespace rocks::editor
