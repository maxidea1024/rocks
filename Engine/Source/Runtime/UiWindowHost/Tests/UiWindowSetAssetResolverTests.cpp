#include <Core/Memory/SystemAllocator.h>
#include <Localization/Loc.h>
#include <TestSupport/Test.h>
#include <UiCore/Rendering/NullUiRenderer.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Assets/UiAssetResolver.h>
#include <UiFramework/Controls/Image.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiRender/VectorImageAtlas.h>
#include <UiWindowHost/Window/UiWindowSet.h>

// 창 집합의 UI 에셋 해석기다(Docs/Design/UiToolkit 41.16절 4항): 단 해석기가 지금 창과 나중에 더한
// 창의 Application에 걸리고, null로 떼면 모든 창에서 빠진다. OS 창 대신 가짜 창을 쓴다.

namespace rocks::ui {

namespace window_asset_resolver_tests_file {

namespace {

constexpr uint32 AssetFakeWidth = 160;
constexpr uint32 AssetFakeHeight = 120;

class FakeAssetWindow final : public platform::Window {
public:
    void TakeEvents(input::InputQueue&) noexcept override {
    }

    bool IsCloseRequested() const noexcept override {
        return false;
    }

    void ClearCloseRequest() noexcept override {
    }

    uint32 Width() const noexcept override {
        return AssetFakeWidth;
    }

    uint32 Height() const noexcept override {
        return AssetFakeHeight;
    }

    bool ConsumeResize(uint32&, uint32&) noexcept override {
        return false;
    }

    bool HasFocus() const noexcept override {
        return true;
    }

    bool IsMinimized() const noexcept override {
        return false;
    }

    platform::NativeWindowHandle NativeHandle() const noexcept override {
        return {};
    }

    Result<void> SetTitle(StringView) noexcept override {
        return Result<void>::Success();
    }

    Result<void> SetOsFileDropHandler(OsFileDropHandler&&) noexcept override {
        return Result<void>::Success();
    }

    Result<void> SetOsFileDragHandler(OsFileDragHandler&&) noexcept override {
        return Result<void>::Success();
    }
};

// 아무 키도 풀지 않는 해석기다(다는 길만 본다).
class EmptyResolver final : public UiAssetResolver {
public:
    explicit EmptyResolver(Allocator& allocator) noexcept : UiAssetResolver(allocator) {
    }

    ~EmptyResolver() noexcept override {
        ShutdownLifetime();
    }

    UiAssetState Find(UiAssetKey) const noexcept override {
        UiAssetState state;
        state.status = UiAssetStatus::Failed;
        state.error = ErrorCode::NotFound;
        return state;
    }

    Result<SharedPtr<MaterialBrush>> CreateDynamicMaterial(UiAssetKey) noexcept override {
        return Result<SharedPtr<MaterialBrush>>::Failure(ErrorCode::NotFound);
    }

    uint64 Revision() const noexcept override {
        return 1;
    }

protected:
    Result<void> OnAcquire(UiAssetKey) noexcept override {
        ++acquires;
        return Result<void>::Success();
    }

    void OnRelease(UiAssetKey) noexcept override {
        ++releases;
    }

public:
    uint32 acquires = 0;
    uint32 releases = 0;
};

} // namespace

TEST(UiWindowHost_AssetResolverReachesEveryWindow) {
    SystemAllocator allocator;
    // 해석기는 창 집합보다 오래 산다(먼저 선언).
    EmptyResolver resolver(allocator);
    NullUiRenderer renderer(allocator);
    VectorImageAtlas icons(allocator, renderer);
    UiWindowSet windows(allocator, renderer, {}, icons, {});
    auto first = SharedPtr<Overlay>::TryMake(allocator, allocator);
    auto second = SharedPtr<Overlay>::TryMake(allocator, allocator);
    auto image = SharedPtr<Image>::TryMake(allocator, allocator);
    REQUIRE(image);
    image.Value()->SetAssetBrush(UiAssetKey{Guid{0xA5, 5}});
    REQUIRE(second && second.Value()->TryAddChild(image.Value()));
    auto firstNative = UniquePtr<FakeAssetWindow>::TryMake(allocator);
    auto secondNative = UniquePtr<FakeAssetWindow>::TryMake(allocator);
    REQUIRE(first && second && firstNative && secondNative);

    // 이미 있는 창에 건다.
    auto firstWindow = windows.Add(UniquePtr<platform::Window>(Move(firstNative.Value())),
                                   first.Value(), Invariant("First"));
    REQUIRE(firstWindow);
    CHECK(firstWindow.Value()->App().GetAssetResolver() == nullptr);
    // 창의 기본 전경색은 테마 전경색이다(UE SWindow — Docs/Design/UiToolkit 53.16.2절).
    CHECK(firstWindow.Value()->App().GetForegroundColor() ==
          ColorRef::FromTheme(ThemeSlot::Foreground));
    REQUIRE(windows.SetAssetResolver(&resolver));
    CHECK(firstWindow.Value()->App().GetAssetResolver() == &resolver);

    // 나중에 더한 창도 같은 해석기를 받는다.
    auto secondWindow = windows.Add(UniquePtr<platform::Window>(Move(secondNative.Value())),
                                    second.Value(), Invariant("Second"));
    REQUIRE(secondWindow);
    CHECK(secondWindow.Value()->App().GetAssetResolver() == &resolver);
    REQUIRE(windows.Step());
    // 새 창의 Image가 그 해석기에서 lease를 얻는다(창은 내용을 붙인 뒤 해석기를 단다 — 첫 측정).
    CHECK(resolver.acquires == 1);

    // 떼면 모든 창에서 빠진다(해석기를 부수기 전).
    REQUIRE(windows.SetAssetResolver(nullptr));
    CHECK(firstWindow.Value()->App().GetAssetResolver() == nullptr);
    CHECK(secondWindow.Value()->App().GetAssetResolver() == nullptr);
    CHECK(resolver.AttachedHostCount() == 0);
}

} // namespace window_asset_resolver_tests_file

} // namespace rocks::ui
