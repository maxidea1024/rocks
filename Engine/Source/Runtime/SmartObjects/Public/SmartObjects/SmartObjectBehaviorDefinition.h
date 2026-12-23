#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Meta/Annotations.h>
#include <Object/Object.h>
#include <SmartObjects/SmartObjectRuntimeBehavior.h>

namespace rocks {

class SmartObjectBuildContext;

// 자리에서 무엇을 하는지다(UE USmartObjectBehaviorDefinition — Docs/Design/SmartObject 3.3절).
// 정의의 하위 객체로 저장한다. 자리를 쓰는 방식마다 파생하고, 쓰는 쪽은 그 클래스로 자리의 행동을
// 찾는다. 예: StateTreeInteractionBehavior는 StateTree를 돌린다.
//
// 사용 예:
//   ROCKS_CLASS()
//   class SitBehavior final : public SmartObjectBehaviorDefinition {
//       ROCKS_GENERATED_BODY()
//   public:
//       Result<UniquePtr<SmartObjectRuntimeBehavior>>
//       CreateRuntimeBehavior(SmartObjectBuildContext& context) const noexcept override {
//           return context.MakeBehavior<SitRuntimeBehavior>(sitTime);
//       }
//       ROCKS_PROPERTY(Edit, Category = "Sit") float sitTime = 5.0f;
//   };
ROCKS_CLASS(ScriptType, Abstract)
class ROCKS_SMARTOBJECTS_API SmartObjectBehaviorDefinition : public Object {
    ROCKS_GENERATED_BODY()

public:
    explicit SmartObjectBehaviorDefinition(Allocator& allocator) noexcept {
        (void)allocator;
    }

    // 불변 실행 몫을 만든다. 실패와 빈 포인터는 정의 만들기의 Error다.
    //
    // 쓰는 쪽은 정의 클래스로 찾은 결과를 그 클래스의 실행 형식으로 static_cast한다. 그래서 구체
    // 클래스에서 다시 파생한 정의는 기반 정의의 실행 형식이나 그 파생을 만들어야 한다.
    virtual Result<UniquePtr<SmartObjectRuntimeBehavior>>
    CreateRuntimeBehavior(SmartObjectBuildContext& context) const noexcept = 0;
};

} // namespace rocks
