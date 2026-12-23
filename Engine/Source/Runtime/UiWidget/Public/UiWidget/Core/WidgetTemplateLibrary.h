#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Memory/SharedPtr.h>
#include <Object/AssetId.h>
#include <UiWidget/Core/WidgetCompileDiagnostic.h>
#include <UiWidget/Core/WidgetTemplate.h>

namespace rocks::ui {

class WidgetAssetSource;
class WidgetEventCatalog;

// 위젯 에셋 ID → Compile한 template 캐시다(Docs/Design/UiToolkit/53-Ut6Completion/
// 53.07-Uh3Design.ko.md 53.7.3절 2항). 목록 노드의 엔트리 에셋(ListViewWidget::entryWidgetAsset)을
// 풀어 template에 싣는다. 서식 텍스트의 스타일 시트(RichTextBlockWidget::styleSheet)도 여기서
// 읽고, 여러 화면이 같은 시트 자료를 나눠 쓴다(53.9.2절 3항). 엔트리 에셋이나 시트가 있는 화면은
// 이 라이브러리로 만든다(WidgetAsset::Compile만 하면 Instantiate가 NotReady다). 기다릴 수 없는
// 자리(프레임 안)에서는 WidgetTemplateLoad로 준비한다 — 같은 캐시에 남는다(53.9.8절).
//
// 소스로 에셋을 열어 Compile하고, 소스 콜백이 끝난 뒤(다른 에셋의 With 안에서 다시 로드하지 않는다)
// 엔트리 에셋마다 자기를 다시 불러 푼다. 만든 template은 캐시에 남고 같은 ID는 같은 포인터를
// 준다. lease를 쥐지 않는다(template이 객체 그래프 byte를 복사해 쥔다). 게임 스레드 전용이다(소스의
// 스레드 규칙을 따른다).
//
// 수명: source·allocator·events는 라이브러리보다 오래 살아야 한다. 나눠 준 template은 라이브러리가
// 사라져도 산다(SharedPtr).
//
// 사용 예:
//   AssetManagerWidgetAssetSource source(manager);
//   WidgetTemplateLibrary library(source, allocator, &events);
//   WidgetCompileDiagnostic why(allocator);
//   auto made = library.FindOrCompile(inventoryScreen, &why);
//   if (!made) { Log::Error(..., WidgetCompileDiagnosticName(why.code)); }
//   auto screen = made.Value()->Instantiate(objects, {}, "Inventory", &events);
class ROCKS_UIWIDGET_API WidgetTemplateLibrary {
public:
    WidgetTemplateLibrary(WidgetAssetSource& source, Allocator& allocator,
                          const WidgetEventCatalog* events = nullptr) noexcept;

    WidgetTemplateLibrary(const WidgetTemplateLibrary&) = delete;
    WidgetTemplateLibrary& operator=(const WidgetTemplateLibrary&) = delete;

    // asset의 template이다(캐시에 있으면 그것, 없으면 열어 Compile하고 엔트리를 푼다).
    // diagnostic이 있으면 실패 때 원인을 쓴다(성공이면 그대로 둔다). 화면 에셋을 열지 못한 것처럼
    // 코드가 없는 실패는 None을 쓴다. 엔트리 에셋 실패는 그 목록
    // 노드의 RUI1020 ListEntryInvalid다 — 없는 에셋 NotFound, WidgetAsset이 아님 TypeMismatch,
    // 엔트리 사슬 순환 InvalidArgument, 엔트리 Compile 실패는 그 오류(엔트리의 원인 코드는 Warning
    // 로그). 스타일 시트 실패는 그 서식 텍스트 노드의 RUI1022 TextStyleSheetInvalid다 — 없는 에셋
    // NotFound, 시트가 아님 TypeMismatch, 잘못된 항목은 RichTextStyleSheetData::TryCreate의 오류.
    // 오류: 빈 ID InvalidArgument, 소스·Compile의 오류, 할당 실패 OutOfMemory.
    Result<SharedPtr<const WidgetTemplate>>
    FindOrCompile(AssetId asset, WidgetCompileDiagnostic* diagnostic = nullptr) noexcept;

    // asset의 캐시를 버린다(에디터가 에셋 저장 알림에서 부른다 — 이미 만든 인스턴스와 나눠 준
    // template은 그대로다). 스타일 시트의 id면 시트 자료를 버린다. 그 에셋을 엔트리나 시트로 쓰는
    // template은 버리지 않는다 — 함께 바꾸려면 InvalidateAll이다.
    void Invalidate(AssetId asset) noexcept;
    void InvalidateAll() noexcept;
    // 캐시에 있는 template 수다.
    usize CachedCount() const noexcept;

private:
    friend class WidgetTemplateLoad;

    // WidgetTemplateLoad가 먼저 읽어 둔 에셋 하나다(53.9.8절 6항). 읽지 못한 까닭도 결과로 남아
    // Build가 잇는 차례에 알린다. styleSheet면 sheet만, 아니면 compiled와 diagnostic만 쓴다.
    struct PreparedAsset {
        explicit PreparedAsset(Allocator& allocator) noexcept : diagnostic(allocator) {
        }

        AssetId asset{};
        bool styleSheet = false;
        // 엔트리와 시트를 아직 풀지 않은 template이다.
        Result<WidgetTemplate> compiled = Result<WidgetTemplate>::Failure(ErrorCode::NotReady);
        WidgetCompileDiagnostic diagnostic;
        Result<SharedPtr<const RichTextStyleSheetData>> sheet =
            Result<SharedPtr<const RichTextStyleSheetData>>::Failure(ErrorCode::NotReady);
    };

    // 캐시에 없는 asset을 Compile하고 엔트리를 푼다.
    Result<SharedPtr<const WidgetTemplate>> Build(AssetId asset,
                                                  WidgetCompileDiagnostic* diagnostic) noexcept;
    // FindOrCompile과 같되 소스를 열지 않고 prepared에서만 읽는다(없으면 NotReady). prepared의
    // template을 가져가므로 끝나면 버린다.
    Result<SharedPtr<const WidgetTemplate>> Link(AssetId asset, Span<PreparedAsset> prepared,
                                                 WidgetCompileDiagnostic* diagnostic) noexcept;
    // asset을 소스로 열어 Compile한다(엔트리·시트는 풀지 않는다).
    Result<WidgetTemplate> CompileFromSource(AssetId asset,
                                             WidgetCompileDiagnostic* diagnostic) noexcept;
    Result<WidgetTemplate> TakePrepared(AssetId asset,
                                        WidgetCompileDiagnostic* diagnostic) noexcept;
    Result<SharedPtr<const RichTextStyleSheetData>>
    LoadStyleSheetFromSource(AssetId asset) noexcept;
    PreparedAsset* FindPrepared(AssetId asset, bool styleSheet) noexcept;
    // 열린 대표 객체를 읽는다(소스의 visit과 AssetManager::With 안에서 부른다).
    Result<WidgetTemplate> CompileObject(ObjectRegistry& objects, ObjectHandle object,
                                         WidgetCompileDiagnostic* diagnostic) noexcept;
    Result<SharedPtr<const RichTextStyleSheetData>>
    ReadStyleSheetObject(ObjectRegistry& objects, ObjectHandle object) noexcept;
    // asset의 시트 자료다(캐시에 있으면 그것, 없으면 읽는다).
    Result<SharedPtr<const RichTextStyleSheetData>> FindOrLoadStyleSheet(AssetId asset) noexcept;
    bool IsCompiling(AssetId asset) const noexcept;

    WidgetAssetSource& source_;
    Allocator& allocator_;
    const WidgetEventCatalog* events_;
    HashMap<AssetId, SharedPtr<const WidgetTemplate>, SeededHash<AssetId>> cache_;
    HashMap<AssetId, SharedPtr<const RichTextStyleSheetData>, SeededHash<AssetId>> sheets_;
    // Compile 진행 중인 에셋 ID 스택이다(엔트리 사슬 순환 검사).
    Array<AssetId> compiling_;
    // Link가 도는 동안만 쓰는 준비된 에셋이다. linking_이면 소스를 열지 않는다.
    Span<PreparedAsset> prepared_;
    bool linking_ = false;
    // Invalidate·InvalidateAll마다 1씩 오른다(준비 중인 WidgetTemplateLoad가 다시 읽는다).
    uint64 invalidations_ = 0;
};

} // namespace rocks::ui
