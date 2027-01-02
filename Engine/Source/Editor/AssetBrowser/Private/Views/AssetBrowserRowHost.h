#pragma once

#include <AssetBrowser/AssetBrowserUserSettings.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Text/StringView.h>
#include <Localization/Text.h>
#include <Object/AssetId.h>
#include <UiCore/DragOverReply.h>
#include <UiFramework/Controls/TextCommitReason.h>

namespace rocks::ui {

struct DragEvent;
class HeaderRow;
class ListView;
class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

class AssetBrowserModel;
class AssetKindRegistry;
class AssetThumbnailService;
struct AssetBrowserType;

// 자산 행(AssetBrowserAssetRow)이 보는 본체다(Docs/Design/RocksStrata 33.13절 3 — Asset Browser
// 보기와 에셋 선택기가 같은 행을 쓴다, UE SAssetView를 브라우저와 선택기가 같이 쓰는 것과 같다).
// 본체가 행보다 오래 산다. UI 스레드 전용이다.
class AssetBrowserRowHost {
public:
    virtual ~AssetBrowserRowHost() = default;

    virtual const AssetBrowserModel& Model() const noexcept = 0;
    virtual const SharedPtr<ui::TextShaper>& Shaper() const noexcept = 0;
    // 행이 임시 레이블(열 폭 재기)에 쓰는 allocator다.
    virtual Allocator& RowAllocator() const noexcept = 0;
    // 종류 등록부다(타일 재생 단추가 종류 미리듣기를 찾는다 — 없으면 null이고 단추도 없다).
    virtual const AssetKindRegistry* Kinds() const noexcept = 0;
    // 목록 부품 키의 에셋이다(폴더 카드·임시 항목·모르는 키는 null id).
    virtual AssetId AssetIdOf(uint64 key) const noexcept = 0;
    // 저장할 변경이 있는 에셋인지다(타일과 목록 아이콘의 별표).
    virtual bool IsUnsaved(AssetId asset) const noexcept {
        (void)asset;
        return false;
    }

    // 지금 보이는 목록 부품 키다(보기 순서).
    virtual Span<const uint64> Shown() const noexcept = 0;
    // 타일 그림을 만드는 썸네일 서비스다(없으면 null — 종류 그림만 보인다, 52장).
    virtual AssetThumbnailService* Thumbnails() const noexcept {
        return nullptr;
    }

    // 타일 크기 단계다(52.4절 11 — 크기를 바꾸지 않는 본체는 Medium이다).
    virtual AssetThumbnailSize ThumbnailSize() const noexcept {
        return AssetThumbnailSize::Medium;
    }

    // 폴더 카드 이름·형식 글자다(폴더 카드가 없는 본체는 빈 글).
    virtual StringView FolderLabel(uint32 folder) const noexcept = 0;
    virtual StringView FolderTypeName() const noexcept = 0;
    // 형식 칸 표시 문구와 그것을 지금 문맥으로 푼 글자다.
    virtual Text TypeText(const AssetBrowserType& type) const noexcept = 0;
    virtual StringView TypeLabel(const AssetBrowserType& type) const noexcept = 0;
    // 지금 보이는 목록 부품이다(없으면 null).
    virtual ui::ListView* AssetView() const noexcept = 0;
    // 목록 보기 열 머리다(null이면 행이 [아이콘 + 이름 | 형식]으로 스스로 나눈다).
    virtual ui::HeaderRow* Header() const noexcept = 0;
    // 이름 편집 검사·확정이다(이름을 바꾸지 않는 본체는 거부·무시).
    virtual bool ValidateName(uint64 key, StringView name, Text& error) const noexcept = 0;
    virtual void CommitRename(uint64 key, StringView name,
                              ui::TextCommitReason reason) noexcept = 0;
    // 폴더 카드 끌어 놓기다(받지 않는 본체는 Unhandled·거짓).
    virtual ui::DragOverReply DragOverFolder(uint64 key, const ui::DragEvent& event) noexcept = 0;
    virtual void LeaveFolder(const ui::DragEvent& event) noexcept = 0;
    virtual bool DropOnFolder(uint64 key, const ui::DragEvent& event) noexcept = 0;
};

} // namespace rocks::editor
