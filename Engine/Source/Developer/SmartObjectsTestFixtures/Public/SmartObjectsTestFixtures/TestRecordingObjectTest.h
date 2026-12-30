#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>
#include <SmartObjects/Testing/SmartObjectTest.h>

namespace rocks::smart_object_fixture {

// 불린 횟수를 적는 시험이다(Docs/Design/SmartObject 8.9절). 저장하는 값은 없다.
ROCKS_CLASS()
class ROCKS_SMARTOBJECTSTESTFIXTURES_API TestRecordingObjectTest final : public SmartObjectTest {
    ROCKS_GENERATED_BODY()

public:
    explicit TestRecordingObjectTest(Allocator& allocator) noexcept;

    void Run(const SmartObjectTestContext& context) noexcept override;
    void Reset() noexcept override;

    ROCKS_NATIVE() uint32 runs = 0;
    ROCKS_NATIVE() uint32 resets = 0;
    // 마지막에 돌 때 있던 객체의 수다.
    ROCKS_NATIVE() usize objectCount = 0;
    // 돌면서 자기 Actor를 없앤다.
    ROCKS_NATIVE() bool destroysActor = false;
    // 돌면서 편집 World의 Smart Object를 멈춘다.
    ROCKS_NATIVE() bool stopsObjects = false;
};

} // namespace rocks::smart_object_fixture
