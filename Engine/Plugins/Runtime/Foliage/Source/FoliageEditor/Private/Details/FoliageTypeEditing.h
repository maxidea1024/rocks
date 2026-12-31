#pragma once

#include "FoliageTypeDocument.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/Documents/EditDocuments.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>
#include <UiFramework/Controls/CheckState.h>

namespace rocks {

class FoliageType;

namespace editor {

class AssetEditing;

} // namespace editor

// 고른 식생 타입을 고치는 문서와 명령이다(Docs/Design/Foliage 11.11절 "세부 정보").
//
// 사용 예:
//   FoliageTypeEditing editing(allocator);
//   ROCKS_RETURN_IF_ERROR(editing.Start(*session.ReimportEditing()));
//   auto found = editing.Find(chosen);
//   if (found && !editing.IsShowing(found.Value().View())) {
//       ... 앞의 대상을 놓는다 ...
//       ROCKS_RETURN_IF_ERROR(editing.Show(Move(found.Value())));
//   }
//
// 수명: Start에 준 것보다 먼저 부수거나 Stop한다. 소유 스레드 전용이다.
class FoliageTypeEditing {
public:
    using Entry = FoliageTypeDocument::Entry;

    explicit FoliageTypeEditing(Allocator& allocator) noexcept;
    ~FoliageTypeEditing() noexcept;

    FoliageTypeEditing(const FoliageTypeEditing&) = delete;
    FoliageTypeEditing& operator=(const FoliageTypeEditing&) = delete;

    // 오류: 두 번 AlreadyExists, 문서를 시작하지 못함, 할당 실패. 실패하면 멈춘 채다.
    Result<void> Start(editor::AssetEditing& assets) noexcept;
    void Stop() noexcept;
    bool IsStarted() const noexcept {
        return commands_ != nullptr;
    }

    // 아래는 시작한 동안만 부른다.

    // types의 열린 객체다. 열지 않은 것은 열고, 열지 못한 것은 뺀다. 오류: 할당 실패.
    Result<Array<Entry>> Find(Span<const AssetId> types) const noexcept;
    bool IsShowing(Span<const Entry> entries) const noexcept;
    // 다루는 타입을 바꾼다. 오류: 할당 실패(앞의 것이 남는다).
    Result<void> Show(Array<Entry>&& entries) noexcept;
    // 다루는 타입이다.
    Span<const Entry> Entries() const noexcept {
        return document_->Entries();
    }
    // Entries의 객체다.
    Span<const ObjectHandle> Objects() const noexcept {
        return objects_.View();
    }

    editor::EditDocument& Document() const noexcept {
        return *document_;
    }
    editor::EditCommands& Commands() const noexcept {
        return *commands_;
    }
    // 하나라도 쓸 수 없는 에셋이다.
    bool IsReadOnly() const noexcept {
        return document_->IsReadOnly();
    }

    // 다루는 타입의 bool 값이다. 서로 다르면 Indeterminate다.
    ui::CheckState FlagState(bool FoliageType::* flag) const noexcept;
    // 모두의 bool 필드 field를 되돌리기 하나(title)로 고친다. 하지 못하면 Warning을 남긴다.
    void SetFlag(StringView field, bool isOn, StringView title) noexcept;

    // 에셋의 되돌리기와 다시 하기다. 다른 에셋을 고친 것도 되돌린다(기록이 하나다).
    bool CanUndo() const noexcept;
    bool CanRedo() const noexcept;
    void Undo() noexcept;
    void Redo() noexcept;

private:
    Allocator& allocator_;
    editor::AssetEditing* assets_ = nullptr;
    UniquePtr<FoliageTypeDocument> document_;
    UniquePtr<editor::EditDocuments> documents_;
    UniquePtr<editor::EditCommands> commands_;
    // 문서의 Entries와 같은 차례다.
    Array<ObjectHandle> objects_;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
