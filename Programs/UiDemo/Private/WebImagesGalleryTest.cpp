#include "WebImagesGalleryTest.h"

#include "DemoLog.h"
#include "Gallery/GalleryWindow.h"
#include "Gallery/WebImages/WebImagesPage.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/StringBuilder.h>
#include <Platform/Clock.h>
#include <Platform/Thread.h>
#include <PlatformWindow/Window.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <UiFramework/Lists/TileView.h>
#include <UiRemoteImage/RemoteImagePresenter.h>

namespace rocks::ui::gallery {

namespace {

constexpr usize SampleCount = WebImagesGalleryTestCatalog::SampleCount;

bool Fail(StringView step) noexcept {
    Log::Error(LogUiDemo, "Web Images gallery test failed at {Step}", step);
    return false;
}

bool Activate(Button& button) noexcept {
    if (!button.IsEnabled()) {
        return false;
    }

    input::InputEvent input{};
    input.key = input::Key::Enter;
    input.type = input::InputEventType::KeyDown;
    const KeyEvent key{.input = input, .action = NavigationAction::Accept};
    if (!button.OnKeyEvent(key).IsHandled()) {
        return false;
    }

    input.type = input::InputEventType::KeyUp;
    return button.OnKeyEvent(key).IsHandled();
}

// 원격 이미지 서비스는 일이 생기면 창 메시지 대기를 깨운다(Main — WakeMessageWait). 그것으로 깨고,
// GPU 업로드 fence(알림 없음)를 위해 프레임 간격으로도 Pump한다. 시한은 바깥
// 실행(Rocks.ToolTests)이 가진다.
constexpr uint32 GalleryFrameMs = 10;

template <typename Condition>
bool PumpUntil(GalleryWindow& gallery, Condition done) noexcept {
    while (!done()) {
        gallery.PumpRemoteImages();
        const auto counts = gallery.WebImages()->Counts();
        if (counts.active > WebImagesMaxActive ||
            counts.active + counts.queued + counts.ready + counts.failed != SampleCount) {
            return false;
        }

        platform::WaitForMessages(GalleryFrameMs);
        platform::PumpMessages();
    }

    return true;
}

bool DrawnResource(const RemoteImageView& view, PaintList& list, UiTextureId& texture) noexcept {
    list.Clear();
    if (!view.OnPaint(list, 0) || list.Boxes().IsEmpty()) {
        return false;
    }

    texture = list.Boxes()[list.Boxes().Size() - 1].resource;
    return true;
}

// 두 Widgets 이미지의 실제 Load 버튼으로 단계별 요청을 보낸다.
// 서버는 응답 전에 각 타일의 누적 GET 횟수를 검사한다.
bool LoadCheckpoint(GalleryWindow& gallery, StringView baseUrl, StringView name,
                    Allocator& allocator) noexcept {
    const auto& single = gallery.WidgetsSamples().webImage;
    auto url = TryFormat(allocator, "{}/{}", baseUrl, name);
    if (!url || !single.url->Editor().SetText(url.Value().View()) || !Activate(*single.load) ||
        !PumpUntil(gallery, [&]() {
            return single.image->State() != image::RemoteImageState::Loading &&
                   single.customImage->State() != image::RemoteImageState::Loading;
        })) {
        return false;
    }

    PaintList list(allocator);
    UiTextureId regular, custom;
    return single.image->State() == image::RemoteImageState::Ready &&
           single.customImage->State() == image::RemoteImageState::Ready &&
           DrawnResource(*single.image, list, regular) && !regular.IsNull() &&
           DrawnResource(*single.customImage, list, custom) && custom == regular;
}

bool LoadCatalog(GalleryWindow& gallery, WebImagesPage& page) noexcept {
    page.Start();
    if (!page.IsRunning() || !PumpUntil(gallery, [&]() { return !page.IsRunning(); })) {
        return false;
    }

    const auto counts = page.Counts();
    if (counts.active != 0 || counts.queued != 0 || counts.ready != SampleCount - 1 ||
        counts.failed != 1) {
        return false;
    }

    for (usize i = 0; i < SampleCount; ++i) {
        const auto expected =
            i == SampleCount - 1 ? image::RemoteImageState::Failed : image::RemoteImageState::Ready;
        if (!page.Image(i) || page.Image(i)->State() != expected) {
            return false;
        }
    }

    return true;
}

TileView* FindTiles(Element& root) noexcept {
    if (auto* view = ElementCast<TileView>(&root)) {
        return view;
    }

    for (const auto& child : root.ActiveChildren()) {
        if (auto* view = FindTiles(*child)) {
            return view;
        }
    }

    return nullptr;
}

} // namespace

bool VerifyWebImagesPriority(Allocator& allocator, GalleryWindow& gallery,
                             const SharedPtr<DockManager>& area, StringView baseUrl) noexcept {
    auto* page = gallery.WebImages();
    if (!page) {
        return Fail("priority page");
    }

    // 시험 Application은 갤러리 트리에 붙고 요소들이 앱 allocator로 만든 객체(타이머·약한 참조)를
    // 앱보다 오래 쥘 수 있다 — 트리보다 오래 사는 allocator를 쓴다.
    Application app(allocator);
    const auto& single = gallery.WidgetsSamples().webImage;
    const auto sampleBounds = Geometry::Root({64, 64}, {});
    if (!single.image->Arrange(sampleBounds) || !single.customImage->Arrange(sampleBounds)) {
        return Fail("priority checkpoint images");
    }

    app.SetRoot(area);
    if (!area->ActivateTab(GalleryWindow::WebImagesTab)) {
        return Fail("activate priority tab");
    }

    auto* tiles = FindTiles(*page->Root());
    const auto bounds = Geometry::Root({380, 410}, {});
    const auto layout = [&]() noexcept { return app.PrepareLayout(bounds, 1).IsOk(); };
    if (!tiles || !layout()) {
        return Fail("priority viewport");
    }

    tiles->SetScrollIntoViewAlignment(ScrollIntoViewAlignment::Start);
    if (!tiles->ScrollIndexIntoView(64) || !layout() || !tiles->IsItemVisible(65)) {
        return Fail("initial scroll position");
    }

    page->Start();
    if (!PumpUntil(gallery,
                   [&]() noexcept {
                       return page->Image(64) &&
                              page->Image(64)->State() == image::RemoteImageState::Ready;
                   }) ||
        page->Image(0)) {
        return Fail("visible first instead of catalog first");
    }

    // 서버는 처음 제출된 나머지 요청을 끝내지 않는다. 스크롤 뒤 그 응답을 기다리지 않고
    // 화면의 마지막 타일을 받을 수 있어야 한다(큐 순서만 바꾸는 구현의 음성 대조).
    if (!tiles->ScrollToEnd() || !layout() || !tiles->IsItemVisible(SampleCount)) {
        return Fail("scroll while old transfers are blocked");
    }

    if (!PumpUntil(gallery,
                   [&]() noexcept {
                       for (usize index = 0; index < SampleCount; ++index) {
                           if (tiles->IsItemVisible(index + 1) &&
                               (!page->Image(index) ||
                                page->Image(index)->State() != image::RemoteImageState::Ready)) {
                               return false;
                           }
                       }

                       return true;
                   }) ||
        !page->Image(64) || page->Image(64)->State() != image::RemoteImageState::Ready ||
        page->Counts().failed != 0) {
        return Fail("visible tiles bypass blocked offscreen transfers");
    }

    page->Stop();
    return LoadCheckpoint(gallery, baseUrl, "priority-complete", allocator) ||
           Fail("priority completion");
}

Result<void> WebImagesGalleryTestCatalog::Initialize(StringView baseUrl) noexcept {
    if (!baseUrl.StartsWith("http://127.0.0.1:") || !urls_.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto reserved = urls_.TryReserve(SampleCount);
    if (!reserved) {
        return reserved;
    }

    for (usize i = 0; i < SampleCount; ++i) {
        auto url = TryFormat(allocator_, "{}/sample/{}", baseUrl, i);
        if (!url) {
            return Result<void>::Failure(url.Error());
        }

        auto added = urls_.TryEmplaceBack(Move(url.Value()));
        if (!added) {
            return Result<void>::Failure(added.Error());
        }

        const auto full = added.Value()->View();
        samples_[i] = {
            full.SliceBytes(baseUrl.ByteCount() + 1, full.ByteCount() - baseUrl.ByteCount() - 1),
            full};
    }

    return Result<void>::Success();
}

bool VerifyWebImagesGallery(GalleryWindow& gallery, StringView baseUrl) noexcept {
    auto* page = gallery.WebImages();
    const auto& single = gallery.WidgetsSamples().webImage;
    if (!page || !single.image || !single.customImage || !single.clear || !single.load ||
        !single.url || page->IsRunning() || page->Counts().queued != SampleCount ||
        page->Counts().active != 0 || single.image->State() != image::RemoteImageState::Empty ||
        single.customImage->State() != image::RemoteImageState::Empty) {
        return Fail("initial controls");
    }

    SystemAllocator allocator;
    PaintList list(allocator);
    UiTextureId regular, custom;
    const Geometry bounds = Geometry::Root({64, 64}, {});
    if (!single.image->Arrange(bounds) || !single.customImage->Arrange(bounds) ||
        !DrawnResource(*single.image, list, regular) ||
        !DrawnResource(*single.customImage, list, custom) || !regular.IsNull() || custom.IsNull()) {
        return Fail("default and checker placeholders");
    }

    if (!LoadCheckpoint(gallery, baseUrl, "startup", allocator) || !LoadCatalog(gallery, *page) ||
        !LoadCheckpoint(gallery, baseUrl, "cold", allocator)) {
        return Fail("initial network load");
    }

    page->Start();
    if (!PumpUntil(gallery, [&]() { return page->Counts().ready > 0; }) || !page->IsRunning()) {
        return Fail("stop setup");
    }

    page->Stop();
    const auto stopped = page->Counts();
    if (page->IsRunning() || stopped.active != 0 || stopped.ready == 0 || !page->Image(0) ||
        page->Image(0)->State() != image::RemoteImageState::Ready ||
        !LoadCheckpoint(gallery, baseUrl, "stopped", allocator) ||
        page->Counts().ready != stopped.ready) {
        return Fail("stop preserves displayed tiles");
    }

    if (!LoadCatalog(gallery, *page) || !LoadCheckpoint(gallery, baseUrl, "warm", allocator)) {
        return Fail("warm restart");
    }

    page->Start();
    (void)gallery.PumpRemoteImages();
    if (!page->IsRunning() || page->Counts().queued == SampleCount) {
        return Fail("clear during bulk load");
    }

    if (!Activate(*single.clear) || single.load->IsEnabled() || single.clear->IsEnabled() ||
        page->IsRunning() || page->Counts().queued != SampleCount ||
        single.image->State() != image::RemoteImageState::Empty ||
        single.customImage->State() != image::RemoteImageState::Empty) {
        return Fail("begin clear");
    }

    page->Start();
    if (page->IsRunning() || !PumpUntil(gallery, [&]() { return single.load->IsEnabled(); }) ||
        !single.clear->IsEnabled()) {
        return Fail("clear barrier");
    }

    for (usize i = 0; i < SampleCount; ++i) {
        if (page->Image(i) && page->Image(i)->State() != image::RemoteImageState::Empty) {
            return Fail("cleared tiles");
        }
    }

    if (!LoadCheckpoint(gallery, baseUrl, "cleared", allocator) || !LoadCatalog(gallery, *page) ||
        !LoadCheckpoint(gallery, baseUrl, "complete", allocator)) {
        return Fail("reload after clear");
    }

    return true;
}

} // namespace rocks::ui::gallery
