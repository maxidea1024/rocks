#include <Core/Memory/SystemAllocator.h>
#include <Platform/Clock.h>
#include <Platform/Thread.h>
#include <TestSupport/Test.h>
#include <UiCore/PaintList.h>
#include <UiCore/Rendering/NullUiRenderer.h>
#include <UiRemoteImage/RemoteImagePresenter.h>

namespace rocks::test {
bool RegisterProcessProbe(const char* mode,
                          int (*function)(int, const char* const*) noexcept) noexcept;
}

namespace remote_image_presenter_tests_file {

using namespace rocks;
using namespace rocks::ui;
using image::RemoteImageService;
using image::RemoteImageState;

constexpr Vec2 ViewSize{96, 48};
constexpr LinearColor LoadingColor{0, 1, 0, 1};
constexpr LinearColor FailureColor{1, 0, 0, 1};
constexpr int32 Layer = 7;

bool WaitForView(RemoteImagePresenter& presenter, const RemoteImageView& view) noexcept {
    constexpr uint64 timeoutNs = 10'000'000'000ull;
    const uint64 startNs = platform::MonotonicNanoseconds();
    while (view.State() == RemoteImageState::Loading) {
        if (!presenter.Pump() && view.State() == RemoteImageState::Loading) {
            return false;
        }
        if (platform::MonotonicNanoseconds() - startNs >= timeoutNs) {
            return false;
        }
        platform::SleepFor(1);
    }
    return true;
}

Result<SharedPtr<RemoteImageView>> MakeView(Allocator& allocator) noexcept {
    auto view = SharedPtr<RemoteImageView>::TryMake(allocator, allocator);
    if (!view) {
        return view;
    }
    auto& image = *view.Value();
    auto result = image.SetImageSize(ViewSize);
    if (result) {
        result = image.SetPlaceholderBrushes(Brush::RoundedBox(LoadingColor, 0),
                                             Brush::RoundedBox(FailureColor, 0));
    }
    if (result) {
        result = image.Arrange(Geometry::Root(ViewSize, {}));
    }
    return result ? Move(view) : Result<SharedPtr<RemoteImageView>>::Failure(result.Error());
}

bool PaintOne(const RemoteImageView& view, PaintList& list) noexcept {
    list.Clear();
    return view.ComputeDesiredSize(1) == ViewSize && view.OnPaint(list, Layer) &&
           list.Boxes().Size() == 1 && list.Boxes()[0].layer == Layer;
}

bool ShowsPlaceholder(const RemoteImageView& view, PaintList& list, LinearColor color) noexcept {
    if (!PaintOne(view, list)) {
        return false;
    }

    const auto& box = list.Boxes()[0];
    return box.resource.IsNull() && box.color == color && box.geometry.size == ViewSize;
}

UiTextureId DrawnTexture(const RemoteImageView& view, PaintList& list) noexcept {
    if (view.State() != RemoteImageState::Ready || !PaintOne(view, list)) {
        return {};
    }
    const auto& box = list.Boxes()[0];
    const auto bounds = box.geometry.WindowBounds();
    // 정사각형 원본은 96x48 슬롯에서 48x48로 가운데 정렬된다.
    if (box.geometry.size != Vec2(48, 48) || !bounds || bounds.Value().min != Vec2(24, 0) ||
        bounds.Value().max != Vec2(72, 48)) {
        return {};
    }
    return box.resource;
}

int SharedTexture(RemoteImageService& service, NullUiRenderer& renderer, Allocator& allocator,
                  StringView url) noexcept {
    auto first = MakeView(allocator);
    auto second = MakeView(allocator);
    auto third = MakeView(allocator);
    if (!first || !second || !third) {
        return 10;
    }

    RemoteImagePresenter presenter(allocator, service, renderer);
    PaintList list(allocator);
    if (!presenter.SetUrl(first.Value(), url) || !presenter.SetUrl(second.Value(), url) ||
        first.Value()->State() != RemoteImageState::Loading ||
        !ShowsPlaceholder(*first.Value(), list, LoadingColor) ||
        !WaitForView(presenter, *first.Value())) {
        return 11;
    }

    const auto texture = DrawnTexture(*first.Value(), list);
    if (texture.IsNull() || DrawnTexture(*second.Value(), list) != texture ||
        renderer.LiveTextures() != 1 || !presenter.SetUrl(third.Value(), url) ||
        DrawnTexture(*third.Value(), list) != texture) {
        return 12;
    }

    // 명시적으로 URL을 지우거나 뷰가 파괴되어도 다른 표시자의 텍스처는 살아 있다.
    if (!presenter.SetUrl(first.Value(), {}) || first.Value()->State() != RemoteImageState::Empty) {
        return 13;
    }
    second.Value().Reset();
    if (renderer.LiveTextures() != 1 || DrawnTexture(*third.Value(), list) != texture ||
        !renderer.DescribeTexture(texture)) {
        return 14;
    }
    third.Value().Reset();
    return renderer.LiveTextures() == 0 && !renderer.DescribeTexture(texture) ? 0 : 15;
}

int ReplaceWhileLoading(RemoteImageService& service, NullUiRenderer& renderer, Allocator& allocator,
                        const char* const* urls) noexcept {
    auto current = MakeView(allocator);
    auto other = MakeView(allocator);
    if (!current || !other) {
        return 20;
    }

    PaintList list(allocator);
    {
        RemoteImagePresenter presenter(allocator, service, renderer);
        if (!presenter.SetUrl(current.Value(), urls[0]) ||
            !presenter.SetUrl(other.Value(), urls[0]) ||
            !presenter.SetUrl(current.Value(), urls[1]) ||
            !WaitForView(presenter, *current.Value())) {
            return 21;
        }
        const auto currentTexture = DrawnTexture(*current.Value(), list);
        if (currentTexture.IsNull() || other.Value()->State() != RemoteImageState::Loading ||
            !ShowsPlaceholder(*other.Value(), list, LoadingColor)) {
            return 22;
        }

        // 서버가 이전 URL 응답을 보류한다. 교체한 브러시를 검사한 뒤 응답을 풀고 다시 그린다.
        auto release = service.Request(urls[2]);
        if (!release || !WaitForView(presenter, *other.Value())) {
            return 23;
        }
        const auto previousTexture = DrawnTexture(*other.Value(), list);
        if (previousTexture.IsNull() || previousTexture == currentTexture ||
            DrawnTexture(*current.Value(), list) != currentTexture ||
            renderer.LiveTextures() != 2) {
            return 24;
        }
        other.Value().Reset();
        if (renderer.LiveTextures() != 1 || renderer.DescribeTexture(previousTexture)) {
            return 25;
        }
    }

    // presenter가 먼저 소멸해도 뷰에 해제한 텍스처 핸들이 남지 않는다.
    return current.Value()->State() == RemoteImageState::Empty && renderer.LiveTextures() == 0 &&
                   ShowsPlaceholder(*current.Value(), list, LoadingColor)
               ? 0
               : 26;
}

int FailureBrush(RemoteImageService& service, NullUiRenderer& renderer, Allocator& allocator,
                 const char* const* urls) noexcept {
    auto image = MakeView(allocator);
    if (!image) {
        return 30;
    }

    RemoteImagePresenter presenter(allocator, service, renderer);
    PaintList list(allocator);
    if (!presenter.SetUrl(image.Value(), urls[0]) || !WaitForView(presenter, *image.Value()) ||
        image.Value()->State() != RemoteImageState::Failed ||
        image.Value()->Error() != ErrorCode::NotFound || renderer.LiveTextures() != 0 ||
        !ShowsPlaceholder(*image.Value(), list, FailureColor)) {
        return 31;
    }

    if (!presenter.SetUrl(image.Value(), urls[1]) ||
        !ShowsPlaceholder(*image.Value(), list, LoadingColor) ||
        !WaitForView(presenter, *image.Value()) || image.Value()->Error() != ErrorCode::None ||
        DrawnTexture(*image.Value(), list).IsNull()) {
        return 32;
    }
    return 0;
}

int UploadBudget(RemoteImageService& service, NullUiRenderer& renderer, Allocator& allocator,
                 const char* const* urls) noexcept {
    auto first = service.Request(urls[0]);
    auto second = service.Request(urls[1]);
    if (!first || !second) {
        return 40;
    }
    constexpr uint64 timeoutNs = 10'000'000'000ull;
    const uint64 startNs = platform::MonotonicNanoseconds();
    while (first.Value().State() == RemoteImageState::Loading ||
           second.Value().State() == RemoteImageState::Loading) {
        service.Pump();
        if (platform::MonotonicNanoseconds() - startNs >= timeoutNs) {
            return 41;
        }
        platform::SleepFor(1);
    }
    if (first.Value().State() != RemoteImageState::Ready ||
        second.Value().State() != RemoteImageState::Ready) {
        return 42;
    }

    auto a = MakeView(allocator);
    auto b = MakeView(allocator);
    PaintList list(allocator);
    if (!a || !b) {
        return 43;
    }
    {
        // 두 CPU 결과를 미리 준비해 네트워크 도착 순서가 업로드 한도 시험에 영향을 주지 않는다.
        RemoteImagePresenter presenter(allocator, service, renderer, {.maxUploadsPerPump = 1});
        if (!presenter.SetUrl(a.Value(), urls[0]) || !presenter.SetUrl(b.Value(), urls[1]) ||
            !presenter.Pump() || renderer.LiveTextures() != 1 ||
            (a.Value()->State() == RemoteImageState::Ready) ==
                (b.Value()->State() == RemoteImageState::Ready)) {
            return 44;
        }
        (void)presenter.Pump();
        if (renderer.LiveTextures() != 2 || DrawnTexture(*a.Value(), list).IsNull() ||
            DrawnTexture(*b.Value(), list).IsNull()) {
            return 45;
        }
    }
    RemoteImagePresenter constrained(allocator, service, renderer, {.maxResidentBytes = 3});
    if (!constrained.SetUrl(a.Value(), urls[0]) || !WaitForView(constrained, *a.Value()) ||
        a.Value()->State() != RemoteImageState::Failed ||
        a.Value()->Error() != ErrorCode::CapacityExceeded ||
        !ShowsPlaceholder(*a.Value(), list, FailureColor) || renderer.LiveTextures() != 0) {
        return 46;
    }
    return 0;
}

int PresenterProbe(int argc, const char* const* argv) noexcept {
    if (argc != 7) {
        return 2;
    }
    SystemAllocator allocator;
    RemoteImageService service(allocator);
    NullUiRenderer renderer(allocator);
    if (!service.Initialize()) {
        return 3;
    }
    const StringView scenario(argv[3]);
    if (scenario == "ui-share") {
        return SharedTexture(service, renderer, allocator, argv[4]);
    }
    if (scenario == "ui-replace") {
        return ReplaceWhileLoading(service, renderer, allocator, argv + 4);
    }
    if (scenario == "ui-failure") {
        return FailureBrush(service, renderer, allocator, argv + 4);
    }
    if (scenario == "ui-upload-budget") {
        return UploadBudget(service, renderer, allocator, argv + 4);
    }
    return 4;
}

const bool ProbeRegistered = rocks::test::RegisterProcessProbe("ui-remote-image", &PresenterProbe);

TEST(RemoteImage_UiPresenterProbeRegistration) {
    CHECK(ProbeRegistered);
}

} // namespace remote_image_presenter_tests_file
