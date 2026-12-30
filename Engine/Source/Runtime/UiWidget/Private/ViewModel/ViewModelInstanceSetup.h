#pragma once

#include "ViewModelViewData.h"
#include <Object/ConstructionContext.h>

namespace rocks::ui {

// 인스턴스 생성 트랜잭션 안에서 WidgetViewModels를 만든다(53.5.1절 3항 — 템플릿 확장이 부른다).
struct ViewModelInstanceSetup {
    // owner 아래 WidgetViewModels를 만들고 Compile 자료·노드 handle·빈 소스 칸을 넣는다. nodes는
    // 템플릿 트리 노드 handle(템플릿 노드 번호 순서)이다.
    static Result<ObjectHandle> Create(ConstructionContext& stage, ObjectHandle owner,
                                       const SharedPtr<const ViewModelViewData>& view,
                                       Span<const ObjectHandle> nodes) noexcept;
};

} // namespace rocks::ui
