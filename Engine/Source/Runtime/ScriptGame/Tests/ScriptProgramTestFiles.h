#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Platform/File.h>
#include <ScriptGame/Tests/ScriptProgramTestHandle.h>

// ScriptProgram 시험의 메모리 파일 시스템이다(Docs/Design/ScriptRuntime/34-EI6e.ko.md 32.92절 EI6e2
// 상세 — 읽기 전용, 경로의 '\\'는 '/'로 본다). 열기 gate: gateAfter 파일을 연 뒤 gateTarget 파일의
// 내용을 gateContent로 바꾸거나(gateRemove면) 지운다 — 목록을 읽은 뒤 모듈 파일이 바뀐 장면이다.
namespace rocks::test::script_game {

class ProgramTestFiles final : public platform::FileSystem {
public:
    explicit ProgramTestFiles(Allocator& allocator) noexcept
        : gateAfter(allocator), gateTarget(allocator), gateContent(allocator),
          allocator_(allocator), entries_(allocator), handles_(allocator) {
    }

    // path에 content를 둔다(있으면 바꾼다). size는 Size가 돌려줄 크기다(0이면 content 크기).
    bool Put(StringView path, Span<const uint8> content, uint64 size = 0) noexcept {
        Entry* entry = Find(path);
        if (entry == nullptr) {
            Entry made(allocator_);
            if (!made.path.TryAssign(path) || !entries_.TryPushBack(rocks::Move(made))) {
                return false;
            }

            entry = &entries_[entries_.Size() - 1];
        }

        entry->content.Clear();
        if (!entry->content.TryResize(content.Size())) {
            return false;
        }

        for (usize at = 0; at < content.Size(); ++at) {
            entry->content[at] = content[at];
        }

        entry->size = size != 0 ? size : content.Size();
        return true;
    }

    bool PutText(StringView path, StringView text, uint64 size = 0) noexcept {
        return Put(path,
                   Span<const uint8>(reinterpret_cast<const uint8*>(text.Data()), text.ByteCount()),
                   size);
    }

    bool Remove(StringView path) noexcept {
        for (usize at = 0; at < entries_.Size(); ++at) {
            if (Same(entries_[at].path.View(), path)) {
                return entries_.TryRemoveAt(at).IsOk();
            }
        }

        return false;
    }

    platform::FileStatus Open(const char* path, usize pathBytes, platform::FileOpenMode mode,
                              platform::FileHandle*& out) noexcept override {
        out = nullptr;
        if (mode != platform::FileOpenMode::ReadExisting) {
            return {platform::FileCode::AccessDenied, 0};
        }

        const StringView view(path, pathBytes);
        const Entry* entry = Find(view);
        if (entry == nullptr) {
            return {platform::FileCode::NotFound, 2};
        }

        ProgramTestHandle* handle = nullptr;
        for (UniquePtr<ProgramTestHandle>& pooled : handles_) {
            handle = handle == nullptr && !pooled->inUse ? pooled.Get() : handle;
        }

        if (handle == nullptr) {
            auto made = UniquePtr<ProgramTestHandle>::TryMake(allocator_, allocator_);
            if (!made || !handles_.TryPushBack(rocks::Move(made.Value()))) {
                return {platform::FileCode::OutOfMemory, 0};
            }

            handle = handles_[handles_.Size() - 1].Get();
        }

        if (!handle->Reset(entry->content.View(), entry->size)) {
            return {platform::FileCode::OutOfMemory, 0};
        }

        out = handle;
        ++opens;
        if (!gateAfter.IsEmpty() && Same(view, gateAfter.View())) {
            gateAfter.Clear();
            const bool applied =
                gateRemove ? Remove(gateTarget.View()) : Put(gateTarget.View(), gateContent.View());
            gateApplied = applied;
        }

        return {};
    }

    platform::FileStatus FileExists(const char* path, usize pathBytes,
                                    bool& exists) noexcept override {
        exists = Find(StringView(path, pathBytes)) != nullptr;
        return {};
    }

    platform::FileStatus Delete(const char* path, usize pathBytes) noexcept override {
        return Remove(StringView(path, pathBytes))
                   ? platform::FileStatus{}
                   : platform::FileStatus{platform::FileCode::NotFound, 2};
    }

    uint32 opens = 0;
    String gateAfter;
    String gateTarget;
    Array<uint8> gateContent;
    bool gateRemove = false;
    bool gateApplied = false;

private:
    struct Entry {
        explicit Entry(Allocator& allocator) noexcept : path(allocator), content(allocator) {
        }

        String path;
        Array<uint8> content;
        uint64 size = 0;
    };

    // '\\'와 '/'를 같게 보는 경로 비교다(Path::Combine이 호스트 구분자를 쓴다).
    static bool Same(StringView left, StringView right) noexcept {
        if (left.ByteCount() != right.ByteCount()) {
            return false;
        }

        for (usize at = 0; at < left.ByteCount(); ++at) {
            const char a = left.Data()[at] == '\\' ? '/' : left.Data()[at];
            const char b = right.Data()[at] == '\\' ? '/' : right.Data()[at];
            if (a != b) {
                return false;
            }
        }

        return true;
    }

    Entry* Find(StringView path) noexcept {
        for (Entry& entry : entries_) {
            if (Same(entry.path.View(), path)) {
                return &entry;
            }
        }

        return nullptr;
    }

    Allocator& allocator_;
    Array<Entry> entries_;
    Array<UniquePtr<ProgramTestHandle>> handles_;
};

} // namespace rocks::test::script_game
