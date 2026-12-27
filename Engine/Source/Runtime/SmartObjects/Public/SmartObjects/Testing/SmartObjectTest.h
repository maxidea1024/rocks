#pragma once

#include <Base/Compiler.h>
#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>
#include <Object/EditChange.h>
#include <Object/Object.h>
#include <SmartObjects/Testing/SmartObjectTestContext.h>

namespace rocks {

class LineBatcher;

// 시험용 Actor(SmartObjectTestActor)가 돌리는 시험 하나다(Docs/Design/SmartObject 8.7절, UE
// USmartObjectTest). 게임이 파생해 자기 시험을 만든다. 엔진이 주는 것은 SmartObjectQueryTest다.
//
// 사용 예(자리의 수를 세는 시험):
//   ROCKS_CLASS(DisplayName = "Count Objects")
//   class CountObjectsTest final : public SmartObjectTest {
//       ROCKS_GENERATED_BODY()
//   public:
//       explicit CountObjectsTest(Allocator& allocator) noexcept : SmartObjectTest(allocator) {}
//       void Run(const SmartObjectTestContext& context) noexcept override {
//           count_ = context.objects.ObjectCount();
//       }
//       void Reset() noexcept override { count_ = 0; }
//   private:
//       ROCKS_NATIVE() usize count_ = 0;
//   };
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS(Abstract)
class ROCKS_SMARTOBJECTS_API SmartObjectTest : public Object {
    ROCKS_GENERATED_BODY()

public:
    explicit SmartObjectTest(Allocator& allocator) noexcept;
    ~SmartObjectTest() noexcept;

    // 시험을 돌리고 결과를 가진다. 앞의 결과는 버린다. subsystem이 도는 동안에만 불린다. 이 안에서
    // 레벨의 Actor와 Smart Object를 바꿔도 된다. 기본은 아무 일도 하지 않는다.
    virtual void Run(const SmartObjectTestContext& context) noexcept;
    // 결과를 버린다. 돌릴 수 없게 되면 불린다.
    virtual void Reset() noexcept;
    // 결과를 그린다. World를 고칠 수 없다.
    virtual void Draw(const SmartObjectTestContext& context, LineBatcher& out) const noexcept;

    // 다음 frame에 다시 돌게 한다. 편집기에서 필드를 고치면 저절로 불린다. 코드로 고친 뒤에 부른다.
    void RequestRun() noexcept {
        ++requests_;
    }

    // RequestRun을 부른 수다.
    uint32 RunRequests() const noexcept {
        return requests_;
    }

#if ROCKS_WITH_EDITOR_DATA
    // 편집과 undo 뒤에 편집기가 부른다. 파생이 가리면 이것도 불러야 한다.
    void AfterEdit(const EditChange& change) noexcept;
    void AfterUndo(const UndoEvent& event) noexcept;
#endif

private:
    ROCKS_NATIVE() uint32 requests_ = 0;
};

} // namespace rocks
