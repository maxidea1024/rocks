#pragma once

#include <Core/Containers/Array.h>
#include <Core/Guid.h>
#include <Meta/Annotations.h>
#include <UiWidget/ViewModel/ViewModelConversionArgument.h>

namespace rocks::ui {

// 결합 하나의 → 대상 변환 함수다(53.5.3절 7항 — UE UMVVMBlueprintViewConversionFunction). binding은
// 결합 id(그 결합의 sourceField·sourcePath는 비워 둔다), owner는 함수를 선언한 클래스 TypeId,
// function은 함수 id, arguments는 매개변수 순서의 값이다. 허용 함수는 ViewModelConversionLibrary
// 파생의 Static·Pure 함수와 컨트롤러(또는 그 기반)의 Const·Pure 멤버 함수이고, 반환 값이 하나다.
// 매개변수·반환은 단일 값만이다(struct·컨테이너는 결합 값 경로와 같이 아직 없다).
//
// 사용 예:
//   ViewModelConversion sum(allocator);
//   sum.binding = meterBinding;
//   sum.owner = GeneratedType<ViewModelConversions>::Id();
//   sum.function = notFunctionId;
//   (void)sum.arguments.TryPushBack(Move(alive));
//   (void)data->AddConversion(sum);
ROCKS_STRUCT()
struct ViewModelConversion {
    ROCKS_GENERATED_BODY()

    explicit ViewModelConversion(Allocator& allocator) noexcept : arguments(allocator) {
    }

    ROCKS_PROPERTY() Guid binding {};
    ROCKS_PROPERTY() Guid owner {};
    ROCKS_PROPERTY() Guid function {};
    ROCKS_PROPERTY() Array<ViewModelConversionArgument> arguments;
};

} // namespace rocks::ui
