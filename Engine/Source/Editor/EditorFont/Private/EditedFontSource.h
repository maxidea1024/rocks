#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <TextLayout/CompositeFont.h>
#include <TextLayout/TextBackend.h>
#include <UiCore/UiAssetKey.h>
#include <UiFramework/Assets/UiFontSource.h>
#include <UiWindowHost/Text/UiFontSourceId.h>

namespace rocks::ui {

class FontText;

} // namespace rocks::ui

namespace rocks::editor {

// 열어 고치는 글꼴로 셸에 글자를 그리는 글꼴 소스다(Docs/Design/Font 17.9절). 저장하지 않은 편집도
// 보인다. 줄마다 face 하나만 든 조합 글꼴이라, 없는 글자가 다른 face로 넘어가지 않는다. 모든 글꼴
// 창이 하나를 함께 쓴다: FontText에 붙이는 번호는 다시 쓰이지 않아, 창마다 붙이면 여닫을 때마다
// 쌓인다.
//
// SetRow는 프레임 갱신(글자를 만들기 전)에서만 부른다(UiFontSource 계약). 이미 그 키로 만든 글자는
// 다음 프레임에 바뀐다.
//
// 사용 예:
//   auto id = source.Attach(fontText);                 // 창을 만들 때
//   (void)source.SetRow(key, MakeFontFaceDesc(face, data, 0, true));
//   auto label = ui::MakeStyledLabel(allocator, shaper, text, {.size = 24, .font = key});
//   ...
//   source.RemoveRow(key);                             // 창을 놓을 때(레이블을 먼저 없앤다)
//   source.Detach();
//
// 수명: 붙은 창이 모두 Detach한 뒤에 부순다. 스레드: 게임 lane.
class EditedFontSource final : public ui::UiFontSource {
public:
    explicit EditedFontSource(Allocator& allocator) noexcept;
    ~EditedFontSource() noexcept override;

    // 창 하나가 쓰기 시작한다. 첫 창이 text에 이 소스를 붙이고, 뒤의 창은 그 번호를 함께 쓴다.
    // 오류: 다른 FontText에 붙어 있음 InvalidArgument, FontText::AddFontSource의 오류. 성공한
    // 것마다 Detach를 한 번 부른다.
    Result<ui::UiFontSourceId> Attach(ui::FontText& text) noexcept;
    // 창 하나가 그만 쓴다. 마지막 창이면 text에서 뗀다.
    void Detach() noexcept;

    // key의 글꼴을 face 하나로 정한다. 앞의 값과 같으면 아무것도 바뀌지 않는다: 조합 글꼴이 바뀌면
    // 셸 전체의 글리프 cache가 비므로 실제로 달라진 때만 새 판을 낸다. 오류: 빈 key·data가 없는
    // face InvalidArgument, 할당 실패(앞 값이 남는다).
    Result<void> SetRow(ui::UiAssetKey key, const text::FontFaceDesc& face) noexcept;
    // key를 그만 쓴다. 아직 쓰는 글자가 있으면 그것이 놓을 때 지운다. 없는 key면 아무 일도 없다.
    void RemoveRow(ui::UiAssetKey key) noexcept;

    // 붙어 있는 창과 줄의 수다(시험·진단).
    uint32 AttachedWindows() const noexcept {
        return windows_;
    }

    usize RowCount() const noexcept {
        return rows_.Size();
    }

    Result<void> Acquire(ui::UiAssetKey key) noexcept override;
    void Release(ui::UiAssetKey key) noexcept override;
    ui::UiFontState Find(ui::UiAssetKey key) const noexcept override;

    uint64 Revision() const noexcept override {
        return revision_;
    }

private:
    // 줄 하나다. spec과 entry를 가리키는 포인터가 나가므로 자리가 옮겨지지 않는다.
    struct Row {
        ui::UiAssetKey key{};
        // 이 줄의 글자를 만든 FontText가 쥔 수다.
        uint32 uses = 0;
        // SetRow로 정했고 아직 RemoveRow하지 않았다.
        bool isKept = false;
        ui::UiFontState state{};
        text::CompositeTypefaceEntry entry[1];
        text::CompositeFontSpec spec{};
    };

    Row* FindRow(ui::UiAssetKey key) const noexcept;
    Result<Row*> FindOrAddRow(ui::UiAssetKey key) noexcept;
    // 아무도 쓰지 않는 줄이면 지운다.
    void DropIfUnused(ui::UiAssetKey key) noexcept;

    Allocator& allocator_;
    Array<UniquePtr<Row>> rows_;
    ui::FontText* text_ = nullptr;
    ui::UiFontSourceId id_ = ui::UiFontSourceId::None;
    uint32 windows_ = 0;
    // 판이 바뀔 때마다 오른다. 줄의 version도 이 값이라 앞에 쓴 번호가 다시 나오지 않는다(실행
    // 취소로 앞 값이 돌아와도 새 판이다).
    uint64 revision_ = 0;
};

} // namespace rocks::editor
