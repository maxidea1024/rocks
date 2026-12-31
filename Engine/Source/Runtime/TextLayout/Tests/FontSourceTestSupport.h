#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Platform/Thread.h>
#include <TextLayout/FontFaceData.h>
#include <TextLayout/FontFaceSource.h>
#include <string.h>

// 읽기를 세고 원하는 자리에서 실패하는 글꼴 소스다(Docs/Design/Font 13.8절 B).
namespace rocks::textlayouttest {

// 소스 밖에 두는 설정과 기록이다. 소스보다 오래 산다.
struct FontSourceLog {
    // 블록 크기와 첫 블록의 크기다. 첫 블록이 짧은 것은 파일 헤더 뒤에서 시작하는 bulk와 같다(0이면
    // 다른 블록과 같다).
    uint64 blockBytes = 64;
    uint64 firstBlockBytes = 0;
    // failFrom번째 읽기(1부터, 0이면 없음)부터 failCount번 error로 실패한다.
    uint64 failFrom = 0;
    uint64 failCount = 1;
    ErrorCode error = ErrorCode::IoError;
    // 참이면 Block이 원본 밖의 범위를 준다.
    bool badBlocks = false;

    uint64 reads = 0;
    uint64 readBytes = 0;
    // 블록 중간에서 시작하거나 끝난 읽기 수다(원본 끝에서 끝난 것은 뺀다).
    uint64 unalignedReads = 0;
    uint64 closes = 0;
    bool destroyed = false;
};

class LoggedFontSource final : public text::FontFaceSource {
public:
    // bytes와 log는 이 소스보다 오래 산다.
    LoggedFontSource(Span<const uint8> bytes, FontSourceLog& log) noexcept
        : bytes_(bytes), log_(log) {
    }

    ~LoggedFontSource() override {
        log_.destroyed = true;
    }

    static UniquePtr<text::FontFaceSource> Make(Allocator& allocator, Span<const uint8> bytes,
                                                FontSourceLog& log) noexcept {
        auto made = UniquePtr<LoggedFontSource>::TryMake(allocator, bytes, log);
        return made ? UniquePtr<text::FontFaceSource>(Move(made.Value()))
                    : UniquePtr<text::FontFaceSource>();
    }

    uint64 Bytes() const noexcept override {
        return bytes_.Size();
    }

    text::FontByteRange Block(uint64 offset) const noexcept override {
        if (log_.badBlocks) {
            return {offset, bytes_.Size() - offset + 1};
        }

        const uint64 first = log_.firstBlockBytes != 0 ? log_.firstBlockBytes : log_.blockBytes;
        const uint64 begin =
            offset < first ? 0 : first + (offset - first) / log_.blockBytes * log_.blockBytes;
        const uint64 end = offset < first ? first : begin + log_.blockBytes;
        return {begin, (end < bytes_.Size() ? end : bytes_.Size()) - begin};
    }

    Result<void> Read(uint64 offset, Span<uint8> destination) noexcept override {
        if (log_.closes != 0) {
            return Result<void>::Failure(ErrorCode::ShuttingDown);
        }

        ++log_.reads;
        const uint64 end = offset + destination.Size();
        if (Block(offset).offset != offset || (end != bytes_.Size() && Block(end).offset != end)) {
            ++log_.unalignedReads;
        }

        if (log_.failFrom != 0 && log_.reads >= log_.failFrom &&
            log_.reads - log_.failFrom < log_.failCount) {
            return Result<void>::Failure(log_.error);
        }

        log_.readBytes += destination.Size();
        memcpy(destination.Data(), bytes_.Data() + offset, destination.Size());
        return Result<void>::Success();
    }

    void Close() noexcept override {
        ++log_.closes;
    }

private:
    Span<const uint8> bytes_;
    FontSourceLog& log_;
};

// 부탁받은 읽기를 쌓아 두고 시험이 정한 차례와 결과로 끝내는 소스의 상태다. 소스보다 오래 산다.
struct FontReadGate {
    static constexpr usize MaxReads = 8;

    struct Held {
        uint64 offset = 0;
        Span<uint8> destination;
        text::FontReadDone done = nullptr;
        void* context = nullptr;
    };

    explicit FontReadGate(Span<const uint8> source) noexcept : bytes(source) {
    }

    // index번째로 쌓인 읽기를 끝낸다.
    void Complete(usize index, ErrorCode error = ErrorCode::None) noexcept {
        const Held read = held[index];
        for (usize next = index + 1; next < count; ++next) {
            held[next - 1] = held[next];
        }

        --count;
        if (error == ErrorCode::None) {
            memcpy(read.destination.Data(), bytes.Data() + read.offset, read.destination.Size());
        }

        read.done(read.context, error);
    }

    // 쌓인 읽기를 먼저 부탁한 것부터 모두 끝낸다.
    void CompleteAll(ErrorCode error = ErrorCode::None) noexcept {
        while (count != 0) {
            Complete(0, error);
        }
    }

    Span<const uint8> bytes;
    Held held[MaxReads];
    usize count = 0;
    // 부탁받은 읽기 수와 닫힌 횟수다.
    uint32 begun = 0;
    uint32 closes = 0;
    bool destroyed = false;
    // 0이 아니면 이 번째 부탁(1부터)을 refusal로 거절한다.
    uint32 refuseAt = 0;
    ErrorCode refusal = ErrorCode::OutOfMemory;
};

class GatedFontSource final : public text::FontFaceSource {
public:
    explicit GatedFontSource(FontReadGate& gate) noexcept : gate_(gate) {
    }

    ~GatedFontSource() override {
        gate_.destroyed = true;
    }

    static SharedPtr<const text::FontFaceData> MakeDeferred(Allocator& allocator,
                                                            FontReadGate& gate) noexcept {
        auto source = UniquePtr<GatedFontSource>::TryMake(allocator, gate);
        if (!source) {
            return {};
        }

        auto data = text::FontFaceData::TryCreateDeferred(allocator, Move(source.Value()));
        return data ? SharedPtr<const text::FontFaceData>(Move(data.Value()))
                    : SharedPtr<const text::FontFaceData>();
    }

    uint64 Bytes() const noexcept override {
        return gate_.bytes.Size();
    }

    text::FontByteRange Block(uint64 offset) const noexcept override {
        return {offset, 1};
    }

    // 기다리지 않는 읽기만 본다.
    Result<void> Read(uint64, Span<uint8>) noexcept override {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    Result<void> BeginRead(uint64 offset, Span<uint8> destination, text::FontReadDone done,
                           void* context) noexcept override {
        ++gate_.begun;
        if (gate_.begun == gate_.refuseAt || gate_.count == FontReadGate::MaxReads) {
            return Result<void>::Failure(gate_.refusal);
        }

        gate_.held[gate_.count++] = {offset, destination, done, context};
        return Result<void>::Success();
    }

    void Close() noexcept override {
        ++gate_.closes;
        gate_.CompleteAll(ErrorCode::Cancelled);
    }

private:
    FontReadGate& gate_;
};

} // namespace rocks::textlayouttest
