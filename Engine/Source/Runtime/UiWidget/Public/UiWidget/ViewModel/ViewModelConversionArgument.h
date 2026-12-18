#pragma once

#include <Core/Containers/Array.h>
#include <Core/Guid.h>
#include <Core/Text/String.h>
#include <Meta/Annotations.h>
#include <UiWidget/ViewModel/ViewModelSourceKind.h>

namespace rocks::ui {

// 변환 함수 매개변수 하나의 값이다(53.5.3절 7항 — UE FMVVMBlueprintPin). constant가 거짓이면 결합
// 소스와 같은 뜻의 소스 경로(sourceKind·source·sourcePath·sourceField — 53.5.3절 6항)를 읽고,
// 참이면 constantText를 매개변수 형식으로 읽은 상수다(리플렉션 텍스트 표기 — ReflectionText
// TextValue, UE DefaultString). 경로 인자는 통지를 구독해 바뀔 때마다 변환을 다시 실행한다.
//
// 사용 예:
//   ViewModelConversionArgument health(allocator);
//   health.source = playerDefinition;
//   (void)health.sourcePath.TryPushBack(statsField);
//   health.sourceField = healthField;
//   ViewModelConversionArgument factor(allocator);
//   factor.constant = true;
//   (void)factor.constantText.TryAssign("2");
ROCKS_STRUCT()
struct ViewModelConversionArgument {
    ROCKS_GENERATED_BODY()

    explicit ViewModelConversionArgument(Allocator& allocator) noexcept
        : sourcePath(allocator), constantText(allocator) {
    }

    ROCKS_PROPERTY() ViewModelSourceKind sourceKind = ViewModelSourceKind::Definition;
    ROCKS_PROPERTY() Guid source {};
    ROCKS_PROPERTY() Array<Guid> sourcePath;
    ROCKS_PROPERTY() Guid sourceField {};
    ROCKS_PROPERTY() bool constant = false;
    ROCKS_PROPERTY() String constantText;
};

} // namespace rocks::ui
