#include <EditorFramework/EditorFrameworkLog.h>
#include <EditorFramework/Shell/ShellExtensions.h>

#include <Core/Diagnostics/Log.h>

// 셸 확장 등록부의 에셋 편집기 몫이다(Docs/Design/MaterialEditor 5.7절 ME1b2 세부 2).
namespace rocks::editor {

namespace {

// 편집기 이름 규칙이다: 영문자·숫자 1–52바이트(AssetEditorNameMaxBytes), 기본 공장 이름은 예약(배치
// 파일 이름 `AssetEditor-<name>`과 메뉴 이름 `AssetEditor.<name>.…` 안에 든다).
bool IsAssetEditorNameValid(StringView name) noexcept {
    if (name.IsEmpty() || name.ByteCount() > AssetEditorNameMaxBytes ||
        name == GenericAssetEditorName) {
        return false;
    }

    for (usize at = 0; at < name.ByteCount(); ++at) {
        const char c = name.Data()[at];
        const bool letter = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z');
        const bool digit = c >= '0' && c <= '9';
        if (!letter && !digit) {
            return false;
        }
    }

    return true;
}

} // namespace

Result<ShellExtensionToken> ShellExtensions::RegisterAssetEditor(TypeId type,
                                                                 AssetEditorDesc&& desc) noexcept {
    return RegisterAssetEditor(Span<const TypeId>(&type, 1), Move(desc));
}

Result<ShellExtensionToken> ShellExtensions::RegisterAssetEditor(Span<const TypeId> types,
                                                                 AssetEditorDesc&& desc) noexcept {
    if (types.IsEmpty() || !desc.make.IsBound() || !IsAssetEditorNameValid(desc.name) ||
        desc.displayName.IsEmpty() || (desc.windowWidth == 0) != (desc.windowHeight == 0)) {
        return Result<ShellExtensionToken>::Failure(ErrorCode::InvalidArgument);
    }

    for (usize at = 0; at < types.Size(); ++at) {
        if (types[at] == TypeId{}) {
            return Result<ShellExtensionToken>::Failure(ErrorCode::InvalidArgument);
        }

        for (usize other = at + 1; other < types.Size(); ++other) {
            if (types[at] == types[other]) {
                return Result<ShellExtensionToken>::Failure(ErrorCode::InvalidArgument);
            }
        }
    }

    for (const TypeId type : types) {
        if (FindEditor(type) != nullptr) {
            return Result<ShellExtensionToken>::Failure(ErrorCode::AlreadyExists);
        }
    }

    // 이름은 메뉴 `AssetEditor.<name>.…`·배치 파일 `AssetEditor-<name>`의 키라 등록 사이에서도
    // 하나다(타입 여럿이 한 편집기를 쓰면 types로 한 번에 등록한다).
    for (const UniquePtr<EditorEntry>& entry : editors_) {
        if (entry->name.View() == desc.name) {
            return Result<ShellExtensionToken>::Failure(ErrorCode::AlreadyExists);
        }
    }

    auto made = UniquePtr<EditorEntry>::TryMake(allocator_, allocator_);
    if (!made) {
        return Result<ShellExtensionToken>::Failure(made.Error());
    }

    EditorEntry& entry = *made.Value();
    Result<void> stored = entry.name.TryAssign(desc.name);
    if (stored) {
        stored = entry.types.TryAppend(types);
    }

    if (stored) {
        stored = editors_.TryEnsureCapacity(editors_.Size() + 1);
    }

    if (!stored) {
        return Result<ShellExtensionToken>::Failure(stored.Error());
    }

    entry.handle = nextHandle_++;
    entry.desc = Move(desc);
    // 이름은 복사본을 가리킨다(모듈 상수가 먼저 사라져도 된다).
    entry.desc.name = entry.name.View();
    const uint64 handle = entry.handle;
    // 위에서 확보했으므로 실패하지 않는다.
    (void)editors_.TryPushBack(Move(made.Value()));
    return Result<ShellExtensionToken>::Success(ShellExtensionToken(*this, handle));
}

StringView ShellExtensions::AssetEditorName(TypeId type) const noexcept {
    const EditorEntry* entry = FindEditor(type);
    return entry != nullptr ? entry->name.View() : StringView();
}

const Text* ShellExtensions::AssetEditorDisplayName(TypeId type) const noexcept {
    const EditorEntry* entry = FindEditor(type);
    return entry != nullptr ? &entry->desc.displayName : nullptr;
}

uint32 ShellExtensions::AssetEditorLayoutVersion(TypeId type) const noexcept {
    const EditorEntry* entry = FindEditor(type);
    return entry != nullptr ? entry->desc.layoutVersion : 0;
}

bool ShellExtensions::AssetEditorWindowSize(TypeId type, uint32& width,
                                            uint32& height) const noexcept {
    const EditorEntry* entry = FindEditor(type);
    if (entry == nullptr) {
        return false;
    }

    width = entry->desc.windowWidth;
    height = entry->desc.windowHeight;
    return true;
}

bool ShellExtensions::RunAssetEditorSelfCheck(TypeId type, ui::Element& content,
                                              const PanelSelfCheckContext& context) const noexcept {
    const EditorEntry* entry = FindEditor(type);
    if (entry == nullptr) {
        Log::Error(LogEditorFramework, "No asset editor is registered for the self check");
        return false;
    }

    return !entry->desc.selfCheck.IsBound() || entry->desc.selfCheck.Execute(content, context);
}

Result<AssetId>
ShellExtensions::MakeAssetEditorSample(TypeId type,
                                       const AssetEditorSampleArgs& args) const noexcept {
    const EditorEntry* entry = FindEditor(type);
    return entry != nullptr && entry->desc.makeSample.IsBound()
               ? entry->desc.makeSample.Execute(args)
               : Result<AssetId>::Failure(ErrorCode::NotFound);
}

Result<AssetEditorContent> ShellExtensions::MakeAssetEditor(TypeId type,
                                                            const AssetEditorArgs& args) noexcept {
    const EditorEntry* entry = FindEditor(type);
    if (entry == nullptr) {
        return Result<AssetEditorContent>::Failure(ErrorCode::NotFound);
    }

    auto made = entry->desc.make.Execute(args);
    if (!made) {
        return made;
    }

    if (!made.Value().element) {
        Log::Error(LogEditorFramework,
                   "The asset editor '{Editor}' returned no content; the window is not opened",
                   entry->name.View());
        if (made.Value().release.IsBound()) {
            made.Value().release.Execute();
        }

        return Result<AssetEditorContent>::Failure(ErrorCode::InvalidArgument);
    }

    if (made.Value().hasUnapplied.IsBound() != made.Value().confirmClose.IsBound()) {
        Log::Error(LogEditorFramework,
                   "The asset editor '{Editor}' gave only one of its two close question hooks; the "
                   "window is not opened",
                   entry->name.View());
        if (made.Value().release.IsBound()) {
            made.Value().release.Execute();
        }

        return Result<AssetEditorContent>::Failure(ErrorCode::InvalidArgument);
    }

    if (made.Value().saveEnded.IsBound() && !made.Value().confirmSave.IsBound()) {
        Log::Error(LogEditorFramework,
                   "The asset editor '{Editor}' gave the save end hook without the save question "
                   "hook; the window is not opened",
                   entry->name.View());
        if (made.Value().release.IsBound()) {
            made.Value().release.Execute();
        }

        return Result<AssetEditorContent>::Failure(ErrorCode::InvalidArgument);
    }

    made.Value().lease = entry->desc.lease;
    return made;
}

const ShellExtensions::EditorEntry* ShellExtensions::FindEditor(TypeId type) const noexcept {
    for (const UniquePtr<EditorEntry>& entry : editors_) {
        for (const TypeId registered : entry->types) {
            if (registered == type) {
                return entry.Get();
            }
        }
    }

    return nullptr;
}

bool ShellExtensions::ReleaseEditor(uint64 handle) noexcept {
    for (usize at = 0; at < editors_.Size(); ++at) {
        if (editors_[at]->handle != handle) {
            continue;
        }

        // 창이 이 편집기의 내용을 먼저 놓는다(내용은 lease 사본으로 코드를 보존한다).
        if (editorListener_ != nullptr) {
            editorListener_->OnAssetEditorReleasing(editors_[at]->types.View());
        }

        // 알림이 다른 등록을 놓았을 수 있어 다시 찾는다.
        for (usize again = 0; again < editors_.Size(); ++again) {
            if (editors_[again]->handle == handle) {
                (void)editors_.TryRemoveAt(again);
                break;
            }
        }

        return true;
    }

    return false;
}

} // namespace rocks::editor
