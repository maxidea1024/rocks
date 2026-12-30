#include "CultureOptionSlot.h"

#include <EditorBackend/EditorBackendLog.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <Localization/CultureRules.h>
#include <Localization/CultureTag.h>
#include <Localization/TextContext.h>

namespace rocks::editor {

namespace {

// 후보 배열의 allocator다(공개 API에 allocator 인자를 두지 않는다 — 프로세스 수명, 소멸자를
// 부르지 않아 정적 소멸 순서와 무관하게 후보 배열을 해제할 수 있다).
struct OptionsAllocatorStorage {
    OptionsAllocatorStorage() noexcept : allocator(InitializeAt<SystemAllocator>(bytes)) {
    }

    alignas(SystemAllocator) unsigned char bytes[sizeof(SystemAllocator)];
    SystemAllocator* allocator;
};

Allocator& OptionsAllocator() noexcept {
    static OptionsAllocatorStorage storage;
    return *storage.allocator;
}

// tag를 options 끝에 더한다. 할당 실패면 Error 로그 뒤 거짓이다.
bool AppendOption(Array<String>& options, StringView tag, StringView listName) noexcept {
    String option(options.GetAllocator());
    if (option.TryAssign(tag) && options.TryPushBack(Move(option))) {
        return true;
    }

    Log::Error(LogEditorBackend, "The {List} options could not be listed ({Error})", listName,
               ErrorCodeName(ErrorCode::OutOfMemory));
    return false;
}

} // namespace

Array<String> ListCultureOptions(const CultureOptionsSource& slot, StringView listName) noexcept {
    Array<String> options(OptionsAllocator());
    if (!AppendOption(options, SourceTextCulture, listName) || slot.list == nullptr) {
        return options;
    }

    Array<String> listed(OptionsAllocator());
    if (auto found = slot.list(slot.state, listed); !found) {
        return options;
    }

    for (const String& tag : listed) {
        if (tag.View() == SourceTextCulture) {
            continue;
        }

        if (!AppendOption(options, tag.View(), listName)) {
            break;
        }
    }

    return options;
}

Array<String> ListFormatCultureOptions(StringView listName) noexcept {
    Array<String> options(OptionsAllocator());
    Array<CultureTag> cultures(OptionsAllocator());
    if (auto listed = CultureRules::ListCultures(cultures); !listed) {
        Log::Error(LogEditorBackend, "The {List} options could not be listed ({Error})", listName,
                   ErrorCodeName(listed.Error()));
        return options;
    }

    for (const CultureTag& culture : cultures) {
        if (!AppendOption(options, culture.View(), listName)) {
            break;
        }
    }

    return options;
}

Result<void> AttachCultureOptions(CultureOptionsSource& slot,
                                  const CultureOptionsSource& source) noexcept {
    if (source.list == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (slot.list != nullptr) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    slot = source;
    return Result<void>::Success();
}

} // namespace rocks::editor
