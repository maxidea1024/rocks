#include "BakeMaterialWarpCloudPass.h"
#include "BakeMaterialWarpHarness.h"

#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <stdio.h>

using namespace rocks;
namespace bake_material_warp_cloud_tests_file {

using namespace rocks::bake_material_warp;

// 구름 공급: 문맥 값마다 구름 추적 셰이더와 같은 공급 정의로 그린 값과 BakeCloudSupply의 값이 같다.
TEST(BakeMaterialWarp_CloudSupply) {
    SystemAllocator allocator;
    BakeMaterialWarpHarness harness(allocator);
    const Span<const WarpCase> cases = WarpCloudCases();
    CHECK(harness.Prepare(cases) == 0);
    CHECK(harness.ReadyCases() == cases.Size());
    const char* skipped = nullptr;
    const uint32 failures = harness.Compare(skipped);
    if (skipped != nullptr) {
        printf("[SKIP] BakeMaterialWarp_CloudSupply WARP: %s\n", skipped);
        return;
    }

    CHECK(failures == 0);
}

} // namespace bake_material_warp_cloud_tests_file
