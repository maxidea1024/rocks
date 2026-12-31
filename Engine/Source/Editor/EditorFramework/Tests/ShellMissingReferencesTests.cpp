#include "../../../Developer/ToolElements/Tests/DialogTestBench.h"
#include "../../EditorBackend/Tests/EditorAssetSessionTestSupport.h"
#include "../Private/Shell/ShellAssetEditing.h"
#include "../Private/Shell/ShellFolderSaving.h"
#include "../Private/Shell/ShellMissingReferences.h"
#include "../Private/Shell/ShellReferenceLocation.h"
#include "../Private/Shell/ShellSaveContent.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <AssetTestFixtures/CombinationAssets.generated.h>
#include <AssetTestFixtures/CombinationAssets.h>
#include <AssetTestFixtures/TestAssets.generated.h>
#include <AssetTestFixtures/TestAssets.h>
#include <AssetTestFixtures/ValueAssets.generated.h>
#include <AssetTestFixtures/ValueAssets.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <Localization/TextContext.h>
#include <TestSupport/Test.h>
#include <ToolElements/Dialogs/CustomDialog.h>
#include <UiFramework/Controls/Button.h>

// 끊긴 참조가 있는 에셋의 저장 물음 시험이다(Docs/Design/RocksStrata 60장).
#if ROCKS_WITH_EDITOR_DATA

namespace shell_missing_references_tests_file {

using namespace rocks;
using namespace rocks::editor_session_test;
using editor::EditorLevelSession;
using editor::EditorLevelSessionConfig;
using editor::MissingReferenceAsset;
using editor::MissingReferenceRow;
using editor::MissingReferencesAnswer;
using editor::MissingReferencesButton;
using editor::ReferenceLocationText;
using editor::SaveContentButton;
using editor::SaveContentFailure;
using editor::ShellAssetEditing;
using editor::ShellFolderSaving;
using editor::ShellMissingReferences;
using editor::ShellSaveContent;

namespace {

constexpr uint64 RequiredId = 3380;
constexpr StringView HeroPath = "/Game/Hero";
constexpr StringView GameFolder = "/Game";

// Hero(Base와 Derived를 잃음), Hub(Base·Derived·CycleA를 잃음), Required(비울 수 없는 칸이 Base를
// 잃음), Leaf(잃은 것 없음)를 연 프로젝트와 저장 물음이다.
struct MissingBench {
    MissingBench() noexcept
        : sources(env.allocator),
          scene(env, "shell-missing-references-project", "shell-missing-references-engine") {
    }

    ~MissingBench() noexcept {
        if (missing) {
            missing->CloseQuestion();
        }

        if (content) {
            content->DetachWindow();
        }
    }

    bool WriteRequired() noexcept {
        ObjectRegistry& registry = *env.source;
        const ObjectAccessContext access = registry.OwnerAccess();
        const ObjectHandle asset = MakeAsset<TestRequiredAsset>(registry, RequiredId, required);
        auto base = registry.FindChild(access, sources.packages[0].Handle(), "");
        const bool linked =
            base &&
            WithBorrow<TestRequiredAsset>(registry, asset, [&](TestRequiredAsset& value) noexcept {
                return static_cast<bool>(
                    registry.SetReference(access, asset, value.target, base.Value()));
            });
        const Array<uint8> bytes =
            linked ? Write(env.allocator, registry, required.Handle(), EditorOptions())
                   : Array<uint8>(env.allocator);
        return !bytes.IsEmpty() &&
               WriteContentFile(env.allocator, scene.project, "Required.rasset", bytes.View());
    }

    bool Start() noexcept {
        if (!env.Ready() || !MakeSources(env, sources) || !scene.Prepare(env, nullptr) ||
            !WriteContentFile(env.allocator, scene.project, "Hero.rasset", sources.hero.View()) ||
            !WriteContentFile(env.allocator, scene.project, "Villain.rasset",
                              sources.villain.View()) ||
            !WriteContentFile(env.allocator, scene.project, "Leaf.rasset", sources.leaf.View()) ||
            !WriteContentFile(env.allocator, scene.project, "Hub.rasset", sources.hub.View()) ||
            !WriteRequired() || !scene.Open(env) || !dialogs.Make()) {
            return false;
        }

        EditorPackageSet& set = scene.session.Packages();
        for (const uint64 id : {HeroId, HubId, LeafId, RequiredId}) {
            if (!set.Open(FixedId(id))) {
                return false;
            }
        }

        EditorLevelSessionConfig config;
        config.assets = &scene.session;
        config.types = &env.types;
        Allocator& allocator = env.allocator;
        auto madeLevels = UniquePtr<EditorLevelSession>::TryMake(allocator, allocator, config);
        if (!madeLevels) {
            return false;
        }

        levels = Move(madeLevels.Value());
        auto madeEditing =
            UniquePtr<ShellAssetEditing>::TryMake(allocator, allocator, scene.session, *levels);
        if (!madeEditing || !madeEditing.Value()->Start()) {
            return false;
        }

        editing = Move(madeEditing.Value());
        auto madeMissing = UniquePtr<ShellMissingReferences>::TryMake(
            allocator, allocator, *editing, dialogs.owner.shaper);
        auto madeContent = UniquePtr<ShellSaveContent>::TryMake(allocator, allocator, *editing,
                                                                dialogs.owner.shaper);
        if (!madeMissing || !madeContent) {
            return false;
        }

        missing = Move(madeMissing.Value());
        content = Move(madeContent.Value());
        content->SetMissingReferences(missing.Get());
        content->AttachWindow(dialogs.opener);
        return true;
    }

    EditorPackageSet& Set() noexcept {
        return scene.session.Packages();
    }

    bool MarkDirty(std::initializer_list<uint64> ids) noexcept {
        for (const uint64 id : ids) {
            if (!Set().MarkDirty(FixedId(id))) {
                return false;
            }
        }

        return true;
    }

    bool IsDirty(uint64 id) noexcept {
        return Set().Find(FixedId(id))->dirty;
    }

    // 바뀐 에셋을 모두 저장한다고 답한다. 이어질 일은 continued를 올린다.
    bool SaveAll() noexcept {
        usize* count = &continued;
        content->Confirm(
            ShellSaveContent::Continuation::CreateLambda([count]() noexcept { ++*count; }));
        ui::CustomDialog* dialog = content->Dialog();
        return dialog != nullptr &&
               dialog->PressButton(static_cast<usize>(SaveContentButton::Save)) &&
               dialogs.DialogFrame();
    }

    bool Press(MissingReferencesButton button) noexcept {
        ui::CustomDialog* dialog = missing->Dialog();
        return dialog != nullptr && dialog->PressButton(static_cast<usize>(button)) &&
               dialogs.DialogFrame();
    }

    // Hero의 끊긴 두 칸에 둔다.
    bool LinkHero(ObjectHandle base, ObjectHandle derived) noexcept {
        ObjectRegistry& registry = Set().Registry();
        const ObjectHandle hero = RepresentativeOf(Set(), HeroId);
        return WithBorrow<TestAsset>(registry, hero, [&](TestAsset& value) noexcept {
            return registry.SetReference(Set().Access(), hero, value.hard, base) &&
                   registry.SetReference(Set().Access(), hero, value.editorRef, derived);
        });
    }

    AssetEnv env;
    Sources sources;
    RootRef<Package> required;
    SessionScene scene;
    ui::DialogBench dialogs;
    UniquePtr<EditorLevelSession> levels;
    UniquePtr<ShellAssetEditing> editing;
    UniquePtr<ShellMissingReferences> missing;
    UniquePtr<ShellSaveContent> content;
    usize continued = 0;
};

// text가 화면에서 expected로 보이는지다(영어 원문).
bool ShowsAs(const Text& text, StringView expected) noexcept {
    auto shown = ResolveText(text, TextContextSnapshot::Source());
    return shown && shown.Value().value.View() == expected;
}

} // namespace

// 막힌 것을 두고 나머지를 저장한 뒤 한 번에 묻는다. 지우고 저장하면 이어질 일을 한다.
TEST(ShellMissingReferences_AsksOnceAndSaves) {
    MissingBench bench;
    REQUIRE(bench.Start() && bench.MarkDirty({HeroId, HubId, LeafId}));
    REQUIRE(bench.SaveAll());
    CHECK(bench.missing->IsPrompting() && bench.content->IsPrompting());
    CHECK(bench.continued == 0 && bench.dialogs.service->opens == 2);
    CHECK(!bench.IsDirty(LeafId) && bench.IsDirty(HeroId) && bench.IsDirty(HubId));

    const Span<const MissingReferenceAsset> assets = bench.missing->Assets();
    REQUIRE(assets.Size() == 2);
    const usize hero = assets[0].id == FixedId(HeroId) ? 0 : 1;
    CHECK(assets[hero].path.View() == HeroPath && assets[1 - hero].id == FixedId(HubId));
    REQUIRE(assets[hero].rows.Size() == 2 && assets[1 - hero].rows.Size() == 3);
    // 한 배열에서 잃은 셋은 저마다 제 자리로 보인다.
    const Span<const MissingReferenceRow> hub = assets[1 - hero].rows.View();
    CHECK(hub[0].location.View() != hub[1].location.View() &&
          hub[1].location.View() != hub[2].location.View() &&
          hub[0].location.View() != hub[2].location.View());
    for (const MissingReferenceRow& row : assets[hero].rows) {
        const bool isBase = row.target == FixedId(BaseId);
        CHECK(isBase || row.target == FixedId(DerivedId));
        CHECK(row.location.View() == StringView(isBase ? "hard" : "editorRef"));
        CHECK(ShowsAs(row.shownLocation, isBase ? "Hard" : "Editor Ref"));
        CHECK(!row.isRequired);
    }

    // 묻는 동안 다시 부른 저장은 새 물음을 열지 않는다.
    bench.content->Confirm(ShellSaveContent::Continuation());
    CHECK(bench.dialogs.service->opens == 2);
    const AssetId again[] = {FixedId(HeroId)};
    CHECK(bench.missing->Ask(*bench.dialogs.opener, again, {}, {}).Error() ==
          ErrorCode::AlreadyExists);

    REQUIRE(bench.Press(MissingReferencesButton::Remove));
    CHECK(!bench.missing->IsPrompting() && bench.continued == 1);
    CHECK(!bench.IsDirty(HeroId) && !bench.IsDirty(HubId));
    CHECK(bench.Set().FirstUnresolved(*bench.Set().Find(FixedId(HubId))) == nullptr);
}

// 취소하면 저장하지 않고 이어질 일도 하지 않는다. 고치면 묻지 않고, 되돌린 뒤에는 다시 묻는다.
TEST(ShellMissingReferences_CancelAndRepair) {
    MissingBench bench;
    REQUIRE(bench.Start() && bench.MarkDirty({HeroId}));
    REQUIRE(bench.SaveAll());
    ui::CustomDialog* dialog = bench.missing->Dialog();
    REQUIRE(dialog != nullptr);
    const Optional<usize> focus = dialog->InitialFocusButton();
    CHECK(focus && *focus == static_cast<usize>(MissingReferencesButton::Cancel));
    REQUIRE(bench.Press(MissingReferencesButton::Cancel));
    CHECK(bench.continued == 0 && bench.IsDirty(HeroId) && !bench.missing->IsPrompting());

    REQUIRE(bench.SaveAll());
    REQUIRE(bench.missing->IsPrompting());
    bench.dialogs.service->RequestClose();
    REQUIRE(bench.dialogs.DialogFrame());
    CHECK(bench.continued == 0 && bench.IsDirty(HeroId) && !bench.missing->IsPrompting());

    const ObjectHandle leaf = RepresentativeOf(bench.Set(), LeafId);
    REQUIRE(bench.LinkHero(leaf, leaf));
    REQUIRE(bench.SaveAll());
    CHECK(bench.continued == 1 && !bench.IsDirty(HeroId) && !bench.missing->IsPrompting());
    REQUIRE(bench.LinkHero(leaf, {}) && bench.MarkDirty({HeroId}));
    REQUIRE(bench.SaveAll());
    CHECK(bench.missing->IsPrompting() && bench.continued == 1);
}

// 비운 채로 저장할 수 없는 에셋은 빼고 저장하고, 이어질 일을 하지 않는다. 그런 것뿐이면 지울 수
// 없다.
TEST(ShellMissingReferences_RequiredStaysUnsaved) {
    MissingBench bench;
    REQUIRE(bench.Start() && bench.MarkDirty({RequiredId}));
    REQUIRE(bench.SaveAll());
    ui::CustomDialog* dialog = bench.missing->Dialog();
    REQUIRE(dialog != nullptr);
    REQUIRE(bench.missing->Assets().Size() == 1 && bench.missing->Assets()[0].rows.Size() == 1);
    CHECK(bench.missing->Assets()[0].rows[0].isRequired);
    CHECK(!dialog->PressButton(static_cast<usize>(MissingReferencesButton::Remove)));
    REQUIRE(bench.Press(MissingReferencesButton::Cancel));

    REQUIRE(bench.MarkDirty({HeroId}));
    REQUIRE(bench.SaveAll());
    REQUIRE(bench.Press(MissingReferencesButton::Remove));
    CHECK(!bench.IsDirty(HeroId) && bench.IsDirty(RequiredId) && bench.continued == 0);
    CHECK(!bench.missing->IsPrompting());
}

// 묻는 동안 보이지 않은 손실이 생기면 다시 묻고, 그 사이 닫힌 에셋은 건너뛴다.
TEST(ShellMissingReferences_AsksAgain) {
    MissingBench bench;
    REQUIRE(bench.Start());
    const ObjectHandle leaf = RepresentativeOf(bench.Set(), LeafId);
    REQUIRE(bench.LinkHero({}, leaf) && bench.MarkDirty({HeroId}));
    REQUIRE(bench.SaveAll());
    REQUIRE(bench.missing->Assets().Size() == 1);
    CHECK(bench.missing->Assets()[0].rows.Size() == 1);

    // 고쳤던 칸을 되돌린 채 답하면 그 손실은 승인하지 않은 것이다.
    REQUIRE(bench.LinkHero({}, {}));
    REQUIRE(bench.Press(MissingReferencesButton::Remove));
    REQUIRE(bench.missing->IsPrompting() && bench.missing->Assets().Size() == 1);
    CHECK(bench.missing->Assets()[0].rows.Size() == 2);
    CHECK(bench.continued == 0 && bench.IsDirty(HeroId));

    // 닫힌 에셋은 저장할 것이 없다. Hero를 가리키는 것부터 닫는다.
    REQUIRE(bench.Set().Close(FixedId(HubId)) && bench.Set().Close(FixedId(VillainId)));
    REQUIRE(bench.Set().Close(FixedId(HeroId)));
    REQUIRE(bench.Press(MissingReferencesButton::Remove));
    CHECK(!bench.missing->IsPrompting() && bench.continued == 1);
}

// 다른 오류가 섞이면 오류로 끝나고, 이미 저장된 것은 저장된 채다. 물을 창이 없으면 거부도 저장
// 오류다.
TEST(ShellMissingReferences_OtherFailures) {
    MissingBench bench;
    REQUIRE(bench.Start() && bench.MarkDirty({HeroId, LeafId}));
    const AssetId ids[] = {FixedId(HeroId), FixedId(LeafId), FixedId(NowhereId)};
    Array<AssetId> refused(bench.env.allocator);
    SaveContentFailure failure;
    CHECK(!bench.content->SaveSelected(ids, &failure, &refused));
    CHECK(failure.id == FixedId(NowhereId) && !bench.missing->IsRefusal(failure.diagnostic));
    CHECK(refused.Size() == 1 && !bench.IsDirty(LeafId) && bench.IsDirty(HeroId));

    // 대상이 없는 다른 실패는 진단 코드가 같아도 묻지 않는다.
    AssetDiagnostic other;
    other.code = AssetDiagnosticCode::MissingDependency;
    other.error = ErrorCode::NotFound;
    other.asset = FixedId(HeroId);
    CHECK(!bench.missing->IsRefusal(other));

    bench.content->SetMissingReferences(nullptr);
    refused.Clear();
    CHECK(!bench.content->SaveSelected(Span<const AssetId>(ids, 1), &failure, &refused));
    CHECK(failure.id == FixedId(HeroId) && refused.IsEmpty());
}

// 폴더 저장은 나머지를 저장한 뒤 묻고, 바로 거짓을 돌려준다.
TEST(ShellMissingReferences_FolderSave) {
    MissingBench bench;
    REQUIRE(bench.Start() && bench.MarkDirty({HeroId, LeafId}));
    ShellFolderSaving saving(bench.env.allocator, bench.content.Get(), *bench.levels, {});
    const StringView folders[] = {GameFolder};
    CHECK(!saving.SaveUnder(folders));
    CHECK(bench.missing->IsPrompting() && !bench.IsDirty(LeafId));
    REQUIRE(bench.Press(MissingReferencesButton::Remove));
    CHECK(!bench.IsDirty(HeroId) && saving.SaveUnder(folders));
}

// 참조의 자리는 디테일 패널과 같은 표시 이름으로 보인다. 순번과 키는 그대로다.
TEST(ShellMissingReferences_ShowsDisplayNamesOfTheLocation) {
    AssetEnv env;
    ObjectRegistry& registry = *env.source;
    const ObjectAccessContext access = registry.OwnerAccess();
    RootRef<Package> packages[3];
    const ObjectHandle plain =
        MakeAsset<asset_fixture::DuplicableAsset>(registry, 901, packages[0]);
    const ObjectHandle derived =
        MakeAsset<asset_fixture::DerivedGameAsset>(registry, 902, packages[1]);
    const ObjectHandle combined = MakeAsset<asset_fixture::ComboAsset>(registry, 903, packages[2]);
    REQUIRE(!plain.IsNull() && !derived.IsNull() && !combined.IsNull());
    const auto shows = [&](ObjectHandle object, StringView location, StringView expected) noexcept {
        return ShowsAs(ReferenceLocationText(env.allocator, registry, access, object, location),
                       expected);
    };
    CHECK(shows(plain, "titleCopy", "Title Copy"));
    CHECK(shows(plain, "slot.kept", "Slot.Kept"));
    CHECK(shows(plain, "classLines[3]", "Class Lines[3]"));
    CHECK(shows(plain, "slots[2].kept", "Slots[2].Kept"));
    // 상속한 필드의 이름은 선언한 클래스의 것이다.
    CHECK(shows(derived, "baseValue", "Base Value"));
    CHECK(shows(derived, "extras[0]", "Extras[0]"));
    CHECK(shows(combined, "values.cBool.mapped[7]", "Values.C Bool.Mapped[7]"));
    // 풀 수 없는 경로와 없는 객체는 받은 글 그대로다.
    CHECK(shows(plain, "noSuchField", "noSuchField"));
    CHECK(shows(ObjectHandle{}, "slots[2].kept", "slots[2].kept"));
    CHECK(ReferenceLocationText(env.allocator, registry, access, plain, "").IsEmpty());
}

} // namespace shell_missing_references_tests_file

#endif
