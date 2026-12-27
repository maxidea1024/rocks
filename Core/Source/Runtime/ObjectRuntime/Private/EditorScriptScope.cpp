#include <Object/EditorScriptScope.h>

#include <Object/EditorWriteObserver.h>
#include <Object/ObjectRegistry.h>
#include <Platform/Fatal.h>

namespace rocks {

EditorScriptScope::EditorScriptScope(ObjectRegistry& registry) noexcept : registry_(registry) {
    if (!registry.VerifyAccess(registry.OwnerAccess())) {
        platform::Fatal("EditorScriptScope opened off the registry's owner thread");
    }

    ++registry_.editorScriptScopes_;
}

EditorScriptScope::EditorScriptScope(ObjectRegistry& registry,
                                     EditorWriteObserver& observer) noexcept
    : EditorScriptScope(registry) {
    if (registry_.editorWriteObserver_ != nullptr) {
        platform::Fatal("EditorScriptScope opened while another one already observes writes");
    }

    registry_.editorWriteObserver_ = &observer;
    registry_.editorScriptFailure_ = ErrorCode::None;
    observes_ = true;
}

EditorScriptScope::~EditorScriptScope() noexcept {
    if (!registry_.VerifyAccess(registry_.OwnerAccess())) {
        platform::Fatal("EditorScriptScope closed off the registry's owner thread");
    }

    if (observes_) {
        registry_.editorWriteObserver_ = nullptr;
        registry_.editorScriptFailure_ = ErrorCode::None;
    }

    --registry_.editorScriptScopes_;
}

Result<void> EditorScriptScope::NoteWrite(ObjectRegistry& registry, ObjectHandle object) noexcept {
    if (registry.editorWriteObserver_ == nullptr) {
        return Result<void>::Success();
    }

    if (registry.editorScriptFailure_ != ErrorCode::None) {
        return Result<void>::Failure(registry.editorScriptFailure_);
    }

    if (registry.tellingEditorWrite_) {
        platform::Fatal("EditorWriteObserver changed an object while it was being told of a write");
    }

    registry.tellingEditorWrite_ = true;
    auto noted = registry.editorWriteObserver_->OnBeforeWrite(object, EditorWriteCertainty::Writes);
    registry.tellingEditorWrite_ = false;
    if (!noted) {
        registry.editorScriptFailure_ = noted.Error();
    }

    return noted;
}

void EditorScriptScope::NoteMayWrite(ObjectRegistry& registry, ObjectHandle object) noexcept {
    // 관찰자가 앞 값을 뜨려고 빌리는 것은 다시 알리지 않는다.
    if (registry.editorWriteObserver_ == nullptr || registry.tellingEditorWrite_) {
        return;
    }

    registry.tellingEditorWrite_ = true;
    auto noted =
        registry.editorWriteObserver_->OnBeforeWrite(object, EditorWriteCertainty::MayWrite);
    registry.tellingEditorWrite_ = false;
    if (!noted && registry.editorScriptFailure_ == ErrorCode::None) {
        registry.editorScriptFailure_ = noted.Error();
    }
}

void EditorScriptScope::NoteCreated(ObjectRegistry& registry, ObjectHandle object) noexcept {
    if (registry.editorWriteObserver_ == nullptr) {
        return;
    }

    if (registry.tellingEditorWrite_) {
        platform::Fatal("EditorWriteObserver created an object while it was being told of a write");
    }

    registry.tellingEditorWrite_ = true;
    auto noted = registry.editorWriteObserver_->OnCreated(object);
    registry.tellingEditorWrite_ = false;
    if (!noted && registry.editorScriptFailure_ == ErrorCode::None) {
        registry.editorScriptFailure_ = noted.Error();
    }
}

Result<void> EditorScriptScope::RefuseChange(ObjectRegistry& registry, ErrorCode error) noexcept {
    if (registry.editorWriteObserver_ == nullptr) {
        return Result<void>::Success();
    }

    if (registry.editorScriptFailure_ == ErrorCode::None) {
        registry.editorScriptFailure_ = error;
    }

    return Result<void>::Failure(registry.editorScriptFailure_);
}

ErrorCode EditorScriptScope::Failure(const ObjectRegistry& registry) noexcept {
    return registry.editorScriptFailure_;
}

} // namespace rocks
