#pragma once

#include "AudioInspectorAssets.h"
#include "AudioInspectorTableRow.h"
#include "AudioInspectorValueRow.h"
#include "AudioInspectorViewArgs.h"

#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Localization/Loc.h>
#include <ToolElements/Filtering/TextFilterExpression.h>
#include <UiCore/Element.h>
#include <UiFramework/Lists/ColumnSortMode.h>

namespace rocks::ui {

class HeaderRow;
class ListView;
class MenuAnchor;
class TextLabel;
class VerticalStack;

} // namespace rocks::ui

namespace rocks::editor {

struct AudioInspectorValueColumn {
    // 거르기 식이 열을 고르는 이름이다(언어와 상관없다).
    StringView id;
    TextLiteral text;
    TextLiteral toolTip;
    // 남는 폭을 나누는 몫이다.
    float weight = 1.0f;
};

struct AudioInspectorValueTableArgs {
    // 숨긴 열을 사용자 설정에 남기는 이름이다. 비면 남기지 않는다.
    StringView name{};
    // 프로그램이 끝날 때까지 산다.
    Span<const AudioInspectorValueColumn> columns;
    // 열과 값의 글자다(AudioInspectorValueRow::SetValue).
    Delegate<Text(usize, int64)> format;
    // 줄이 없을 때의 안내다.
    TextLiteral emptyText;
    // 비면 찾기 칸을 두지 않는다. 찾기는 모든 글자와 이름표 칸을 본다.
    Optional<TextLiteral> searchHint{};
    // 거짓이면 더한 차례 그대로다.
    bool sortable = true;
};

// Audio Inspector에서 값을 줄로 보이는 테이블이다(Docs/Design/AudioSystem 3.61.5절): 찾기, 정렬,
// 고른 줄, 에셋을 여는 메뉴. 줄은 채울 때마다 새로 더하고 키로 이어진다. 값이 바뀐 칸만 글자를 다시
// 만든다. UI 스레드 전용이다.
//
// 사용 예:
//   (void)table->Initialize({.name = "Buses", .columns = Columns, .format = ..., .emptyText =
//   NoBusesText}); table->Begin(); if (AudioInspectorValueRow* row = table->Add(bus.key,
//   bus.asset)) {
//       row->SetText(NameColumn, name);
//       row->SetValue(PeakColumn, AudioInspectorLevelStamp(bus.peak, decibels));
//   }
//   table->End();
class AudioInspectorValueTable final : public ui::Element, private AudioInspectorAssetSelection {
    ROCKS_UI_ELEMENT(AudioInspectorValueTable, ui::Element)

public:
    AudioInspectorValueTable(Allocator& allocator, const AudioInspectorViewArgs& args) noexcept;
    ~AudioInspectorValueTable() noexcept override;

    // 화면을 만든다. 오류: 열이 없거나 format이 비었음 InvalidArgument, 두 번 AlreadyExists, 할당
    // 실패.
    Result<void> Initialize(AudioInspectorValueTableArgs&& args) noexcept;

    // 줄을 다시 채우기 시작한다. End까지 화면은 그대로다.
    void Begin() noexcept;
    // 줄을 더한다. key는 0이 아니고 테이블 안에서 겹치지 않는다. 다음 Add까지 유효하고, 메모리가
    // 모자라면 null이다.
    AudioInspectorValueRow* Add(uint64 key, AssetId asset = {}) noexcept;
    // 채운 줄을 보인다.
    void End() noexcept;
    // 줄을 모두 지운다.
    void Clear() noexcept;
    // 거짓이면(끝난 엔진) 모두 흐리다.
    void SetLive(bool live) noexcept;

    // 시험과 self-check가 쓴다.
    usize RowCount() const noexcept {
        return count_;
    }

    usize VisibleCount() const noexcept {
        return visible_.Size();
    }

    // 보이는 차례의 줄이다.
    const AudioInspectorValueRow& VisibleRow(usize index) const noexcept {
        return rows_[visible_[index]];
    }

    AudioInspectorTableRow* FindShownRow(uint64 key) const noexcept;
    bool IsHintShown() const noexcept;

    ui::ListView* List() const noexcept {
        return list_.Get();
    }

    // 헤더의 column을 눌러 정렬한 것과 같다.
    void SortBy(usize column, ui::ColumnSortMode mode) noexcept;
    // 찾기 칸에 text를 친 것과 같다.
    void ApplySearch(StringView text) noexcept;

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;
    ui::KeyReply OnKeyEvent(const ui::KeyEvent& key) noexcept override;
    ui::PointerReply OnPointerEvent(const ui::PointerEvent& event) noexcept override;

private:
    class RowSource;

    enum class Hint : uint8 {
        NoRows,
        NoMatches,
        Failed
    };

    Result<void> BuildSearch() noexcept;
    Result<void> BuildTable() noexcept;
    Array<AssetId> SelectedAssets() const noexcept override;
    const AudioInspectorValueRow* Find(uint64 key) const noexcept;
    ui::ColumnSortMode SortModeOf(usize column) const noexcept;
    void BindRow(AudioInspectorTableRow& row) noexcept;
    Result<void> BindCell(AudioInspectorTableRow& row, const AudioInspectorValueRow& values,
                          usize column) noexcept;
    bool Before(uint32 left, uint32 right) const noexcept;
    // 거르고 정렬해 목록과 붙은 행을 맞춘다.
    void Refresh() noexcept;
    void UpdateHint() noexcept;
    Result<SharedPtr<ui::Element>> MakeRowMenu() noexcept;

    Allocator& allocator_;
    AudioInspectorPreferences& preferences_;
    SharedPtr<ui::TextShaper> shaper_;
    AudioInspectorAssets assets_;
    Optional<AudioInspectorValueTableArgs> args_;
    // 줄은 다시 쓴다. 앞 count_개가 지금 줄이다.
    Array<AudioInspectorValueRow> rows_;
    usize count_ = 0;
    // 보이는 차례의 rows_ 번호다.
    Array<uint32> visible_;
    ui::TextFilterExpression filter_;
    usize sortColumn_ = 0;
    bool sortDescending_ = false;
    SharedPtr<ui::VerticalStack> stack_;
    SharedPtr<ui::HeaderRow> header_;
    SharedPtr<RowSource> source_;
    SharedPtr<ui::ListView> list_;
    SharedPtr<ui::TextLabel> hint_;
    SharedPtr<ui::MenuAnchor> rowMenu_;
    // 안내에 든 글이다(글을 바꿀 때만 다시 만든다).
    Hint shownHint_ = Hint::NoRows;
    // 메모리가 모자라 줄을 보이지 못했다.
    bool rowsFailed_ = false;
    // 칸을 보이지 못한 것을 적었다. Clear가 푼다.
    bool cellFailed_ = false;
    bool live_ = true;
};

} // namespace rocks::editor
