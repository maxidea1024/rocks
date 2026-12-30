#pragma once

#include <Core/Containers/Array.h>
#include <UiWidget/Core/WidgetAssetSource.h>

namespace rocks {

class EditorPackageSet;
struct EditorWarning;

} // namespace rocks

namespace rocks::ui_asset_tools {

// 에디터 패키지 집합에서 위젯 에셋을 여는 WidgetTemplateLibrary 소스다(Docs/Design/UiToolkit/
// 53-Ut6Completion/53.07-Uh3Design.ko.md 53.7.3절 2항 — 실행은 AssetManagerWidgetAssetSource,
// 도구는 이것). validate --ui와 에디터가 런타임과 같은 라이브러리로 목록 엔트리 에셋을 푼다.
//
// WithAsset은 EditorPackageSet::Open(이미 열렸으면 그 handle)으로 패키지를 열고 대표 객체를 소유
// 접근 범위 안에서 visit에 준다. 연 패키지는 닫지 않는다(집합의 수명을 따른다 — 같은 에셋을 다시
// 열 때 파일을 다시 읽지 않는다). 패키지 집합의 스레드 규칙을 따른다.
//
// 오류: 색인에 없는 에셋 NotFound, 대표 객체가 type이 아님 TypeMismatch, 대표 객체 없음과
// 그 밖의 열기 오류는 Open·FindChild의 오류다(visit을 부르지 않는다). 열기의 자세한 진단
// (AssetDiagnostic)이 필요하면 호출자가 먼저 EditorPackageSet::Open으로 연다(validate --ui처럼).
//
// 수명: packages·warnings는 소스보다 오래 살아야 한다.
//
// 사용 예:
//   EditorPackageWidgetAssetSource source(session.service->Packages(), &session.warnings);
//   ui::WidgetTemplateLibrary library(source, allocator);
//   ui::WidgetCompileDiagnostic why(allocator);
//   auto made = library.FindOrCompile(screenId, &why);
class ROCKS_UIASSETTOOLS_API EditorPackageWidgetAssetSource final : public ui::WidgetAssetSource {
public:
    // packages: Initialize한 패키지 집합. warnings: 열 때 붙는 편집 경고를 받을 곳(null이면
    // 버린다).
    explicit EditorPackageWidgetAssetSource(EditorPackageSet& packages,
                                            Array<EditorWarning>* warnings = nullptr) noexcept;

    Result<void> WithAsset(AssetId asset, TypeId type, Visit visit) noexcept override;

private:
    EditorPackageSet& packages_;
    Array<EditorWarning>* warnings_;
};

} // namespace rocks::ui_asset_tools
