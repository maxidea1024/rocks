#include "../../../Developer/ToolElements/Tests/DialogTestBench.h"
#include "../../EditorBackend/Tests/EditorAssetSessionTestSupport.h"

#include <Base/Compiler.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Move.h>
#include <EditorFramework/Shell/ShellAssetBrowsing.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <Localization/Loc.h>
#include <TestSupport/Test.h>
#include <UiFramework/Controls/Button.h>
#include <World/WorldSettings.generated.h>

#include "ClassPickerTypesFixture.h"

// 에셋 선택기 대화상자의 답과 토큰 시험이다(Docs/Design/RocksStrata 33.12절 10 STD451, 33.13절 4).
// 선택기는 받은 설정을 적어 두고, 실제 선택기의 검색 칸처럼 초점을 받는 단추 하나다. 고른 것이
// 없으면 Open이 꺼져 있어 대화상자에서 처음 초점을 받을 것이 선택기뿐이다.
#if ROCKS_WITH_EDITOR_DATA

namespace shell_asset_browsing_picker_tests_file {

using namespace rocks;
using namespace rocks::asset_test;
using namespace rocks::editor_session_test;
using editor::AssetBrowsingToken;
using editor::AssetPickerCallback;
using editor::AssetPickerConfig;
using editor::ClassPickerDialog;
using editor::ShellAssetBrowsing;
using editor::ShellExtensions;

namespace {

constexpr AssetId Picked{Guid{0xC, 0x1}};

struct PickerBench {
    PickerBench() noexcept
        : scene(env, "asset-picker", "asset-picker-engine"), extensions(env.allocator),
          browsing(env.allocator) {
        auto made = SharedPtr<int32>::TryMake(env.allocator, 0);
        auto factory = extensions.RegisterAssetPicker(
            {.make = editor::AssetPickerFactory::CreateLambda(
                 [this](const editor::AssetPickerArgs&, AssetPickerConfig&& config) noexcept {
                     using Made = Result<SharedPtr<ui::Element>>;
                     shown = Move(config);
                     auto search = SharedPtr<ui::Button>::TryMake(env.allocator, env.allocator);
                     if (!search) {
                         return Made::Failure(search.Error());
                     }

                     picker = search.Value();
                     return Made::Success(SharedPtr<ui::Element>(search.Value()));
                 }),
             .lease = {}});
        if (!made || !factory || !dialogs.Make()) {
            return;
        }

        probe = Move(made.Value());
        factory_ = Move(factory.Value());
        browsing.SetPickerSource(&extensions, {.allocator = &env.allocator,
                                               .assets = &scene.session,
                                               .types = &classes.types,
                                               .shaper = dialogs.owner.shaper});
        ready = classes.ready;
    }

    ~PickerBench() noexcept {
        browsing.SetPickerSource(nullptr, {});
        shown = {};
    }

    Result<AssetBrowsingToken> Open() noexcept {
        return browsing.OpenAssetPicker(
            *dialogs.opener, {.title = Loc("Test.PickAsset", "Pick"),
                              .onChosen = AssetPickerCallback::CreateLambda(
                                  [this, kept = probe](Span<const AssetId> ids) noexcept {
                                      ++chosen;
                                      last = ids[0];
                                  }),
                              .onCancelled = Delegate<void()>::CreateLambda(
                                  [this, kept = probe]() noexcept { ++cancelled; })});
    }

    Result<AssetBrowsingToken> OpenClasses() noexcept {
        return browsing.OpenClassPicker(
            *dialogs.opener,
            {.title = Loc("Test.PickClass", "Pick Class"), .base = ObjectTypeIdOf<WorldSettings>()},
            ClassPickerDialog::PickedCallback::CreateLambda(
                [this, kept = probe](TypeId type) noexcept {
                    ++classPicks;
                    pickedClass = type;
                }));
    }

    // 선택기에서 두 번 눌러 고른다.
    void Confirm() noexcept {
        const AssetId ids[] = {Picked};
        shown.onConfirmed.Execute(ids);
    }

    // 대화상자 창의 초점이 선택기에 있는지다.
    bool PickerHasFocus() const noexcept {
        const SharedPtr<ui::Element> made = picker.Lock();
        return made && dialogs.dialogApp.GetFocus(0).Get() == made.Get();
    }

    // 받은 함수가 남아 있는지다. 함수마다 probe를 하나 쥔다.
    bool HoldsCallbacks() const noexcept {
        return probe.UseCount() > 1;
    }

    AssetEnv env;
    editor::class_picker_test::ClassPickerTypes classes;
    SessionScene scene;
    ui::DialogBench dialogs;
    ShellExtensions extensions;
    ShellAssetBrowsing browsing;
    AssetPickerConfig shown{};
    WeakPtr<ui::Element> picker{};
    SharedPtr<int32> probe;
    AssetId last{};
    TypeId pickedClass{};
    int32 classPicks = 0;
    int32 chosen = 0;
    int32 cancelled = 0;
    bool ready = false;

private:
    editor::ShellExtensionToken factory_;
};

} // namespace

// 고르거나 취소하면 한쪽만 부르고 둘 다 사라진다.
TEST(ShellAssetBrowsing_PickerAnswersOnce) {
    PickerBench bench;
    REQUIRE(bench.ready);
    const auto picking = bench.Open();
    REQUIRE(picking && picking.Value().IsActive() && bench.dialogs.service->opens == 1);
    bench.Confirm();
    CHECK(bench.chosen == 1 && bench.cancelled == 0 && bench.last == Picked);
    CHECK(!picking.Value().IsActive() && !bench.HoldsCallbacks());
    CHECK(bench.dialogs.service->closes == 1);

    REQUIRE(bench.dialogs.DialogFrame());
    const auto again = bench.Open();
    REQUIRE(again && again.Value().IsActive() && bench.dialogs.DialogFrame());
    CHECK(bench.PickerHasFocus());
    REQUIRE(bench.dialogs.Key(input::Key::Escape));
    CHECK(bench.chosen == 1 && bench.cancelled == 1);
    CHECK(!again.Value().IsActive() && !bench.HoldsCallbacks());
}

// 토큰을 놓으면 대화상자는 남고, 그 뒤의 답은 아무것도 부르지 않는다.
TEST(ShellAssetBrowsing_PickerTokenReleasesTheCallbacks) {
    PickerBench bench;
    REQUIRE(bench.ready);
    auto picking = bench.Open();
    REQUIRE(picking && bench.HoldsCallbacks());
    picking.Value().Reset();
    CHECK(!bench.HoldsCallbacks() && bench.dialogs.service->closes == 0);
    bench.Confirm();
    CHECK(bench.chosen == 0 && bench.cancelled == 0 && bench.dialogs.service->closes == 1);

    // 결과를 버려도 같다. 취소도 부르지 않는다.
    REQUIRE(bench.dialogs.DialogFrame());
    (void)bench.Open();
    CHECK(!bench.HoldsCallbacks() && bench.dialogs.service->opens == 2);
    REQUIRE(bench.dialogs.DialogFrame() && bench.dialogs.Key(input::Key::Escape));
    CHECK(bench.chosen == 0 && bench.cancelled == 0 && bench.dialogs.service->closes == 2);
}

// 열지 못하면 선택기가 설정을 쥐고 있어도 받은 함수는 남지 않는다.
TEST(ShellAssetBrowsing_FailedPickerKeepsNoCallbacks) {
    PickerBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.dialogs.owner.app.SetModalWindowService({}));
    CHECK(!bench.Open() && !bench.HoldsCallbacks());
    CHECK(bench.chosen == 0 && bench.cancelled == 0);
    bench.browsing.SetPickerSource(nullptr, {});
    CHECK(bench.Open().Error() == ErrorCode::NotFound && !bench.HoldsCallbacks());
}

// 클래스를 고르면 한 번 부르고 함수가 사라진다. 취소하거나 토큰을 놓으면 부르지 않는다.
TEST(ShellAssetBrowsing_ClassPickerAnswersOnce) {
    PickerBench bench;
    REQUIRE(bench.ready);
    const auto picking = bench.OpenClasses();
    REQUIRE(picking && picking.Value().IsActive() && bench.dialogs.DialogFrame());
    // 검색 칸에서 아래로 내려 첫 줄을 고르고 Enter로 닫는다.
    REQUIRE(bench.dialogs.Key(input::Key::Down) && bench.dialogs.DialogFrame());
    REQUIRE(bench.dialogs.Key(input::Key::Enter));
    CHECK(bench.classPicks == 1 && !(bench.pickedClass == TypeId{}));
    CHECK(!picking.Value().IsActive() && !bench.HoldsCallbacks());

    REQUIRE(bench.dialogs.DialogFrame());
    const auto cancelled = bench.OpenClasses();
    REQUIRE(cancelled && bench.dialogs.DialogFrame() && bench.dialogs.Key(input::Key::Escape));
    CHECK(bench.classPicks == 1);

    REQUIRE(bench.dialogs.DialogFrame());
    auto released = bench.OpenClasses();
    REQUIRE(released && bench.dialogs.DialogFrame());
    released.Value().Reset();
    REQUIRE(bench.dialogs.Key(input::Key::Down) && bench.dialogs.Key(input::Key::Enter));
    CHECK(bench.classPicks == 1);
}

// 묶지 않은 함수와 재료가 없는 것은 오류이고 창을 열지 않는다.
TEST(ShellAssetBrowsing_ClassPickerRejectsMissingParts) {
    PickerBench bench;
    REQUIRE(bench.ready);
    CHECK(bench.browsing
              .OpenClassPicker(*bench.dialogs.opener, {.base = ObjectTypeIdOf<WorldSettings>()}, {})
              .Error() == ErrorCode::InvalidArgument);
    bench.browsing.SetPickerSource(nullptr, {});
    CHECK(bench.OpenClasses().Error() == ErrorCode::NotFound && !bench.HoldsCallbacks());
    CHECK(bench.dialogs.service->opens == 0);
}

} // namespace shell_asset_browsing_picker_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
