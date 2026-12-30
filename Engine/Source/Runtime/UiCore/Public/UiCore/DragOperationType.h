#pragma once

namespace rocks::ui {

// 끌기 연산의 형식 정보다(Docs/Design/UiToolkit 29.2절 — UE DRAG_DROP_OPERATOR_TYPE). 이름과 부모
// 형식이고, 연산 클래스 선언의 ROCKS_UI_DRAG_OPERATION이 만든다. IsA·DragOperationCast가 부모
// 사슬을 따라 판정한다. 같은 형식인지는 주소 또는 부모 사슬 전체의 이름으로 본다(모듈마다 생긴
// 정적 사본 — ElementType과 같은 규칙). 그래서 연산 클래스 이름은 UI 모듈 안에서 겹치면 안 된다.
struct DragOperationType {
    const char* name;
    const DragOperationType* parent;
};

} // namespace rocks::ui

// DragOperation 파생 클래스 본문 맨 앞에 쓴다(UE DRAG_DROP_OPERATOR_TYPE). Super·ThisClass 별칭과
// 형식 정보를 만든다. 끝에서 접근 지정이 private로 돌아간다.
//
// 사용 예:
//   class ColorDragOperation final : public DragOperation {
//       ROCKS_UI_DRAG_OPERATION(ColorDragOperation, DragOperation)
//   public:
//       LinearColor color;
//   };
#define ROCKS_UI_DRAG_OPERATION(ClassName, BaseName)                                               \
public:                                                                                            \
    using Super = BaseName;                                                                        \
    using ThisClass = ClassName;                                                                   \
    static const ::rocks::ui::DragOperationType& StaticType() noexcept {                           \
        static const ::rocks::ui::DragOperationType type{#ClassName, &BaseName::StaticType()};     \
        return type;                                                                               \
    }                                                                                              \
    const ::rocks::ui::DragOperationType& GetType() const noexcept override {                      \
        return StaticType();                                                                       \
    }                                                                                              \
                                                                                                   \
private:
