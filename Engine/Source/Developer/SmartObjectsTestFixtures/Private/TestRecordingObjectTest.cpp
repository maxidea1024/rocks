#include <SmartObjects/SmartObjectSubsystem.h>
#include <SmartObjectsTestFixtures/TestRecordingObjectTest.h>
#include <World/World.h>

namespace rocks::smart_object_fixture {

TestRecordingObjectTest::TestRecordingObjectTest(Allocator& allocator) noexcept
    : SmartObjectTest(allocator) {
}

void TestRecordingObjectTest::Run(const SmartObjectTestContext& context) noexcept {
    ++runs;
    objectCount = context.objects.ObjectCount();
    if (destroysActor) {
        (void)context.world.DestroyActor(context.actor);
    }

    if (stopsObjects) {
        (void)context.objects.StopInEditor();
    }
}

void TestRecordingObjectTest::Reset() noexcept {
    ++resets;
}

} // namespace rocks::smart_object_fixture
