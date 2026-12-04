#pragma once

#include "BrowserItem.h"
#include "BrowserSortColumn.h"

#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Text/StringBuilder.h>

namespace rocks::ui::gallery {

// 없는 항목·부모 없음 표지다.
inline constexpr uint32 BrowserNoItem = NumericLimits<uint32>::Max();

// 견본 Content Browser의 폴더·자산 모델이다(Docs/Design/UiToolkit 26.12절). 폴더 트리는 폴더만
// 이름 순으로, 자산 보기는 지금 폴더의 하위 폴더(먼저)와 자산을 — 검색·필터 중이면 지금 폴더
// 아래 모든 자산 중 맞는 것만 — 정렬해 내준다. 이름 검사·만들기·지우기는 UE AssetViewUtils 규칙을
// 따른다.
//
// 사용 예:
//   BrowserModel model(allocator);
//   (void)model.Seed();
//   Array<uint32> shown(allocator);
//   (void)model.Collect(model.ContentId(), {}, 0, BrowserSortColumn::Name, true, shown);
class BrowserModel final {
public:
    explicit BrowserModel(Allocator& allocator) noexcept;

    // 견본을 채운다(비어 있을 때만 — 아니면 AlreadyExists).
    Result<void> Seed() noexcept;

    uint32 RootId() const noexcept;
    uint32 ContentId() const noexcept;
    // 고정 폴더(All·Content)인지다 — 이름을 바꾸거나 지울 수 없다(UE 마운트 루트, 26.12절).
    bool IsFixed(uint32 id) const noexcept;
    Span<const BrowserItem> Items() const noexcept;
    const BrowserItem* Find(uint32 id) const noexcept;
    uint32 ParentOf(uint32 id) const noexcept;
    bool IsBelow(uint32 id, uint32 ancestor) const noexcept;
    // 폴더 트리 자식(폴더만, 이름 순)이다.
    uint32 FolderCount(uint32 parent) const noexcept;
    uint32 FolderAt(uint32 parent, uint32 index) const noexcept;
    // 루트부터 id까지의 폴더 경로(id 포함)다.
    Result<void> PathTo(uint32 id, Array<uint32>& out) const noexcept;
    // 항목의 폴더 경로("/Game/StarterContent/Materials" — Content가 /Game)다. 자산이면 그 폴더다.
    Result<void> AppendFolderPath(uint32 id, StringBuilderBase& out) const noexcept;

    // 자산 보기 목록이다. query가 비고 typeMask가 0이면 folder의 하위 폴더와 자산, 아니면 folder
    // 아래 모든 자산 중 이름 부분 일치(대소문자 무시)이고 형식 비트(browser_types::Filterable
    // 순서)가 켜진 것이다. 폴더가 먼저다.
    Result<void> Collect(uint32 folder, StringView query, uint32 typeMask, BrowserSortColumn column,
                         bool ascending, Array<uint32>& out) const noexcept;

    // 이름 검사 오류 문구다(통과하면 빈 문자열).
    StringView ValidateName(uint32 id, StringView name, StringBuilderBase& scratch) const noexcept;
    Result<void> Rename(uint32 id, StringView name) noexcept;
    // folder 아래에 type의 새 항목(폴더면 type이 Folder)을 만들고 그 id다.
    Result<uint32> Create(uint32 folder, const BrowserAssetType& type) noexcept;
    // 항목을 지운다(폴더면 아래 전부 — UE 폴더 삭제). 루트·Content는 InvalidArgument다.
    Result<void> Remove(uint32 id) noexcept;
    void SaveAll() noexcept;
    bool AnyDirty() const noexcept;

    // 형식의 필터 비트 번호다(Filterable에 없으면 비어 있다).
    static Optional<usize> FilterIndex(const BrowserAssetType& type) noexcept;

private:
    Result<void> SeedEnvironment(uint32 content) noexcept;
    BrowserItem* FindMutable(uint32 id) noexcept;
    usize IndexOf(uint32 id) const noexcept;
    Result<uint32> Add(uint32 parent, bool folder, const BrowserAssetType& type, StringView name,
                       bool dirty) noexcept;
    bool NameTaken(uint32 parent, bool folder, StringView name, uint32 except) const noexcept;
    bool Precedes(const BrowserItem& a, const BrowserItem& b, BrowserSortColumn column,
                  bool ascending) const noexcept;

    Allocator& allocator_;
    Array<BrowserItem> items_;
    uint32 nextId_ = 0;
    uint32 nextOrder_ = 0;
};

} // namespace rocks::ui::gallery
