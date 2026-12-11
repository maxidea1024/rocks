#include "../Private/GltfDocument.h"

#include <Core/Memory/BudgetAllocator.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>

using namespace rocks;

TEST(GltfDocument_ParseAndRelease) {
    SystemAllocator allocator;
    {
        mesh_import::GltfDocument document(allocator);
        constexpr char valid[] = "{\"asset\":{\"version\":\"2.0\"}}";
        const auto* bytes = reinterpret_cast<const uint8*>(valid);
        REQUIRE(document.Parse({bytes, sizeof(valid) - 1}));
        REQUIRE(document.Data() != nullptr);

        // 실패가 이전 문서를 유지하면 재시도 호출자가 오래된 데이터를 읽을 수 있다.
        constexpr char invalid[] = "{";
        CHECK(!document.Parse({reinterpret_cast<const uint8*>(invalid), sizeof(invalid) - 1}));
        CHECK(document.Data() == nullptr);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 파서 도중 할당이 실패해도 할당된 부분은 모두 반환해야 한다.
TEST(GltfDocument_AllocationFailureReleasesMemory) {
    SystemAllocator backing;
    BudgetAllocator limited(backing, 64);
    {
        mesh_import::GltfDocument document(limited);
        constexpr char input[] = "{\"asset\":{\"version\":\"2.0\"}}";
        const auto* bytes = reinterpret_cast<const uint8*>(input);
        auto parsed = document.Parse({bytes, sizeof(input) - 1});
        CHECK(!parsed);
        CHECK(parsed.Error() == ErrorCode::OutOfMemory);
        CHECK(document.Data() == nullptr);
    }

    CHECK(limited.Stats().liveAllocations == 0);
}
