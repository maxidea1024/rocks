#pragma once

#include <EditorFramework/MessageLog/MessageLogListSource.h>
#include <EditorFramework/MessageLog/MessageLogListing.h>

#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>
#include <Localization/Text.h>
#include <UiCore/Element.h>
#include <UiFramework/Application/Platform.h>

namespace rocks::ui {

class Frame;
class ListView;
class Splitter;
class TextLabel;
class TextShaper;
class UiTimer;

} // namespace rocks::ui

namespace rocks::editor {

class MessageLogCategorySource;
class MessageLogListView;
class MessageLogRegistry;
class SourceCodeAccess;

// Message Log 패널 내용이다(Docs/Design/ScriptRuntime/37-EI6f4d.ko.md 32.126절 d3-D5 — UE
// SMessageLog). Panel 바탕에 여백을 두고, 분할 막대(10)가 왼쪽 범주 목록(이름과 메시지 수)과 오른쪽
// 메시지 목록 (MessageLogListView — 고른 범주의 listing)을 0.28 : 0.72로 나눈다. 0.2 s마다
// 등록부·listing Version을 보고 바뀐 때만 다시 짓는다.
//
// 사용 예(패널 내용 함수):
//   auto view = SharedPtr<MessageLogView>::TryMake(allocator, allocator, shaper,
//                                                  *context.messageLogs, context.sourceCode,
//                                                  clipboard);
//   if (auto ready = view.Value()->Initialize(); !ready) { ... }
//
// 수명: 등록부·원천 열기 서비스는 이 내용보다 오래 산다(셸 수명). UI 스레드에서만 쓴다.
class MessageLogView final : public ui::Element, private MessageLogListSource {
    ROCKS_UI_ELEMENT(MessageLogView, ui::Element)

public:
    // 고른 범주가 없음을 나타내는 값이다.
    static constexpr usize NoListing = IndexNone;

    MessageLogView(Allocator& allocator, SharedPtr<ui::TextShaper> shaper,
                   MessageLogRegistry& registry, SourceCodeAccess* sourceCode,
                   ui::Platform platform) noexcept;
    ~MessageLogView() noexcept override;

    // 부품을 만들고 첫 listing(보이기 요청이 있으면 그것)을 고른다. 오류: 할당 실패, 빈 shaper
    // InvalidArgument, 두 번 부르면 AlreadyExists.
    Result<void> Initialize() noexcept;

    // 등록부·고른 listing의 Version이나 보이기 요청을 보고 바뀐 때만 다시 짓는다(타이머 — 시험은
    // 직접 부른다).
    void Refresh() noexcept;

    // 고른 범주의 등록부 index다(없으면 NoListing).
    usize SelectedListing() const noexcept {
        return selectedListing_;
    }

    // 고른 listing이다(없으면 nullptr).
    MessageLogListing* SelectedListingObject() const noexcept;

    // 등록부 index(< 등록부 Count) 범주를 고르고 메시지 목록을 다시 짓는다(선택은 지운다). 범주
    // 목록이 낡았으면 먼저 다시 짓는다. 오류: 범위 밖 InvalidArgument.
    Result<void> SelectListing(usize index) noexcept;

    // 범주 목록의 범주 수다(등록부 수와 같다 — 마지막 다시 짓기 때).
    usize CategoryCount() const noexcept;
    const Text& CategoryName(usize index) const noexcept;
    // 범주의 메시지 수다(마지막으로 본 값 — 행이 "이름 (수)"로 보인다).
    usize CategoryMessageCount(usize index) const noexcept;

    // 부품이다(시험·self-test — Initialize 뒤).
    MessageLogListView& List() const noexcept {
        return *list_;
    }

    ui::ListView* Categories() const noexcept {
        return categories_.Get();
    }

    ui::TextLabel* EmptyHint() const noexcept {
        return emptyHint_.Get();
    }

    const SharedPtr<ui::TextShaper>& Shaper() const noexcept {
        return shaper_;
    }

    static uint64 KeyOf(usize index) noexcept {
        return static_cast<uint64>(index) + 1;
    }

    static usize IndexOf(uint64 key) noexcept {
        return key == 0 ? NoListing : static_cast<usize>(key - 1);
    }

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;
    // 범주 목록에 초점이 있어도 메시지 목록의 키(Copy·Enter)를 쓴다.
    ui::KeyReply OnKeyEvent(const ui::KeyEvent& key) noexcept override;
    void OnUiHostServicesChanged() noexcept override;

private:
    // --- MessageLogListSource ---
    MessageLogListing* Listing() const noexcept override;
    uint64 Version() const noexcept override;
    void Update() noexcept override;

    Result<void> BuildLeft(ui::Splitter& splitter) noexcept;
    Result<void> BuildRight(ui::Splitter& splitter) noexcept;
    // 범주 목록을 등록부로 다시 짓고 고른 listing을 잇는다. 메시지 목록은 부른 쪽이 다시 짓는다.
    void RebuildCategories() noexcept;
    // 메시지 수가 바뀐 범주가 있으면 범주 행을 다시 묶는다.
    void UpdateCategoryCounts() noexcept;
    void PickListing(usize index) noexcept;
    // 안내 글과 메시지 목록 가운데 하나를 보인다.
    void ShowHint() noexcept;

    Allocator& allocator_;
    SharedPtr<ui::TextShaper> shaper_;
    MessageLogRegistry& registry_;
    SourceCodeAccess* sourceCode_;
    ui::Platform platform_;
    Array<Text> categoryNames_;
    // categoryNames_와 같은 자리의 메시지 수다.
    Array<usize> categoryCounts_;
    SharedPtr<ui::Frame> frame_;
    SharedPtr<MessageLogCategorySource> categorySource_;
    SharedPtr<ui::Splitter> splitter_;
    SharedPtr<ui::ListView> categories_;
    SharedPtr<MessageLogListView> list_;
    SharedPtr<ui::TextLabel> emptyHint_;
    SharedPtr<ui::UiTimer> timer_;
    usize selectedListing_ = NoListing;
    // 마지막으로 범주를 다시 지을 때의 등록부 Version이다.
    uint64 registryVersion_ = 0;
    // 고른 listing을 바꾼 횟수다(1부터 — MessageLogListSource::Version).
    uint64 selectionVersion_ = 1;
    // 고른 listing의 등록 번호다(등록부가 바뀌어도 같은 listing을 잇는다 — 0은 없음).
    uint32 selectedSerial_ = 0;
    // 범주 목록을 코드가 고르는 중이다(선택 바뀜 알림을 무시한다).
    bool selectingCategory_ = false;
    bool initialized_ = false;
};

} // namespace rocks::editor
