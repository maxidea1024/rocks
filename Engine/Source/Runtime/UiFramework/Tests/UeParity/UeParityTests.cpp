#include "UeParityCheck.h"

#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>

// UE 5.8 실행 기준값과의 비교다(Docs/Design/UiToolkit/47-UeParityDump.ko.md — UD6). 장면과 기대값은
// UeParityBaselines.generated.h에 있다. 실패하면 로그에 장면·항목·UE 값·Rocks 값이 나온다.

namespace rocks::ui::ue_parity {

TEST(UiFramework_UeParityLayout) {
    SystemAllocator allocator;
    CHECK(CheckUeParitySuite(allocator, ParitySuite::Layout));
}

TEST(UiFramework_UeParityRouting) {
    SystemAllocator allocator;
    CHECK(CheckUeParitySuite(allocator, ParitySuite::Routing));
}

TEST(UiFramework_UeParityFocus) {
    SystemAllocator allocator;
    CHECK(CheckUeParitySuite(allocator, ParitySuite::Focus));
}

} // namespace rocks::ui::ue_parity
