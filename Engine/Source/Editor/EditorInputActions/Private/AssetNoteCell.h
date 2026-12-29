#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Delegate.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Inspector/InspectorLayoutBuilder.h>
#include <Inspector/InspectorValueEditors.h>
#include <Localization/Text.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

// 값 칸이 에셋 칸을 만들 재료다.
InspectorRowUi AssetRowUi(const InspectorValueArgs& args) noexcept;

// 에셋 칸 아래의 알림 한 줄이다. 에셋 칸만으로 드러나지 않는 상태를 알린다. note가 빈 글을 돌려주는
// 동안에는 줄이 없다. 칸이 값을 쓴 뒤에는 Update를 부른다. 값을 쓴 단추에 초점이 있으면 Inspector가
// 그 칸을 다시 보이지 않아, 부르지 않으면 앞의 이름과 알림이 남는다. UI 스레드 전용이다.
//
// 사용 예:
//   auto note = AssetNote::Make(args, Move(noteText));
//   auto box = InspectorAssetEntryBox::Make(args.allocator, AssetRowUi(args),
//       {..., .onChanged = [handle, weak = WeakPtr<AssetNote>(note.Value())](AssetId chosen) {
//            Write(handle, chosen); UpdateNote(weak); }});
//   return MakeAssetNoteCell(args, box.Value(), note.Value(), Move(refreshBox));
class AssetNote {
public:
    // 오류: 할당과 글 셰이핑의 오류.
    static Result<SharedPtr<AssetNote>> Make(const InspectorValueArgs& args,
                                             Delegate<Text()>&& note) noexcept;

    // 에셋 칸과 알림을 지금 값으로 다시 맞춘다. 오류: 글 셰이핑의 오류.
    Result<void> Update() noexcept;

private:
    friend Result<InspectorValueCell>
    MakeAssetNoteCell(const InspectorValueArgs& args, const SharedPtr<ui::Element>& box,
                      const SharedPtr<AssetNote>& note,
                      Delegate<Result<void>()>&& refresh) noexcept;

    SharedPtr<ui::TextLabel> label_;
    SharedPtr<ui::TextShaper> shaper_;
    Delegate<Result<void>()> refresh_{};
    Delegate<Text()> note_{};
    float fontSize_ = 0;
};

// note가 살아 있으면 Update를 부르고 실패는 로그로 남긴다.
void UpdateNote(const WeakPtr<AssetNote>& note) noexcept;

// 에셋 칸 box 아래에 note를 둔 값 칸이다. refresh는 box를 지금 값으로 다시 맞춘다. 오류: 할당과 글
// 셰이핑의 오류.
Result<InspectorValueCell> MakeAssetNoteCell(const InspectorValueArgs& args,
                                             const SharedPtr<ui::Element>& box,
                                             const SharedPtr<AssetNote>& note,
                                             Delegate<Result<void>()>&& refresh) noexcept;

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
