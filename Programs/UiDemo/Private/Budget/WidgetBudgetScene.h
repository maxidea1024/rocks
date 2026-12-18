#pragma once

#include "BudgetScene.h"

#include "../Gallery/GameUi/GalleryWidgetHost.h"

#include <Core/Memory/UniquePtr.h>

namespace rocks::ui::budget {

// 결과들 가운데 앞에서부터 처음 실패한 것의 오류다(모두 성공이면 None). 여러 Widget을 만든 뒤 한
// 번에 검사할 때 원인 코드를 잃지 않게 쓴다.
//   if (const ErrorCode error = FirstBudgetFailure(root, label); error != ErrorCode::None) { ... }
template <class... Results>
ErrorCode FirstBudgetFailure(const Results&... results) noexcept {
    ErrorCode error = ErrorCode::None;
    ((error == ErrorCode::None && !results ? (void)(error = results.Error()) : (void)0), ...);
    return error;
}

// Widget 판 예산 장면의 공통 바탕이다(Docs/Design/UiToolkit 51.10절 UG6c). 갤러리 Widget 호스트
// (형식 등록부·객체 등록부·글꼴 서비스)를 장면 allocator로 한 번 만들고, 예산 모델 형식을 함께
// 등록한다. 뿌리 Widget의 Element를 장면 내용으로 내주고, 경우가 바뀔 때와 장면이 부서질 때 그
// Widget의 ReleaseElements로 해체 통지를 맞춘다(뗀 Element를 해체 대기열에 남기지 않는다).
//
// 사용 예(파생 장면의 Build):
//   if (auto ready = PrepareHost(context); !ready) { return ...; }
//   auto grid = Host().Construct(GeneratedType<UniformGridPanelWidget>::Id(), "Grid");
//   ...
//   return TakeRoot(grid.Value());
//
// 수명: 파생 장면은 자기 소멸자에서 ReleaseRoot를 먼저 부른 뒤 자기 원본을 놓는다(호스트는 이
// 바탕이 마지막에 놓는다). 실행기의 세는 allocator가 장면보다 오래 산다.
class WidgetBudgetScene : public BudgetScene {
public:
    ~WidgetBudgetScene() noexcept override;

protected:
    // 호스트를 처음이면 만든다(context.allocator·font — 경우마다 같다). 오류: 할당·형식 등록·호스트
    // 초기화 실패.
    Result<void> PrepareHost(BudgetSceneContext& context) noexcept;
    gallery::GalleryWidgetHost& Host() noexcept;
    // widget의 Element를 장면 내용으로 쥐고 돌려준다(앞 뿌리는 ReleaseRoot로 먼저 놓는다).
    Result<SharedPtr<Element>> TakeRoot(ObjectHandle widget) noexcept;
    // 뿌리 Widget의 Element를 놓는다(없으면 아무것도 하지 않는다).
    void ReleaseRoot() noexcept;
    ObjectHandle RootWidget() const noexcept {
        return rootWidget_;
    }

private:
    UniquePtr<gallery::GalleryWidgetHost> host_;
    ObjectHandle rootWidget_{};
    SharedPtr<Element> root_;
};

} // namespace rocks::ui::budget
