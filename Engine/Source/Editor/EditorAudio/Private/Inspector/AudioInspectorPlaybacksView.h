#pragma once

#include "AudioInspectorColumn.h"
#include "AudioInspectorModel.h"
#include "AudioInspectorTableRow.h"
#include "AudioInspectorViewArgs.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>
#include <Localization/Text.h>
#include <Object/AssetId.h>
#include <UiCore/Element.h>
#include <UiFramework/Lists/ColumnSortMode.h>

namespace rocks::ui {

class HeaderRow;
class ListView;
class MenuAnchor;
class MenuBuilder;
class SearchBox;
class TextLabel;
class VerticalStack;

} // namespace rocks::ui

namespace rocks::editor {

// Audio Inspector의 Playbacks 탭이다(Docs/Design/AudioSystem 3.61.5절): 찾기와 상태 거르기,
// 정렬하는 테이블, 줄의 메뉴. 줄은 재생의 순번으로 이어져 값이 바뀌어도 고른 줄이 남는다. UI 스레드
// 전용이다.
//
// 사용 예:
//   auto view = SharedPtr<AudioInspectorPlaybacksView>::TryMake(allocator, allocator, args);
//   (void)view.Value()->Initialize();
//   if (args.session.Tick(seconds, true)) { view.Value()->Refresh(); }
class AudioInspectorPlaybacksView final : public ui::Element {
    ROCKS_UI_ELEMENT(AudioInspectorPlaybacksView, ui::Element)

public:
    AudioInspectorPlaybacksView(Allocator& allocator, const AudioInspectorViewArgs& args) noexcept;
    ~AudioInspectorPlaybacksView() noexcept override;

    // 화면을 만든다. 오류: 할당 실패, 두 번 부르면 AlreadyExists.
    Result<void> Initialize() noexcept;

    // 모델의 줄과 값을 다시 보인다. live가 거짓이면(끝난 엔진) 모두 흐리다.
    void Refresh(bool live) noexcept;

    // 고른 소리를 모두 끄거나 혼자 듣는다. 이미 모두 그러면 푼다.
    void ToggleSelectedMute() noexcept;
    void ToggleSelectedSolo() noexcept;
    bool HasSelection() const noexcept;

    // 시험과 self-check가 쓴다.
    ui::ListView* List() const noexcept {
        return list_.Get();
    }

    ui::HeaderRow* Header() const noexcept {
        return header_.Get();
    }

    // 찾기 칸에 text를 친 것과 같다.
    void ApplySearch(StringView text) noexcept;

    AudioInspectorTableRow* FindShownRow(uint64 key) const noexcept;
    bool IsHintShown() const noexcept;

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;
    ui::KeyReply OnKeyEvent(const ui::KeyEvent& key) noexcept override;
    ui::PointerReply OnPointerEvent(const ui::PointerEvent& event) noexcept override;

private:
    class RowSource;

    // 한 칸을 끄거나 혼자 듣게 하는 두 명령이다.
    enum class Audition : uint8 {
        Mute,
        Solo
    };

    Result<void> BuildBar(ui::VerticalStack& stack) noexcept;
    Result<void> BuildTable(ui::VerticalStack& stack) noexcept;
    void BindRow(AudioInspectorTableRow& row) noexcept;
    Result<void> BindCell(AudioInspectorTableRow& row, const AudioInspectorRow& playback,
                          AudioInspectorColumn column) noexcept;
    void RefreshRows() noexcept;
    void ApplySort(usize column, ui::ColumnSortMode mode) noexcept;
    void PressIcon(uint64 key, usize column) noexcept;
    bool IsAudition(Audition what, AssetId sound) const noexcept;
    void SetAudition(Audition what, AssetId sound, bool on) noexcept;
    void ToggleSelected(Audition what) noexcept;
    bool AreAllSelected(Audition what) const noexcept;
    // 고른 줄이다(이미 사라진 줄은 뺀다).
    Array<uint64> SelectedPlaybacks() const noexcept;
    void StopSelected() noexcept;
    bool CanStopSelected() const noexcept;
    // 마지막에 고른 줄의 에셋이다(없으면 빈 id).
    AssetId SelectedAsset() const noexcept;
    bool CanOpen(AssetId asset) const noexcept;
    void OpenAsset(AssetId asset) noexcept;
    void ShowSelectedAssets() noexcept;
    Result<SharedPtr<ui::Element>> MakeRowMenu() noexcept;
    Result<SharedPtr<ui::Element>> MakeStateMenu() noexcept;

    Allocator& allocator_;
    AudioInspectorSession& session_;
    AudioInspectorPreferences& preferences_;
    SharedPtr<ui::TextShaper> shaper_;
    EditorAssetSession* assets_;
    AssetKindRegistry* kinds_;
    ShellAssetBrowsing* browsing_;
    SharedPtr<ui::VerticalStack> stack_;
    SharedPtr<ui::MenuAnchor> states_;
    SharedPtr<ui::SearchBox> search_;
    SharedPtr<ui::HeaderRow> header_;
    SharedPtr<RowSource> source_;
    SharedPtr<ui::ListView> list_;
    SharedPtr<ui::TextLabel> hint_;
    SharedPtr<ui::MenuAnchor> rowMenu_;
    // 안내 글이 거르기 때문인지다(글을 바꿀 때만 다시 만든다).
    bool hintForFilter_ = false;
    bool live_ = true;
};

} // namespace rocks::editor
