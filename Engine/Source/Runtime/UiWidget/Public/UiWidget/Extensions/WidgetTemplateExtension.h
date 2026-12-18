#pragma once

#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Object/ConstructionContext.h>

namespace rocks::ui {

// 에셋 확장 자료(WidgetAssetExtension)를 Compile한 값이다(53.5.1절 1항). WidgetTemplate이 가지며
// 에셋 Registry를 참조하지 않는다 — 템플릿은 다른 Registry에도 인스턴스를 만든다. 바뀌지 않는
// 자료라 여러 인스턴스와 템플릿 사본이 함께 쓴다.
class ROCKS_UIWIDGET_API WidgetTemplateExtension {
public:
    virtual ~WidgetTemplateExtension() noexcept = default;

    // 인스턴스 생성 트랜잭션 안에서 인스턴스 확장 객체(UserWidgetExtension 파생)를 만든다. outer는
    // owner(새 UserWidget)이고 nodes는 템플릿 트리의 새 위젯 handle이다(Compile 때 받은 노드 번호
    // 순서). 만들 것이 없으면 빈 handle이다. 오류는 인스턴스 생성 실패다.
    virtual Result<ObjectHandle> CreateInstance(ConstructionContext& stage, ObjectHandle owner,
                                                Span<const ObjectHandle> nodes) const noexcept = 0;
};

} // namespace rocks::ui
