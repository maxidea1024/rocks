#include <EditorFramework/Shell/AssetBrowsingProvider.h>
#include <EditorFramework/Shell/ShellAssetBrowsing.h>

#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>

// 셸 에셋 브라우저 연결 시험이다(Docs/Design/RocksStrata 29장 ST6b3d 세부 5): 걸기·떼기(같은 것은
// 성공, 다른 것은 AlreadyExists, 빈 패널 id InvalidArgument, 다른 것을 떼면 그대로), 걸린 것이
// 없으면 선택은 빈 목록·보이기는 NotReady, 보이기는 패널 열기(기억한 id) 뒤 넘기고 열기 실패도
// 넘기기는 계속한다, 열기가 다시 건 provider에 넘긴다, provider 오류는 그대로다.
using namespace rocks;

namespace shell_asset_browsing_tests_file {

using editor::AssetBrowsingProvider;
using editor::ShellAssetBrowsing;

namespace {

constexpr StringView BrowserPanel = "AssetBrowser";
constexpr AssetId FirstAsset{Guid{0xC, 0x1}};
constexpr AssetId SecondAsset{Guid{0xD, 0x2}};

// 고른 것을 돌려주고 보인 id를 남기는 시험 provider다. result로 보이기 오류를 고른다.
class RecordingProvider final : public AssetBrowsingProvider {
public:
    explicit RecordingProvider(Allocator& allocator) noexcept : selected(allocator) {
    }

    Result<void> SelectedAssets(Array<AssetId>& out) noexcept override {
        return out.TryAppend(selected.View());
    }

    Result<void> ShowAsset(AssetId asset) noexcept override {
        ++shows;
        shown = asset;
        return result == ErrorCode::None ? Result<void>::Success() : Result<void>::Failure(result);
    }

    Array<AssetId> selected;
    uint32 shows = 0;
    AssetId shown{};
    ErrorCode result = ErrorCode::None;
};

// 받은 패널 id·횟수를 남기는 패널 열기다. 열 때 provider를 걸 수 있다(닫힌 패널을 다시 연 것).
struct OpenLog {
    uint32 calls = 0;
    bool samePanel = true;
    ErrorCode result = ErrorCode::None;
    ShellAssetBrowsing* browsing = nullptr;
    AssetBrowsingProvider* reopen = nullptr;
};

ShellAssetBrowsing::PanelOpener MakeOpener(OpenLog& log) noexcept {
    OpenLog* target = &log;
    return ShellAssetBrowsing::PanelOpener::CreateLambda([target](StringView panel) noexcept {
        ++target->calls;
        target->samePanel = target->samePanel && panel == BrowserPanel;
        if (target->reopen != nullptr) {
            (void)target->browsing->SetProvider(*target->reopen, panel);
        }

        return target->result == ErrorCode::None ? Result<void>::Success()
                                                 : Result<void>::Failure(target->result);
    });
}

} // namespace

TEST(ShellAssetBrowsing_ProviderRules) {
    SystemAllocator allocator;
    ShellAssetBrowsing browsing(allocator);
    RecordingProvider first(allocator);
    RecordingProvider second(allocator);
    CHECK(!browsing.HasProvider());

    // 걸린 것이 없으면 선택은 빈 목록, 보이기는 NotReady다.
    Array<AssetId> selected(allocator);
    CHECK(browsing.SelectedAssets(selected).IsOk() && selected.IsEmpty());
    CHECK(browsing.ShowAsset(FirstAsset).Error() == ErrorCode::NotReady);

    CHECK(browsing.SetProvider(first, StringView()).Error() == ErrorCode::InvalidArgument);
    CHECK(!browsing.HasProvider());
    REQUIRE(browsing.SetProvider(first, BrowserPanel).IsOk());
    CHECK(browsing.SetProvider(first, BrowserPanel).IsOk());
    CHECK(browsing.SetProvider(second, BrowserPanel).Error() == ErrorCode::AlreadyExists);

    // 선택은 provider 순서대로 끝에 붙는다.
    REQUIRE(first.selected.TryPushBack(SecondAsset).IsOk());
    REQUIRE(first.selected.TryPushBack(FirstAsset).IsOk());
    REQUIRE(selected.TryPushBack(FirstAsset).IsOk());
    REQUIRE(browsing.SelectedAssets(selected).IsOk());
    REQUIRE(selected.Size() == 3);
    CHECK(selected[1] == SecondAsset && selected[2] == FirstAsset);

    // 다른 것을 떼면 그대로, 건 것을 떼면 빈다.
    browsing.RemoveProvider(second);
    CHECK(browsing.HasProvider());
    browsing.RemoveProvider(first);
    CHECK(!browsing.HasProvider());
    REQUIRE(browsing.SetProvider(second, BrowserPanel).IsOk());
    CHECK(browsing.ShowAsset(FirstAsset).IsOk() && second.shown == FirstAsset && first.shows == 0);
}

TEST(ShellAssetBrowsing_ShowOpensPanel) {
    SystemAllocator allocator;
    ShellAssetBrowsing browsing(allocator);
    RecordingProvider provider(allocator);
    OpenLog log;
    browsing.SetPanelOpener(MakeOpener(log));

    // 패널 id를 모르면(한 번도 걸리지 않음) 열지 않고 NotReady다.
    CHECK(browsing.ShowAsset(FirstAsset).Error() == ErrorCode::NotReady);
    CHECK(log.calls == 0);

    REQUIRE(browsing.SetProvider(provider, BrowserPanel).IsOk());
    REQUIRE(browsing.ShowAsset(SecondAsset).IsOk());
    CHECK(log.calls == 1 && log.samePanel && provider.shows == 1 && provider.shown == SecondAsset);

    // 열기 실패는 Warning이고 넘기기는 계속한다. provider 오류는 그대로다.
    log.result = ErrorCode::NotFound;
    provider.result = ErrorCode::NotFound;
    CHECK(browsing.ShowAsset(FirstAsset).Error() == ErrorCode::NotFound);
    CHECK(log.calls == 2 && provider.shows == 2 && provider.shown == FirstAsset);
    log.result = ErrorCode::None;
    provider.result = ErrorCode::None;

    // 패널이 닫혀 provider가 떨어져도 id는 남아, 열기가 다시 건 provider에 넘긴다.
    browsing.RemoveProvider(provider);
    log.browsing = &browsing;
    log.reopen = &provider;
    REQUIRE(browsing.ShowAsset(SecondAsset).IsOk());
    CHECK(log.calls == 3 && log.samePanel && browsing.HasProvider() && provider.shows == 3);

    // 열기를 비우면 열지 않는다.
    browsing.SetPanelOpener({});
    REQUIRE(browsing.ShowAsset(FirstAsset).IsOk());
    CHECK(log.calls == 3 && provider.shows == 4);
}

} // namespace shell_asset_browsing_tests_file
