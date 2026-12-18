#pragma once

#include <Core/Guid.h>
#include <Meta/Annotations.h>
#include <UiWidget/ViewModel/ViewModelBindingMode.h>
#include <UiWidget/ViewModel/ViewModelExecution.h>
#include <UiWidget/ViewModel/ViewModelSourceKind.h>

namespace rocks::ui {

// 소스 필드 하나를 트리 위젯 속성 하나에 잇는 결합이다(53.5.1절 2항 — UE
// FMVVMBlueprintViewBinding). source는 sourceKind가 Definition이면 ViewModel 정의 id, Widget이면
// 위젯 안정 id이고 Self면 쓰지 않는다. sourceField는 소스 클래스의 필드 id(한 단계 — 긴 경로는
// UH1c), widget·targetField는 대상 위젯과 그 속성이다. execution은 실행 시점이다(기본 Auto —
// 53.5.2절 8항). enabled가 거짓이면 실행하지 않는다(UE EnabledByDefault). id는 진단·로그가 결합을
// 가리키는 값이다.
ROCKS_STRUCT()
struct ViewModelBinding {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY() Guid id {};
    ROCKS_PROPERTY() ViewModelSourceKind sourceKind = ViewModelSourceKind::Definition;
    ROCKS_PROPERTY() Guid source {};
    ROCKS_PROPERTY() Guid sourceField {};
    ROCKS_PROPERTY() Guid widget {};
    ROCKS_PROPERTY() Guid targetField {};
    ROCKS_PROPERTY() ViewModelBindingMode mode = ViewModelBindingMode::OneWay;
    ROCKS_PROPERTY() ViewModelExecution execution = ViewModelExecution::Auto;
    ROCKS_PROPERTY() bool enabled = true;
};

} // namespace rocks::ui
