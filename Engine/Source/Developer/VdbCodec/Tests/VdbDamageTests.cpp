#include "VdbTestFiles.h"

#include <Base/InitializerList.h>
#include <Base/NumericLimits.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 손상·상한·할당 실패다(Docs/Design/Renderer 48.11절 3·9 SVT5a). 어떤 입력도 오류로 끝나고 메모리를
// 넘거나 남기지 않아야 한다.
using namespace rocks;
namespace vdb_damage_tests_file {

namespace {

using vdb_test::MakeSmallFile;
using vdb_test::SmallFile;

constexpr usize VersionOffset = 8;

// 파일을 열고 읽을 수 있는 grid를 모두 읽는다. 첫 오류를 준다(없으면 None).
ErrorCode ReadEverything(Allocator& allocator, Span<const uint8> bytes) noexcept {
    auto opened = VdbFile::Open(allocator, bytes);
    if (!opened) {
        return opened.Error();
    }

    ErrorCode first = ErrorCode::None;
    VdbGrid grid(allocator);
    for (usize index = 0; index < opened.Value().Grids().Size(); ++index) {
        if (!opened.Value().Grids()[index].supported) {
            continue;
        }

        const auto bounds = opened.Value().ReadBounds(index);
        const auto read = opened.Value().ReadGrid(index, grid);
        if (!read) {
            CHECK(grid.leaves.IsEmpty() && grid.tiles.IsEmpty() && grid.values.IsEmpty() &&
                  grid.bounds.IsEmpty());
            first = first == ErrorCode::None ? read.Error() : first;
        } else {
            CHECK(bounds && bounds.Value() == grid.bounds);
        }
    }

    return first;
}

ErrorCode ReadSmallFile(const SmallFile& file) noexcept {
    SystemAllocator allocator;
    ErrorCode error = ErrorCode::None;
    {
        Array<uint8> bytes(allocator);
        const bool made = static_cast<bool>(MakeSmallFile(file, bytes));
        CHECK(made);
        error = ReadEverything(allocator, bytes.View());
    }

    CHECK(allocator.Stats().liveAllocations == 0);
    return error;
}

bool IsReadError(ErrorCode error) noexcept {
    return error == ErrorCode::None || error == ErrorCode::CorruptData ||
           error == ErrorCode::Unsupported || error == ErrorCode::CapacityExceeded;
}

} // namespace

// 규칙을 어기지 않은 작은 파일이다(아래 시험의 기준).
TEST(VdbDamage_SmallFileIsValid) {
    SystemAllocator allocator;
    {
        Array<uint8> bytes(allocator);
        REQUIRE(MakeSmallFile(SmallFile(), bytes));
        auto opened = VdbFile::Open(allocator, bytes.View());
        REQUIRE(opened);
        VdbGrid grid(allocator);
        REQUIRE(opened.Value().ReadGrid(0, grid));
        REQUIRE(grid.leaves.Size() == 1 && grid.values.Size() == 3);
        CHECK(grid.values[0] == 0.0f && grid.values[1] == 1.0f && grid.values[2] == 63.0f);
        CHECK(grid.bounds.minimum == IntVec3(0, 0, 0) && grid.bounds.maximum == IntVec3(1, 8, 8));
        CHECK(opened.Value().ReadGrid(1, grid).Error() == ErrorCode::InvalidArgument);
        CHECK(opened.Value().ReadBounds(1).Error() == ErrorCode::InvalidArgument);
    }

    // 두 root child와 음수 크기로 적은(압축하지 않은) 덩어리다.
    SmallFile file;
    file.secondChild = true;
    CHECK(ReadSmallFile(file) == ErrorCode::None);
    for (const uint32 compression : {1u, 4u}) {
        file.compression = compression;
        CHECK(ReadSmallFile(file) == ErrorCode::None);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

TEST(VdbDamage_Versions) {
    SystemAllocator allocator;
    Array<uint8> bytes(allocator);
    REQUIRE(vdb_test::LoadFixture("InactiveRaw.vdb", bytes));
    for (const uint8 version : {uint8{222}, uint8{223}, uint8{224}, uint8{225}, uint8{226}}) {
        bytes[VersionOffset] = version;
        auto opened = VdbFile::Open(allocator, bytes.View());
        REQUIRE(opened);
        CHECK(opened.Value().Version() == version);
        CHECK(opened.Value().IsNewerVersion() == (version == 226));
        CHECK(ReadEverything(allocator, bytes.View()) == ErrorCode::None);
    }

    bytes[VersionOffset] = 221;
    CHECK(VdbFile::Open(allocator, bytes.View()).Error() == ErrorCode::Unsupported);
    bytes[0] = 0;
    CHECK(VdbFile::Open(allocator, bytes.View()).Error() == ErrorCode::CorruptData);
    CHECK(VdbFile::Open(allocator, {}).Error() == ErrorCode::CorruptData);
}

TEST(VdbDamage_BrokenRules) {
    const auto check = [](ErrorCode expected, auto change) noexcept {
        SmallFile file;
        change(file);
        CHECK(ReadSmallFile(file) == expected);
    };
    const ErrorCode corrupt = ErrorCode::CorruptData;
    check(corrupt, [](SmallFile& file) { file.gridCount = 2; });
    check(ErrorCode::CapacityExceeded, [](SmallFile& file) { file.gridCount = 5000; });
    check(corrupt, [](SmallFile& file) { file.endOffsetDelta = 1; });
    check(corrupt, [](SmallFile& file) { file.firstOrigin = IntVec3(8, 0, 0); });
    check(ErrorCode::CapacityExceeded, [](SmallFile& file) {
        file.firstOrigin = IntVec3(NumericLimits<int32>::Max() - 4095, 0, 0);
    });
    check(corrupt, [](SmallFile& file) {
        file.secondChild = true;
        file.secondOrigin = file.firstOrigin;
    });
    check(corrupt, [](SmallFile& file) {
        file.secondChild = true;
        file.secondOrigin = IntVec3(-4096, 0, 0);
    });
    check(corrupt, [](SmallFile& file) {
        file.tileCount = 1;
        file.tileOrigins[0] = file.firstOrigin;
    });
    check(corrupt, [](SmallFile& file) {
        file.tileCount = 2;
        file.tileOrigins[0] = IntVec3(0, 4096, 0);
        file.tileOrigins[1] = IntVec3(0, 4096, 0);
    });
    // tile의 순서는 자유다(라이브러리도 받는다).
    check(ErrorCode::None, [](SmallFile& file) {
        file.tileCount = 2;
        file.tileOrigins[0] = IntVec3(0, 4096, 0);
        file.tileOrigins[1] = IntVec3(0, -4096, 0);
    });
    check(corrupt, [](SmallFile& file) { file.activeUnderChild = true; });
    check(corrupt, [](SmallFile& file) { file.nodeMetadata = 7; });
    check(corrupt, [](SmallFile& file) { file.repeatedLeafMask ^= 4; });
    for (const uint32 compression : {1u, 4u}) {
        for (const int64 delta : {int64{4}, int64{-4}}) {
            check(corrupt, [=](SmallFile& file) {
                file.compression = compression;
                file.chunkSizeDelta = delta;
            });
        }
    }

    // 읽지 않는 구성은 목록에 남고 supported가 거짓이다.
    for (const bool buffers : {true, false}) {
        SystemAllocator allocator;
        Array<uint8> bytes(allocator);
        SmallFile file;
        file.bufferCount = buffers ? 2 : 1;
        file.compression = buffers ? 0 : 8;
        REQUIRE(MakeSmallFile(file, bytes));
        auto opened = VdbFile::Open(allocator, bytes.View());
        REQUIRE(opened);
        CHECK(opened.Value().Grids().Size() == 1 && !opened.Value().Grids()[0].supported);
    }
}

// 자른 파일은 모두 오류다(마지막 grid의 끝 위치가 파일 끝이다). 스트림도 끝까지 훑으므로 같다.
TEST(VdbDamage_Truncation) {
    constexpr usize Step = 211;
    SystemAllocator allocator;
    for (const StringView name : {StringView("Inactive.vdb"), StringView("Instances.vdb"),
                                  StringView("InstancesStream.vdb"), StringView("Tiles.vdb")}) {
        Array<uint8> bytes(allocator);
        REQUIRE(vdb_test::LoadFixture(name, bytes));
        CHECK(ReadEverything(allocator, bytes.View()) == ErrorCode::None);
        for (usize size = 0; size < bytes.Size(); size += Step) {
            CHECK(ReadEverything(allocator, bytes.View().Slice(0, size)) == ErrorCode::CorruptData);
        }

        CHECK(ReadEverything(allocator, bytes.View().Slice(0, bytes.Size() - 1)) ==
              ErrorCode::CorruptData);
    }
}

// byte 하나를 바꾼 파일은 읽히거나(값 자리) 읽기 오류로 끝난다.
TEST(VdbDamage_ChangedBytes) {
    constexpr usize Step = 37;
    // 헤더와 서술이 있는 앞부분은 byte마다 바꾼다.
    constexpr usize HeadBytes = 700;
    SystemAllocator allocator;
    {
        for (const StringView name : {StringView("Inactive.vdb"), StringView("InactiveRaw.vdb"),
                                      StringView("InstancesStream.vdb"), StringView("Tiles.vdb")}) {
            Array<uint8> bytes(allocator);
            REQUIRE(vdb_test::LoadFixture(name, bytes));
            for (usize offset = 0; offset < bytes.Size();
                 offset += offset < HeadBytes ? usize{1} : Step) {
                for (const uint8 change : {uint8{0x01}, uint8{0x80}, uint8{0xFF}}) {
                    bytes[offset] ^= change;
                    CHECK(IsReadError(ReadEverything(allocator, bytes.View())));
                    bytes[offset] ^= change;
                }
            }
        }
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

TEST(VdbDamage_AllocationFailures) {
    SystemAllocator system;
    {
        for (const StringView name :
             {StringView("InstancesStream.vdb"), StringView("Inactive.vdb")}) {
            Array<uint8> bytes(system);
            REQUIRE(vdb_test::LoadFixture(name, bytes));
            test::NFailAllocator allocator(system);
            uint64 attempt = 1;
            for (;; ++attempt) {
                allocator.FailOnAttempt(attempt);
                auto opened = VdbFile::Open(allocator, bytes.View());
                if (!opened) {
                    REQUIRE(opened.Error() == ErrorCode::OutOfMemory);
                    continue;
                }

                VdbGrid grid(allocator);
                const auto read = opened.Value().ReadGrid(0, grid);
                if (read) {
                    break;
                }

                // 다른 오류면 실패를 주입하지 않아도 끝나지 않으므로 시험을 멈춘다.
                REQUIRE(read.Error() == ErrorCode::OutOfMemory);
                allocator.DisableFailure();
                REQUIRE(opened.Value().ReadGrid(0, grid));
            }

            CHECK(attempt > 5);
        }
    }

    CHECK(system.Stats().liveAllocations == 0);
}

} // namespace vdb_damage_tests_file
