#pragma once

#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Optional.h>
#include <Core/Text/String.h>
#include <UiCore/Element.h>
#include <UiCore/Styles/ButtonStyle.h>

namespace rocks::ui {

class Button;
class Image;
class MenuAnchor;
class TextLabel;
class TextShaper;

// 구분 화살표 크기다(UE "BreadcrumbTrail.Delimiter" — Docs/Design/UiToolkit 26.7절). 조각 버튼 안
// 여백은 테마 키 "Breadcrumb.ButtonPadding"이다(42.7절 UWS3a3).
inline constexpr float BreadcrumbDelimiterSize = 16.0f;

// 조각을 차례로 잇는 경로 표시다(Docs/Design/UiToolkit 26.7절 — UE SBreadcrumbTrail). 조각마다
// 글자와 앱 값(data)을 두고 조각 사이에 구분 화살표를 둔다. 조각을 누르면 콜백(data)이고, 기본은 그
// 뒤 조각을 버린다(UE PersistentBreadcrumbs 끔 — 켜면 남긴다). 구분 화살표 메뉴가 묶이면 화살표를
// 눌러 그 조각의 하위 메뉴를 연다(UE GetCrumbMenuContent). 폭이 모자라면 앞 조각부터 접어 "…"
// 메뉴로 둔다(Rocks 보강 — UE는 잘린다). 조각 버튼 스타일 키 "BreadcrumbButton".
//
// 사용 예(Content Browser 경로):
//   auto trail = SharedPtr<Breadcrumb>::TryMake(allocator, allocator, shaper);
//   (void)trail.Value()->Initialize(13);
//   (void)trail.Value()->PushCrumb("All", 0);
//   (void)trail.Value()->PushCrumb("Content", contentFolder);
//   trail.Value()->SetOnCrumbClicked(Delegate<void(uint64)>::CreateLambda(
//       [&](uint64 folder) noexcept { browser.Go(folder); }));
class ROCKS_TOOLELEMENTS_API Breadcrumb final : public Element {
    ROCKS_UI_ELEMENT(Breadcrumb, Element)

public:
    // 구분 화살표 메뉴다(앞 조각 번호 — 그 조각의 하위 항목).
    using CrumbMenu = Delegate<Result<SharedPtr<Element>>(usize)>;

    Breadcrumb(Allocator& allocator, SharedPtr<TextShaper> shaper) noexcept;
    ~Breadcrumb() noexcept override;

    // 한 번만 부른다(AlreadyExists). 글꼴 크기가 양의 유한수가 아니면 InvalidArgument다.
    Result<void> Initialize(float fontSize) noexcept;
    Result<void> PushCrumb(StringView text, uint64 data) noexcept;
    // 마지막 조각을 빼고 그 값이다(없으면 비어 있다).
    Optional<uint64> PopCrumb() noexcept;
    void ClearCrumbs() noexcept;
    usize CrumbCount() const noexcept;
    StringView CrumbText(usize index) const noexcept;
    uint64 CrumbData(usize index) const noexcept;
    void SetPersistent(bool persistent) noexcept;
    void SetShowLeadingDelimiter(bool show) noexcept;
    void SetOnCrumbClicked(Delegate<void(uint64)>&& callback) noexcept;
    void SetCrumbMenu(CrumbMenu&& factory) noexcept;
    // 조각 누름과 같다(시험·키보드): 콜백 뒤 영구가 아니면 그 뒤 조각을 버린다.
    void ClickCrumb(usize index) noexcept;
    // 시험: 접힌(… 메뉴로 간) 앞 조각 수, 조각 버튼, 조각 뒤 구분 화살표.
    usize CollapsedCount() const noexcept;
    Button* CrumbButton(usize index) const noexcept;
    MenuAnchor* DelimiterButton(usize index) const noexcept;

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const Geometry& geometry) noexcept override;

private:
    struct Crumb {
        explicit Crumb(Allocator& allocator) noexcept : text(allocator) {
        }

        String text;
        uint64 data = 0;
        SharedPtr<Button> button;
        // 이 조각 뒤 구분 화살표다(마지막 조각도 둔다 — 그 하위 메뉴).
        SharedPtr<MenuAnchor> delimiter;
    };

    // 조각 버튼 스타일("BreadcrumbButton")과 안 여백("Breadcrumb.ButtonPadding")을 다시 넣는다.
    void ApplyStyles(const UiHostServices& host) noexcept override;
    Result<SharedPtr<MenuAnchor>> MakeDelimiter(usize index) noexcept;
    Result<SharedPtr<Element>> MakeOverflowMenu() noexcept;
    Result<SharedPtr<TextLabel>> MakeLabel(StringView text, float fontSize) noexcept;
    void RefreshDelimiters() noexcept;

    Allocator& allocator_;
    SharedPtr<TextShaper> shaper_;
    float fontSize_ = 0;
    bool initialized_ = false;
    bool persistent_ = false;
    bool leadingDelimiter_ = false;
    ButtonStyle buttonStyle_;
    Vec4 buttonPadding_{};
    Array<Crumb> crumbs_;
    SharedPtr<MenuAnchor> overflow_;
    SharedPtr<Image> leading_;
    usize collapsed_ = 0;
    Delegate<void(uint64)> clicked_;
    CrumbMenu menu_;
};

} // namespace rocks::ui
