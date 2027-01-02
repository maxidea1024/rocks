#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/UniqueName.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

using namespace rocks;
namespace unique_name_tests_file {

// 겹치지 않는 이름을 고르는 ChooseUniqueName의 시험이다.

namespace {

bool DisplayIs(NamePool& pool, Name name, StringView expected) noexcept {
    auto lease = pool.Acquire(name);
    return lease && lease.Value().View() == expected;
}

} // namespace

TEST(UniqueName_CountsFromOne) {
    SystemAllocator allocator;
    NamePool names(allocator);
    const auto choose = [&](StringView text, uint32 takenCount) noexcept {
        uint32 asked = 0;
        return ChooseUniqueName(text, names, allocator,
                                [&](Name) noexcept { return asked++ < takenCount; });
    };

    auto name = choose("Pose", 0);
    CHECK(name && DisplayIs(names, name.Value(), "Pose"));
    name = choose("Pose", 1);
    CHECK(name && DisplayIs(names, name.Value(), "Pose_1"));
    name = choose("Pose", 12);
    CHECK(name && DisplayIs(names, name.Value(), "Pose_12"));

    // 이미 번호가 있으면 그 다음 번호다.
    name = choose("Pose_3", 0);
    CHECK(name && DisplayIs(names, name.Value(), "Pose_3"));
    name = choose("Pose_3", 2);
    CHECK(name && DisplayIs(names, name.Value(), "Pose_5"));
}

// 이름은 대소문자를 가리지 않으므로, 대소문자만 다른 이름도 겹친다.
TEST(UniqueName_IgnoresCase) {
    SystemAllocator allocator;
    NamePool names(allocator);
    const auto taken = names.TryIntern("walk");
    REQUIRE(taken);
    auto name = ChooseUniqueName("Walk", names, allocator,
                                 [&](Name one) noexcept { return one == taken.Value(); });
    CHECK(name && DisplayIs(names, name.Value(), "Walk_1"));
}

TEST(UniqueName_Errors) {
    SystemAllocator allocator;
    NamePool names(allocator);
    const auto isFree = [](Name) noexcept { return false; };
    CHECK(ChooseUniqueName("", names, allocator, isFree).Error() == ErrorCode::InvalidArgument);

    // 이름을 더하지 못하면 그 오류다.
    test::NFailAllocator failing(allocator);
    NamePool small(failing);
    failing.FailOnAttempt(1);
    auto name = ChooseUniqueName("Pose", small, allocator, isFree);
    CHECK(!name && name.Error() == ErrorCode::OutOfMemory);
    failing.DisableFailure();
    name = ChooseUniqueName("Pose", small, allocator, isFree);
    CHECK(name && DisplayIs(small, name.Value(), "Pose"));
}

} // namespace unique_name_tests_file
