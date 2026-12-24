#include "EditorSourceScripts.h"
#include "EditorAssetSourceHostInternal.h"

#include <AssetDatabase/AssetIndex.h>
#include <ContentHashing/ContentHasher.h>
#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/FileRead.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <Platform/File.h>
#include <ScriptGame/ScriptProgram.h>

// 에디터 에셋 원천의 Sparks 프로그램이다(Docs/Design/ScriptRuntime/54-EI11.ko.md 54.6절).
namespace rocks {

namespace {

// 목록 파일의 상한이다(ScriptProgram::Load의 상한과 같다).
constexpr uint64 SourceProgramListMaxBytes = 16ull * 1024 * 1024;
// 읽기 실패 사유 한 줄의 inline 크기다.
constexpr usize SourceScriptReasonBytes = 256;

} // namespace

EditorSourceScripts::EditorSourceScripts(Allocator& allocator) noexcept
    : allocator_(allocator), programFile_(allocator), engineDirectory_(allocator),
      projectConfigDirectory_(allocator) {
}

EditorSourceScripts::~EditorSourceScripts() {
    static_cast<void>(Close());
}

Result<void> EditorSourceScripts::Initialize(const EditorSourceScriptsDesc& desc) noexcept {
    desc_ = desc;
    Result<void> copied = programFile_.TryAssign(desc.programFile);
    if (copied) {
        copied = engineDirectory_.TryAssign(desc.engineDirectory);
    }

    if (copied) {
        copied = projectConfigDirectory_.TryAssign(desc.projectConfigDirectory);
    }

    return copied;
}

Result<EditorSourceScripts::ListRead> EditorSourceScripts::ReadList(ContentHash& hash) noexcept {
    using Out = Result<ListRead>;
    Array<uint8> bytes(allocator_);
    bool existed = false;
    if (auto read = ReadWholeFile(platform::PhysicalFileSystem(), programFile_.View(),
                                  SourceProgramListMaxBytes, bytes, existed);
        !read) {
        if (read.Error() == ErrorCode::OutOfMemory) {
            return Out::Failure(read.Error());
        }

        if (!unreadableReported_) {
            Log::Warning(detail::LogEditorAssetSourceHost,
                         "The Sparks program list {Path} could not be read ({Error}); the editor "
                         "asset source keeps the program it has",
                         programFile_.View(), ErrorCodeName(read.Error()));
            unreadableReported_ = true;
        }

        return Out::Success(ListRead::Unreadable);
    }

    unreadableReported_ = false;
    if (!existed) {
        return Out::Success(ListRead::Missing);
    }

    hash = ContentHasher::Hash(bytes.View());
    return Out::Success(ListRead::Read);
}

Result<UniquePtr<ScriptProgram>>
EditorSourceScripts::LoadProgram(const ContentHash& hash) noexcept {
    using Out = Result<UniquePtr<ScriptProgram>>;
    const bool known = refused_ && refusedHash_ == hash;
    if (known && refusedForGood_) {
        return Out::Success(nullptr);
    }

    StringBuilder<SourceScriptReasonBytes> reason(allocator_);
    auto loaded = ScriptProgram::Load(platform::PhysicalFileSystem(), programFile_.View(), reason);
    if (loaded) {
        refused_ = false;
        return loaded;
    }

    if (loaded.Error() == ErrorCode::OutOfMemory) {
        return loaded;
    }

    if (!known) {
        Log::Warning(detail::LogEditorAssetSourceHost,
                     "The Sparks program for the editor asset source could not be read ({Error}): "
                     "{Reason}; the source cooks with {Kept}",
                     ErrorCodeName(loaded.Error()), reason.View(),
                     scripts_ ? StringView("the previous program") : StringView("no program"));
    }

    refused_ = true;
    refusedHash_ = hash;
    // 내용이 잘못된 것만 다시 읽지 않는다. 섞인 읽기(Busy)·그사이 지운 목록(NotFound)·잠긴 파일은
    // 다음 일에서 다시 읽는다.
    refusedForGood_ =
        loaded.Error() == ErrorCode::CorruptData || loaded.Error() == ErrorCode::Unsupported;
    return Out::Success(nullptr);
}

Result<void> EditorSourceScripts::Replace(UniquePtr<ScriptProgram> program, const ContentHash& hash,
                                          const AssetIndex& index) noexcept {
    if (auto closed = Close(); !closed) {
        return closed;
    }

    auto made = UniquePtr<ScriptCookScripts>::TryMake(allocator_, allocator_);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    if (auto started = made.Value()->StartLoaded(
            Move(program), programFile_.View(), engineDirectory_.View(),
            projectConfigDirectory_.View(), index, *desc_.types, desc_.settings);
        !started) {
        return started;
    }

    scripts_ = Move(made.Value());
    openHash_ = hash;
    indexRevision_ = index.Revision();
    desc_.setClassSource(desc_.state, scripts_->KeySource());
    return Result<void>::Success();
}

Result<bool> EditorSourceScripts::UpdateTypes(const AssetIndex& index,
                                              uint64 prepareThread) noexcept {
    using Out = Result<bool>;
    bool changed = false;
    if (closing_) {
        if (auto closed = Close(); !closed) {
            return Out::Failure(closed.Error());
        }

        changed = true;
    }

    ContentHash hash;
    auto read = ReadList(hash);
    if (!read) {
        return Out::Failure(read.Error());
    }

    if (read.Value() == ListRead::Missing) {
        if (!missingReported_) {
            Log::Info(detail::LogEditorAssetSourceHost,
                      "There is no Sparks program at {Path}; the editor asset source cooks without "
                      "scripts",
                      programFile_.View());
            missingReported_ = true;
        }

        changed = changed || scripts_;
        if (auto closed = Close(); !closed) {
            return Out::Failure(closed.Error());
        }

        return Out::Success(changed);
    }

    missingReported_ = false;
    bool rebuild = read.Value() == ListRead::Read && (!scripts_ || hash != openHash_);
    if (scripts_ && !rebuild && index.Revision() != indexRevision_) {
        auto answers = scripts_->AssetAnswersChanged();
        if (!answers) {
            return Out::Failure(answers.Error());
        }

        rebuild = answers.Value() && read.Value() == ListRead::Read;
        if (!answers.Value()) {
            indexRevision_ = index.Revision();
        }
    }

    if (rebuild) {
        auto loaded = LoadProgram(hash);
        if (!loaded) {
            return Out::Failure(loaded.Error());
        }

        if (loaded.Value()) {
            if (auto replaced = Replace(Move(loaded.Value()), hash, index); !replaced) {
                return Out::Failure(replaced.Error());
            }

            changed = true;
        }
    }

    if (scripts_) {
        if (auto bound = scripts_->SetBindThread(prepareThread); !bound) {
            return Out::Failure(bound.Error());
        }
    }

    return Out::Success(changed);
}

Result<void> EditorSourceScripts::Close() noexcept {
    if (!scripts_) {
        return Result<void>::Success();
    }

    // 공급은 scripts_ 안에 있으므로 먼저 뗀다. 닫지 못하면 다음 일에서 먼저 다시 닫는다(그동안의
    // 일은 실패한다 — 공급 없이 쿠킹하지 않는다).
    desc_.setClassSource(desc_.state, nullptr);
    closing_ = true;
    if (auto closed = scripts_->Close(); !closed) {
        return closed;
    }

    scripts_.Reset();
    closing_ = false;
    return Result<void>::Success();
}

} // namespace rocks
