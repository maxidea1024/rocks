#pragma once

#include <Meta/Annotations.h>
#include <Object/Object.h>

namespace rocks::ui {

// ViewModel 변환 함수 모음의 기반 클래스다(53.5.3절 7항 — UE UBlueprintFunctionLibrary). 파생
// 클래스가 선언한 ROCKS_FUNCTION(Pure) static 함수를 결합 변환으로 쓸 수 있다. 객체를 만들지
// 않는다(함수만 쓴다).
//
// 사용 예:
//   ROCKS_CLASS()
//   class HudConversions : public ViewModelConversionLibrary {
//       ROCKS_GENERATED_BODY()
//   public:
//       explicit HudConversions(Allocator& allocator) noexcept
//           : ViewModelConversionLibrary(allocator) {}
//       ROCKS_FUNCTION(Pure) static float Ratio(int32 current, int32 max) noexcept;
//   };
ROCKS_CLASS(Abstract)
class ROCKS_UIWIDGET_API ViewModelConversionLibrary : public Object {
    ROCKS_GENERATED_BODY()

public:
    explicit ViewModelConversionLibrary(Allocator& allocator) noexcept;
};

} // namespace rocks::ui
