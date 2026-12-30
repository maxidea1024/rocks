#pragma once

#include <Object/AssetId.h>
#include <Object/ClassRef.h>
#include <UiWidget/Core/UserWidget.h>
#include <UiWidget/Animation/WidgetAnimationEventBinding.h>
#include <UiWidget/Binding/WidgetEventBinding.h>
#include <UiWidget/Extensions/WidgetTemplateExtension.h>
#include <UiWidget/Text/RichTextStyleSheetData.h>

namespace rocks::ui {

class WidgetEventCatalog;

// 컴파일된 위젯 트리와 바인딩을 이용해 독립적인 화면 인스턴스를 생성한다.
class ROCKS_UIWIDGET_API WidgetTemplate {
public:
    explicit WidgetTemplate(Allocator& allocator) noexcept;

    // 에셋 저장소와 다른 게임 저장소에도 생성할 수 있다. 객체 그래프·결합·확장 객체를 한 번에
    // 공개한다. ViewModel 소스는 인스턴스를 만든 뒤 UserWidget::SetViewModel로 준다(53.5.1절 3항 —
    // 결합은 Construct 때 실행한다). 목록 노드의 엔트리 에셋(entryWidgetAsset)은
    // WidgetTemplateLibrary가 풀어 실은 template을 목록 Widget에 준다(53.7.3절 2항). 풀리지 않은
    // 엔트리 에셋이 있으면(라이브러리를 거치지 않은 Compile) NotReady와 Error 로그다. 서식 텍스트의
    // 스타일 시트 에셋(styleSheet)도 같은 규칙이다(53.9.2절 3항).
    Result<RootRef<UserWidget>>
    Instantiate(ObjectRegistry& objects, ObjectHandle outer = {}, StringView name = {},
                const WidgetEventCatalog* events = nullptr) const noexcept;

    // 라이브러리가 아직 풀지 않은 에셋(목록 엔트리·스타일 시트)이 있는지다.
    bool HasUnresolvedAssets() const noexcept;

    // Compile에 준 사건 카탈로그다(없으면 nullptr). 목록 행처럼 template을 대신 생성하는 쪽은
    // 이 값을 Instantiate에 넘긴다. 예: entry->Instantiate(objects, owner, name,
    // entry->CompiledEventCatalog()). 수명: 카탈로그는 이 template보다 오래 살아야 한다.
    const WidgetEventCatalog* CompiledEventCatalog() const noexcept;

    // 이름이 name인 ViewModel 정의의 생성 방식이다(53.7.3절 3항 — 목록 엔트리 ViewModel 검사).
    // 정의가 없으면 NotFound다.
    //
    // 사용 예:
    //   auto creation = entry->FindViewModelCreation("Item");
    //   bool manual = creation && creation.Value() == ViewModelCreation::Manual;
    Result<ViewModelCreation> FindViewModelCreation(StringView name) const noexcept;

    // 이름이 name인 ViewModel 정의의 클래스다(53.7.4절 6항 d). 정의가 없으면 NotFound다.
    //
    // 사용 예:
    //   auto type = entry->FindViewModelType("Item");
    Result<TypeId> FindViewModelType(StringView name) const noexcept;

    // template 노드 번호 node인 목록의 items 결합 원소 클래스와 기반 사슬이다(53.7.4절 6항 d —
    // 원소 클래스가 처음). 빈 Span은 원소가 Object라는 뜻이다. items 결합이 없으면 NotFound다.
    // 수명: Span은 이 template이 사는 동안 유효하다.
    //
    // 사용 예:
    //   auto chain = screen->FindListItemTypes(listNode);
    //   bool typed = chain && !chain.Value().IsEmpty();
    Result<Span<const TypeId>> FindListItemTypes(usize node) const noexcept;

private:
    friend class WidgetAsset;
    friend class WidgetTemplateLibrary;
    friend class WidgetTemplateLoad;
    struct Binding {
        TypeId declaringType;
        Guid field;
        usize nodeIndex;
        bool animation;
    };

    // 목록 노드의 엔트리 에셋이다(53.7.3절 2항 — resolved는 WidgetTemplateLibrary가 채운다).
    struct EntryAsset {
        explicit EntryAsset(Allocator& allocator) noexcept : viewModel(allocator) {
        }

        usize nodeIndex = 0;
        AssetId asset{};
        // 목록 노드 stable ID다(진단 대상 칸).
        Guid widget{};
        // 목록의 엔트리 ViewModel 이름이다(53.7.3절 4항 — 비면 쓰지 않는다).
        String viewModel;
        SharedPtr<const WidgetTemplate> resolved;
    };

    // 서식 텍스트 노드의 스타일 시트 에셋이다(53.9.2절 3항 — resolved는 WidgetTemplateLibrary가
    // 채운다).
    struct StyleSheetAsset {
        usize nodeIndex = 0;
        AssetId asset{};
        // 서식 텍스트 노드 stable ID다(진단 대상 칸).
        Guid widget{};
        SharedPtr<const RichTextStyleSheetData> resolved;
    };

    struct EventConnection {
        Array<WidgetEventBinding> bindings;
        TypeId senderType;
        usize nodeIndex;
    };

    ClassRef<UserWidget> controller_;
    Array<Array<uint8>> animations_;
    Array<uint8> graph_;
    Array<Binding> bindings_;
    Array<EventConnection> events_;
    // 인스턴스 Commit 뒤 UserWidget 사건 결합으로 등록할 애니메이션 사건 결합이다(53.6.3절 3항).
    Array<WidgetAnimationEventBinding> animationEvents_;
    // 에셋 확장 자료를 Compile한 값이다(53.5.1절 1항 — 인스턴스마다 확장 객체를 만든다).
    Array<SharedPtr<const WidgetTemplateExtension>> extensions_;
    Array<EntryAsset> entryAssets_;
    Array<StyleSheetAsset> styleSheets_;
    // Compile 때 쓴 사건 카탈로그다(소유하지 않음).
    const WidgetEventCatalog* eventCatalog_ = nullptr;
};

} // namespace rocks::ui
