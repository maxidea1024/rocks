#include "../../InputActions/Tests/InputAssetScene.h"

#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include <UiWidget/Core/AssetManagerWidgetAssetSource.h>
#include <UiWidget/Core/UserWidget.generated.h>
#include <UiWidget/Core/Widget.generated.h>
#include <UiWidget/Core/WidgetAsset.generated.h>
#include <UiWidget/Core/WidgetTemplateLibrary.h>
#include <UiWidget/Core/WidgetTemplateLoad.h>
#include <UiWidget/Core/WidgetTree.generated.h>
#include <UiWidget/Layout/OverlayWidget.generated.h>
#include <UiWidget/Layout/SpacerWidget.generated.h>
#include <UiWidget/Lists/ListViewWidget.generated.h>
#include <UiWidget/Text/RichTextBlockWidget.generated.h>
#include <UiWidget/Text/RichTextStyleSheet.generated.h>

// 위젯 template 비동기 준비의 시험이다(Docs/Design/UiToolkit/53-Ut6Completion/53.09-Uh4Design.ko.md
// 53.9.8절 UH4e). 쿠킹한 에셋을 진짜 AssetManager로 읽고, 결과를 동기
// 길(AssetManagerWidgetAssetSource 를 쓰는 WidgetTemplateLibrary::FindOrCompile)과 견준다.
namespace rocks::ui {

namespace {

// 쿠킹 장면의 패키지 id다(오름차순 — InputAssetScene 규칙).
constexpr uint64 LoadSheetLow = 50;
constexpr uint64 LoadLeafEntryLow = 51;
// 목록 엔트리가 LoadLeafEntryLow이고 시트를 쓰는 엔트리다.
constexpr uint64 LoadNestedEntryLow = 52;
constexpr uint64 LoadScreenLow = 53;
constexpr uint64 LoadCycleALow = 54;
constexpr uint64 LoadCycleBLow = 55;
constexpr uint64 LoadMissingSheetLow = 56;
constexpr uint64 LoadWrongSheetLow = 57;
constexpr uint64 LoadWrongEntryLow = 58;
constexpr uint64 LoadNestedMissingLow = 59;
constexpr uint64 LoadTwoFailuresLow = 60;
constexpr uint64 LoadMissingLow = 99;
constexpr uint32 LoadPumpLimit = 128;
constexpr uint64 LoadAllocationLimit = 4096;
constexpr LinearColor LoadTint{1, 0, 0, 1};

struct LoadScene {
    LoadScene() noexcept : scene(env) {
        ready = scene.Ready() && RegisterWidgetTypes(env.modules).IsOk() && AddSheet() &&
                AddScreen(LoadLeafEntryLow, 0, 0) &&
                AddScreen(LoadNestedEntryLow, LoadLeafEntryLow, LoadSheetLow) &&
                AddScreen(LoadScreenLow, LoadNestedEntryLow, LoadSheetLow) &&
                AddScreen(LoadCycleALow, LoadCycleBLow, 0) &&
                AddScreen(LoadCycleBLow, LoadCycleALow, 0) &&
                AddScreen(LoadMissingSheetLow, 0, LoadMissingLow) &&
                AddScreen(LoadWrongSheetLow, 0, LoadLeafEntryLow) &&
                AddScreen(LoadWrongEntryLow, LoadSheetLow, 0) &&
                AddScreen(LoadNestedMissingLow, LoadMissingSheetLow, 0) &&
                AddScreen(LoadTwoFailuresLow, LoadWrongEntryLow, LoadMissingLow) && scene.Start();
    }

    // Default 행 하나(색 LoadTint)인 시트다.
    bool AddSheet() noexcept {
        auto* const sheet = asset_test::Pointer<RichTextStyleSheet>(
            scene.Source(), scene.AddAsset<RichTextStyleSheet>(LoadSheetLow));
        if (sheet == nullptr) {
            return false;
        }

        auto row = sheet->styles.TryEmplaceBack(env.allocator);
        if (!row || !row.Value()->name.TryAssign(RichTextStyleSheetData::DefaultStyleName)) {
            return false;
        }

        row.Value()->tint = LoadTint;
        return true;
    }

    // Overlay 안에 목록(엔트리 에셋 entry)과 서식 텍스트(시트 sheet)를 둔 화면이다. 0이면 뺀다.
    bool AddScreen(uint64 id, uint64 entry, uint64 sheet) noexcept {
        ObjectRegistry& source = scene.Source();
        const auto access = source.OwnerAccess();
        ObjectAccessScope scope(access);
        auto design = source.ResolveForWrite<WidgetAsset>(access, scene.AddAsset<WidgetAsset>(id));
        if (!design) {
            return false;
        }

        WidgetAsset& value = *design.Value().Get().Value();
        value.SetController(ClassRef<UserWidget>::Of<UserWidget>());
        if (!value.Initialize(source)) {
            return false;
        }

        auto treeBorrow = source.ResolveForWrite<WidgetTree>(access, value.Tree());
        if (!treeBorrow) {
            return false;
        }

        WidgetTree& tree = *treeBorrow.Value().Get().Value();
        auto root = tree.ConstructWidget(source, GeneratedType<OverlayWidget>::Id(), "Root");
        if (!root || !tree.SetRoot(source, root.Value().Handle())) {
            return false;
        }

        auto panel = source.ResolveForWrite<OverlayWidget>(access, root.Value().Handle());
        if (!panel) {
            return false;
        }

        if (entry != 0) {
            auto made = tree.ConstructWidget(source, GeneratedType<ListViewWidget>::Id(), "List");
            auto list = made ? source.ResolveForWrite<ListViewWidget>(access, made.Value().Handle())
                             : Result<Borrow<ListViewWidget>>::Failure(made.Error());
            if (!list ||
                !list.Value().Get().Value()->SetEntryWidgetAsset(asset_test::FixedId(entry)) ||
                !panel.Value().Get().Value()->AddChild(source, made.Value().Handle())) {
                return false;
            }
        }

        if (sheet != 0) {
            auto made =
                tree.ConstructWidget(source, GeneratedType<RichTextBlockWidget>::Id(), "Rich");
            auto rich =
                made ? source.ResolveForWrite<RichTextBlockWidget>(access, made.Value().Handle())
                     : Result<Borrow<RichTextBlockWidget>>::Failure(made.Error());
            if (!rich ||
                !rich.Value().Get().Value()->SetStyleSheetAsset(asset_test::FixedId(sheet)) ||
                !panel.Value().Get().Value()->AddChild(source, made.Value().Handle())) {
                return false;
            }
        }

        return true;
    }

    // 결과가 나올 때까지 로더를 한 단계씩 돌린다(한도를 넘으면 빈 값).
    Optional<Result<SharedPtr<const WidgetTemplate>>>
    Finish(WidgetTemplateLoad& load, WidgetCompileDiagnostic* why = nullptr) noexcept {
        for (uint32 round = 0; round < LoadPumpLimit; ++round) {
            if (auto done = load.Poll(why)) {
                return done;
            }

            if (!scene.manager->Pump()) {
                return {};
            }
        }

        return {};
    }

    // 갓 Start한 load가 화면을 읽고 그 안의 에셋을 읽기 시작할 때까지 돌린다. 읽기 작업이 두 번째로
    // 시작하는 때다(첫 번째는 화면이다). 캐시가 비어 있어야 한다. 오류: 한도를 넘거나 먼저 끝나면
    // 거짓이다.
    bool PumpUntilNested(WidgetTemplateLoad& load) noexcept {
        const uint32 before = scene.worker.runs;
        for (uint32 round = 0; round < LoadPumpLimit; ++round) {
            if (load.Poll() || !scene.manager->Pump()) {
                return false;
            }

            if (scene.worker.runs - before >= 2) {
                return load.IsActive();
            }
        }

        return false;
    }

    uint32 LeasesOfAll() noexcept {
        uint32 total = 0;
        for (uint64 id = LoadSheetLow; id <= LoadTwoFailuresLow; ++id) {
            total += scene.LeasesAfterPump(id);
        }

        return total;
    }

    asset_test::AssetEnv env;
    input_asset_test::InputAssetScene scene;
    bool ready = false;
};

// design으로 만든 화면의 서식 텍스트 "Rich"가 LoadTint 시트를 쥐는지다.
bool HasSheet(LoadScene& bench, const WidgetTemplate& design) noexcept {
    ObjectRegistry objects(bench.env.allocator, bench.env.types, ContextId{0x4c4f4144, 1});
    const auto access = objects.OwnerAccess();
    ObjectAccessScope scope(access);
    auto screen = design.Instantiate(objects);
    if (!screen) {
        return false;
    }

    auto user = objects.Resolve<UserWidget>(access, screen.Value().Handle());
    auto tree = user ? objects.Resolve<WidgetTree>(access, user.Value().Get().Value()->Tree())
                     : Result<Borrow<WidgetTree>>::Failure(user.Error());
    auto found = tree ? tree.Value().Get().Value()->FindWidget(objects, "Rich")
                      : Result<ObjectHandle>::Failure(tree.Error());
    auto rich = found ? objects.Resolve<RichTextBlockWidget>(access, found.Value())
                      : Result<Borrow<RichTextBlockWidget>>::Failure(found.Error());
    if (!rich) {
        return false;
    }

    const SharedPtr<const RichTextStyleSheetData> sheet = rich.Value().Get().Value()->StyleSheet();
    return sheet && sheet->DefaultStyle() != nullptr && sheet->DefaultStyle()->tint == LoadTint;
}

} // namespace

// 화면과 엔트리의 엔트리, 두 곳이 쓰는 시트까지 읽어 동기 길처럼 잇고 같은 캐시에 남긴다. 끝나면
// lease를 쥐지 않고, 다시 시작하면 캐시의 같은 template이 바로 온다.
TEST(UiWidget_TemplateLoadPreparesNestedAssets) {
    LoadScene bench;
    REQUIRE(bench.ready);
    AssetManagerWidgetAssetSource source(*bench.scene.manager);
    WidgetTemplateLibrary library(source, bench.env.allocator);
    WidgetTemplateLoad load(library, *bench.scene.manager);
    CHECK(!load.IsActive());
    CHECK(!load.Poll());
    CHECK(load.Start(AssetId{}).Error() == ErrorCode::InvalidArgument);
    CHECK(!load.IsActive());

    REQUIRE(load.Start(asset_test::FixedId(LoadScreenLow)));
    CHECK(load.IsActive());
    CHECK(load.Start(asset_test::FixedId(LoadLeafEntryLow)).Error() == ErrorCode::Busy);
    CHECK(!load.Poll());
    CHECK(library.CachedCount() == 0);
    auto done = bench.Finish(load);
    REQUIRE(done);
    REQUIRE(*done);
    const SharedPtr<const WidgetTemplate> made = done->Value();
    CHECK(!load.IsActive());
    CHECK(!load.Poll());
    CHECK(!made->HasUnresolvedAssets());
    CHECK(HasSheet(bench, *made));
    CHECK(library.CachedCount() == 3);
    CHECK(bench.LeasesOfAll() == 0);

    // 동기 길도 캐시의 같은 것을 준다(다시 읽지 않는다).
    auto shared = library.FindOrCompile(asset_test::FixedId(LoadScreenLow));
    REQUIRE(shared);
    CHECK(shared.Value().Get() == made.Get());
    // 동기 길만 쓰는 라이브러리가 만든 화면과 결과가 같다.
    WidgetTemplateLibrary separate(source, bench.env.allocator);
    auto blocking = separate.FindOrCompile(asset_test::FixedId(LoadScreenLow));
    REQUIRE(blocking);
    CHECK(blocking.Value().Get() != made.Get());
    CHECK(!blocking.Value()->HasUnresolvedAssets());
    CHECK(HasSheet(bench, *blocking.Value()));
    CHECK(separate.CachedCount() == library.CachedCount());
    auto nested = library.FindOrCompile(asset_test::FixedId(LoadNestedEntryLow));
    REQUIRE(nested);
    CHECK(HasSheet(bench, *nested.Value()));
    CHECK(library.CachedCount() == 3);

    REQUIRE(load.Start(asset_test::FixedId(LoadScreenLow)));
    auto again = load.Poll();
    REQUIRE(again);
    REQUIRE(*again);
    CHECK(again->Value().Get() == made.Get());
}

// 실패의 오류와 진단이 동기 길과 같다: 없는 에셋·다른 타입·순환, 시트와 엔트리, 엔트리 안쪽의 실패,
// 여럿이 함께 실패할 때의 첫 실패. 실패한 화면은 캐시에 남지 않는다.
TEST(UiWidget_TemplateLoadReportsBlockingDiagnostics) {
    LoadScene bench;
    REQUIRE(bench.ready);
    struct Case {
        uint64 screen;
        ErrorCode error;
        WidgetCompileDiagnosticCode code;
    };
    constexpr Case cases[] = {
        {LoadMissingLow, ErrorCode::NotFound, WidgetCompileDiagnosticCode::None},
        {LoadSheetLow, ErrorCode::TypeMismatch, WidgetCompileDiagnosticCode::None},
        {LoadMissingSheetLow, ErrorCode::NotFound,
         WidgetCompileDiagnosticCode::TextStyleSheetInvalid},
        {LoadWrongSheetLow, ErrorCode::TypeMismatch,
         WidgetCompileDiagnosticCode::TextStyleSheetInvalid},
        {LoadWrongEntryLow, ErrorCode::TypeMismatch, WidgetCompileDiagnosticCode::ListEntryInvalid},
        {LoadNestedMissingLow, ErrorCode::NotFound, WidgetCompileDiagnosticCode::ListEntryInvalid},
        {LoadCycleALow, ErrorCode::InvalidArgument, WidgetCompileDiagnosticCode::ListEntryInvalid},
        {LoadTwoFailuresLow, ErrorCode::TypeMismatch,
         WidgetCompileDiagnosticCode::ListEntryInvalid},
    };
    for (const Case& expected : cases) {
        const AssetId screen = asset_test::FixedId(expected.screen);
        AssetManagerWidgetAssetSource source(*bench.scene.manager);
        WidgetTemplateLibrary blocking(source, bench.env.allocator);
        // 앞 실패가 남은 진단을 다시 써도 이번 실패만 남는다.
        WidgetCompileDiagnostic blockingWhy(bench.env.allocator);
        blockingWhy.code = WidgetCompileDiagnosticCode::BindingInvalid;
        REQUIRE(blockingWhy.slot.TryAssign("Old"));
        auto blockingMade = blocking.FindOrCompile(screen, &blockingWhy);
        REQUIRE(!blockingMade);
        CHECK(blockingMade.Error() == expected.error);
        CHECK(blockingWhy.code == expected.code);

        WidgetTemplateLibrary library(source, bench.env.allocator);
        WidgetTemplateLoad load(library, *bench.scene.manager);
        REQUIRE(load.Start(screen));
        WidgetCompileDiagnostic why(bench.env.allocator);
        why.code = WidgetCompileDiagnosticCode::BindingInvalid;
        REQUIRE(why.slot.TryAssign("Old"));
        auto done = bench.Finish(load, &why);
        REQUIRE(done);
        REQUIRE(!*done);
        CHECK(done->Error() == expected.error);
        CHECK(why.code == expected.code);
        CHECK(why.widget == blockingWhy.widget);
        CHECK(why.entryCode == blockingWhy.entryCode);
        CHECK(why.slot.View() == blockingWhy.slot.View());
        CHECK(why.slot.IsEmpty());
        CHECK(library.CachedCount() == blocking.CachedCount());
        CHECK(!load.IsActive());
    }

    CHECK(bench.LeasesOfAll() == 0);
}

// 기다리는 중 취소하거나 부수면 늦은 결과를 버리고 lease를 남기지 않는다. 취소한 뒤 다시 시작할 수
// 있다.
TEST(UiWidget_TemplateLoadCancels) {
    LoadScene bench;
    REQUIRE(bench.ready);
    AssetManagerWidgetAssetSource source(*bench.scene.manager);
    WidgetTemplateLibrary library(source, bench.env.allocator);
    {
        WidgetTemplateLoad load(library, *bench.scene.manager);
        REQUIRE(load.Start(asset_test::FixedId(LoadScreenLow)));
        load.Cancel();
        load.Cancel();
        CHECK(!load.IsActive());
        for (uint32 round = 0; round < LoadPumpLimit; ++round) {
            REQUIRE(bench.scene.manager->Pump());
            REQUIRE(!load.Poll());
        }

        CHECK(library.CachedCount() == 0);
        CHECK(bench.LeasesOfAll() == 0);
        REQUIRE(load.Start(asset_test::FixedId(LoadScreenLow)));
        auto done = bench.Finish(load);
        REQUIRE(done);
        CHECK(*done);
        library.InvalidateAll();

        // 화면이 도착했지만 Poll이 읽기 전에 취소한다.
        REQUIRE(load.Start(asset_test::FixedId(LoadScreenLow)));
        for (uint32 round = 0; round < LoadPumpLimit; ++round) {
            REQUIRE(bench.scene.manager->Pump());
        }

        load.Cancel();
        CHECK(!load.Poll());
        CHECK(bench.LeasesOfAll() == 0);

        // 화면은 읽었고 엔트리를 기다리는 중에 취소한다.
        REQUIRE(load.Start(asset_test::FixedId(LoadScreenLow)));
        REQUIRE(bench.PumpUntilNested(load));
        load.Cancel();
        CHECK(!load.Poll());
        CHECK(library.CachedCount() == 0);
        CHECK(bench.LeasesOfAll() == 0);
        REQUIRE(load.Start(asset_test::FixedId(LoadScreenLow)));
    }

    for (uint32 round = 0; round < LoadPumpLimit; ++round) {
        REQUIRE(bench.scene.manager->Pump());
    }

    CHECK(library.CachedCount() == 0);
    CHECK(bench.LeasesOfAll() == 0);
}

// 준비 중에 캐시를 버리면 캐시에 기대던 엔트리와 이미 읽은 화면까지 처음부터 다시 읽어 끝낸다.
TEST(UiWidget_TemplateLoadRestartsAfterInvalidate) {
    LoadScene bench;
    REQUIRE(bench.ready);
    AssetManagerWidgetAssetSource source(*bench.scene.manager);
    WidgetTemplateLibrary library(source, bench.env.allocator);
    REQUIRE(library.FindOrCompile(asset_test::FixedId(LoadNestedEntryLow)));
    CHECK(library.CachedCount() == 2);
    WidgetTemplateLoad load(library, *bench.scene.manager);
    REQUIRE(load.Start(asset_test::FixedId(LoadScreenLow)));
    CHECK(!load.Poll());
    library.InvalidateAll();
    CHECK(!load.Poll());
    CHECK(load.IsActive());
    auto done = bench.Finish(load);
    REQUIRE(done);
    REQUIRE(*done);
    CHECK(!done->Value()->HasUnresolvedAssets());
    CHECK(HasSheet(bench, *done->Value()));
    CHECK(library.CachedCount() == 3);

    // 처음부터 끝까지 읽는 데 드는 읽기 작업 수다.
    library.InvalidateAll();
    CHECK(bench.LeasesOfAll() == 0);
    const uint32 beforeFull = bench.scene.worker.runs;
    REQUIRE(load.Start(asset_test::FixedId(LoadScreenLow)));
    done = bench.Finish(load);
    REQUIRE(done);
    REQUIRE(*done);
    const uint32 full = bench.scene.worker.runs - beforeFull;
    CHECK(full >= 4);

    // 화면을 읽은 뒤 버리면 화면도 다시 읽는다. 버린 Poll은 요청하지 않는다.
    library.InvalidateAll();
    CHECK(bench.LeasesOfAll() == 0);
    REQUIRE(load.Start(asset_test::FixedId(LoadScreenLow)));
    REQUIRE(bench.PumpUntilNested(load));
    library.InvalidateAll();
    const uint32 beforeRestart = bench.scene.worker.runs;
    CHECK(!load.Poll());
    CHECK(load.IsActive());
    CHECK(bench.LeasesOfAll() == 0);
    CHECK(bench.scene.worker.runs == beforeRestart);
    done = bench.Finish(load);
    REQUIRE(done);
    REQUIRE(*done);
    CHECK(bench.scene.worker.runs - beforeRestart == full);
    CHECK(library.CachedCount() == 3);
}

// 어느 할당이 실패해도 OutOfMemory로 끝나고, 그 뒤 다시 시작하면 된다.
TEST(UiWidget_TemplateLoadSurvivesAllocationFailure) {
    LoadScene bench;
    REQUIRE(bench.ready);
    AssetManagerWidgetAssetSource source(*bench.scene.manager);
    bool finished = false;
    for (uint64 attempt = 1; attempt < LoadAllocationLimit && !finished; ++attempt) {
        rocks::test::NFailAllocator allocator(bench.env.allocator);
        {
            WidgetTemplateLibrary library(source, allocator);
            WidgetTemplateLoad load(library, *bench.scene.manager);
            allocator.FailOnAttempt(attempt);
            auto started = load.Start(asset_test::FixedId(LoadScreenLow));
            ErrorCode error = started.Error();
            if (started) {
                auto done = bench.Finish(load);
                REQUIRE(done);
                error = done->Error();
            }

            finished = allocator.Attempts() < attempt;
            allocator.DisableFailure();
            REQUIRE((error == ErrorCode::None || error == ErrorCode::OutOfMemory));
            CHECK((!finished || error == ErrorCode::None));
            CHECK(!load.IsActive());
            if (error != ErrorCode::None) {
                REQUIRE(load.Start(asset_test::FixedId(LoadScreenLow)));
                auto retried = bench.Finish(load);
                REQUIRE(retried);
                REQUIRE(*retried);
            }
        }

        // 남은 알림이 allocator를 놓게 한다.
        REQUIRE(bench.scene.manager->Pump());
    }

    CHECK(finished);
    CHECK(bench.LeasesOfAll() == 0);
}

} // namespace rocks::ui
