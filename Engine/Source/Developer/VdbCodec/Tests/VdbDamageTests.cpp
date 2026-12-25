#include "VdbTestFiles.h"

#include <Base/InitializerList.h>
#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>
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
    // 남은 byte로 담을 수 없는 개수와 부모 없는 인스턴스다.
    const uint32 most = NumericLimits<uint32>::Max();
    check(corrupt, [=](SmallFile& file) { file.extraTiles = most; });
    check(corrupt, [=](SmallFile& file) { file.extraChildren = most - 1; });
    check(corrupt, [](SmallFile& file) { file.parentName = "missing"; });
    for (const uint32 compression : {1u, 4u}) {
        for (const int64 delta : {int64{4}, int64{-4}}) {
            check(corrupt, [=](SmallFile& file) {
                file.compression = compression;
                file.chunkSizeDelta = delta;
            });
        }
    }
}

// 읽지 않는 구성(버퍼 여럿, 모르는 압축 bit, 모르는 변환)은 목록에 남고 supported가 거짓이다.
// 위치가 적힌 파일은 뒤 grid를 읽을 수 있고, 스트림은 트리의 끝을 몰라 뒤 grid가 빈 항목으로
// 남는다.
TEST(VdbDamage_UnreadableSetups) {
    SystemAllocator allocator;
    for (uint32 kind = 0; kind < 3; ++kind) {
        SmallFile odd;
        odd.gridCount = 2;
        odd.writtenGrids = 2;
        odd.bufferCount = kind == 0 ? 2 : 1;
        odd.compression = kind == 1 ? 8 : 0;
        odd.mapName = kind == 2 ? StringView("SpiralMap") : odd.mapName;
        for (const bool stream : {false, true}) {
            odd.stream = stream;
            Array<uint8> bytes(allocator);
            REQUIRE(MakeSmallFile(odd, bytes));
            auto opened = VdbFile::Open(allocator, bytes.View());
            REQUIRE(opened);
            const Span<const VdbGridInfo> grids = opened.Value().Grids();
            REQUIRE(grids.Size() == 2);
            CHECK(grids[0].name == "smoke" && !grids[0].supported);
            CHECK(grids[1].supported == !stream && grids[1].name.IsEmpty() == stream);
            VdbGrid grid(allocator);
            CHECK(opened.Value().ReadGrid(0, grid).Error() == ErrorCode::Unsupported);
            CHECK(static_cast<bool>(opened.Value().ReadGrid(1, grid)) == !stream);
        }
    }
}

// 부모와 값 타입이 다른 인스턴스는 손상이다. 자기 압축 bit는 쓰이지 않으므로 몰라도 읽는다.
TEST(VdbDamage_Instances) {
    constexpr StringView FloatTree = "Tree_float_5_4_3";
    constexpr StringView VectorTree = "Tree_vec3s_5_4_3";
    static_assert(FloatTree.ByteCount() == VectorTree.ByteCount());
    SystemAllocator allocator;
    Array<uint8> bytes(allocator);
    REQUIRE(vdb_test::LoadFixture("Instances.vdb", bytes));
    usize found[4] = {};
    usize count = 0;
    for (usize at = 0; at + FloatTree.ByteCount() <= bytes.Size() && count < 4; ++at) {
        if (platform::MemoryCompare(bytes.Data() + at, FloatTree.Data(), FloatTree.ByteCount()) ==
            0) {
            found[count++] = at;
        }
    }

    REQUIRE(count == 4);
    // 타입 뒤에 부모 이름, 위치 셋이 있고 첫 위치가 압축 bit를 가리킨다.
    usize at = found[1] + FloatTree.ByteCount();
    at += sizeof(uint32) + bytes[at];
    uint64 offset = 0;
    platform::MemoryCopy(&offset, bytes.Data() + at, sizeof(offset));
    REQUIRE(offset < bytes.Size());
    bytes[static_cast<usize>(offset)] ^= 0x40;
    CHECK(ReadEverything(allocator, bytes.View()) == ErrorCode::None);
    auto opened = VdbFile::Open(allocator, bytes.View());
    REQUIRE(opened);
    CHECK(opened.Value().Grids()[1].supported);

    platform::MemoryCopy(bytes.Data() + found[1], VectorTree.Data(), VectorTree.ByteCount());
    CHECK(VdbFile::Open(allocator, bytes.View()).Error() == ErrorCode::CorruptData);
}

// 자른 파일은 모두 오류다(마지막 grid의 끝 위치가 파일 끝이다). 스트림도 끝까지 훑으므로 같다.
TEST(VdbDamage_Truncation) {
    constexpr usize Step = 211;
    constexpr usize LargeFileSamples = 150;
    SystemAllocator allocator;
    for (const StringView name :
         {StringView("Inactive.vdb"), StringView("Instances.vdb"),
          StringView("InstancesStream.vdb"), StringView("Tiles.vdb"),
          StringView("HalfSavedZipMask.vdb"), StringView("WidthsStream.vdb")}) {
        Array<uint8> bytes(allocator);
        REQUIRE(vdb_test::LoadFixture(name, bytes));
        CHECK(ReadEverything(allocator, bytes.View()) == ErrorCode::None);
        const usize step = math::Max(Step, bytes.Size() / LargeFileSamples);
        for (usize size = 0; size < bytes.Size(); size += step) {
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

// 여러 타입·저장 폭·읽지 못하는 grid가 섞인 큰 파일은 고르게 뽑은 자리만 바꾼다.
TEST(VdbDamage_ChangedBytesInLargeFiles) {
    constexpr usize Samples = 300;
    SystemAllocator allocator;
    {
        for (const StringView name :
             {StringView("HalfSavedBloscMask.vdb"), StringView("TypesZip.vdb"),
              StringView("MixedStream.vdb"), StringView("WidthsStream.vdb")}) {
            Array<uint8> bytes(allocator);
            REQUIRE(vdb_test::LoadFixture(name, bytes));
            for (usize offset = 0; offset < bytes.Size(); offset += bytes.Size() / Samples + 1) {
                bytes[offset] ^= 0xFF;
                CHECK(IsReadError(ReadEverything(allocator, bytes.View())));
                bytes[offset] ^= 0xFF;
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
