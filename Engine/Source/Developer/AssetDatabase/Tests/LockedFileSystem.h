#pragma once

#include <Base/Compiler.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/UniquePtr.h>
#include <Platform/Atomics.h>
#include <Platform/Clock.h>
#include <Platform/File.h>
#include <Platform/Sync.h>

// 다른 파일 시스템(보통 MemoryFileSystem)의 모든 호출을 잠금 하나로 줄 세우는 감싸개다(여러 스레드
// 시험 — Docs/Design/AssetSystem 22.4.2 9 AS5f3b). 연 handle도 감싸 handle 호출도 같은 잠금
// 안에서 한다. 같은 스레드의 재진입(EnumerateDirectory visitor 안 호출)은 받는다. 감싼 handle은
// 풀에서 빌린다(풀은 allocator로 자란다 — allocator는 여러 스레드를 받아야 한다).
namespace rocks::asset_database_test {

// 감싼 handle 풀이 자라지 못했을 때의 상태다.
constexpr platform::FileStatus LockedHandleExhausted{platform::FileCode::SystemError, 11};

class LockedFileSystem final : public platform::FileSystem {
public:
    LockedFileSystem(Allocator& allocator, platform::FileSystem& inner) noexcept
        : allocator_(allocator), inner_(inner), handles_(allocator) {
    }

    LockedFileSystem(const LockedFileSystem&) = delete;
    LockedFileSystem& operator=(const LockedFileSystem&) = delete;

    platform::FileStatus Open(const char* path, usize pathBytes, platform::FileOpenMode mode,
                              platform::FileHandle*& out) noexcept override {
        Scope scope(*this);
        platform::FileHandle* opened = nullptr;
        const platform::FileStatus status = inner_.Open(path, pathBytes, mode, opened);
        if (!status) {
            return status;
        }

        Handle* handle = Borrow();
        if (handle == nullptr) {
            (void)opened->Close();
            opened->Destroy();
            return LockedHandleExhausted;
        }

        handle->Attach(*opened);
        out = handle;
        return status;
    }

    platform::FileStatus FileExists(const char* path, usize pathBytes,
                                    bool& exists) noexcept override {
        Scope scope(*this);
        return inner_.FileExists(path, pathBytes, exists);
    }

    platform::FileStatus Delete(const char* path, usize pathBytes) noexcept override {
        Scope scope(*this);
        return inner_.Delete(path, pathBytes);
    }

    platform::FileStatus Stat(const char* path, usize pathBytes,
                              platform::FileInfo& info) noexcept override {
        Scope scope(*this);
        return inner_.Stat(path, pathBytes, info);
    }

    platform::FileStatus DirectoryExists(const char* path, usize pathBytes,
                                         bool& exists) noexcept override {
        Scope scope(*this);
        return inner_.DirectoryExists(path, pathBytes, exists);
    }

    platform::FileStatus MakeDirectory(const char* path, usize pathBytes) noexcept override {
        Scope scope(*this);
        return inner_.MakeDirectory(path, pathBytes);
    }

    platform::FileStatus DeleteDirectory(const char* path, usize pathBytes) noexcept override {
        Scope scope(*this);
        return inner_.DeleteDirectory(path, pathBytes);
    }

    platform::FileStatus EnumerateDirectory(const char* path, usize pathBytes,
                                            platform::DirectoryVisitor visitor,
                                            void* context) noexcept override {
        Scope scope(*this);
        return inner_.EnumerateDirectory(path, pathBytes, visitor, context);
    }

    platform::FileStatus Move(const char* from, usize fromBytes, const char* to, usize toBytes,
                              bool replaceExisting) noexcept override {
        Scope scope(*this);
        return inner_.Move(from, fromBytes, to, toBytes, replaceExisting);
    }

    platform::FileStatus Copy(const char* from, usize fromBytes, const char* to, usize toBytes,
                              bool replaceExisting) noexcept override {
        Scope scope(*this);
        return inner_.Copy(from, fromBytes, to, toBytes, replaceExisting);
    }

    platform::FileStatus Replace(const char* from, usize fromBytes, const char* to,
                                 usize toBytes) noexcept override {
        Scope scope(*this);
        return inner_.Replace(from, fromBytes, to, toBytes);
    }

    platform::FileStatus SetModifiedTime(const char* path, usize pathBytes,
                                         int64 modifiedTicks) noexcept override {
        Scope scope(*this);
        return inner_.SetModifiedTime(path, pathBytes, modifiedTicks);
    }

    platform::FileStatus SyncDirectory(const char* path, usize pathBytes) noexcept override {
        Scope scope(*this);
        return inner_.SyncDirectory(path, pathBytes);
    }

private:
    // 잠금 안에 있는 동안의 범위다(같은 스레드 재진입은 깊이만 센다).
    class Scope {
    public:
        explicit Scope(LockedFileSystem& files) noexcept : files_(files) {
            files_.Enter();
        }

        ~Scope() {
            files_.Leave();
        }

        Scope(const Scope&) = delete;
        Scope& operator=(const Scope&) = delete;

    private:
        LockedFileSystem& files_;
    };

    // 감싼 handle이다(풀 칸 — Destroy가 칸을 돌려준다).
    class Handle final : public platform::FileHandle {
    public:
        explicit Handle(LockedFileSystem& files) noexcept : files_(files) {
        }

        void Attach(platform::FileHandle& inner) noexcept {
            inner_ = &inner;
            inUse = true;
        }

        platform::FileTransfer Read(void* destination, usize bytes) noexcept override {
            Scope scope(files_);
            return inner_->Read(destination, bytes);
        }

        platform::FileTransfer Write(const void* source, usize bytes) noexcept override {
            Scope scope(files_);
            return inner_->Write(source, bytes);
        }

        platform::FileStatus Seek(int64 offset, platform::FileSeekOrigin origin,
                                  uint64& position) noexcept override {
            Scope scope(files_);
            return inner_->Seek(offset, origin, position);
        }

        platform::FileStatus Size(uint64& bytes) noexcept override {
            Scope scope(files_);
            return inner_->Size(bytes);
        }

        platform::FileStatus Flush() noexcept override {
            Scope scope(files_);
            return inner_->Flush();
        }

        platform::FileStatus Close() noexcept override {
            Scope scope(files_);
            return inner_->Close();
        }

        void Destroy() noexcept override {
            Scope scope(files_);
            inner_->Destroy();
            inner_ = nullptr;
            inUse = false;
        }

        bool inUse = false;

    private:
        LockedFileSystem& files_;
        platform::FileHandle* inner_ = nullptr;
    };

    // 잠금을 잡는다(같은 스레드면 깊이만 올린다).
    void Enter() noexcept ROCKS_NO_THREAD_SAFETY_ANALYSIS {
        const uint64 self = platform::CurrentThreadId();
        if (owner_.Load<platform::MemoryOrder::Acquire>() == self) {
            ++depth_;
            return;
        }

        gate_.Lock();
        owner_.Store<platform::MemoryOrder::Release>(self);
        depth_ = 1;
    }

    void Leave() noexcept ROCKS_NO_THREAD_SAFETY_ANALYSIS {
        --depth_;
        if (depth_ != 0) {
            return;
        }

        owner_.Store<platform::MemoryOrder::Release>(0);
        gate_.Unlock();
    }

    // 빈 handle 칸을 빌린다(없으면 풀을 늘린다 — 실패하면 null). 잠금 안에서 부른다.
    Handle* Borrow() noexcept {
        for (UniquePtr<Handle>& pooled : handles_) {
            if (!pooled->inUse) {
                return pooled.Get();
            }
        }

        auto made = UniquePtr<Handle>::TryMake(allocator_, *this);
        if (!made || !handles_.TryPushBack(rocks::Move(made.Value()))) {
            return nullptr;
        }

        return handles_[handles_.Size() - 1].Get();
    }

    Allocator& allocator_;
    platform::FileSystem& inner_;
    platform::Mutex gate_;
    platform::Atomic<uint64> owner_{0};
    usize depth_ = 0;
    Array<UniquePtr<Handle>> handles_;
};

} // namespace rocks::asset_database_test
