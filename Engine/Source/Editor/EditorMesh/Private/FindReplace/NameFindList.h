#pragma once

#include "NameFindResult.h"
#include "NameFindState.h"

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Localization/Text.h>
#include <Object/AssetId.h>
#include <UiCore/Element.h>
#include <UiFramework/Lists/ColumnSortMode.h>
#include <UiFramework/Lists/TableRowSource.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::ui {

class HeaderRow;
class ListView;
class TextLabel;

} // namespace rocks::ui

namespace rocks::editor {

class AssetKindRegistry;
class NameFindRow;

inline constexpr float NameFindRowHeight = 24.0f;

// 열 머리의 열 차례다.
inline constexpr usize NameFindNameColumn = 0;
inline constexpr usize NameFindResultsColumn = 1;
inline constexpr usize NameFindTypeColumn = 2;
inline constexpr usize NameFindPathColumn = 3;

// 이름을 찾은 에셋의 목록이다(Docs/Design/MeshEditor 17.12절 MX9h2 4): 열 머리와 정렬, 여럿 고르기,
// 두 번 눌러 열기, 항목 수. 결과는 NameFindState의 것이고, 쓰는 쪽이 상태를 새로 찾은 뒤 Sync를
// 부른다. 고른 에셋은 다시 찾아도 목록에 있는 한 남는다. 소유 스레드 전용이다.
//
// 사용 예:
//   auto list = SharedPtr<NameFindList>::TryMake(allocator, allocator,
//                                                NameFindList::Args{.state = state, ...});
//   ROCKS_RETURN_IF_ERROR(list.Value()->Initialize());
//   list.Value()->Sync();
class NameFindList final : public ui::Element, public ui::TableRowSource {
    ROCKS_UI_ELEMENT(NameFindList, ui::Element)

public:
    struct Args {
        SharedPtr<NameFindState> state{};
        // 형식의 이름과 에셋의 편집기다. Disconnect까지 산다. null이면 형식이 비고 열 수 없다.
        AssetKindRegistry* kinds = nullptr;
        SharedPtr<ui::TextShaper> shaper{};
    };

    NameFindList(Allocator& allocator, Args&& args) noexcept;
    ~NameFindList() noexcept override;

    // 머리와 목록을 짓는다. 오류: 두 번 AlreadyExists, 재료가 모자람 InvalidArgument, 할당·셰이핑의
    // 오류.
    Result<void> Initialize() noexcept;
    // 목록을 비우고 상태와 종류를 그만 쓴다. 요소가 더 살아 있어도 된다.
    void Disconnect() noexcept;

    // 상태의 결과를 보인다. 고른 것은 남은 에셋만 남는다.
    void Sync() noexcept;

    NameFindState& State() const noexcept {
        return *args_.state;
    }

    const SharedPtr<ui::TextShaper>& Shaper() const noexcept {
        return args_.shaper;
    }

    // 형식의 표시 이름이다. 모르면 빈 값이다.
    Text TypeText(TypeId type) const noexcept;
    // 행 키의 결과다(목록에 없으면 null). 다시 찾을 때까지 산다.
    const NameFindResult* ItemOf(uint64 key) const noexcept;
    bool HasSelection() const noexcept;
    // 고른 에셋을 목록 차례로 out에 더한다. 오류: 할당 실패.
    Result<void> CollectSelected(Array<AssetId>& out) const noexcept;

    ui::HeaderRow* Header() const noexcept;
    ui::ListView* List() const noexcept;
    ui::TextLabel* Footer() const noexcept;
    // 배치된 행이다(없으면 null).
    NameFindRow* FindRow(AssetId asset) const noexcept;

    // ---- ui::Element ----

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;

    // ---- ui::TableRowSource ----

    uint32 RootCount() const noexcept override;
    uint64 RootKey(uint32 index) const noexcept override;
    Result<SharedPtr<ui::Element>> CreateRow(Allocator& allocator) noexcept override;
    Result<void> BindRow(ui::Element& row, ui::TableItem item) noexcept override;

private:
    // 행 하나다. 키는 에셋마다 바뀌지 않는다.
    struct Shown {
        uint64 key = 0;
        // 상태의 결과 번호다.
        uint32 result = 0;
    };

    // 형식의 표시 이름의 원문이다. 견주기에 쓴다. 다음 종류 등록까지 빌린다.
    StringView TypePattern(TypeId type) const noexcept;
    Result<void> BuildHeader() noexcept;
    Result<void> BuildList() noexcept;
    Result<void> CollectShown(Array<Shown>& out) noexcept;
    // 열 column의 값을 견준다. 같으면 경로로 견준다.
    int32 Compare(const NameFindResult& a, const NameFindResult& b, usize column) const noexcept;
    void SetSort(usize column, ui::ColumnSortMode mode) noexcept;
    void UpdateFooter() noexcept;
    void Open(uint64 key) noexcept;
    template <class Fn>
    void ForEachRow(Fn&& fn) const noexcept;

    Allocator& allocator_;
    Args args_;
    SharedPtr<ui::HeaderRow> header_;
    SharedPtr<ui::ListView> list_;
    SharedPtr<ui::TextLabel> footer_;
    // 에셋마다의 번호다. 목록이 사는 동안 늘기만 한다.
    HashMap<AssetId, uint32, SeededHash<AssetId>> serials_;
    // 보이는 행이다(목록 차례).
    Array<Shown> shown_;
    usize sortColumn_ = NameFindNameColumn;
    ui::ColumnSortMode sortMode_ = ui::ColumnSortMode::Ascending;
};

} // namespace rocks::editor
