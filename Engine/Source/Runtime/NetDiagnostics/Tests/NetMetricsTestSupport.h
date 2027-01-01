#pragma once

#include <Base/Compiler.h>
#include <Config/Tests/ConfigTestSupport.h>
#include <Core/FileRead.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/Json.h>
#include <Core/Text/StringBuilder.h>
#include <NetBase/NetMemory.h>
#include <Platform/File.h>
#include <Platform/Sync.h>
#include <Platform/Thread.h>

namespace rocks::net::test::metrics {

// CPU가 꽉 찬 기계에서는 멀쩡한 스레드도 몇 초씩 돌지 못한다. 그것을 멈춘 것으로 보지 않는다.
inline constexpr uint32 PatientMs = 60'000;

// 파일의 줄들이다. JSON이 아닌 줄은 broken으로 센다.
struct Lines {
    explicit Lines(StringView path) noexcept {
        Array<uint8> bytes(NetAllocator());
        bool existed = false;
        REQUIRE(
            ReadWholeFile(platform::PhysicalFileSystem(), path, usize{1} << 24, bytes, existed));
        usize begin = 0;
        for (usize index = 0; index < bytes.Size(); ++index) {
            if (bytes[index] == '\n') {
                Add(StringView(reinterpret_cast<const char*>(bytes.Data()) + begin, index - begin));
                begin = index + 1;
            }
        }

        // 끝나지 않은 줄이다.
        broken += begin != bytes.Size() ? 1 : 0;
    }

    void Add(StringView line) noexcept {
        auto made = UniquePtr<JsonDocument>::TryMake(NetAllocator(), NetAllocator());
        REQUIRE(made);
        if (!made.Value()->Parse(line).Succeeded()) {
            ++broken;
            return;
        }

        longest = line.ByteCount() + 1 > longest ? line.ByteCount() + 1 : longest;
        REQUIRE(documents.TryPushBack(Move(made.Value())));
    }

    usize Count() const noexcept {
        return documents.Size();
    }

    JsonValue At(usize index) const noexcept {
        return documents[index]->Root();
    }

    // "tick.network_ms.p99"처럼 찾는다. 없으면 유효하지 않은 값이다.
    JsonValue Find(usize index, StringView path) const noexcept {
        JsonValue value = At(index);
        usize begin = 0;
        for (usize end = 0; end <= path.ByteCount() && value.IsValid(); ++end) {
            if (end == path.ByteCount() || path.Data()[end] == '.') {
                value = value.Find(StringView(path.Data() + begin, end - begin));
                begin = end + 1;
            }
        }

        return value;
    }

    bool Has(usize index, StringView path) const noexcept {
        return Find(index, path).IsValid();
    }

    double Number(usize index, StringView path) const noexcept {
        const JsonValue value = Find(index, path);
        if (!value.IsValid()) {
            printf("line %u lacks %.*s\n", static_cast<unsigned>(index),
                   static_cast<int>(path.ByteCount()), path.Data());
            CHECK(value.IsValid());
            return MissingNumber;
        }

        auto number = value.TryGetDouble();
        CHECK(number);
        return number ? number.Value() : MissingNumber;
    }

    double Sum(StringView path) const noexcept {
        double sum = 0.0;
        for (usize index = 0; index < Count(); ++index) {
            sum += Number(index, path);
        }

        return sum;
    }

    // 없는 칸을 읽으면 CHECK가 실패하고 이 값이 나온다. 맞는 값과 우연히 같지 않게 크다.
    static constexpr double MissingNumber = -1e18;

    Array<UniquePtr<JsonDocument>> documents{NetAllocator()};
    usize longest = 0;
    uint32 broken = 0;
};

// OS의 파일에 넘기되, 시키면 여는 스레드를 붙잡거나 쓰기를 반만 하고 실패한다.
class GateFiles final : public platform::FileSystem {
public:
    platform::FileStatus Open(const char* path, usize bytes, platform::FileOpenMode mode,
                              platform::FileHandle*& out) noexcept override {
        {
            platform::LockGuard guard(mutex_);
            ++opens_;
            lastOpened_.Clear();
            (void)lastOpened_.TryAppend(StringView(path, bytes));
            changed_.NotifyAll();
            while (isShut_ && passes_ == 0) {
                (void)changed_.Wait(mutex_);
            }

            passes_ -= isShut_ ? 1 : 0;

            if (failures_ != 0) {
                --failures_;
                return {platform::FileCode::AccessDenied, 5};
            }
        }

        platform::FileHandle* inner = nullptr;
        const platform::FileStatus opened = physical_.Open(path, bytes, mode, inner);
        if (opened) {
            // 한 번에 하나만 열린다.
            handle_.inner = inner;
            handle_.owner = this;
            out = &handle_;
        }

        return opened;
    }

    platform::FileStatus FileExists(const char* path, usize bytes, bool& exists) noexcept override {
        return physical_.FileExists(path, bytes, exists);
    }

    platform::FileStatus Delete(const char* path, usize bytes) noexcept override {
        return physical_.Delete(path, bytes);
    }

    platform::FileStatus Stat(const char* path, usize bytes,
                              platform::FileInfo& info) noexcept override {
        return physical_.Stat(path, bytes, info);
    }

    platform::FileStatus Replace(const char* from, usize fromBytes, const char* to,
                                 usize toBytes) noexcept override {
        {
            platform::LockGuard guard(mutex_);
            if (replaceFailures_ != 0) {
                --replaceFailures_;
                return {platform::FileCode::Busy, 32};
            }
        }

        const platform::FileStatus replaced = physical_.Replace(from, fromBytes, to, toBytes);
        platform::LockGuard guard(mutex_);
        ++replaces_;
        changed_.NotifyAll();
        return replaced;
    }

    platform::FileStatus MakeDirectory(const char* path, usize bytes) noexcept override {
        return physical_.MakeDirectory(path, bytes);
    }

    void Shut() noexcept {
        platform::LockGuard guard(mutex_);
        isShut_ = true;
    }

    // 닫아 둔 채로 여는 것 하나만 지나가게 한다.
    void PassOne() noexcept {
        platform::LockGuard guard(mutex_);
        ++passes_;
        changed_.NotifyAll();
    }

    // 마지막으로 열려고 한 경로가 begin으로 시작하는지다.
    bool HasOpened(StringView begin) noexcept {
        platform::LockGuard guard(mutex_);
        return lastOpened_.View().StartsWith(begin);
    }

    void Release() noexcept {
        platform::LockGuard guard(mutex_);
        isShut_ = false;
        changed_.NotifyAll();
    }

    // 다음 여는 것 count번이 실패한다.
    void FailOpens(uint32 count) noexcept {
        platform::LockGuard guard(mutex_);
        failures_ = count;
    }

    // 다음 바꿔 놓기 count번이 실패한다.
    void FailReplaces(uint32 count) noexcept {
        platform::LockGuard guard(mutex_);
        replaceFailures_ = count;
    }

    // 파일을 모두 count번 바꿔 놓을 때까지 기다린다.
    void WaitForReplaces(uint32 count) noexcept {
        platform::LockGuard guard(mutex_);
        while (replaces_ < count) {
            (void)changed_.Wait(mutex_);
        }
    }

    // 다음 쓰기 하나가 반만 쓰고 실패한다.
    void BreakWrite() noexcept {
        platform::LockGuard guard(mutex_);
        breaksWrite_ = true;
    }

    // 스레드가 여는 자리에 모두 count번 올 때까지 기다린다.
    void WaitForOpens(uint32 count) noexcept {
        platform::LockGuard guard(mutex_);
        while (opens_ < count) {
            (void)changed_.Wait(mutex_);
        }
    }

    // 지금까지 여는 자리에 온 수다.
    uint32 Opens() noexcept {
        platform::LockGuard guard(mutex_);
        return opens_;
    }

    // 파일을 모두 count번 닫을 때까지 기다린다.
    void WaitForClosed(uint32 count) noexcept {
        platform::LockGuard guard(mutex_);
        while (closes_ < count) {
            (void)changed_.Wait(mutex_);
        }
    }

private:
    struct Handle final : public platform::FileHandle {
        platform::FileTransfer Read(void* destination, usize bytes) noexcept override {
            return inner->Read(destination, bytes);
        }

        platform::FileTransfer Write(const void* source, usize bytes) noexcept override {
            if (!owner->TakeBreak()) {
                return inner->Write(source, bytes);
            }

            platform::FileTransfer half = inner->Write(source, bytes / 2);
            half.status = {platform::FileCode::SystemError, 1};
            return half;
        }

        platform::FileStatus Seek(int64 offset, platform::FileSeekOrigin origin,
                                  uint64& position) noexcept override {
            return inner->Seek(offset, origin, position);
        }

        platform::FileStatus Size(uint64& bytes) noexcept override {
            return inner->Size(bytes);
        }

        platform::FileStatus Flush() noexcept override {
            return inner->Flush();
        }

        platform::FileStatus Close() noexcept override {
            const platform::FileStatus closed = inner->Close();
            owner->NoteClosed();
            return closed;
        }

        void Destroy() noexcept override {
            inner->Destroy();
        }

        platform::FileHandle* inner = nullptr;
        GateFiles* owner = nullptr;
    };

    void NoteClosed() noexcept {
        platform::LockGuard guard(mutex_);
        ++closes_;
        changed_.NotifyAll();
    }

    bool TakeBreak() noexcept {
        platform::LockGuard guard(mutex_);
        const bool breaks = breaksWrite_;
        breaksWrite_ = false;
        return breaks;
    }

    platform::FileSystem& physical_ = platform::PhysicalFileSystem();
    platform::Mutex mutex_;
    platform::ConditionVariable changed_;
    Handle handle_;
    StringBuilder<> lastOpened_ ROCKS_GUARDED_BY(mutex_){NetAllocator()};
    uint32 opens_ ROCKS_GUARDED_BY(mutex_) = 0;
    uint32 passes_ ROCKS_GUARDED_BY(mutex_) = 0;
    uint32 closes_ ROCKS_GUARDED_BY(mutex_) = 0;
    uint32 failures_ ROCKS_GUARDED_BY(mutex_) = 0;
    uint32 replaces_ ROCKS_GUARDED_BY(mutex_) = 0;
    uint32 replaceFailures_ ROCKS_GUARDED_BY(mutex_) = 0;
    bool isShut_ ROCKS_GUARDED_BY(mutex_) = false;
    bool breaksWrite_ ROCKS_GUARDED_BY(mutex_) = false;
};

} // namespace rocks::net::test::metrics
