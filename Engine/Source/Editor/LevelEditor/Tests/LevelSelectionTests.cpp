#include "../Private/Selection/LevelEditorCommands.h"
#include "../Private/Selection/LevelSelectMenu.h"
#include "../Private/Selection/LevelSelection.h"
#include "../Private/Selection/SimulationKeeping.h"

#include <Base/Compiler.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/Documents/EditDocuments.h>
#include <EditorBackend/Selection/SelectionSet.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorBackend/WorldEditing/ActorAttachCheck.h>
#include <EditorBackend/WorldEditing/SimulationChanges.h>
#include <EditorBackend/WorldEditing/WorldCommands.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <Localization/TextContext.h>
#include <Object/ClassRef.h>
#include <Object/ModuleRegistration.h>
#include <Object/TypeRegistry.h>
#include <TestSupport/Test.h>
#include <UiFramework/Application/Commands.h>
#include <World/Actor.generated.h>
#include <World/LevelScript.generated.h>
#include <World/Lights/PointLight.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>

// 레벨 선택 계산 시험이다(Docs/Design/RocksStrata 36.4절 PA4a): All·
// None·Invert(대상 레벨만 — 다른 레벨·파괴 대기 제외), Children(직접 자식만·지금 선택 남김·중복
// 없음)·Descendants(손자까지), SameClass(정확한 타입 — 하위 타입 빠짐, 여러 타입), 적용이 기록
// 하나·같으면 기록 없음·고른 것 없음 거부. 명령 셋 정의(글·단축키)와 메뉴 켜짐 조건.
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;

namespace level_selection_tests_file {

using editor::CommandIssue;
using editor::CommandResult;
using editor::CommandStatus;
using editor::EditCommands;
using editor::EditDocuments;
using editor::LevelEditorMenuContext;
using editor::LevelSelection;
using editor::LevelSelectionKind;
using editor::LevelSelectMenu;
using editor::OutlinerActions;
using editor::OutlinerEditTarget;
using editor::WorldCommands;
using editor::WorldDocument;

namespace {

constexpr double FrameSeconds = 1.0 / 60.0;

// 편집 World 하나와 그 문서·명령이다(소멸: 문서 표 해제 → 문서 → World → 등록).
struct Fixture {
    Fixture() noexcept
        : types(allocator), modules(types, allocator), documents(allocator),
          commands(allocator, documents), structure(allocator, documents) {
        registered = RegisterWorldTypes(modules).IsOk();
        WorldDesc desc;
        desc.name = "LevelSelection";
        desc.context = {0x4C564C53454Cull, 1u};
        desc.timeStep = {FrameSeconds, 0.25, 8};
        desc.kind = WorldKind::Editor;
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (!created) {
            return;
        }

        world = Move(created.Value());
        auto made = UniquePtr<WorldDocument>::TryMake(allocator, allocator, *world);
        if (made) {
            document = Move(made.Value());
        }
    }

    ~Fixture() {
        if (document && started) {
            documents.Unregister(*document);
        }

        document.Reset();
        world.Reset();
        CHECK(modules.Unregister().IsOk());
    }

    bool Start() noexcept {
        if (!registered || !world || !document || !world->Initialize().IsOk() ||
            !document->Start().IsOk() || !documents.Register(*document).IsOk()) {
            return false;
        }

        started = true;
        return true;
    }

    OutlinerEditTarget Target() noexcept {
        return {.allocator = &allocator,
                .world = world.Get(),
                .document = document.Get(),
                .commands = &commands,
                .structure = &structure};
    }

    // T Actor를 level에(비면 영구 Level) 루트 SceneComponent와 함께 Spawn한다(기록 없이).
    template <class T>
    ObjectHandle Spawn(ObjectHandle level = {}) noexcept {
        SpawnParams params;
        params.level = level;
        auto spawned = world->SpawnActor<T>(params);
        if (!spawned) {
            return {};
        }

        const ObjectHandle actor = spawned.Value();
        auto added = world->AddComponent<SceneComponent>(actor);
        if (!added) {
            return {};
        }

        auto set = world->With<Actor>(
            actor, [&](Actor& value) noexcept { return value.SetRootComponent(added.Value()); });
        return set ? actor : ObjectHandle{};
    }

    bool Attach(ObjectHandle child, ObjectHandle parent) noexcept {
        const ObjectHandle one[] = {child};
        return OutlinerActions::Attach(Target(), document->Revision(), one, parent).IsSuccess();
    }

    bool Select(Span<const ObjectHandle> actors) noexcept {
        return OutlinerActions::Select(Target(), actors).IsSuccess();
    }

    // Collect 결과다(실패면 빈 목록과 false).
    bool Collect(LevelSelectionKind kind, Span<const ObjectHandle> selected,
                 Array<ObjectHandle>& out) noexcept {
        return LevelSelection::Collect(*world, {}, kind, selected, out).IsOk();
    }

    // 파괴 요청이 없는 살아 있는 Actor·컴포넌트인지다.
    bool IsAlive(ObjectHandle object) const noexcept {
        return !world->GetOwningActor(object).IsNull() && !world->IsPendingDestroy(object);
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    EditDocuments documents;
    EditCommands commands;
    WorldCommands structure;
    UniquePtr<World> world;
    UniquePtr<WorldDocument> document;
    bool registered = false;
    bool started = false;
};

bool SameList(Span<const ObjectHandle> actual, Span<const ObjectHandle> expected) noexcept {
    if (actual.Size() != expected.Size()) {
        return false;
    }

    for (usize i = 0; i < actual.Size(); ++i) {
        if (actual[i] != expected[i]) {
            return false;
        }
    }

    return true;
}

} // namespace

TEST(LevelSelection_AllNoneInvertStayInLevel) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle first = fixture.Spawn<Actor>();
    const ObjectHandle second = fixture.Spawn<PointLight>();
    const ObjectHandle doomed = fixture.Spawn<Actor>();
    auto sub = fixture.world->CreateLevel("SelectionSubLevel");
    REQUIRE(sub);
    const ObjectHandle elsewhere = fixture.Spawn<Actor>(sub.Value());
    REQUIRE(!first.IsNull() && !second.IsNull() && !doomed.IsNull() && !elsewhere.IsNull());
    REQUIRE(fixture.world->DestroyActor(doomed).IsOk());
    // 두 Level 모두 0번에 WorldSettings가 있지만 선택 명령은 고르지 않는다(Docs/Design/
    // WorldSettings 5.3절 — UE IsSelectable 거짓).
    REQUIRE(!fixture.world->LevelWorldSettings(fixture.world->PersistentLevel()).IsNull());
    REQUIRE(!fixture.world->LevelWorldSettings(sub.Value()).IsNull());

    Array<ObjectHandle> out(fixture.allocator);
    REQUIRE(fixture.Collect(LevelSelectionKind::All, {}, out));
    const ObjectHandle both[] = {first, second};
    CHECK(SameList(out.View(), both));

    const ObjectHandle chosen[] = {second, elsewhere};
    REQUIRE(fixture.Collect(LevelSelectionKind::None, chosen, out));
    CHECK(out.IsEmpty());

    // 반전: 대상 레벨에서 고르지 않은 것만(다른 레벨 선택은 버린다).
    REQUIRE(fixture.Collect(LevelSelectionKind::Invert, chosen, out));
    const ObjectHandle onlyFirst[] = {first};
    CHECK(SameList(out.View(), onlyFirst));

    // 다른 레벨을 대상으로 하면 그 레벨 Actor뿐이다.
    REQUIRE(LevelSelection::Collect(*fixture.world, sub.Value(), LevelSelectionKind::All, {}, out));
    const ObjectHandle onlyElsewhere[] = {elsewhere};
    CHECK(SameList(out.View(), onlyElsewhere));
}

// 레벨 스크립트는 전체 선택·뒤집기에 들지 않고, 골라져 있으면(다른 것과 섞여도) Delete가 꺼진다. 그
// Component만 지우는 것은 된다.
TEST(LevelSelection_LevelScriptIsLeftOut) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle plain = fixture.Spawn<Actor>();
    auto made = fixture.world->SetLevelScript(fixture.world->PersistentLevel(),
                                              ClassRef<LevelScript>::Of<LevelScript>());
    REQUIRE(!plain.IsNull() && made);
    const ObjectHandle script = made.Value();
    const ObjectHandle onlyPlain[] = {plain};
    const ObjectHandle onlyScript[] = {script};
    Array<ObjectHandle> out(fixture.allocator);
    REQUIRE(fixture.Collect(LevelSelectionKind::All, onlyScript, out));
    CHECK(SameList(out.View(), onlyPlain));
    REQUIRE(fixture.Collect(LevelSelectionKind::Invert, {}, out));
    CHECK(SameList(out.View(), onlyPlain));

    REQUIRE(fixture.Select(onlyPlain));
    CHECK(LevelSelection::CanDelete(fixture.Target()));
    CHECK(LevelSelection::CanApply(fixture.document.Get(), LevelSelectionKind::SameClass));
    CHECK(!LevelSelection::HasLevelScript(fixture.Target()));
    REQUIRE(fixture.Select(onlyScript));
    CHECK(!LevelSelection::CanDelete(fixture.Target()) &&
          LevelSelection::HasLevelScript(fixture.Target()));
    CHECK(
        !LevelSelection::CanApply(fixture.document.Get(), LevelSelectionKind::SameClass) &&
        !LevelSelection::CanApply(fixture.document.Get(), LevelSelectionKind::ImmediateChildren) &&
        LevelSelection::CanApply(fixture.document.Get(), LevelSelectionKind::All));
    const ObjectHandle mixed[] = {plain, script};
    REQUIRE(fixture.Select(mixed));
    CHECK(!LevelSelection::CanDelete(fixture.Target()));

    // 둘째 것은 루트가 아니라 지울 수 있다.
    auto root = fixture.world->AddComponent<SceneComponent>(script);
    auto part = fixture.world->AddComponent<SceneComponent>(script);
    REQUIRE(root && part);
    REQUIRE(fixture.world->With<Actor>(
        script, [&](Actor& value) noexcept { return value.SetRootComponent(root.Value()); }));
    const ObjectHandle withPart[] = {script, part.Value()};
    REQUIRE(fixture.Select(withPart));
    CHECK(LevelSelection::CanDelete(fixture.Target()) &&
          !LevelSelection::HasLevelScript(fixture.Target()));
    REQUIRE(LevelSelection::Delete(fixture.Target()).IsSuccess());
    CHECK(!fixture.IsAlive(part.Value()) && fixture.IsAlive(script));
}

TEST(LevelSelection_ChildrenAndDescendants) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle root = fixture.Spawn<Actor>();
    const ObjectHandle child = fixture.Spawn<Actor>();
    const ObjectHandle grandchild = fixture.Spawn<Actor>();
    const ObjectHandle other = fixture.Spawn<Actor>();
    const ObjectHandle otherChild = fixture.Spawn<Actor>();
    REQUIRE(fixture.Attach(child, root));
    REQUIRE(fixture.Attach(grandchild, child));
    REQUIRE(fixture.Attach(otherChild, other));

    // 직접 자식만, 지금 선택을 앞에 남긴다.
    Array<ObjectHandle> out(fixture.allocator);
    const ObjectHandle chosen[] = {root};
    REQUIRE(fixture.Collect(LevelSelectionKind::ImmediateChildren, chosen, out));
    const ObjectHandle immediate[] = {root, child};
    CHECK(SameList(out.View(), immediate));

    // 자손은 손자까지다.
    REQUIRE(fixture.Collect(LevelSelectionKind::AllDescendants, chosen, out));
    const ObjectHandle descendants[] = {root, child, grandchild};
    CHECK(SameList(out.View(), descendants));

    // 부모와 자식을 함께 고르면 중복 없이 더한다.
    const ObjectHandle pair[] = {root, child, other};
    REQUIRE(fixture.Collect(LevelSelectionKind::ImmediateChildren, pair, out));
    const ObjectHandle pairChildren[] = {root, child, other, grandchild, otherChild};
    CHECK(SameList(out.View(), pairChildren));
}

TEST(LevelSelection_SameClassIsExact) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle plain = fixture.Spawn<Actor>();
    const ObjectHandle light = fixture.Spawn<PointLight>();
    const ObjectHandle plainTwo = fixture.Spawn<Actor>();
    const ObjectHandle lightTwo = fixture.Spawn<PointLight>();
    REQUIRE(!plain.IsNull() && !light.IsNull() && !plainTwo.IsNull() && !lightTwo.IsNull());

    // Actor를 골라도 하위 타입 PointLight는 들지 않는다(UE GetClass()==Class).
    Array<ObjectHandle> out(fixture.allocator);
    const ObjectHandle onePlain[] = {plain};
    REQUIRE(fixture.Collect(LevelSelectionKind::SameClass, onePlain, out));
    const ObjectHandle plains[] = {plain, plainTwo};
    CHECK(SameList(out.View(), plains));

    // 두 타입을 고르면 둘 다다.
    const ObjectHandle mixed[] = {lightTwo, plainTwo};
    REQUIRE(fixture.Collect(LevelSelectionKind::SameClass, mixed, out));
    const ObjectHandle all[] = {lightTwo, plainTwo, plain, light};
    CHECK(SameList(out.View(), all));
}

TEST(LevelSelection_ApplyRecordsOnce) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle first = fixture.Spawn<Actor>();
    const ObjectHandle second = fixture.Spawn<Actor>();
    REQUIRE(!first.IsNull() && !second.IsNull());
    const auto target = fixture.Target();
    const usize before = fixture.document->History().UndoCount();

    // 고른 것이 없으면 자식·같은 타입은 거부, 기록 없음.
    auto children = LevelSelection::Apply(target, LevelSelectionKind::ImmediateChildren);
    CHECK(children.status == CommandStatus::Rejected);
    CHECK(children.issue == CommandIssue::NoTargets);
    CHECK(fixture.document->History().UndoCount() == before);

    REQUIRE(LevelSelection::Apply(target, LevelSelectionKind::All).IsSuccess());
    CHECK(fixture.document->Selection().Count() == 2);
    CHECK(fixture.document->History().UndoCount() == before + 1);

    // 같은 선택이면 기록하지 않는다.
    REQUIRE(LevelSelection::Apply(target, LevelSelectionKind::All).IsSuccess());
    CHECK(fixture.document->History().UndoCount() == before + 1);

    REQUIRE(LevelSelection::Apply(target, LevelSelectionKind::None).IsSuccess());
    CHECK(fixture.document->Selection().Count() == 0);
    CHECK(fixture.document->History().UndoCount() == before + 2);

    // 대상이 없으면 UnknownDocument다.
    auto unknown = LevelSelection::Apply(OutlinerEditTarget{}, LevelSelectionKind::All);
    CHECK(unknown.status == CommandStatus::Rejected);
    CHECK(unknown.issue == CommandIssue::UnknownDocument);
}

// viewport·메뉴의 지우기다(47.6.1절 9): 컴포넌트를 골랐으면 그것만, 아니면 Actor다.
TEST(LevelSelection_DeletesComponentsBeforeActors) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    CHECK(!LevelSelection::CanDelete(fixture.Target()));
    CHECK(LevelSelection::Delete({}).issue == CommandIssue::UnknownDocument);

    // 광원 Actor의 루트는 클래스가 선언했고 added는 더한 것이다.
    SpawnParams params;
    auto spawned = fixture.world->SpawnActor<PointLight>(params);
    REQUIRE(spawned);
    const ObjectHandle light = spawned.Value();
    auto root = fixture.world->With<Actor>(
        light, [](Actor& value) noexcept { return value.RootComponent(); });
    auto added = fixture.world->AddComponent<SceneComponent>(light);
    REQUIRE(root && added);
    REQUIRE(
        fixture.world->With<SceneComponent>(added.Value(), [&root](SceneComponent& value) noexcept {
            return value.AttachTo(root.Value());
        }));

    // 클래스가 선언한 컴포넌트만 고르면 지울 것이 없다. Actor까지 지우지 않는다.
    const ObjectHandle declared[] = {light, root.Value()};
    REQUIRE(fixture.commands
                .Select({.document = fixture.document->Id()},
                        {.mode = editor::SelectionMode::Replace, .handles = declared})
                .IsSuccess());
    CHECK(!LevelSelection::CanDelete(fixture.Target()));
    CHECK(!LevelSelection::Delete(fixture.Target()).IsSuccess());
    CHECK(fixture.IsAlive(light));

    const ObjectHandle component[] = {light, added.Value()};
    REQUIRE(fixture.commands
                .Select({.document = fixture.document->Id()},
                        {.mode = editor::SelectionMode::Replace, .handles = component})
                .IsSuccess());
    CHECK(LevelSelection::CanDelete(fixture.Target()));
    REQUIRE(LevelSelection::Delete(fixture.Target()).IsSuccess());
    CHECK(!fixture.IsAlive(added.Value()));
    CHECK(fixture.IsAlive(light));

    const ObjectHandle one[] = {light};
    REQUIRE(fixture.Select(one));
    CHECK(LevelSelection::CanDelete(fixture.Target()));
    REQUIRE(LevelSelection::Delete(fixture.Target()).IsSuccess());
    CHECK(!fixture.IsAlive(light));
    REQUIRE(fixture.document->History().Undo());
    CHECK(fixture.document->History().CanRedo().allowed);
}

TEST(LevelSelection_CanApplyAndNoTargets) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle here = fixture.Spawn<Actor>();
    auto sub = fixture.world->CreateLevel("CanApplySubLevel");
    REQUIRE(sub);
    const ObjectHandle elsewhere = fixture.Spawn<Actor>(sub.Value());
    REQUIRE(!here.IsNull() && !elsewhere.IsNull());

    // 문서가 없으면 모두 꺼진다.
    CHECK(!LevelSelection::CanApply(nullptr, LevelSelectionKind::All));
    CHECK(!LevelSelection::CanApply(nullptr, LevelSelectionKind::None));

    // 열린 레벨·선택 없음이면 All·None·Invert만 켜진다.
    const WorldDocument* document = fixture.document.Get();
    CHECK(LevelSelection::CanApply(document, LevelSelectionKind::All));
    CHECK(LevelSelection::CanApply(document, LevelSelectionKind::None));
    CHECK(LevelSelection::CanApply(document, LevelSelectionKind::Invert));
    CHECK(!LevelSelection::CanApply(document, LevelSelectionKind::ImmediateChildren));
    CHECK(!LevelSelection::CanApply(document, LevelSelectionKind::AllDescendants));
    CHECK(!LevelSelection::CanApply(document, LevelSelectionKind::SameClass));

    // 다른 레벨 Actor만 고른 경우: 켜지지만 적용은 NoTargets이고 선택·기록이 그대로다.
    const ObjectHandle onlyElsewhere[] = {elsewhere};
    REQUIRE(fixture.Select(onlyElsewhere));
    CHECK(LevelSelection::CanApply(document, LevelSelectionKind::SameClass));
    const usize before = fixture.document->History().UndoCount();
    const auto target = fixture.Target();
    const LevelSelectionKind refused[] = {LevelSelectionKind::ImmediateChildren,
                                          LevelSelectionKind::SameClass};
    for (const LevelSelectionKind kind : refused) {
        const CommandResult result = LevelSelection::Apply(target, kind);
        CHECK(result.status == CommandStatus::Rejected);
        CHECK(result.issue == CommandIssue::NoTargets);
    }

    CHECK(fixture.document->Selection().Count() == 1);
    CHECK(fixture.document->Selection().Contains(elsewhere));
    CHECK(fixture.document->History().UndoCount() == before);
}

TEST(LevelEditorCommands_DefinesSelectionCommands) {
    SystemAllocator allocator;
    ui::CommandSet set(allocator);
    REQUIRE(editor::DefineLevelEditorCommands(set));
    // 다시 정의해도 그대로다.
    REQUIRE(editor::DefineLevelEditorCommands(set));
    CHECK(set.Commands().Size() == 22);
    const ui::CommandInfo* goHere = set.Find(editor::LevelEditorGoHereCommand);
    REQUIRE(goHere != nullptr);
    CHECK(goHere->label.SourcePattern() == "Go Here");
    CHECK(goHere->defaults.primary.key == input::Key::None);
    const ui::CommandInfo* navigation = set.Find(editor::LevelEditorToggleNavigationCommand);
    REQUIRE(navigation != nullptr);
    CHECK(navigation->label.SourcePattern() == "Navigation");
    CHECK(navigation->defaults.primary.key == input::Key::P);
    const ui::CommandInfo* keep = set.Find(editor::LevelEditorKeepSimulationChangesCommand);
    REQUIRE(keep != nullptr);
    CHECK(keep->label.SourcePattern() == "Keep Simulation Changes");
    CHECK(keep->defaults.primary.key == input::Key::K);
    const ui::CommandInfo* none = set.Find(editor::LevelEditorSelectNoneCommand);
    REQUIRE(none != nullptr);
    CHECK(none->label.SourcePattern() == "Unselect All");
    CHECK(none->defaults.primary.key == input::Key::Escape);
    const ui::CommandInfo* same = set.Find(editor::LevelEditorSelectAllOfSameClassCommand);
    REQUIRE(same != nullptr);
    CHECK(same->defaults.primary.key == input::Key::A);
    CHECK(same->defaults.primary.control && same->defaults.primary.shift);
    const ui::CommandInfo* children = set.Find(editor::LevelEditorSelectImmediateChildrenCommand);
    REQUIRE(children != nullptr);
    CHECK(children->defaults.primary.key == input::Key::D);
    CHECK(children->defaults.primary.control && children->defaults.primary.alt);
    const ui::CommandInfo* invert = set.Find(editor::LevelEditorInvertSelectionCommand);
    REQUIRE(invert != nullptr);
    CHECK(invert->defaults.primary.key == input::Key::None);
    // Detach는 UE DetachFromParent 글·설명이고 단축키가 없다(PA4b).
    const ui::CommandInfo* detach = set.Find(editor::LevelEditorDetachCommand);
    REQUIRE(detach != nullptr);
    CHECK(detach->label.SourcePattern() == "Detach");
    CHECK(detach->description.SourcePattern() == "Detach the actor from its parent");
    CHECK(detach->defaults.primary.key == input::Key::None);
    CHECK(detach->defaults.secondary.key == input::Key::None);
    // Asset Options 명령은 UE FindInContentBrowser·EditAsset·EditAssetNoConfirmMultiple 글(Content
    // Browser는 Asset Browser)과 단축키다(PA4c).
    const ui::CommandInfo* browse = set.Find(editor::LevelEditorBrowseToAssetCommand);
    REQUIRE(browse != nullptr);
    CHECK(browse->label.SourcePattern() == "Browse to Asset(s)");
    CHECK(browse->description.SourcePattern() ==
          "Browses and selects the associated asset(s) in the most recently used Asset Browser "
          "(summoning one if necessary)");
    CHECK(browse->defaults.primary.key == input::Key::B && browse->defaults.primary.control &&
          !browse->defaults.primary.shift && !browse->defaults.primary.alt);
    const ui::CommandInfo* edit = set.Find(editor::LevelEditorEditAssetCommand);
    REQUIRE(edit != nullptr);
    CHECK(edit->label.SourcePattern() == "Edit Asset");
    CHECK(edit->description.SourcePattern() ==
          "Edits the asset associated with the selected actor");
    CHECK(edit->defaults.primary.key == input::Key::E && edit->defaults.primary.control &&
          !edit->defaults.primary.shift);
    const ui::CommandInfo* edits = set.Find(editor::LevelEditorEditAssetsCommand);
    REQUIRE(edits != nullptr);
    CHECK(edits->label.SourcePattern() == "Edit Multiple Assets");
    CHECK(edits->description.SourcePattern() ==
          "Edits multiple assets associated with the selected actor without a confirmation "
          "prompt");
    CHECK(edits->defaults.primary.key == input::Key::E && edits->defaults.primary.control &&
          edits->defaults.primary.shift);
}

// 옮긴 결과를 알리는 글이다(Docs/Design/RocksStrata 54.7절 5).
TEST(SimulationKeeping_DescribesTheResult) {
    const auto shown = [](uint32 actors, uint32 properties) noexcept {
        const Text text = editor::SimulationChangesText(
            {.actors = actors, .properties = properties}, Text::FromValue("Crate"));
        auto resolved = ResolveText(text, TextContextSnapshot::Source());
        return resolved ? Move(resolved.Value()) : ResolvedText();
    };
    CHECK(shown(1, 1).value.View() == "Saved state for Crate (1 property)");
    CHECK(shown(1, 3).value.View() == "Saved state for Crate (3 properties)");
    CHECK(shown(2, 5).value.View() == "Saved state for 2 actors (5 properties)");
    CHECK(shown(0, 0).value.View() == "No properties were copied");
}

TEST(LevelSelectMenu_CanSelectNeedsLevelAndSelection) {
    // 레벨 세션이 없으면 모두 꺼진다.
    const LevelEditorMenuContext empty{};
    CHECK(!LevelSelectMenu::CanSelect(empty, LevelSelectionKind::All));
    CHECK(!LevelSelectMenu::CanSelect(empty, LevelSelectionKind::None));
    SystemAllocator allocator;
    auto rejected = LevelSelectMenu::Select(allocator, empty, LevelSelectionKind::All);
    CHECK(rejected.status == CommandStatus::Rejected);
    CHECK(rejected.issue == CommandIssue::UnknownDocument);
    CHECK(!LevelSelection::NeedsSelection(LevelSelectionKind::All));
    CHECK(!LevelSelection::NeedsSelection(LevelSelectionKind::Invert));
    CHECK(LevelSelection::NeedsSelection(LevelSelectionKind::ImmediateChildren));
    CHECK(LevelSelection::NeedsSelection(LevelSelectionKind::AllDescendants));
    CHECK(LevelSelection::NeedsSelection(LevelSelectionKind::SameClass));
}

} // namespace level_selection_tests_file

#endif
