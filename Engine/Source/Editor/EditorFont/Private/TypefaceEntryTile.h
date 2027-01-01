#pragma once

#include "CompositeFontPanelContext.h"
#include "FontIssueNotes.h"

#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <UiFramework/Layout/SizeBox.h>

namespace rocks::ui {

class Button;
class Frame;
class InlineEditableText;
class StackPanel;
class TextComboBox;

} // namespace rocks::ui

namespace rocks::editor {

class FontIssueMarker;
class InspectorObjectEntryBox;

// 글꼴 하나(typeface entry)의 칸이다(Docs/Design/Font 17.5절 — UE STypefaceEntryEditor). 이름,
// FontFace 에셋과 파일 고르기, 하위 face, 삭제 단추를 둔다.
//
// 사용 예:
//   auto tile = SharedPtr<TypefaceEntryTile>::TryMake(allocator, allocator, context);
//   if (auto built = tile.Value()->Initialize(); !built) { return built; }
//   (void)tile.Value()->Sync(family, index, notes);        // 값이 바뀔 때마다
//
// UI 스레드 전용이다.
class TypefaceEntryTile final : public ui::SizeBox {
    ROCKS_UI_ELEMENT(TypefaceEntryTile, ui::SizeBox)

public:
    TypefaceEntryTile(Allocator& allocator, SharedPtr<CompositeFontPanelContext> context) noexcept;

    Result<void> Initialize() noexcept;

    // family의 index 번째 entry를 보인다. 앞에 보이던 것과 다른 entry면 고치던 이름을 버린다. 오류:
    // 글자·목록의 할당 실패.
    Result<void> Sync(const FontFamilyView& family, uint32 index,
                      const FontIssueNotes& notes) noexcept;

    // 이름을 고치기 시작한다. 화면에 붙어 있어야 한다.
    void BeginRename(uint32 user = 0) noexcept;

    const TypefaceEntryRef& Entry() const noexcept {
        return entry_;
    }

    // 하위 face 목록을 읽은 파일이다(시험). face가 비었거나 읽지 못했으면 null이다.
    const SharedPtr<const EditedFontFile>& File() const noexcept {
        return file_;
    }

    // 칸의 부품이다(시험).
    ui::InlineEditableText* NameText() const noexcept {
        return name_.Get();
    }

    InspectorObjectEntryBox* FaceBox() const noexcept {
        return faceBox_.Get();
    }

    ui::TextComboBox* SubFaces() const noexcept {
        return subFaces_.Get();
    }

    ui::Button* ChooseFileButton() const noexcept {
        return chooseFile_.Get();
    }

    ui::Button* RemoveButton() const noexcept {
        return remove_.Get();
    }

    FontIssueMarker* Marker() const noexcept {
        return marker_.Get();
    }

private:
    Result<void> BuildName(ui::StackPanel& column) noexcept;
    Result<void> BuildFace(ui::StackPanel& column) noexcept;
    Result<void> BuildSubFaces(ui::StackPanel& column) noexcept;
    Result<void> BuildRemove(ui::StackPanel& column) noexcept;
    Result<void> ShowName() noexcept;
    Result<void> ShowSubFaces() noexcept;
    bool CheckName(StringView text, Text& error) const noexcept;
    void CommitName(StringView text) noexcept;
    void PickFace(ObjectHandle face) noexcept;
    void PickSubFace(int32 index) noexcept;

    Allocator& allocator_;
    SharedPtr<CompositeFontPanelContext> context_;
    TypefaceEntryRef entry_{};
    SharedPtr<ui::Frame> card_;
    SharedPtr<FontIssueMarker> marker_;
    SharedPtr<ui::InlineEditableText> name_;
    SharedPtr<InspectorObjectEntryBox> faceBox_;
    SharedPtr<ui::Button> chooseFile_;
    SharedPtr<ui::TextComboBox> subFaces_;
    SharedPtr<ui::Button> remove_;
    // 하위 face 목록의 파일이다. 쥐고 있는 동안 다시 읽지 않는다.
    SharedPtr<const EditedFontFile> file_;
    bool bound_ = false;
};

} // namespace rocks::editor
