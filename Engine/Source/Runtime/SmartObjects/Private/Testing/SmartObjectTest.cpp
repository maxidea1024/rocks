#include <SmartObjects/Testing/SmartObjectTest.h>

#include <Base/Compiler.h>

namespace rocks {

SmartObjectTest::SmartObjectTest(Allocator&) noexcept {
}

SmartObjectTest::~SmartObjectTest() noexcept = default;

void SmartObjectTest::Run(const SmartObjectTestContext&) noexcept {
}

void SmartObjectTest::Reset() noexcept {
}

void SmartObjectTest::Draw(const SmartObjectTestContext&, LineBatcher&) const noexcept {
}

#if ROCKS_WITH_EDITOR_DATA

void SmartObjectTest::AfterEdit(const EditChange&) noexcept {
    RequestRun();
}

void SmartObjectTest::AfterUndo(const UndoEvent&) noexcept {
    RequestRun();
}

#endif

} // namespace rocks
