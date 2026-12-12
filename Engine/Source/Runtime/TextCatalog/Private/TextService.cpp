#include <TextCatalog/TextService.h>
#include "TextCatalogLog.h"
#include "TranslationMissLog.h"
#include <Core/Algorithms.h>
#include <Core/FileRead.h>
#include <Core/Text/StringBuilder.h>
#include <Localization/TextMemory.h>

// TextService 구현이다(Docs/Design/Localization 8.3절, LZ3d1).
namespace rocks {

namespace {

// name이 expected와 ASCII 대소문자만 다른지다(같으면 거짓).
bool DiffersOnlyInServiceCase(StringView name, StringView expected) noexcept {
    return name != expected && name.ByteCount() == expected.ByteCount() &&
           name.StartsWith(expected, StringComparison::IgnoreAsciiCase);
}

// 읽기 진단을 그 무게로 로그에 남긴다(8.3절 — 파일:행:열: 메시지).
void LogServiceDiagnostics(const TextCatalogReadResult& read, const CultureTag& folder) noexcept {
    for (const TextCatalogDiagnostic& diagnostic : read.diagnostics) {
        if (diagnostic.severity == TextCatalogSeverity::Error) {
            Log::Error(textcatalog::LogTextCatalog, "{File}:{Line}:{Column}: {Message}",
                       diagnostic.file.View(), diagnostic.line, diagnostic.column,
                       diagnostic.message.View());
        } else {
            Log::Warning(textcatalog::LogTextCatalog, "{File}:{Line}:{Column}: {Message}",
                         diagnostic.file.View(), diagnostic.line, diagnostic.column,
                         diagnostic.message.View());
        }
    }

    if (read.omittedDiagnostics != 0) {
        Log::Warning(textcatalog::LogTextCatalog,
                     "{Count} more diagnostics of culture folder '{Culture}' were not kept",
                     read.omittedDiagnostics, folder.View());
    }
}

} // namespace

Result<UniquePtr<TextService>> TextService::Create(const TextServiceDesc& desc) noexcept {
    if (desc.roots.Size() > MaxTextCatalogRoots) {
        return Result<UniquePtr<TextService>>::Failure(ErrorCode::CapacityExceeded);
    }

    for (const StringView root : desc.roots) {
        if (root.IsEmpty()) {
            return Result<UniquePtr<TextService>>::Failure(ErrorCode::InvalidArgument);
        }
    }

    auto source = CultureTag::Parse(SourceCultureFolder);
    if (!source) {
        return Result<UniquePtr<TextService>>::Failure(source.Error());
    }

    auto created = UniquePtr<TextService>::TryMake(TextAllocator(), ConstructionKey(), desc);
    if (!created) {
        return Result<UniquePtr<TextService>>::Failure(created.Error());
    }

    TextService& service = *created.Value();
    service.culture_ = source.Value();
    if (auto reserved = service.roots_.TryReserve(desc.roots.Size()); !reserved) {
        return Result<UniquePtr<TextService>>::Failure(reserved.Error());
    }

    if (auto reserved = service.rootViews_.TryReserve(desc.roots.Size()); !reserved) {
        return Result<UniquePtr<TextService>>::Failure(reserved.Error());
    }

    for (const StringView root : desc.roots) {
        String copy(TextAllocator());
        if (auto assigned = copy.TryAssign(root); !assigned) {
            return Result<UniquePtr<TextService>>::Failure(assigned.Error());
        }

        if (auto pushed = service.roots_.TryPushBack(Move(copy)); !pushed) {
            return Result<UniquePtr<TextService>>::Failure(pushed.Error());
        }
    }

    // 문자열 payload는 Array가 자라도 옮겨지지 않지만, 모두 넣은 뒤에 뷰를 만든다.
    for (const String& root : service.roots_) {
        if (auto pushed = service.rootViews_.TryPushBack(root.View()); !pushed) {
            return Result<UniquePtr<TextService>>::Failure(pushed.Error());
        }
    }

    return created;
}

TextService::TextService(ConstructionKey, const TextServiceDesc& desc) noexcept
    : files_(desc.files != nullptr ? *desc.files : platform::PhysicalFileSystem()),
      mode_(desc.mode), roots_(TextAllocator()), rootViews_(TextAllocator()),
      changed_(TextAllocator()), current_(TextContextSnapshot::Source()),
      missLogs_(TextAllocator()) {
}

// 서비스보다 오래 사는 문맥이 있어도 카운터는 더 바꾸지 않는다.
TextService::~TextService() noexcept {
    if (activeMissLog_) {
        activeMissLog_->Deactivate();
    }
}

Result<void> TextService::SetCulture(StringView culture) noexcept {
    auto requested = CultureTag::Parse(culture);
    if (!requested) {
        return Result<void>::Failure(requested.Error());
    }

    // 표에 없는 언어는 폴더가 없어도 Unsupported다(NotFound보다 먼저). 원문 언어인지는 확장형의
    // 언어로 본다(und는 en이다).
    auto expanded = ExpandCultureTag(requested.Value());
    if (!expanded) {
        return Result<void>::Failure(expanded.Error());
    }

    Array<CultureTag> folders(TextAllocator());
    if (auto found = FindCultureFolders(folders); !found) {
        return found;
    }

    CultureFolderOrder order;
    if (!folders.IsEmpty()) {
        auto selected = SelectCultureFolders(requested.Value(), folders.View());
        if (!selected) {
            return Result<void>::Failure(selected.Error());
        }

        order = selected.Value();
    }

    const bool sourceLanguage = expanded.Value().Language() == SourceCultureFolder;
    if (order.count == 0 && !sourceLanguage) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    CatalogSnapshot chain[MaxTextCultureChain];
    for (usize step = 0; step < order.count; ++step) {
        const CultureTag& folder = folders[order.folders[step]];
        auto read = ReadCultureCatalog(files_, rootViews_.View(), folder, mode_);
        if (!read) {
            return Result<void>::Failure(read.Error());
        }

        LogServiceDiagnostics(read.Value(), folder);
        chain[step] = Move(read.Value().catalog);
    }

    // 원문 언어가 아니면 그 언어의 번역 누락 진단을 붙인다(8.7절 — 언어마다 하나, 돌아와도 같은
    // 것). 원문 언어의 변형(폴더 있는 en-GB)은 다른 표기만 담으므로 없는 항목이 정상이라 붙이지
    // 않는다. 새로 만든 진단은 게시가 확정된 뒤 목록에 넣는다(자리는 미리 잡는다).
    SharedPtr<textcatalog::TranslationMissLog> missLog;
    bool newMissLog = false;
    if (!sourceLanguage) {
        missLog = FindMissLog(requested.Value());
        if (!missLog) {
            auto made = SharedPtr<textcatalog::TranslationMissLog>::TryMake(TextAllocator(),
                                                                            requested.Value());
            if (!made) {
                return Result<void>::Failure(made.Error());
            }

            if (auto reserved = missLogs_.TryReserve(missLogs_.Size() + 1); !reserved) {
                return Result<void>::Failure(reserved.Error());
            }

            missLog = Move(made.Value());
            newMissLog = true;
        }
    }

    auto context =
        TextContextSnapshot::Create(Span<const CatalogSnapshot>(chain, order.count), missLog);
    if (!context) {
        return Result<void>::Failure(context.Error());
    }

    if (newMissLog) {
        // 자리를 잡아 두었으므로 실패하지 않는다.
        if (auto pushed = missLogs_.TryPushBack(missLog); !pushed) {
            platform::Fatal("Reserved translation miss log slot was not available");
        }
    }

    const uint64 revision = context.Value().Revision();
    // 이전 문맥은 gate 밖에서 놓는다(마지막 참조면 문구 allocator로 반환한다).
    TextContextSnapshot previous;
    {
        platform::LockGuard lock(gate_);
        previous = Move(current_);
        current_ = Move(context.Value());
    }

    // 이전 언어를 먼저 끄고 새 언어로 카운터를 맞춘다(이전 언어 문맥으로 아직 푸는 다른 스레드가
    // 카운터를 바꾸지 않게 — 8.7절).
    if (activeMissLog_) {
        activeMissLog_->Deactivate();
    }

    if (missLog) {
        missLog->Activate();
    } else {
        textcatalog::TranslationMissLog::ResetCounters();
    }

    activeMissLog_ = Move(missLog);
    culture_ = requested.Value();
    changed_.Broadcast(revision);
    return Result<void>::Success();
}

SharedPtr<textcatalog::TranslationMissLog>
TextService::FindMissLog(const CultureTag& culture) const noexcept {
    for (const SharedPtr<textcatalog::TranslationMissLog>& log : missLogs_) {
        if (log->Culture() == culture) {
            return log;
        }
    }

    return nullptr;
}

StringView TextService::Culture() const noexcept {
    return culture_.View();
}

TextContextSnapshot TextService::Acquire() const noexcept {
    platform::LockGuard lock(gate_);
    return current_;
}

MulticastDelegate<void(uint64)>& TextService::OnTextRevisionChanged() noexcept {
    return changed_;
}

Result<void> TextService::FindCultureFolders(Array<CultureTag>& folders) const noexcept {
    for (const StringView root : rootViews_) {
        if (auto found = FindRootFolders(root, folders); !found) {
            return found;
        }
    }

    // 여러 루트의 같은 언어 폴더는 한 언어다. 순서는 SelectCultureFolders가 사슬로 정한다.
    algo::Sort(folders.View(), [](const CultureTag& left, const CultureTag& right) noexcept {
        return StringView::CompareBytes(left.View(), right.View()) < 0;
    });

    usize kept = 0;
    for (usize index = 0; index < folders.Size(); ++index) {
        if (kept == 0 || !(folders[kept - 1] == folders[index])) {
            folders[kept] = folders[index];
            ++kept;
        }
    }

    if (folders.Size() > kept) {
        // 범위 안의 끝 원소들이라 실패하지 않는다(할당하지 않는다).
        static_cast<void>(folders.TryRemoveAt(kept, folders.Size() - kept));
    }

    return Result<void>::Success();
}

Result<void> TextService::FindRootFolders(StringView root,
                                          Array<CultureTag>& folders) const noexcept {
    Array<String> names(TextAllocator());
    bool exists = false;
    if (auto listed = ListDirectoryFolders(files_, root, names, exists); !listed) {
        return listed;
    }

    if (names.Size() > MaxTextCatalogRootFolders) {
        Log::Error(textcatalog::LogTextCatalog,
                   "Localization root '{Root}' has {Count} folders, more than the limit {Limit}",
                   root, names.Size(), MaxTextCatalogRootFolders);
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    for (const String& name : names) {
        if (name.View() == SourceCultureFolder) {
            continue;
        }

        auto tag = CultureTag::Parse(name.View());
        if (!tag) {
            Log::Warning(textcatalog::LogTextCatalog,
                         "Localization folder '{Folder}' in '{Root}' is not a culture tag "
                         "({Error}); it is skipped",
                         name.View(), root, ErrorCodeName(tag.Error()));
            continue;
        }

        if (tag.Value().View() != name.View()) {
            // 대소문자만 다르면 대소문자를 가리지 않는 파일 시스템(Windows·macOS)에서는 읽기가 그
            // 폴더를 정규화 표기 이름으로 연다. 건너뛰었다고 알리면 거짓이 되므로 실패시킨다.
            if (DiffersOnlyInServiceCase(name.View(), tag.Value().View())) {
                Log::Error(textcatalog::LogTextCatalog,
                           "Localization folder '{Folder}' in '{Root}' differs from the culture "
                           "tag '{Expected}' only in letter case; rename the folder to the tag",
                           name.View(), root, tag.Value().View());
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            Log::Warning(textcatalog::LogTextCatalog,
                         "Localization folder '{Folder}' in '{Root}' is not in canonical form "
                         "(expected '{Expected}'); it is skipped",
                         name.View(), root, tag.Value().View());
            continue;
        }

        if (auto match = CultureMatchForm(tag.Value()); !match) {
            if (match.Error() == ErrorCode::Unsupported) {
                Log::Warning(textcatalog::LogTextCatalog,
                             "Localization folder '{Folder}' in '{Root}' names a culture outside "
                             "the CLDR tables; it is skipped",
                             name.View(), root);
            } else {
                Log::Warning(textcatalog::LogTextCatalog,
                             "Localization folder '{Folder}' in '{Root}' could not be matched "
                             "({Error}); it is skipped",
                             name.View(), root, ErrorCodeName(match.Error()));
            }

            continue;
        }

        if (auto pushed = folders.TryPushBack(tag.Value()); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
