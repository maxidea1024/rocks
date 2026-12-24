#pragma once

#include <Base/Guid.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>

namespace rocks::ui {

// WidgetAsset::Compile 실패 원인 코드다(진단 등록부 RUI1000–RUI1999 — Docs/Design/UiToolkit/
// 51-Ut5Completion/51.09-Ug5Design.ko.md 테이블). 값이 그 RUI 번호다. 한 번 발급하면 뜻을 바꾸지
// 않는다. None은 코드가 없는 실패(할당·내부 구조 오류)다.
enum class WidgetCompileDiagnosticCode : uint16 {
    None = 0,
    BindingTargetMissing = 1001,
    BindingFieldMissing = 1002,
    BindingTypeMismatch = 1003,
    AnimationTargetMissing = 1004,
    NamedSlotMissing = 1005,
    NamedSlotConflict = 1006,
    DuplicateStableId = 1007,
    DuplicateWidgetName = 1008,
    NavigationTargetMissing = 1009,
    ParentChainInvalid = 1010,
    ControllerMismatch = 1011,
    BindingInvalid = 1012,
    ViewModelDefinitionInvalid = 1013,
    ViewModelSourceMissing = 1014,
    ViewModelNotifyMissing = 1015,
    ViewModelBindingModeInvalid = 1016,
    ViewModelConversionInvalid = 1017,
    AnimationPropertyInvalid = 1018,
    // 애니메이션 이벤트 키·사건 결합이 규칙을 어김(53.6.3절 — 함수 없음·규칙 위반·길이 밖 키·없는
    // 애니메이션). 대상 칸은 애니메이션 stable ID다.
    AnimationEventInvalid = 1019,
    // 목록 엔트리 에셋이 규칙을 어김(53.7.3절 3항 — 클래스와 에셋을 둘 다 지정, 엔트리 에셋 없음,
    // WidgetAsset이 아님, 엔트리 Compile 실패, 엔트리 사슬 순환). 대상 칸은 목록 노드 stable ID다.
    ListEntryInvalid = 1020,
    // 엔트리 ViewModel 이름이 규칙을 어김(53.7.3절 3항 — 정의 없음, Manual이 아님, 컬렉션 결합의
    // 원소 타입 불일치). 대상 칸은 목록 노드 stable ID다.
    ListEntryViewModelInvalid = 1021,
    // 서식 텍스트의 스타일 시트가 규칙을 어김(53.9.2절 3항 — 시트 에셋 없음, RichTextStyleSheet가
    // 아님, 잘못된 스타일 항목). 대상 칸은 서식 텍스트 노드 stable ID다.
    TextStyleSheetInvalid = 1022,
};

// 코드 이름이다(테이블의 이름 — 모르는 값은 "Unknown").
ROCKS_UIWIDGET_API StringView
WidgetCompileDiagnosticName(WidgetCompileDiagnosticCode code) noexcept;

// Compile이 실패한 지점이다(선택 출력 — 실패 때만 쓴다). widget·field·slot은 코드 테이블의 대상
// 칸이고 없으면 비어 있다.
struct WidgetCompileDiagnostic {
    explicit WidgetCompileDiagnostic(Allocator& allocator) noexcept : slot(allocator) {
    }

    WidgetCompileDiagnosticCode code = WidgetCompileDiagnosticCode::None;
    Guid widget{};
    Guid field{};
    String slot;
    // RUI1020·RUI1021(WidgetTemplateLibrary)일 때 엔트리 사슬 끝의 원인 코드다 — 엔트리 에셋 자신의
    // Compile 실패 코드(엔트리의 엔트리가 실패했으면 그 원인). 열기 실패·이벤트 카탈로그 대기처럼
    // 코드 없는 실패와 그 밖의 코드는 None이다.
    WidgetCompileDiagnosticCode entryCode = WidgetCompileDiagnosticCode::None;
};

} // namespace rocks::ui
