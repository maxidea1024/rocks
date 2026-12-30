#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Shapes.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>
#include <SmartObjects/SmartObjectRequestFilter.h>
#include <SmartObjects/SmartObjectSlotHandle.h>
#include <SmartObjects/Testing/SmartObjectTest.h>

namespace rocks {

// 시험용 Actor 둘레의 상자에서 자리를 찾는 시험이다(Docs/Design/SmartObject 8.7절, UE
// USmartObjectSimpleQueryTest). 찾는 상자와, 찾은 자리마다 작은 상자와 Actor까지의 선을 그린다.
// 사용자는 시험용 Actor다.
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS(DisplayName = "Find Slots")
class ROCKS_SMARTOBJECTS_API SmartObjectQueryTest final : public SmartObjectTest {
    ROCKS_GENERATED_BODY()

public:
    // 찾은 자리 하나다. 자리는 돌린 때의 위치다.
    struct Found {
        SmartObjectSlotHandle slot;
        Vec3d location;
    };

    static constexpr double DefaultBoxExtent = 500.0;

    explicit SmartObjectQueryTest(Allocator& allocator) noexcept;
    ~SmartObjectQueryTest() noexcept;

    void Run(const SmartObjectTestContext& context) noexcept override;
    void Reset() noexcept override;
    void Draw(const SmartObjectTestContext& context, LineBatcher& out) const noexcept override;

    // 마지막에 찾은 자리다. 순서는 SmartObjectSubsystem::FindSmartObjects와 같다.
    Span<const Found> Results() const noexcept {
        return results_.View();
    }

    ROCKS_PROPERTY(Edit, Category = "Query",
                   Help = "Box to search, relative to the location of the test actor (cm). It does "
                          "not rotate with the actor.")
    Box<double> queryBox{Vec3d(-DefaultBoxExtent, -DefaultBoxExtent, -DefaultBoxExtent),
                         Vec3d(DefaultBoxExtent, DefaultBoxExtent, DefaultBoxExtent)};
    ROCKS_PROPERTY(Edit, Category = "Query", Help = "What a slot must offer to be found.")
    SmartObjectRequestFilter filter;

private:
    ROCKS_NATIVE() Allocator* allocator_ = nullptr;
    ROCKS_NATIVE() Array<Found> results_;
};

} // namespace rocks
