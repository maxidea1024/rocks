#pragma once

#include <Core/Containers/Array.h>
#include <Platform/File.h>
#include <string.h>

// ScriptProgram 시험의 메모리 파일 핸들이다(Docs/Design/ScriptRuntime/34-EI6e.ko.md 32.92절 EI6e2
// 상세 — 읽기 전용). 열 때 내용을 복사한다(열린 뒤 파일이 바뀌어도 이 핸들은 연 때의 byte다).
namespace rocks::test::script_game {

class ProgramTestHandle final : public platform::FileHandle {
public:
    explicit ProgramTestHandle(Allocator& allocator) noexcept : content_(allocator) {
    }

    // content를 복사해 연다. size는 Size가 돌려줄 크기다(큰 파일 모사 — content보다 클 수 있다).
    bool Reset(Span<const uint8> content, uint64 size) noexcept {
        content_.Clear();
        if (!content_.TryResize(content.Size())) {
            return false;
        }

        if (!content.IsEmpty()) {
            memcpy(content_.Data(), content.Data(), content.Size());
        }

        size_ = size;
        position_ = 0;
        inUse = true;
        return true;
    }

    platform::FileTransfer Read(void* destination, usize bytes) noexcept override {
        const usize left = position_ < content_.Size() ? content_.Size() - position_ : 0;
        const usize count = bytes < left ? bytes : left;
        if (count != 0) {
            memcpy(destination, content_.Data() + position_, count);
        }

        position_ += count;
        return {platform::FileStatus{}, count};
    }

    platform::FileTransfer Write(const void*, usize) noexcept override {
        return {platform::FileStatus{platform::FileCode::AccessDenied, 0}, 0};
    }

    platform::FileStatus Seek(int64 offset, platform::FileSeekOrigin origin,
                              uint64& position) noexcept override {
        const int64 base = origin == platform::FileSeekOrigin::Begin
                               ? 0
                               : (origin == platform::FileSeekOrigin::Current
                                      ? static_cast<int64>(position_)
                                      : static_cast<int64>(content_.Size()));
        position_ = static_cast<usize>(base + offset);
        position = position_;
        return {};
    }

    platform::FileStatus Size(uint64& bytes) noexcept override {
        bytes = size_;
        return {};
    }

    platform::FileStatus Close() noexcept override {
        return {};
    }

    // File이 닫히면 풀로 돌아간다.
    void Destroy() noexcept override {
        inUse = false;
    }

    bool inUse = false;

private:
    Array<uint8> content_;
    uint64 size_ = 0;
    usize position_ = 0;
};

} // namespace rocks::test::script_game
