#include "FontSourceTestSupport.h"

#include <Core/Memory/SystemAllocator.h>
#include <Platform/Thread.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include <TextLayout/FontFaceData.h>

using namespace rocks;
namespace font_face_data_tests_file {

// 글꼴 원본 자료의 네 종류와 스트림 블록 cache의 시험이다(Docs/Design/Font 13.4절 FT3b).

namespace {

using text::FontFaceData;
using textlayouttest::FontSourceLog;
using textlayouttest::LoggedFontSource;

struct Scene {
    explicit Scene(usize byteCount) noexcept : bytes(allocator) {
        REQUIRE(bytes.TryResize(byteCount));
        for (usize index = 0; index < byteCount; ++index) {
            // 자리마다 다른 값이다(주기가 블록 크기와 맞지 않는다).
            bytes[index] = static_cast<uint8>(index % 251 + 1);
        }
    }

    UniquePtr<text::FontFaceSource> Source() noexcept {
        return LoggedFontSource::Make(allocator, bytes.View(), log);
    }

    SharedPtr<FontFaceData> Stream(usize cacheBlocks) noexcept {
        auto made = FontFaceData::TryCreateStream(allocator, Source(), cacheBlocks);
        return made ? Move(made.Value()) : SharedPtr<FontFaceData>();
    }

    // [offset, offset + count)를 읽어 원본과 같은지다.
    bool ReadsBack(const FontFaceData& data, uint64 offset, usize count) noexcept {
        Array<uint8> read(allocator);
        return read.TryResize(count) && data.Read(offset, read.View()) &&
               Matches(read.View(), offset);
    }

    bool Matches(Span<const uint8> read, uint64 offset) const noexcept {
        for (usize index = 0; index < read.Size(); ++index) {
            if (read[index] != bytes[static_cast<usize>(offset) + index]) {
                return false;
            }
        }

        return true;
    }

    SystemAllocator allocator;
    Array<uint8> bytes;
    FontSourceLog log;
};

} // namespace

TEST(TextLayout_FontFaceDataCopiesBytes) {
    SystemAllocator allocator;
    uint8 bytes[] = {1, 2, 3, 4};
    auto data = FontFaceData::TryCreate(allocator, Span<const uint8>(bytes, sizeof(bytes)));
    REQUIRE(data);
    bytes[0] = 9;
    CHECK(data.Value()->Kind() == text::FontFaceDataKind::Memory && data.Value()->ByteCount() == 4);
    auto loaded = data.Value()->Load();
    REQUIRE(loaded && loaded.Value().Size() == 4);
    CHECK(loaded.Value()[0] == 1u && loaded.Value()[3] == 4u);
    uint8 one[1] = {};
    CHECK(data.Value()->Read(0, one).Error() == ErrorCode::Unsupported);
    CHECK(data.Value()->BeginReads() && data.Value()->ReadError() == ErrorCode::None);

    auto empty = FontFaceData::TryCreate(allocator, Span<const uint8>());
    CHECK(!empty && empty.Error() == ErrorCode::InvalidArgument);
}

// 원본이 없는 자료는 만들어지고 읽을 때 Unsupported다(서버 쿠킹).
TEST(TextLayout_AbsentFontFaceDataIsUnsupported) {
    SystemAllocator allocator;
    auto data = FontFaceData::TryCreateAbsent(allocator);
    REQUIRE(data);
    CHECK(data.Value()->Kind() == text::FontFaceDataKind::Absent && data.Value()->ByteCount() == 0);
    CHECK(data.Value()->Load().Error() == ErrorCode::Unsupported);
    uint8 one[1] = {};
    CHECK(data.Value()->Read(0, one).Error() == ErrorCode::Unsupported);
    CHECK(data.Value()->Close());
}

// 잘못된 소스는 거절하고 닫는다.
TEST(TextLayout_FontFaceDataRejectsBadSources) {
    SystemAllocator allocator;
    CHECK(FontFaceData::TryCreateDeferred(allocator, {}).Error() == ErrorCode::InvalidArgument);
    CHECK(FontFaceData::TryCreateStream(allocator, {}).Error() == ErrorCode::InvalidArgument);
    Scene empty(0);
    CHECK(FontFaceData::TryCreateDeferred(allocator, empty.Source()).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(empty.log.closes == 1 && empty.log.destroyed);
    Scene scene(100);
    CHECK(FontFaceData::TryCreateStream(allocator, scene.Source(), 0).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(scene.log.closes == 1 && scene.log.destroyed && scene.log.reads == 0);

    // 크기만 큰 소스다. 만들 때 거절하므로 byte를 읽지 않는다.
    class HugeSource final : public text::FontFaceSource {
    public:
        uint64 Bytes() const noexcept override {
            return FontFaceData::MaxByteCount + 1;
        }

        text::FontByteRange Block(uint64) const noexcept override {
            return {};
        }

        Result<void> Read(uint64, Span<uint8>) noexcept override {
            return Result<void>::Failure(ErrorCode::IoError);
        }

        void Close() noexcept override {
        }
    };
    auto huge = UniquePtr<HugeSource>::TryMake(allocator);
    REQUIRE(huge);
    CHECK(FontFaceData::TryCreateStream(allocator,
                                        UniquePtr<text::FontFaceSource>(Move(huge.Value())))
              .Error() == ErrorCode::CapacityExceeded);

    // 원본 밖의 블록을 주는 소스는 읽을 때 드러난다.
    Scene broken(100);
    broken.log.badBlocks = true;
    auto data = broken.Stream(2);
    REQUIRE(data);
    uint8 one[1] = {};
    CHECK(data->Read(10, one).Error() == ErrorCode::InvalidArgument);
    CHECK(broken.log.reads == 0);
}

// 지연 자료는 처음 쓸 때 블록 경계에 맞춘 조각으로 한 번 읽고 소스를 닫는다.
TEST(TextLayout_DeferredFontFaceDataReadsOnce) {
    Scene scene(FontFaceData::ReadChunkBytes * 2 + 12345);
    scene.log.blockBytes = 64 * 1024;
    scene.log.firstBlockBytes = 64 * 1024 - 48;
    auto data = FontFaceData::TryCreateDeferred(scene.allocator, scene.Source());
    REQUIRE(data);
    CHECK(data.Value()->ByteCount() == scene.bytes.Size() && scene.log.reads == 0);
    auto loaded = data.Value()->Load();
    REQUIRE(loaded && loaded.Value().Size() == scene.bytes.Size());
    CHECK(scene.Matches(loaded.Value(), 0));
    CHECK(scene.log.reads == 3 && scene.log.readBytes == scene.bytes.Size());
    CHECK(scene.log.unalignedReads == 0);
    CHECK(scene.log.closes == 1 && scene.log.destroyed);

    // 다시 불러도, 닫은 뒤에도 같은 byte다.
    REQUIRE(data.Value()->Close());
    auto again = data.Value()->Load();
    CHECK(again && again.Value().Data() == loaded.Value().Data() && scene.log.reads == 3);
}

// 블록이 조각보다 크면 블록째 읽는다.
TEST(TextLayout_DeferredFontFaceDataHandlesLargeBlocks) {
    Scene scene(FontFaceData::ReadChunkBytes * 5);
    scene.log.blockBytes = FontFaceData::ReadChunkBytes * 2;
    auto data = FontFaceData::TryCreateDeferred(scene.allocator, scene.Source());
    REQUIRE(data);
    auto loaded = data.Value()->Load();
    REQUIRE(loaded);
    CHECK(scene.Matches(loaded.Value(), 0));
    CHECK(scene.log.reads == 3 && scene.log.unalignedReads == 0);
}

// 다시 시도할 수 있는 실패는 처음부터 다시 읽고, 그 밖의 실패는 기억하고 소스를 닫는다.
TEST(TextLayout_DeferredFontFaceDataRemembersPermanentFailures) {
    Scene retried(FontFaceData::ReadChunkBytes + 10);
    retried.log.failFrom = 2;
    retried.log.error = ErrorCode::Cancelled;
    auto data = FontFaceData::TryCreateDeferred(retried.allocator, retried.Source());
    REQUIRE(data);
    CHECK(data.Value()->Load().Error() == ErrorCode::Cancelled);
    CHECK(retried.log.closes == 0);
    auto loaded = data.Value()->Load();
    REQUIRE(loaded);
    CHECK(retried.Matches(loaded.Value(), 0) && retried.log.reads == 4);

    Scene failed(100);
    failed.log.failFrom = 1;
    failed.log.error = ErrorCode::CorruptData;
    auto broken = FontFaceData::TryCreateDeferred(failed.allocator, failed.Source());
    REQUIRE(broken);
    CHECK(broken.Value()->Load().Error() == ErrorCode::CorruptData);
    CHECK(broken.Value()->Load().Error() == ErrorCode::CorruptData);
    CHECK(failed.log.reads == 1 && failed.log.closes == 1);
    // 닫아도 원래 오류다.
    REQUIRE(broken.Value()->Close());
    CHECK(broken.Value()->Load().Error() == ErrorCode::CorruptData);

    // 읽기 전에 닫으면 ShuttingDown이다.
    Scene closed(100);
    auto early = FontFaceData::TryCreateDeferred(closed.allocator, closed.Source());
    REQUIRE(early && early.Value()->Close() && early.Value()->Close());
    CHECK(early.Value()->Load().Error() == ErrorCode::ShuttingDown);
    CHECK(closed.log.reads == 0 && closed.log.closes == 1 && closed.log.destroyed);
}

// 스트림은 부분만 덮는 블록을 cache에 두고, 가장 오래 쓰지 않은 블록부터 버린다.
TEST(TextLayout_FontStreamCachesBlocks) {
    Scene scene(1000);
    scene.log.blockBytes = 100;
    scene.log.firstBlockBytes = 60;
    auto data = scene.Stream(2);
    REQUIRE(data);
    CHECK(data->Kind() == text::FontFaceDataKind::Stream && scene.log.reads == 0);
    CHECK(data->Load().Error() == ErrorCode::Unsupported);

    CHECK(scene.ReadsBack(*data, 10, 4) && scene.log.reads == 1);
    CHECK(scene.ReadsBack(*data, 50, 10) && scene.log.reads == 1);
    // 두 블록에 걸친 읽기다. 새 블록만 읽는다.
    CHECK(scene.ReadsBack(*data, 55, 10) && scene.log.reads == 2);
    // 첫 블록을 다시 쓴 뒤 셋째를 읽으면 둘째가 빠진다.
    CHECK(scene.ReadsBack(*data, 0, 1) && scene.log.reads == 2);
    CHECK(scene.ReadsBack(*data, 200, 5) && scene.log.reads == 3);
    CHECK(scene.ReadsBack(*data, 5, 5) && scene.log.reads == 3);
    CHECK(scene.ReadsBack(*data, 100, 5) && scene.log.reads == 4);
    // 마지막 블록은 짧다.
    CHECK(scene.ReadsBack(*data, 990, 10) && scene.log.reads == 5);
    CHECK(scene.log.unalignedReads == 0);

    // 빈 읽기와 원본 밖이다. 소스를 부르지 않고 ReadError도 남기지 않는다.
    CHECK(scene.ReadsBack(*data, 1000, 0));
    uint8 two[2] = {};
    CHECK(data->Read(999, two).Error() == ErrorCode::InvalidArgument);
    CHECK(data->Read(1001, Span<uint8>()).Error() == ErrorCode::InvalidArgument);
    CHECK(data->ReadError() == ErrorCode::None && scene.log.reads == 5);
}

// 통째로 덮는 이웃 블록은 한 번에 바로 읽고 cache에 넣지 않는다. cache에 있는 블록은 다시 읽지
// 않는다.
TEST(TextLayout_FontStreamReadsWholeBlocksDirectly) {
    Scene scene(1000);
    scene.log.blockBytes = 100;
    auto data = scene.Stream(2);
    REQUIRE(data);
    // 앞뒤 부분 블록 둘과 가운데 여섯 블록이다.
    CHECK(scene.ReadsBack(*data, 50, 700));
    CHECK(scene.log.reads == 3 && scene.log.readBytes == 800);
    CHECK(scene.ReadsBack(*data, 10, 10) && scene.ReadsBack(*data, 760, 10));
    CHECK(scene.log.reads == 3);
    CHECK(scene.ReadsBack(*data, 100, 100) && scene.log.reads == 4);

    // cache에 든 0·7번 블록 앞에서 묶음이 끊긴다.
    CHECK(scene.ReadsBack(*data, 0, 1000));
    CHECK(scene.log.reads == 6 && scene.log.unalignedReads == 0);

    // 묶음은 약 1 MiB까지다.
    Scene large(FontFaceData::ReadChunkBytes * 3);
    large.log.blockBytes = FontFaceData::ReadChunkBytes / 4;
    auto streamed = large.Stream(1);
    REQUIRE(streamed);
    CHECK(large.ReadsBack(*streamed, 0, large.bytes.Size()) && large.log.reads == 3);
}

// 읽기 오류는 다음 BeginReads까지 남고, 그동안 소스를 부르지 않는다. 실패한 블록은 cache에 남지
// 않는다.
TEST(TextLayout_FontStreamKeepsTheFirstError) {
    Scene scene(1000);
    scene.log.blockBytes = 100;
    auto data = scene.Stream(1);
    REQUIRE(data && data->BeginReads());
    CHECK(scene.ReadsBack(*data, 0, 10));
    scene.log.failFrom = 2;
    uint8 ten[10] = {};
    CHECK(data->Read(150, ten).Error() == ErrorCode::IoError);
    scene.log.error = ErrorCode::CorruptData;
    CHECK(data->Read(0, ten).Error() == ErrorCode::IoError);
    CHECK(data->ReadError() == ErrorCode::IoError && scene.log.reads == 2);

    REQUIRE(data->BeginReads());
    CHECK(data->ReadError() == ErrorCode::None);
    CHECK(scene.ReadsBack(*data, 150, 10) && scene.log.reads == 3);
    CHECK(scene.ReadsBack(*data, 0, 10) && scene.log.reads == 4);

    // 닫으면 cache에 있던 블록도 읽지 못한다.
    REQUIRE(data->Close() && data->Close());
    CHECK(scene.log.closes == 1 && scene.log.destroyed);
    CHECK(data->Read(0, ten).Error() == ErrorCode::ShuttingDown);
    CHECK(data->BeginReads().Error() == ErrorCode::ShuttingDown);
}

// 버퍼를 얻지 못한 읽기는 기억하지 않는다. 소스도 닫지 않고 다음에 다시 읽는다.
TEST(TextLayout_FontFaceDataRetriesAfterAllocationFailures) {
    Scene scene(1000);
    scene.log.blockBytes = 100;
    test::NFailAllocator allocator(scene.allocator);
    auto deferred = FontFaceData::TryCreateDeferred(allocator, scene.Source());
    REQUIRE(deferred);
    allocator.FailFromAttempt(1);
    CHECK(deferred.Value()->Load().Error() == ErrorCode::OutOfMemory);
    CHECK(scene.log.reads == 0 && scene.log.closes == 0);
    allocator.DisableFailure();
    auto loaded = deferred.Value()->Load();
    REQUIRE(loaded);
    CHECK(scene.Matches(loaded.Value(), 0));

    Scene other(1000);
    other.log.blockBytes = 100;
    auto stream = FontFaceData::TryCreateStream(allocator, other.Source(), 2);
    REQUIRE(stream && stream.Value()->BeginReads());
    uint8 ten[10] = {};
    // 칸 목록과 블록 버퍼의 할당이 차례로 실패한다.
    for (uint64 attempt = 1; attempt <= 2; ++attempt) {
        allocator.FailOnAttempt(attempt);
        CHECK(stream.Value()->Read(150, ten).Error() == ErrorCode::OutOfMemory);
        CHECK(stream.Value()->ReadError() == ErrorCode::OutOfMemory);
        allocator.DisableFailure();
        REQUIRE(stream.Value()->BeginReads());
    }

    CHECK(other.log.reads == 0);
    CHECK(other.ReadsBack(*stream.Value(), 150, 10) && other.log.reads == 1);
}

// 소스를 쥔 자료는 만든 스레드에서만 읽고 닫는다.
TEST(TextLayout_FontFaceDataRejectsOtherThreads) {
    Scene scene(100);
    Scene other(100);
    auto stream = scene.Stream(1);
    auto deferred = FontFaceData::TryCreateDeferred(other.allocator, other.Source());
    REQUIRE(stream && deferred);
    struct Attempt {
        FontFaceData& stream;
        FontFaceData& deferred;
        ErrorCode began = ErrorCode::None;
        ErrorCode read = ErrorCode::None;
        ErrorCode closed = ErrorCode::None;
        ErrorCode loaded = ErrorCode::None;
    };
    Attempt attempt{*stream, *deferred.Value()};
    platform::Thread thread;
    REQUIRE(thread.Start(
                [](void* context) noexcept {
                    auto& active = *static_cast<Attempt*>(context);
                    uint8 one[1] = {};
                    active.began = active.stream.BeginReads().Error();
                    active.read = active.stream.Read(0, one).Error();
                    active.closed = active.stream.Close().Error();
                    active.loaded = active.deferred.Load().Error();
                },
                &attempt) == platform::ThreadStatus::Success);
    CHECK(thread.Join() == platform::ThreadStatus::Success);
    CHECK(attempt.began == ErrorCode::WrongThread && attempt.read == ErrorCode::WrongThread);
    CHECK(attempt.closed == ErrorCode::WrongThread && attempt.loaded == ErrorCode::WrongThread);
    CHECK(scene.log.reads == 0 && scene.log.closes == 0 && other.log.reads == 0);
    CHECK(scene.ReadsBack(*stream, 0, 10) && deferred.Value()->Load());
}

} // namespace font_face_data_tests_file
