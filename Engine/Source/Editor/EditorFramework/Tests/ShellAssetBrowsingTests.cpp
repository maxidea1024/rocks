#include <EditorFramework/Panels/PanelHost.h>
#include <EditorFramework/Shell/AssetBrowsingProvider.h>
#include <EditorFramework/Shell/ShellAssetBrowsing.h>

#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <TestSupport/Test.h>

// 셸 에셋 브라우저 연결 시험이다(Docs/Design/RocksStrata 29장 ST6b3d 세부 5, 20.10절 STD162): 걸린
// 것이 없으면 선택은 빈 목록·보이기는 NotReady, 최근에 건 것이 주 provider(다시 걸면 자리 갱신과
// 함께 앞으로, host가 있는데 빈 패널 id InvalidArgument), NoteActive가 주 provider를 바꾼다, 떼면
// 그다음 최근 것, 보이기는 주 provider 자리를 host로 앞에 낸 뒤 넘기고 앞에 내기 실패도 넘기기는
// 계속한다, host가 없으면 앞에 내지 않는다, 걸린 것이 없으면 대체 보이기를 부르고 그것이 건
// provider에 넘긴다, provider 오류는 그대로다.
using namespace rocks;

namespace shell_asset_browsing_tests_file {

using editor::AssetBrowsingProvider;
using editor::AssetBrowsingToken;
using editor::AssetCreateArgs;
using editor::AssetCreator;
using editor::PanelHost;
using editor::ShellAssetBrowsing;

namespace {

constexpr StringView BrowserPanel = "AssetBrowser";
constexpr StringView SecondPanel = "AssetBrowser2";
constexpr AssetId FirstAsset{Guid{0xC, 0x1}};
constexpr AssetId SecondAsset{Guid{0xD, 0x2}};

// 고른 것을 돌려주고 보인 id를 남기는 시험 provider다. result로 보이기 오류를 고른다.
class RecordingProvider final : public AssetBrowsingProvider {
public:
    explicit RecordingProvider(Allocator& allocator) noexcept
        : selected(allocator), imported(allocator) {
    }

    Result<void> SelectedAssets(Array<AssetId>& out) noexcept override {
        return out.TryAppend(selected.View());
    }

    Result<void> ShowAssets(Span<const AssetId> assets) noexcept override {
        ++shows;
        shown = assets[0];
        shownCount = assets.Size();
        return result == ErrorCode::None ? Result<void>::Success() : Result<void>::Failure(result);
    }

    Result<void> ImportInto(StringView folder) noexcept override {
        ++imports;
        if (auto kept = imported.TryAssign(folder); !kept) {
            return kept;
        }

        return result == ErrorCode::None ? Result<void>::Success() : Result<void>::Failure(result);
    }

    Result<void> BeginCreate(editor::AssetInlineCreateArgs&& args) noexcept override {
        ++creates;
        if (isNaming) {
            return Result<void>::Failure(ErrorCode::Busy);
        }

        create = Move(args.create);
        if (auto kept = imported.TryAssign(args.folder); !kept) {
            return kept;
        }

        return result == ErrorCode::None ? Result<void>::Success() : Result<void>::Failure(result);
    }

    bool IsLocked() const noexcept override {
        return locked;
    }

    Array<AssetId> selected;
    bool locked = false;
    // 마지막으로 임포트하거나 만들라고 한 폴더다.
    String imported;
    editor::AssetCreator create;
    // 이름을 짓는 중이라 새 요청을 거절한다.
    bool isNaming = false;
    uint32 creates = 0;
    uint32 imports = 0;
    uint32 shows = 0;
    AssetId shown{};
    usize shownCount = 0;
    ErrorCode result = ErrorCode::None;
};

// 이름 짓기를 시작하고, 만드는 함수가 언제 사라지는지 본다.
struct NamingBench {
    NamingBench() noexcept : browsing(allocator), provider(allocator) {
        auto made = SharedPtr<int32>::TryMake(allocator, 0);
        ready = made && browsing.AddProvider(provider, nullptr, StringView());
        if (made) {
            calls = Move(made.Value());
        }
    }

    ~NamingBench() noexcept {
        browsing.RemoveProvider(provider);
    }

    Result<AssetBrowsingToken> Begin() noexcept {
        return browsing.BeginCreate(
            {.folder = "/Game",
             .name = "A",
             .create = AssetCreator::CreateLambda([kept = calls](const AssetCreateArgs&) noexcept {
                 ++*kept;
                 return Result<AssetId>::Success(FirstAsset);
             })});
    }

    Result<AssetId> Name() const noexcept {
        return provider.create.Execute({.path = "/Game/A"});
    }

    // 만드는 함수가 남아 있는지다. 함수가 calls를 하나 쥔다.
    bool HoldsCreator() const noexcept {
        return calls.UseCount() > 1;
    }

    SystemAllocator allocator;
    ShellAssetBrowsing browsing;
    RecordingProvider provider;
    SharedPtr<int32> calls;
    bool ready = false;
};

// 앞에 낸 패널 id·횟수를 남기는 시험 자리다.
class RecordingHost final : public PanelHost {
public:
    Result<void> Reveal(StringView panel) noexcept override {
        ++calls;
        last = panel;
        return result == ErrorCode::None ? Result<void>::Success() : Result<void>::Failure(result);
    }

    uint32 calls = 0;
    StringView last{};
    ErrorCode result = ErrorCode::None;
};

} // namespace

TEST(ShellAssetBrowsing_PrimaryFollowsRecency) {
    SystemAllocator allocator;
    ShellAssetBrowsing browsing(allocator);
    RecordingProvider first(allocator);
    RecordingProvider second(allocator);
    RecordingHost host;
    CHECK(!browsing.HasProvider() && browsing.Primary() == nullptr);

    // 걸린 것이 없으면 선택은 빈 목록, 보이기는 NotReady다(대체 보이기 없음).
    Array<AssetId> selected(allocator);
    CHECK(browsing.SelectedAssets(selected).IsOk() && selected.IsEmpty());
    CHECK(browsing.ShowAsset(FirstAsset).Error() == ErrorCode::NotReady);

    CHECK(browsing.AddProvider(first, &host, StringView()).Error() == ErrorCode::InvalidArgument);
    CHECK(!browsing.HasProvider());
    REQUIRE(browsing.AddProvider(first, &host, BrowserPanel).IsOk());
    REQUIRE(browsing.AddProvider(second, nullptr, StringView()).IsOk());
    CHECK(browsing.ProviderCount() == 2 && browsing.Primary() == &second);

    // 다시 걸면 자리를 바꾸고 앞으로 온다(개수는 그대로).
    REQUIRE(browsing.AddProvider(first, &host, SecondPanel).IsOk());
    CHECK(browsing.ProviderCount() == 2 && browsing.Primary() == &first);

    // 선택은 주 provider 순서대로 끝에 붙는다.
    REQUIRE(first.selected.TryPushBack(SecondAsset).IsOk());
    REQUIRE(first.selected.TryPushBack(FirstAsset).IsOk());
    REQUIRE(second.selected.TryPushBack(SecondAsset).IsOk());
    REQUIRE(selected.TryPushBack(FirstAsset).IsOk());
    REQUIRE(browsing.SelectedAssets(selected).IsOk());
    REQUIRE(selected.Size() == 3);
    CHECK(selected[1] == SecondAsset && selected[2] == FirstAsset);

    // 사람이 누른 것이 주 provider가 된다. 걸리지 않은 것은 아무것도 바꾸지 않는다.
    browsing.NoteActive(second);
    CHECK(browsing.Primary() == &second);
    RecordingProvider stranger(allocator);
    browsing.NoteActive(stranger);
    browsing.RemoveProvider(stranger);
    CHECK(browsing.ProviderCount() == 2 && browsing.Primary() == &second);
    selected.Clear();
    REQUIRE(browsing.SelectedAssets(selected).IsOk());
    CHECK(selected.Size() == 1 && selected[0] == SecondAsset);

    // 주 provider를 떼면 그다음 최근 것이다.
    browsing.RemoveProvider(second);
    CHECK(browsing.ProviderCount() == 1 && browsing.Primary() == &first);
    browsing.RemoveProvider(first);
    CHECK(!browsing.HasProvider() && browsing.Primary() == nullptr);
}

TEST(ShellAssetBrowsing_ShowRevealsPrimary) {
    SystemAllocator allocator;
    ShellAssetBrowsing browsing(allocator);
    RecordingProvider docked(allocator);
    RecordingProvider drawer(allocator);
    RecordingHost host;

    REQUIRE(browsing.AddProvider(docked, &host, BrowserPanel).IsOk());
    REQUIRE(browsing.ShowAsset(SecondAsset).IsOk());
    CHECK(host.calls == 1 && host.last == BrowserPanel && docked.shows == 1 &&
          docked.shown == SecondAsset);

    // 앞에 내기 실패는 Warning이고 넘기기는 계속한다. provider 오류는 그대로다.
    host.result = ErrorCode::NotFound;
    docked.result = ErrorCode::NotFound;
    CHECK(browsing.ShowAsset(FirstAsset).Error() == ErrorCode::NotFound);
    CHECK(host.calls == 2 && docked.shows == 2 && docked.shown == FirstAsset);
    host.result = ErrorCode::None;
    docked.result = ErrorCode::None;

    // host 없는 주 provider(서랍 보기)는 앞에 내지 않고 넘긴다.
    REQUIRE(browsing.AddProvider(drawer, nullptr, StringView()).IsOk());
    REQUIRE(browsing.ShowAsset(SecondAsset).IsOk());
    CHECK(host.calls == 2 && drawer.shows == 1 && docked.shows == 2);

    // 독 보기를 누르면 다시 그쪽이 앞에 나며 받는다.
    browsing.NoteActive(docked);
    REQUIRE(browsing.ShowAsset(FirstAsset).IsOk());
    CHECK(host.calls == 3 && docked.shows == 3 && drawer.shows == 1);
}

TEST(ShellAssetBrowsing_ShowAssetsPassesList) {
    SystemAllocator allocator;
    ShellAssetBrowsing browsing(allocator);
    RecordingProvider docked(allocator);
    RecordingHost host;

    // 빈 목록은 앞에 내지도 넘기지도 않는다(36장 36.3절 20).
    REQUIRE(browsing.AddProvider(docked, &host, BrowserPanel).IsOk());
    CHECK(browsing.ShowAssets(Span<const AssetId>()).Error() == ErrorCode::InvalidArgument);
    CHECK(host.calls == 0 && docked.shows == 0);

    // 목록은 차례 그대로 한 번에 넘긴다. ShowAsset은 하나짜리다.
    const AssetId both[] = {SecondAsset, FirstAsset};
    REQUIRE(browsing.ShowAssets(both).IsOk());
    CHECK(host.calls == 1 && docked.shows == 1 && docked.shown == SecondAsset &&
          docked.shownCount == 2);
    REQUIRE(browsing.ShowAsset(FirstAsset).IsOk());
    CHECK(docked.shows == 2 && docked.shown == FirstAsset && docked.shownCount == 1);
}

TEST(ShellAssetBrowsing_FallbackRevealsWhenNoneRegistered) {
    SystemAllocator allocator;
    ShellAssetBrowsing browsing(allocator);
    RecordingProvider drawer(allocator);
    uint32 fallbacks = 0;
    bool registers = false;
    ErrorCode fallbackResult = ErrorCode::None;
    browsing.SetFallbackRevealer(ShellAssetBrowsing::FallbackRevealer::CreateLambda(
        [&browsing, &drawer, &fallbacks, &registers, &fallbackResult]() noexcept {
            ++fallbacks;
            if (registers) {
                (void)browsing.AddProvider(drawer, nullptr, StringView());
            }

            return fallbackResult == ErrorCode::None ? Result<void>::Success()
                                                     : Result<void>::Failure(fallbackResult);
        }));

    // 대체 보이기가 아무것도 걸지 않으면 NotReady다(실패도 Warning 뒤 NotReady).
    CHECK(browsing.ShowAsset(FirstAsset).Error() == ErrorCode::NotReady);
    fallbackResult = ErrorCode::NotFound;
    CHECK(browsing.ShowAsset(FirstAsset).Error() == ErrorCode::NotReady);
    CHECK(fallbacks == 2);
    fallbackResult = ErrorCode::None;

    // 대체 보이기가 건 provider에 넘긴다.
    registers = true;
    REQUIRE(browsing.ShowAsset(SecondAsset).IsOk());
    CHECK(fallbacks == 3 && drawer.shows == 1 && drawer.shown == SecondAsset);

    // 걸린 것이 있으면 대체 보이기를 부르지 않는다. 비우면 부르지 않는다.
    REQUIRE(browsing.ShowAsset(FirstAsset).IsOk());
    CHECK(fallbacks == 3 && drawer.shows == 2);
    browsing.RemoveProvider(drawer);
    browsing.SetFallbackRevealer({});
    CHECK(browsing.ShowAsset(FirstAsset).Error() == ErrorCode::NotReady);
    CHECK(fallbacks == 3);
}

// 잠근 브라우저는 찾아가기가 건너뛴다. 모두 잠겼으면 대체 보이기를 부르고, 그래도 없으면 Busy다.
// 고른 것 읽기와 임포트는 잠금과 상관없이 주 브라우저가 한다.
TEST(ShellAssetBrowsing_LockedBrowserIsSkipped) {
    SystemAllocator allocator;
    ShellAssetBrowsing browsing(allocator);
    RecordingProvider first(allocator);
    RecordingProvider second(allocator);
    RecordingProvider drawer(allocator);
    REQUIRE(browsing.AddProvider(first, nullptr, StringView()));
    REQUIRE(browsing.AddProvider(second, nullptr, StringView()));
    second.locked = true;
    REQUIRE(browsing.ShowAsset(FirstAsset));
    CHECK(first.shows == 1 && second.shows == 0);
    CHECK(browsing.Primary() == &second);
    REQUIRE(browsing.ImportInto("/Game"));
    CHECK(second.imports == 1 && first.imports == 0);
    REQUIRE(browsing.BeginCreate({.folder = "/Game", .name = "A"}));
    CHECK(first.creates == 1 && second.creates == 0);

    first.locked = true;
    CHECK(browsing.ShowAsset(FirstAsset).Error() == ErrorCode::Busy);
    CHECK(first.shows == 1 && second.shows == 0);
    REQUIRE(browsing.BeginCreate({.folder = "/Game", .name = "B"}));
    CHECK(second.creates == 1);

    uint32 fallbacks = 0;
    browsing.SetFallbackRevealer(ShellAssetBrowsing::FallbackRevealer::CreateLambda(
        [&browsing, &drawer, &fallbacks]() noexcept {
            ++fallbacks;
            return browsing.AddProvider(drawer, nullptr, StringView());
        }));
    REQUIRE(browsing.ShowAsset(SecondAsset));
    CHECK(fallbacks == 1 && drawer.shows == 1 && drawer.shown == SecondAsset);

    // 잠금을 풀면 다시 가장 최근 것이다.
    second.locked = false;
    browsing.NoteActive(second);
    REQUIRE(browsing.ShowAsset(FirstAsset));
    CHECK(fallbacks == 1 && second.shows == 1);
    browsing.RemoveProvider(first);
    browsing.RemoveProvider(second);
    browsing.RemoveProvider(drawer);
}

// Import Content(36장 36.3절 16): 걸린 것이 없으면 대체 보이기 뒤 NotReady, 주 provider를 앞에 내고
// 폴더를 넘기며, provider 오류는 그대로다.
TEST(ShellAssetBrowsing_ImportInto) {
    SystemAllocator allocator;
    ShellAssetBrowsing browsing(allocator);
    RecordingProvider docked(allocator);
    RecordingProvider drawer(allocator);
    RecordingHost host;
    uint32 fallbacks = 0;
    browsing.SetFallbackRevealer(
        ShellAssetBrowsing::FallbackRevealer::CreateLambda([&fallbacks]() noexcept {
            ++fallbacks;
            return Result<void>::Success();
        }));

    CHECK(browsing.ImportInto("/Game/Props").Error() == ErrorCode::NotReady);
    CHECK(fallbacks == 1);

    REQUIRE(browsing.AddProvider(docked, &host, BrowserPanel).IsOk());
    REQUIRE(browsing.AddProvider(drawer, nullptr, StringView()).IsOk());
    browsing.NoteActive(docked);
    REQUIRE(browsing.ImportInto("/Game/Props").IsOk());
    CHECK(host.calls == 1 && docked.imports == 1 && docked.imported.View() == "/Game/Props" &&
          drawer.imports == 0 && fallbacks == 1);

    docked.result = ErrorCode::InvalidArgument;
    CHECK(browsing.ImportInto("/Engine/Base").Error() == ErrorCode::InvalidArgument);
    CHECK(docked.imports == 2 && docked.imported.View() == "/Engine/Base");

    // 이름 짓기도 같은 길이다.
    CHECK(browsing.BeginCreate({.folder = "/Game/New", .name = "A"}).Error() ==
          ErrorCode::InvalidArgument);
    docked.result = ErrorCode::None;
    REQUIRE(browsing.BeginCreate({.folder = "/Game/New", .name = "A"}).IsOk());
    CHECK(host.calls == 4 && docked.creates == 2 && docked.imported.View() == "/Game/New" &&
          drawer.creates == 0);
    browsing.RemoveProvider(drawer);
    browsing.RemoveProvider(docked);
    browsing.SetFallbackRevealer({});
}

// 토큰을 쥔 동안에만 만드는 함수가 남고, 답은 한 번이다(33.12절 10 STD451).
TEST(ShellAssetBrowsing_CreateAnswersWhileTheTokenIsHeld) {
    NamingBench bench;
    REQUIRE(bench.ready);
    auto begun = bench.Begin();
    REQUIRE(begun && begun.Value().IsActive() && bench.HoldsCreator());
    const auto named = bench.Name();
    CHECK(named && named.Value() == FirstAsset);
    CHECK(*bench.calls == 1 && !begun.Value().IsActive() && !bench.HoldsCreator());
    CHECK(bench.Name().Error() == ErrorCode::Cancelled && *bench.calls == 1);
}

TEST(ShellAssetBrowsing_TokenReleasesTheCreator) {
    NamingBench bench;
    REQUIRE(bench.ready);
    auto begun = bench.Begin();
    REQUIRE(begun);
    AssetBrowsingToken token = Move(begun.Value());
    CHECK(token.IsActive() && !begun.Value().IsActive());
    begun.Value().Reset();
    CHECK(token.IsActive() && bench.HoldsCreator());
    token.Reset();
    CHECK(!token.IsActive() && !bench.HoldsCreator());
    CHECK(bench.Name().Error() == ErrorCode::Cancelled && *bench.calls == 0);
    token.Reset();

    // 결과를 버리면 바로 끝난다.
    (void)bench.Begin();
    CHECK(!bench.HoldsCreator() && bench.Name().Error() == ErrorCode::Cancelled);

    // 새 토큰을 대입하면 앞의 요청이 끝난다.
    auto first = bench.Begin();
    REQUIRE(first);
    token = Move(first.Value());
    const AssetCreator firstCreator = Move(bench.provider.create);
    auto second = bench.Begin();
    REQUIRE(second);
    token = Move(second.Value());
    CHECK(firstCreator.Execute({.path = "/Game/A"}).Error() == ErrorCode::Cancelled);
    CHECK(token.IsActive() && bench.Name() && *bench.calls == 1);
}

// 사용자가 이름 짓기를 그만두면 브라우저가 함수를 버린다.
TEST(ShellAssetBrowsing_TokenSeesTheNamingDiscarded) {
    NamingBench bench;
    REQUIRE(bench.ready);
    const auto begun = bench.Begin();
    REQUIRE(begun);
    bench.provider.create = {};
    CHECK(!begun.Value().IsActive() && !bench.HoldsCreator() && *bench.calls == 0);
}

// 만드는 함수 안에서 같은 자리에 새 토큰을 두어도 하던 일이 끝까지 돈다.
TEST(ShellAssetBrowsing_CreatorMayStartTheNextRequest) {
    NamingBench bench;
    REQUIRE(bench.ready);
    AssetBrowsingToken token;
    bool isIntact = false;
    auto begun = bench.browsing.BeginCreate(
        {.folder = "/Game",
         .name = "A",
         .create = AssetCreator::CreateLambda(
             [&bench, &token, &isIntact, kept = bench.calls](const AssetCreateArgs&) noexcept {
                 auto next = bench.Begin();
                 if (next) {
                     token = Move(next.Value());
                 }

                 // 새 요청의 것까지 셋이다.
                 isIntact = kept.UseCount() == 3;
                 return Result<AssetId>::Success(SecondAsset);
             })});
    REQUIRE(begun);
    token = Move(begun.Value());
    // 브라우저는 함수를 꺼낸 뒤 부른다.
    const AssetCreator answering = Move(bench.provider.create);
    const auto made = answering.Execute({.path = "/Game/A"});
    CHECK(made && made.Value() == SecondAsset && isIntact);
    CHECK(token.IsActive() && bench.Name() && *bench.calls == 1);
}

// 거절된 요청은 함수를 남기지 않고, 이름을 짓던 앞 요청은 그대로다.
TEST(ShellAssetBrowsing_FailedCreateKeepsTheFirstRequest) {
    NamingBench bench;
    REQUIRE(bench.ready);
    const auto first = bench.Begin();
    REQUIRE(first);
    const uint64 held = bench.calls.UseCount();
    bench.provider.isNaming = true;
    CHECK(bench.Begin().Error() == ErrorCode::Busy);
    CHECK(first.Value().IsActive() && bench.calls.UseCount() == held);
    CHECK(bench.Name() && *bench.calls == 1);

    // provider가 함수를 받아 두고 실패해도 남지 않는다.
    bench.provider.isNaming = false;
    bench.provider.result = ErrorCode::NotFound;
    CHECK(bench.Begin().Error() == ErrorCode::NotFound && !bench.HoldsCreator());
    CHECK(bench.Name().Error() == ErrorCode::Cancelled && *bench.calls == 1);
}

// 만드는 함수가 없으면 빈 채로 넘긴다. 브라우저가 종류의 함수를 쓴다.
TEST(ShellAssetBrowsing_CreateWithoutAFunction) {
    NamingBench bench;
    REQUIRE(bench.ready);
    const auto begun = bench.browsing.BeginCreate({.folder = "/Game", .name = "A"});
    REQUIRE(begun);
    CHECK(!begun.Value().IsActive() && bench.provider.creates == 1 &&
          !bench.provider.create.IsBound());
}

} // namespace shell_asset_browsing_tests_file
