#include <Core/Memory/SystemAllocator.h>
#include <Platform/Clock.h>
#include <Platform/Sync.h>
#include <Platform/Thread.h>
#include <TestSupport/Test.h>
#include <UiCore/PaintList.h>
#include <UiCore/Rendering/NullUiRenderer.h>
#include <UiCore/ManualClock.h>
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

// 서비스가 Pump할 일을 알리는 사건이다(onProgress). presenter는 GPU 업로드 fence도 보므로 알림이
// 없어도 이 프레임 간격으로 Pump한다(fence 진행은 알림이 없다). 시한은 바깥 실행이 가진다.
platform::ManualResetEvent ServiceProgress;
constexpr uint32 PresenterFrameMs = 10;

Delegate<void()> ProgressNotifier() noexcept {
    return Delegate<void()>::CreateLambda([]() noexcept { ServiceProgress.Signal(); });
}

bool WaitForFrame() noexcept {
    const auto waited = ServiceProgress.Wait(PresenterFrameMs);
    return waited == platform::WaitResult::Signaled || waited == platform::WaitResult::TimedOut;
}

bool WaitForView(RemoteImagePresenter& presenter, const RemoteImageView& view) noexcept {
    for (;;) {
        ServiceProgress.Reset();
        const bool pending = presenter.Pump();
        if (view.State() != RemoteImageState::Loading) {
            return true;
        }

        if (!pending || !WaitForFrame()) {
            return false;
        }
    }
}

Result<SharedPtr<RemoteImageView>> MakeView(Allocator& allocator) noexcept {
    auto view = SharedPtr<RemoteImageView>::TryMake(allocator, allocator);
    if (!view) {
        return view;
    }

    auto& image = *view.Value();
    // 기존 자원·수명 검사는 전환 시각과 독립적으로 한다. 전환은 Reveal에서 수동 시계로 검사한다.
    (void)image.SetFadeInDuration(0);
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

class PlaceholderResolver final : public VectorImageResolver {
public:
    Result<ResolvedVectorImage> Resolve(VectorImageKey key, uint32 width,
                                        uint32 height) noexcept override {
        if (width && height) {
            if (key == VectorImageKey::FromPath("Common/Image")) {
                return Result<ResolvedVectorImage>::Success({SlotHandle{7, 1}, {{0, 0}, {1, 1}}});
            }

            if (key == VectorImageKey::FromPath("Common/BrokenImage")) {
                return Result<ResolvedVectorImage>::Success({SlotHandle{8, 1}, {{0, 0}, {1, 1}}});
            }
        }

        return Result<ResolvedVectorImage>::Failure(ErrorCode::NotFound);
    }

    uint64 Revision() const noexcept override {
        return 0;
    }
};

int FailureBrush(RemoteImageService& service, NullUiRenderer& renderer, Allocator& allocator,
                 const char* const* urls, ErrorCode expected) noexcept {
    auto image = MakeView(allocator);
    auto standard = SharedPtr<RemoteImageView>::TryMake(allocator, allocator);
    if (!image || !standard || !standard.Value()->Arrange(Geometry::Root(ViewSize, {})) ||
        !standard.Value()->SetFadeInDuration(0)) {
        return 30;
    }

    RemoteImagePresenter presenter(allocator, service, renderer);
    PaintList list(allocator);
    PlaceholderResolver icons;
    list.SetVectorImageResolver(&icons);
    if (!presenter.SetUrl(image.Value(), urls[0]) || !presenter.SetUrl(standard.Value(), urls[0]) ||
        !WaitForView(presenter, *image.Value()) ||
        image.Value()->State() != RemoteImageState::Failed || image.Value()->Error() != expected ||
        renderer.LiveTextures() != 0 || !ShowsPlaceholder(*image.Value(), list, FailureColor)) {
        return 31;
    }

    list.Clear();
    if (!standard.Value()->OnPaint(list, Layer) || list.Boxes().Size() != 2 ||
        list.Boxes()[1].resource != SlotHandle{8, 1} ||
        standard.Value()->ShouldShowLoadingIndicator()) {
        return 32;
    }

    const auto retry = expected == ErrorCode::CorruptData ? urls[0] : urls[1];
    if (!presenter.SetUrl(image.Value(), retry) || !presenter.SetUrl(standard.Value(), retry) ||
        !ShowsPlaceholder(*image.Value(), list, LoadingColor) ||
        !WaitForView(presenter, *image.Value()) || image.Value()->Error() != ErrorCode::None ||
        DrawnTexture(*image.Value(), list).IsNull() ||
        standard.Value()->State() != RemoteImageState::Ready) {
        return 33;
    }

    list.Clear();
    if (!standard.Value()->OnPaint(list, Layer) || list.Boxes().Size() != 1 ||
        list.Boxes()[0].resource.IsNull() || list.Boxes()[0].resource == SlotHandle{8, 1}) {
        return 34;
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

    for (;;) {
        ServiceProgress.Reset();
        service.Pump();
        if (first.Value().State() != RemoteImageState::Loading &&
            second.Value().State() != RemoteImageState::Loading) {
            break;
        }

        if (!WaitForFrame()) {
            return 41;
        }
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

// Null 렌더러의 실제 리소스 테이블을 쓰고 초기 GPU 전송 완료 시점만 시험이 정한다.
class UploadProbeRenderer final : public UiRenderer {
public:
    explicit UploadProbeRenderer(Allocator& allocator) noexcept
        : UiRenderer(allocator), renderer(allocator) {
    }

    NullUiRenderer renderer;
    bool hold = false;
    bool lost = false;
    uint32 uploads = 0;

    Result<UiTextureId> CreateTexture(const UiTextureDesc& desc,
                                      Span<const uint8> data) noexcept override {
        auto result = renderer.CreateTexture(desc, data);
        if (result) {
            ++uploads;
        }

        return result;
    }

    void ReleaseTexture(UiTextureId id) noexcept override {
        renderer.ReleaseTexture(id);
    }

    Result<UiTextureDesc> DescribeTexture(UiTextureId id) const noexcept override {
        return renderer.DescribeTexture(id);
    }

    Result<bool> IsInitialUploadComplete(UiTextureId id) const noexcept override {
        return hold ? Result<bool>::Success(false) : renderer.IsInitialUploadComplete(id);
    }

    bool IsDeviceLost() const noexcept override {
        return lost;
    }

    Result<UiWindowSurfaceId>
    CreateWindowSurface(const UiWindowSurfaceDesc& desc) noexcept override {
        return renderer.CreateWindowSurface(desc);
    }

    Result<void> ResizeWindowSurface(UiWindowSurfaceId id, uint32 w, uint32 h) noexcept override {
        return renderer.ResizeWindowSurface(id, w, h);
    }

    Result<void> DestroyWindowSurface(UiWindowSurfaceId id) noexcept override {
        return renderer.DestroyWindowSurface(id);
    }

    Result<void> UpdateTexture(UiTextureId id, Span<const uint8> pixels) noexcept override {
        return renderer.UpdateTexture(id, pixels);
    }

    Result<void> UpdateTextureRegion(UiTextureId id, const UiTextureRegion& region, usize rowPitch,
                                     Span<const uint8> pixels) noexcept override {
        return renderer.UpdateTextureRegion(id, region, rowPitch, pixels);
    }

    Result<void> ResizeRenderTarget(UiTextureId id, uint32 w, uint32 h) noexcept override {
        return renderer.ResizeRenderTarget(id, w, h);
    }

    Result<void> DrawWindows(UiDrawBuffer& buffer) noexcept override {
        return renderer.DrawWindows(buffer);
    }

    Result<uint64> RequestCapture(UiTextureId id) noexcept override {
        return renderer.RequestCapture(id);
    }

    Result<void> WaitCapture(uint64 id) noexcept override {
        return renderer.WaitCapture(id);
    }

    Result<void> TakeCapture(uint64 id, Array<uint8>& rgba) noexcept override {
        return renderer.TakeCapture(id, rgba);
    }

    Result<void> Flush() noexcept override {
        return renderer.Flush();
    }
};

template <typename Condition>
bool PumpUntil(RemoteImagePresenter& presenter, Condition done) noexcept {
    for (;;) {
        ServiceProgress.Reset();
        presenter.Pump();
        if (done()) {
            return true;
        }

        if (!WaitForFrame()) {
            return false;
        }
    }
}

bool PaintsResource(const RemoteImageView& view, PaintList& list, UiTextureId id) noexcept {
    return PaintOne(view, list) && list.Boxes()[0].resource == id;
}

// GPU 완료 전에는 대체 화면을 유지하고, 마지막 요청 완료 뒤에도 호스트를 깨워
// 전환을 끝낸다. 실제 대기 시간 대신 시계와 업로드 완료를 각각 조절한다.
int Reveal(RemoteImageService& service, Allocator& allocator, StringView url) noexcept {
    UploadProbeRenderer renderer(allocator);
    renderer.hold = true;
    ManualClock clock(100.0);
    RemoteImagePresenter presenter(allocator, service, renderer, {}, clock.Function());
    auto made = SharedPtr<RemoteImageView>::TryMake(allocator, allocator);
    auto cached = SharedPtr<RemoteImageView>::TryMake(allocator, allocator);
    PaintList list(allocator);
    PlaceholderResolver icons;
    list.SetVectorImageResolver(&icons);
    if (!made || !cached || !made.Value()->Arrange(Geometry::Root(ViewSize, {})) ||
        !cached.Value()->Arrange(Geometry::Root(ViewSize, {}))) {
        return 90;
    }

    auto& view = *made.Value();
    const auto paint = [&]() noexcept {
        list.Clear();
        return view.OnPaint(list, Layer).IsOk();
    };
    if (!paint() || list.Boxes().Size() != 2 || !list.Boxes()[0].resource.IsNull() ||
        list.Boxes()[1].resource != SlotHandle{7, 1} || view.SetFadeInDuration(-1) ||
        !presenter.SetUrl(made.Value(), url) ||
        !PumpUntil(presenter, [&]() noexcept { return renderer.uploads == 1; })) {
        return 91;
    }

    clock.Advance(0.2);
    if (!presenter.Pump() || !paint() || list.Boxes().Size() != 4) {
        return 92;
    }

    const auto firstDot = list.Boxes()[1];
    clock.Advance(0.1);
    if (!presenter.Pump() || !paint() || list.Boxes().Size() != 4 ||
        view.State() != RemoteImageState::Loading || firstDot.color == list.Boxes()[1].color) {
        return 93;
    }

    renderer.hold = false;
    if (!presenter.Pump() || view.State() != RemoteImageState::Ready || !paint() ||
        list.Boxes().Size() != 5 || list.Boxes()[4].resource.IsNull() ||
        list.Boxes()[4].color.a != 0) {
        return 94;
    }

    const auto texture = list.Boxes()[4].resource;
    clock.Advance(0.12);
    if (!presenter.Pump() || !paint() || list.Boxes().Size() != 5 ||
        list.Boxes()[4].resource != texture || list.Boxes()[4].color.a < 0.49f ||
        list.Boxes()[4].color.a > 0.51f || list.Boxes()[0].color.a < 0.49f ||
        list.Boxes()[0].color.a > 0.51f) {
        return 95;
    }

    // 이미 준비된 GPU 결과는 새 뷰에도 지연 없이 표시하고 원래 뷰의 진행을 되감지 않는다.
    if (!presenter.SetUrl(cached.Value(), url) || !cached.Value()->OnPaint(list, Layer) ||
        list.Boxes()[list.Boxes().Size() - 1].color.a != 1 ||
        !presenter.SetUrl(made.Value(), url) || !paint() || list.Boxes().Size() != 5 ||
        list.Boxes()[4].color.a < 0.49f) {
        return 96;
    }

    clock.Advance(0.121);
    if (presenter.Pump() || !paint() || list.Boxes().Size() != 1 ||
        list.Boxes()[0].resource != texture || list.Boxes()[0].color.a != 1 ||
        !presenter.SetUrl(made.Value(), {}) || !paint() || list.Boxes().Size() != 2 ||
        presenter.Pump()) {
        return 97;
    }

    return 0;
}

int ReloadProbe(RemoteImageService& service, Allocator& allocator, StringView scenario,
                const char* const* urls) noexcept {
    UploadProbeRenderer renderer(allocator);
    const bool budget = scenario == "ui-reload-budget";
    const bool shared = scenario == "ui-reload-shared-budget";
    RemoteImageUploadLimits limits;
    if (budget || shared) {
        limits.maxResidentBytes = 4;
    }

    ManualClock clock(10.0);
    RemoteImagePresenter presenter(allocator, service, renderer, limits, clock.Function());
    PaintList list(allocator);
    auto made = MakeView(allocator);
    auto peer = MakeView(allocator);
    if (!made || !peer || !presenter.SetUrl(made.Value(), urls[0])) {
        return 50;
    }

    auto& view = *made.Value();
    if (shared && !presenter.SetUrl(peer.Value(), urls[0])) {
        return 51;
    }

    if (!WaitForView(presenter, view)) {
        return 52;
    }

    const auto previous = DrawnTexture(view, list);
    if (previous.IsNull() || view.ShouldShowLoadingIndicator()) {
        return 53;
    }

    if (scenario == "ui-reload-interrupt") {
        // no-store A의 두 번째 전송을 GPU에서 잡는다. B로 바꾸는 즉시 이전 A를 내려야 한다.
        renderer.hold = true;
        if (!presenter.SetUrl(made.Value(), urls[0]) || !PaintsResource(view, list, previous) ||
            !PumpUntil(presenter, [&]() noexcept { return renderer.uploads >= 2; }) ||
            !PaintsResource(view, list, previous) || !presenter.SetUrl(made.Value(), urls[1]) ||
            !ShowsPlaceholder(view, list, LoadingColor) || renderer.DescribeTexture(previous) ||
            !PumpUntil(presenter, [&]() noexcept { return renderer.uploads >= 3; })) {
            return 54;
        }

        // B도 아직 표시되기 전이다. A로 돌아와도 과거 A나 늦은 B를 다시 붙이지 않는다.
        if (!presenter.SetUrl(made.Value(), urls[0]) ||
            !ShowsPlaceholder(view, list, LoadingColor) ||
            !PumpUntil(presenter, [&]() noexcept { return renderer.uploads >= 4; }) ||
            !PaintsResource(view, list, {}) || !presenter.SetUrl(made.Value(), {})) {
            return 68;
        }

        renderer.hold = false;
        (void)presenter.Pump();
        if (view.State() != RemoteImageState::Empty || !PaintsResource(view, list, {}) ||
            renderer.renderer.LiveTextures() != 0 || !presenter.SetUrl(made.Value(), urls[1]) ||
            !WaitForView(presenter, view) || DrawnTexture(view, list).IsNull()) {
            return 69;
        }

        // 같은 URL도 다른 presenter에 유지용 GPU 자원을 넘기지 않는다.
        RemoteImagePresenter other(allocator, service, renderer);
        if (!other.SetUrl(made.Value(), urls[1]) || !ShowsPlaceholder(view, list, LoadingColor) ||
            !WaitForView(other, view) || DrawnTexture(view, list).IsNull() ||
            !other.SetUrl(made.Value(), {}) || view.State() != RemoteImageState::Empty ||
            !PaintsResource(view, list, {}) || renderer.renderer.LiveTextures() != 0) {
            return 55;
        }

        return 0;
    }

    if (scenario == "ui-reload-disk") {
        // GPU에 A가 표시된 채 CPU 인덱스의 단 하나의 자리를 B로 교체한다.
        auto second = service.Request(urls[1]);
        if (!second ||
            !PumpUntil(
                presenter,
                [&]() noexcept { return second.Value().State() != RemoteImageState::Loading; }) ||
            second.Value().State() != RemoteImageState::Ready) {
            return 56;
        }
    }

    renderer.hold = true;
    if (!presenter.SetUrl(made.Value(), urls[0]) || view.State() != RemoteImageState::Loading ||
        !PaintsResource(view, list, previous) || view.ShouldShowLoadingIndicator()) {
        return 57;
    }

    clock.Advance(1.0);
    bool continuous = true;
    const auto inspect = [&]() noexcept {
        if (view.State() == RemoteImageState::Loading) {
            if (budget && renderer.uploads == 2) {
                // 단 한 장의 예산은 새 upload가 실제로 시작한 뒤에만 이전 텍스처를 비울 수 있다.
                continuous &= PaintsResource(view, list, {}) && !renderer.DescribeTexture(previous);
            } else {
                continuous &=
                    PaintsResource(view, list, previous) && !view.ShouldShowLoadingIndicator();
            }
        }

        return !continuous || renderer.uploads == 2 || view.State() != RemoteImageState::Loading;
    };
    if (!PumpUntil(presenter, inspect) || !continuous) {
        return 58;
    }

    if (shared || scenario == "ui-reload-failure") {
        const ErrorCode expected = shared ? ErrorCode::CapacityExceeded : ErrorCode::NotFound;
        if (view.State() != RemoteImageState::Failed || view.Error() != expected ||
            !ShowsPlaceholder(view, list, FailureColor) || view.ShouldShowLoadingIndicator()) {
            return 59;
        }

        return !shared || DrawnTexture(*peer.Value(), list) == previous ? 0 : 60;
    }

    if (scenario == "ui-reload-device-loss") {
        renderer.lost = true;
        (void)presenter.Pump();
        return view.State() == RemoteImageState::Failed && !view.ShouldShowLoadingIndicator() &&
                       ShowsPlaceholder(view, list, FailureColor) &&
                       renderer.renderer.LiveTextures() == 0
                   ? 0
                   : 61;
    }

    if (view.State() != RemoteImageState::Loading ||
        renderer.renderer.LiveTextures() != static_cast<usize>(budget ? 1 : 2)) {
        return 62;
    }

    // 한 프레임을 더 잡아 둬도 화면에 그리는 리소스는 바뀌지 않는다.
    if (scenario == "ui-reload-disk") {
        // CPU에는 디스크에서 읽은 같은 결과가 있지만 GPU는 아직 준비되지 않았다.
        for (usize repeat = 0; repeat < 16; ++repeat) {
            if (!presenter.SetUrl(made.Value(), urls[0]) || !PaintsResource(view, list, previous) ||
                view.ShouldShowLoadingIndicator() || renderer.uploads != 2) {
                return 75;
            }
        }
    }

    (void)presenter.Pump();
    (void)inspect();
    renderer.hold = false;
    (void)presenter.Pump();
    const auto next = DrawnTexture(view, list);
    const auto description = renderer.DescribeTexture(next);
    const uint32 width = scenario == "ui-reload-changed" ? 256 : 1;
    if (!continuous || next.IsNull() || next == previous || !description ||
        description.Value().width != width || view.ShouldShowLoadingIndicator() ||
        renderer.DescribeTexture(previous) || renderer.renderer.LiveTextures() != 1) {
        return 63;
    }

    if (scenario == "ui-reload-disk") {
        if (!presenter.SetUrl(made.Value(), {}) || !PaintsResource(view, list, {})) {
            return 64;
        }

        auto second = service.Request(urls[1]);
        if (!second ||
            !PumpUntil(
                presenter,
                [&]() noexcept { return second.Value().State() != RemoteImageState::Loading; }) ||
            second.Value().State() != RemoteImageState::Ready) {
            return 65;
        }

        // 이번에는 유지할 GPU 이미지가 없다. 149ms 이내 디스크 적중을 모든 프레임에서 본다.
        if (!presenter.SetUrl(made.Value(), urls[0]) || view.State() != RemoteImageState::Loading ||
            !PaintsResource(view, list, {})) {
            return 66;
        }

        clock.Advance(0.149);
        if (!PumpUntil(presenter,
                       [&]() noexcept {
                           return view.ShouldShowLoadingIndicator() ||
                                  view.State() != RemoteImageState::Loading;
                       }) ||
            view.ShouldShowLoadingIndicator() || DrawnTexture(view, list).IsNull()) {
            return 67;
        }
    }

    return 0;
}

int LoadingIndicator(RemoteImageService& service, NullUiRenderer& renderer, Allocator& allocator,
                     const char* const* urls) noexcept {
    ManualClock clock(10.0);
    RemoteImagePresenter presenter(allocator, service, renderer, {}, clock.Function());
    auto made = MakeView(allocator);
    if (!made || !presenter.SetUrl(made.Value(), urls[0])) {
        return 70;
    }

    auto& view = *made.Value();
    if (view.ShouldShowLoadingIndicator()) {
        return 71;
    }

    // 서버는 해제 요청까지 응답을 보류한다. 시계만 전진시켜 실제 대기 없이 경계를 검사한다.
    clock.Advance(0.149);
    (void)presenter.Pump();
    if (view.ShouldShowLoadingIndicator()) {
        return 72;
    }

    clock.Advance(0.002);
    (void)presenter.Pump();
    if (!view.ShouldShowLoadingIndicator()) {
        return 72;
    }

    // 두 presenter의 시계 원점이 다르다. 같은 진행 중 요청에 새로 바인딩한 시점부터 다시 잰다.
    ManualClock nextClock(1000.0);
    RemoteImagePresenter other(allocator, service, renderer, {}, nextClock.Function());
    if (!other.SetUrl(made.Value(), urls[0]) || view.ShouldShowLoadingIndicator()) {
        return 76;
    }

    nextClock.Advance(0.149);
    if (view.ShouldShowLoadingIndicator()) {
        return 77;
    }

    nextClock.Advance(0.002);
    if (!view.ShouldShowLoadingIndicator()) {
        return 78;
    }

    auto release = service.Request(urls[2]);
    if (!release || !WaitForView(other, view) || view.State() != RemoteImageState::Ready ||
        view.ShouldShowLoadingIndicator()) {
        return 73;
    }

    // 이미 표시 가능한 캐시는 SetUrl 직후부터 안내가 없어야 한다.
    return other.SetUrl(made.Value(), urls[0]) && view.State() == RemoteImageState::Ready &&
                   !view.ShouldShowLoadingIndicator()
               ? 0
               : 74;
}

int ClearCache(RemoteImageService& service, NullUiRenderer& renderer, Allocator& allocator,
               const char* const* urls) noexcept {
    RemoteImagePresenter presenter(allocator, service, renderer);
    auto ready = MakeView(allocator);
    auto loading = MakeView(allocator);
    if (!ready || !loading || !presenter.SetUrl(ready.Value(), urls[0]) ||
        !WaitForView(presenter, *ready.Value())) {
        return 80;
    }

    PaintList list(allocator);
    const auto old = DrawnTexture(*ready.Value(), list);
    auto pending = service.Request(urls[1]);
    if (old.IsNull() || !pending || !presenter.SetUrl(loading.Value(), urls[1]) ||
        !presenter.BeginClearCache()) {
        return 81;
    }

    if (ready.Value()->State() != RemoteImageState::Empty ||
        loading.Value()->State() != RemoteImageState::Empty ||
        pending.Value().State() != RemoteImageState::Failed ||
        pending.Value().Error() != ErrorCode::Cancelled || renderer.DescribeTexture(old) ||
        renderer.LiveTextures() != 0 || presenter.BeginClearCache().Error() != ErrorCode::Busy ||
        presenter.SetUrl(ready.Value(), urls[0]).Error() != ErrorCode::Busy) {
        return 82;
    }

    if (!PumpUntil(presenter, [&]() noexcept {
            auto clear = presenter.PollClearCache();
            return !clear || clear.Value();
        })) {
        return 83;
    }

    const auto cleared = presenter.PollClearCache();
    if (!cleared || !cleared.Value() || !presenter.SetUrl(ready.Value(), urls[0]) ||
        ready.Value()->State() != RemoteImageState::Loading ||
        !WaitForView(presenter, *ready.Value())) {
        return 84;
    }

    const auto next = DrawnTexture(*ready.Value(), list);
    return !next.IsNull() && next != old && renderer.LiveTextures() == 1 ? 0 : 85;
}

int PresenterProbe(int argc, const char* const* argv) noexcept {
    if (argc != 7 && argc != 8) {
        return 2;
    }

    SystemAllocator allocator;
    RemoteImageService service(allocator);
    NullUiRenderer renderer(allocator);
    const StringView scenario(argv[3]);
    image::RemoteImageOptions options;
    if (argc == 8) {
        options.cacheDirectory = argv[7];
    }

    if (scenario == "ui-reload-disk") {
        options.maxEntries = 1;
        options.maxTransfers = 1;
        options.decodeWorkers = 1;
    }

    if (!service.Initialize(options, ProgressNotifier())) {
        return 3;
    }

    if (scenario == "ui-clear") {
        return ClearCache(service, renderer, allocator, argv + 4);
    }

    if (scenario == "ui-reveal") {
        return Reveal(service, allocator, argv[4]);
    }

    if (scenario == "ui-reload-slow") {
        return LoadingIndicator(service, renderer, allocator, argv + 4);
    }

    if (scenario.StartsWith("ui-reload-")) {
        return ReloadProbe(service, allocator, scenario, argv + 4);
    }

    if (scenario == "ui-share") {
        return SharedTexture(service, renderer, allocator, argv[4]);
    }

    if (scenario == "ui-replace") {
        return ReplaceWhileLoading(service, renderer, allocator, argv + 4);
    }

    if (scenario == "ui-failure" || scenario == "ui-corrupt") {
        return FailureBrush(service, renderer, allocator, argv + 4,
                            scenario == "ui-corrupt" ? ErrorCode::CorruptData
                                                     : ErrorCode::NotFound);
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
