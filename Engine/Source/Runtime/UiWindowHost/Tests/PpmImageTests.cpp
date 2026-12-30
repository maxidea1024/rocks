#include <TestSupport/Test.h>
#include <TestSupport/NFailAllocator.h>
#include <Core/Memory/SystemAllocator.h>
#include <UiWindowHost/Capture/PpmImage.h>

using namespace rocks;
namespace ppm_image_tests_file {

namespace {

constexpr char ExpectedHeader[] = "P6\n2 1\n255\n";

} // namespace

TEST(EncodePpmWritesHeaderAndDropsAlpha) {
    SystemAllocator allocator;
    const uint8 rgba[] = {1, 2, 3, 200, 4, 5, 6, 0};
    Array<uint8> ppm(allocator);
    REQUIRE(ui::EncodePpm(Span<const uint8>(rgba), 2, 1, ppm));
    const usize header = sizeof(ExpectedHeader) - 1;
    REQUIRE(ppm.Size() == header + 6);
    CHECK(StringView(reinterpret_cast<const char*>(ppm.Data()), header) ==
          StringView(ExpectedHeader, header));
    const uint8 expected[] = {1, 2, 3, 4, 5, 6};
    for (usize index = 0; index < 6; ++index) {
        CHECK(ppm[header + index] == expected[index]);
    }
}

TEST(EncodePpmRejectsSizeMismatchAndEmptyImages) {
    SystemAllocator allocator;
    const uint8 rgba[] = {1, 2, 3, 4, 5, 6, 7, 8};
    Array<uint8> ppm(allocator);
    auto short1 = ui::EncodePpm(Span<const uint8>(rgba), 3, 1, ppm);
    CHECK(!short1 && short1.Error() == ErrorCode::InvalidArgument);
    auto empty = ui::EncodePpm(Span<const uint8>(), 0, 0, ppm);
    CHECK(!empty && empty.Error() == ErrorCode::InvalidArgument);
    auto zeroWidth = ui::EncodePpm(Span<const uint8>(rgba), 0, 2, ppm);
    CHECK(!zeroWidth && zeroWidth.Error() == ErrorCode::InvalidArgument);
}

TEST(EncodePpmReportsAllocationFailure) {
    SystemAllocator backing;
    test::NFailAllocator allocator(backing);
    const uint8 rgba[] = {1, 2, 3, 4};
    {
        Array<uint8> ppm(allocator);
        allocator.FailOnAttempt(1);
        auto encoded = ui::EncodePpm(Span<const uint8>(rgba), 1, 1, ppm);
        CHECK(!encoded && encoded.Error() == ErrorCode::OutOfMemory);
    }

    CHECK(backing.Stats().liveAllocations == 0);
}

} // namespace ppm_image_tests_file
