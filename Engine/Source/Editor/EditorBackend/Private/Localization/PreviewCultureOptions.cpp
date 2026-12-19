#include <EditorBackend/Localization/PreviewCultureOptions.h>

#include <EditorBackend/EditorBackendLog.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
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

// 건 후보 출처다(셸 스레드 전용 — SetSource·ClearSource·PreviewGameLanguages 모두 그 스레드).
PreviewCultureSource activeSource{};

// tag를 options 끝에 더한다. 할당 실패면 Error 로그 뒤 거짓이다.
bool AppendOption(Array<String>& options, StringView tag) noexcept {
    String option(options.GetAllocator());
    if (option.TryAssign(tag) && options.TryPushBack(Move(option))) {
        return true;
    }

    Log::Error(LogEditorBackend, "The preview game language options could not be listed ({Error})",
               ErrorCodeName(ErrorCode::OutOfMemory));
    return false;
}

} // namespace

Array<String> PreviewCultureOptions::PreviewGameLanguages() noexcept {
    Array<String> options(OptionsAllocator());
    if (!AppendOption(options, SourceTextCulture) || activeSource.list == nullptr) {
        return options;
    }

    Array<String> listed(OptionsAllocator());
    if (auto found = activeSource.list(activeSource.state, listed); !found) {
        return options;
    }

    for (const String& tag : listed) {
        if (tag.View() == SourceTextCulture) {
            continue;
        }

        if (!AppendOption(options, tag.View())) {
            break;
        }
    }

    return options;
}

Result<void> PreviewCultureOptions::SetSource(const PreviewCultureSource& source) noexcept {
    if (source.list == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (activeSource.list != nullptr) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    activeSource = source;
    return Result<void>::Success();
}

void PreviewCultureOptions::ClearSource() noexcept {
    activeSource = PreviewCultureSource{};
}

} // namespace rocks::editor
