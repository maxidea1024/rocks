#pragma once

#include <Core/Containers/Array.h>
#include <UiWidget/Extensions/WidgetAssetExtension.h>
#include <UiWidget/ViewModel/ViewModelBinding.h>
#include <UiWidget/ViewModel/ViewModelDefinition.h>

namespace rocks::ui {

// WidgetAsset의 ViewModel 정의와 결합이다(Docs/Design/UiToolkit/53-Ut6Completion/
// 53.05-Uh1Design.ko.md 53.5.1절 2항 — UE UMVVMViewClass·UMVVMWidgetBlueprintExtension_View).
// WidgetAsset::CreateExtension<ViewModelAssetData>로 만든다. Compile은 파생 사슬의 자료를 부모 먼저
// 합치고 정의 id·이름, 결합 id가 사슬 안에서 유일한지 본다. 인스턴스마다 WidgetViewModels 확장을
// 만든다.
//
// 사용 예:
//   auto data = asset->CreateExtension<ViewModelAssetData>(objects);
//   (void)data.Value()->AddDefinition(health);
//   (void)data.Value()->AddBinding({.id = barBinding, .source = health.id,
//                                   .sourceField = ratioField, .widget = barId,
//                                   .targetField = valueField});
ROCKS_CLASS()
class ROCKS_UIWIDGET_API ViewModelAssetData final : public WidgetAssetExtension {
    ROCKS_GENERATED_BODY()

public:
    explicit ViewModelAssetData(Allocator& allocator) noexcept;

    // 정의를 더한다(사본). 오류: 빈 id·빈 이름 InvalidArgument, 이 자료 안에서 같은 id·이름
    // AlreadyExists, 할당 실패 OutOfMemory. 사슬 전체의 충돌·형식 검사는 Compile이 한다.
    Result<void> AddDefinition(const ViewModelDefinition& definition) noexcept;
    // 결합을 더한다. 오류: 빈 id InvalidArgument, 이 자료 안에서 같은 id AlreadyExists.
    Result<void> AddBinding(const ViewModelBinding& binding) noexcept;
    Span<const ViewModelDefinition> Definitions() const noexcept;
    Span<const ViewModelBinding> Bindings() const noexcept;

    Result<SharedPtr<const WidgetTemplateExtension>>
    Compile(const WidgetExtensionCompileContext& context,
            Span<const ObjectHandle> chain) const noexcept override;

private:
    ROCKS_PROPERTY(ReadOnly, Name = "definitions") Array<ViewModelDefinition> definitions_;
    ROCKS_PROPERTY(ReadOnly, Name = "bindings") Array<ViewModelBinding> bindings_;
};

} // namespace rocks::ui
