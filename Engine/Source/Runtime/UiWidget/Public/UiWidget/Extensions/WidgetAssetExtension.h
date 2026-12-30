#pragma once

#include <Core/Memory/SharedPtr.h>
#include <Meta/Annotations.h>
#include <Object/Object.h>
#include <UiWidget/Extensions/WidgetExtensionCompileContext.h>
#include <UiWidget/Extensions/WidgetTemplateExtension.h>

namespace rocks::ui {

// WidgetAsset의 확장 자료다(5.4절 확장 행, 53.5.1절 1항 — UE
// UWidgetBlueprintGeneratedClassExtension). WidgetAsset::CreateExtension이 에셋의 하위 객체로
// 만들고 에셋과 함께 저장된다. Compile은 같은 클래스의 확장 자료를 파생 사슬 위(부모)에서 아래
// 순서로 모아 그 첫 자료에 한 번 부른다 — 사슬의 정의를 한 템플릿 확장으로 합친다.
//
// 사용 예:
//   auto data = asset->CreateExtension<ViewModelAssetData>(objects);
ROCKS_CLASS()
class ROCKS_UIWIDGET_API WidgetAssetExtension : public Object {
    ROCKS_GENERATED_BODY()

public:
    explicit WidgetAssetExtension(Allocator& allocator) noexcept;

    // chain은 같은 클래스의 확장 자료 handle이다(부모 먼저, 이 객체가 첫 원소). 인스턴스 쪽이
    // 없으면 빈 포인터로 성공한다. 기본 구현은 빈 포인터다. 오류는 Compile 실패다(diagnostic을
    // 채운다).
    virtual Result<SharedPtr<const WidgetTemplateExtension>>
    Compile(const WidgetExtensionCompileContext& context,
            Span<const ObjectHandle> chain) const noexcept;
};

} // namespace rocks::ui
