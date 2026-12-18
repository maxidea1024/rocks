#pragma once

#include <Object/ObjectRegistry.h>

namespace rocks::ui {

class WidgetViewModels;

// Construct 때 정의 하나의 소스를 생성 방식대로 준비한다(53.5.1절 10항). 실패는 원인 Warning을
// 남기고 빈 handle을 돌려준다(결합 쪽 null 소스 규칙이 이어받는다). Manual은 늘 빈 handle이다.
struct ViewModelSourcePreparation {
    static ObjectHandle Prepare(ObjectRegistry& objects, WidgetViewModels& models,
                                usize index) noexcept;

private:
    static ObjectHandle CreateInstance(ObjectRegistry& objects, WidgetViewModels& models,
                                       usize index) noexcept;
    static ObjectHandle FromCollection(ObjectRegistry& objects, WidgetViewModels& models,
                                       usize index) noexcept;
    static ObjectHandle FromPath(ObjectRegistry& objects, WidgetViewModels& models,
                                 usize index) noexcept;
    static ObjectHandle FromResolver(ObjectRegistry& objects, WidgetViewModels& models,
                                     usize index) noexcept;
    static ObjectHandle FromContext(ObjectRegistry& objects, WidgetViewModels& models,
                                    usize index) noexcept;
};

} // namespace rocks::ui
