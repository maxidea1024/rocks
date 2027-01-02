#pragma once

#include <Core/Delegate.h>
#include <Core/Memory/SharedPtr.h>
#include <Localization/Text.h>
#include <UiFramework/Layout/SizeBox.h>

namespace rocks::ui {

class CheckBox;
class ExpandableArea;
class SearchBox;
class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

// 소스 패널의 펼침 영역 하나다(Docs/Design/RocksStrata 22.5.1절 — UE
// SContentBrowserSourceTreeArea). 머리에 굵은 제목과 검색 단추가 있고, 펼치면 본문이 남은 높이를
// 채운다. 검색 단추를 켜면 영역을 펼치고 제목 아래 검색 칸에 초점을 준다. 단추를 끄거나 영역을
// 접으면 검색 글을 비우고 칸을 감춘다.
//
// 사용 예:
//   auto area = SharedPtr<AssetBrowserSourceArea>::TryMake(allocator, allocator, shaper);
//   (void)area.Value()->Initialize({.title = Text::FromValue("Meadow"),
//                                   .body = tree,
//                                   .expanded = true,
//                                   .onSearch = ..., .onExpansionChanged = ...});
//
// 콜백이 가리키는 것은 이 영역보다 오래 산다. UI 스레드 전용이다.
class AssetBrowserSourceArea final : public ui::SizeBox {
    ROCKS_UI_ELEMENT(AssetBrowserSourceArea, ui::SizeBox)

public:
    struct Args {
        Text title{};
        SharedPtr<ui::Element> body{};
        // SetEmpty(true)일 때 본문 대신 보이는 안내다(없으면 늘 본문이다).
        Text emptyText{};
        bool expanded = true;
        // 검색 글이 바뀔 때다(비우면 빈 값).
        Delegate<void(StringView)> onSearch{};
        Delegate<void(bool)> onExpansionChanged{};
    };

    AssetBrowserSourceArea(Allocator& allocator, SharedPtr<ui::TextShaper> shaper) noexcept;

    // 한 번만 부른다(AlreadyExists). 오류: 빈 본문·셰이퍼 InvalidArgument, 할당·셰이핑 실패.
    Result<void> Initialize(Args&& args) noexcept;

    bool IsExpanded() const noexcept;
    bool IsSearching() const noexcept;
    // 보일 것이 없는지다. 참이면 본문과 검색 칸 대신 안내를 보인다.
    void SetEmpty(bool empty) noexcept;
    bool IsEmpty() const noexcept;
    // 검색을 켜고 끈다(검색 단추와 같다 — user가 초점을 받을 사용자다).
    void SetSearching(bool searching, uint32 user) noexcept;
    // 검색 칸이다(시험·self-test — Initialize 전이면 null).
    ui::SearchBox* Search() const noexcept;
    ui::ExpandableArea* Area() const noexcept;

private:
    Result<SharedPtr<ui::Element>> MakeHeader(const Text& title) noexcept;
    Result<SharedPtr<ui::Element>> MakeBody(const SharedPtr<ui::Element>& body,
                                            const Text& emptyText) noexcept;
    Result<SharedPtr<ui::Element>> MakeEmptyBody(const Text& text) noexcept;
    void HandleExpansion(bool expanded) noexcept;

    Allocator& allocator_;
    SharedPtr<ui::TextShaper> shaper_;
    SharedPtr<ui::ExpandableArea> area_;
    SharedPtr<ui::CheckBox> toggle_;
    SharedPtr<ui::SearchBox> search_;
    SharedPtr<ui::Element> searchRow_;
    // 본문(검색 칸과 body)과 안내다.
    SharedPtr<ui::Element> content_;
    SharedPtr<ui::Element> empty_;
    Delegate<void(StringView)> onSearch_;
    Delegate<void(bool)> onExpansionChanged_;
};

} // namespace rocks::editor
