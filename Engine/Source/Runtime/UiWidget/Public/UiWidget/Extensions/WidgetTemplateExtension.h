#pragma once

#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Object/ConstructionContext.h>
#include <UiWidget/ViewModel/ViewModelCreation.h>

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

    // 이 확장이 이름이 name인 ViewModel 정의를 가지면 그 생성 방식이다(53.7.3절 3항 — 목록 엔트리
    // ViewModel 검사). ViewModel 정의를 가진 확장만 재정의하고(이름은 ASCII 대소문자 구분),
    // 그 밖의 확장은 기본 구현 그대로 NotFound다. 쓰는 쪽은 보통
    // WidgetTemplate::FindViewModelCreation을 부른다.
    //
    // 사용 예(재정의):
    //   Result<ViewModelCreation> FindViewModelCreation(StringView name) const noexcept override;
    virtual Result<ViewModelCreation> FindViewModelCreation(StringView name) const noexcept;
};

} // namespace rocks::ui
