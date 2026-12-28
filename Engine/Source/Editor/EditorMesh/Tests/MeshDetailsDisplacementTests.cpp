#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MeshDetailsApplyTestSupport.h"

#include <Base/InitializerList.h>
#include <Base/NumericLimits.h>
#include <Mesh/StaticMesh/MeshDisplacementMap.h>
#include <Texture/Texture.generated.h>
#include <Texture/Texture.h>
#include <UiFramework/Popups/MenuAnchor.h>

// Polyte Settings 범주의 Displacement Maps 묶음 시험이다(Docs/Design/MeshEditor 18.7절 7).
namespace mesh_details_displacement_tests_file {

using namespace mesh_details_test;
using Scope = MeshDetailsLayout::ApplyScope;
using Entry = MeshDetailsLayout::DisplacementEntry;

namespace {

constexpr uint64 BrickId = 7321;
constexpr uint64 AshId = 7322;
constexpr uint64 MissingId = 7399;
constexpr StringView MapsFields[] = {"displacementMaps"};
constexpr StringView SlotFields[] = {"materialSlots"};
// 머리 줄에서 값 자리와 그 안의 단추 차례다(원소 수 글, 더하기, 모두 지우기).
constexpr usize ValueChild = 1;
constexpr usize AddChild = 1;
constexpr usize ClearChild = 2;

// 텍스처 둘(닫아 둔다)이 있고 Box의 Polyte가 켜진 장면이다.
struct MapsScene : Scene {
    explicit MapsScene(bool polyte = true, Allocator* sessionAllocator = nullptr) noexcept
        : Scene(sessionAllocator) {
        ready = ready && Create("/Game/T_Brick", ObjectTypeIdOf<Texture2D>(), BrickId) &&
                Create("/Game/T_Ash", ObjectTypeIdOf<Texture2D>(), AshId) && CloseTextures() &&
                EditBox(PolyteFields, [polyte](StaticMesh& mesh) noexcept {
                    mesh.virtualGeometry.enabled = polyte;
                });
    }

    bool CloseTextures() noexcept {
        return assets.session.Packages().Close(FixedId(BrickId)).IsOk() &&
               assets.session.Packages().Close(FixedId(AshId)).IsOk();
    }

    // 다른 쪽이 목록을 maps로 바꾼다.
    bool WriteMaps(Span<const Entry> maps) noexcept {
        Array<ObjectHandle> textures(allocator);
        for (const Entry& map : maps) {
            ObjectHandle texture;
            if (!map.texture.IsNull()) {
                auto package = assets.session.Packages().Open(map.texture);
                auto found = package ? Registry().FindChild(Access(), package.Value(), "")
                                     : Result<ObjectHandle>::Failure(package.Error());
                if (!found) {
                    return false;
                }

                texture = found.Value();
            }

            if (!textures.TryPushBack(texture)) {
                return false;
            }
        }

        bool written = true;
        return EditBox(
                   MapsFields,
                   [&](StaticMesh& mesh) noexcept {
                       written =
                           Registry().ClearElements(Access(), box, mesh.displacementMaps).IsOk();
                       for (usize index = 0; written && index < maps.Size(); ++index) {
                           auto added = Registry().AddElement(Access(), box, mesh.displacementMaps);
                           written = added.IsOk();
                           if (written) {
                               MeshDisplacementMap& map = mesh.displacementMaps[added.Value()];
                               map.magnitude = maps[index].magnitude;
                               map.center = maps[index].center;
                               written = Registry()
                                             .SetElementReference(
                                                 Access(), box, mesh.displacementMaps,
                                                 added.Value(), map.texture, textures[index])
                                             .IsOk();
                           }
                       }
                   }) &&
               written;
    }
};

struct Maps : Staged {
    explicit Maps(MapsScene& scene) noexcept : Staged(scene), stored(scene.allocator) {
    }

    // 메시에 저장된 목록이 expected인지다.
    bool StoredIs(Span<const Entry> expected) noexcept {
        stored.Clear();
        Array<ObjectHandle> textures(allocator);
        CHECK(scene.ReadBox([&](const StaticMesh& mesh) noexcept {
            for (usize index = 0; index < mesh.displacementMaps.Size(); ++index) {
                const MeshDisplacementMap& map = mesh.displacementMaps[index];
                if (!stored.TryPushBack({.magnitude = map.magnitude, .center = map.center}) ||
                    !textures.TryPushBack(map.texture.Handle())) {
                    return false;
                }
            }

            return true;
        }));
        for (usize index = 0; index < textures.Size(); ++index) {
            if (!textures[index].IsNull()) {
                auto package = scene.Registry().GetOutermost(scene.Access(), textures[index]);
                const auto* info =
                    package ? scene.assets.session.Packages().FindByPackage(package.Value())
                            : nullptr;
                if (info == nullptr) {
                    return false;
                }

                stored[index].texture = info->id;
            }
        }

        return Same(stored.View(), expected);
    }

    bool ShownIs(Span<const Entry> expected) noexcept {
        return Same(layout->FindDisplacementMaps(), expected);
    }

    static bool Same(Span<const Entry> left, Span<const Entry> right) noexcept {
        bool same = left.Size() == right.Size();
        for (usize index = 0; same && index < left.Size(); ++index) {
            same = left[index] == right[index];
        }

        return same;
    }

    uint64 MapKey(uint32 index, StringView tag) noexcept {
        StringBuilder<> path(allocator);
        CHECK(path.TryAppendFormat("DisplacementMap{}/{}", index, tag));
        return PolyteKey(path.View());
    }

    uint64 MapGroup(uint32 index) noexcept {
        StringBuilder<> path(allocator);
        CHECK(path.TryAppendFormat("DisplacementMaps/DisplacementMap{}", index));
        return PolyteKey(path.View());
    }

    SharedPtr<ui::Element> Whole(uint64 key) noexcept {
        ui::PropertyGridItem item;
        if (key == 0 || !Source().Describe(key, item)) {
            return {};
        }

        auto made = Source().MakeWholeRowElement(item, allocator);
        return made ? made.Value() : SharedPtr<ui::Element>{};
    }

    SharedPtr<ui::Element> Head() noexcept {
        return Whole(PolyteKey("DisplacementMaps"));
    }

    static ui::Button* HeadButton(const SharedPtr<ui::Element>& head, usize child) noexcept {
        ui::Element* value = head ? head->ChildAt(ValueChild) : nullptr;
        return value != nullptr ? ui::ElementCast<ui::Button>(value->ChildAt(child)) : nullptr;
    }

    // 원소 index의 메뉴를 열어 text 항목을 누른다.
    bool PickMenu(uint32 index, StringView text) noexcept {
        SharedPtr<ui::Element> head = Whole(MapGroup(index));
        auto* menu = FindPart<ui::MenuAnchor>(head.Get(),
                                              [](const ui::MenuAnchor&) noexcept { return true; });
        if (menu == nullptr || !menu->IsEnabled()) {
            return false;
        }

        MenuBench bench(allocator, head);
        const bool opened = menu->Open().IsOk();
        bench.Frame();
        ui::MenuRow* row = opened ? FindRow(menu->MenuContent(), text) : nullptr;
        if (row == nullptr || !row->IsEnabled()) {
            return false;
        }

        Press(*row);
        view->FlushPending();
        return true;
    }

    static ui::MenuRow* FindRow(ui::Element* menu, StringView text) noexcept {
        return FindPart<ui::MenuRow>(
            menu, [text](const ui::MenuRow& row) noexcept { return row.LabelText() == text; });
    }

    Array<Entry> stored;
};

} // namespace

// 머리와 행: 원소 수, 단추의 켜짐, 원소 묶음의 이름과 행 차례. 더하기는 메시를 고치지 않는다.
TEST(MeshDetailsDisplacement_Rows) {
    MapsScene scene(false);
    REQUIRE(scene.ready);
    Maps details(scene);
    REQUIRE(details.ready);
    const uint64 group = details.PolyteKey("DisplacementMaps");
    REQUIRE(group != 0u);
    CHECK(details.Source().ChildCount(group) == 0u);
    SharedPtr<ui::Element> head = details.Head();
    CHECK(FindText(head.Get(), "Displacement Maps") != nullptr);
    CHECK(FindText(head.Get(), "0 Array elements") != nullptr);
    ui::Button* add = Maps::HeadButton(head, AddChild);
    ui::Button* clear = Maps::HeadButton(head, ClearChild);
    REQUIRE(add != nullptr && clear != nullptr);
    CHECK(!add->IsEnabled() && !clear->IsEnabled());

    REQUIRE(details.StagePolyteEnabled(true));
    details.view->FlushPending();
    head = details.Head();
    add = Maps::HeadButton(head, AddChild);
    REQUIRE(add != nullptr);
    CHECK(add->IsEnabled() && !Maps::HeadButton(head, ClearChild)->IsEnabled());
    Press(*add);
    details.view->FlushPending();
    const Entry added[] = {Entry{}};
    CHECK(details.ShownIs(added) && details.StoredIs({}));
    CHECK(details.layout->AreDisplacementMapsStaged() && details.layout->IsPolyteStaged());
    CHECK(details.layout->IsApplyNeeded(Scope::Polyte) &&
          !details.layout->IsApplyNeeded(Scope::Lods));

    head = details.Head();
    CHECK(FindText(head.Get(), "1 Array element") != nullptr);
    CHECK(Maps::HeadButton(head, ClearChild)->IsEnabled());
    const uint64 map = details.MapGroup(0);
    REQUIRE(map != 0u);
    REQUIRE(details.Source().ChildCount(map) == 3u);
    const StringView tags[] = {"texture", "magnitude", "center"};
    const StringView names[] = {"Texture", "Magnitude", "Center"};
    for (uint32 index = 0; index < 3; ++index) {
        const uint64 row = details.MapKey(0, tags[index]);
        ui::PropertyGridItem item;
        REQUIRE(row != 0u && details.Source().Describe(row, item));
        CHECK(details.Source().ChildKey(map, index) == row && item.enabled);
        CHECK(ShowsAs(item.displayName.text, names[index]));
    }

    SharedPtr<ui::Element> element = details.Whole(map);
    CHECK(FindText(element.Get(), "Index [0]") != nullptr);

    // 끄면 행과 단추가 꺼진다. 모은 원소는 남는다.
    REQUIRE(details.StagePolyteEnabled(false));
    details.view->FlushPending();
    CHECK(details.ShownIs(added) && !details.RowEnabled(details.MapKey(0, "magnitude")));
    CHECK(!Maps::HeadButton(details.Head(), AddChild)->IsEnabled());
    CHECK(!details.PickMenu(0, "Delete"));
}

// 메뉴의 Insert, Duplicate, Delete와 머리의 모두 지우기. 저장 값으로 돌아오면 모은 것이 없다.
TEST(MeshDetailsDisplacement_ListEdits) {
    MapsScene scene;
    REQUIRE(scene.ready);
    const Entry first{.texture = FixedId(BrickId), .magnitude = 1.0f};
    const Entry second{.texture = FixedId(AshId), .magnitude = 2.0f, .center = 0.5f};
    const Entry stored[] = {first, second};
    REQUIRE(scene.WriteMaps(stored));
    Maps details(scene);
    REQUIRE(details.ready);
    CHECK(details.ShownIs(stored) && !details.layout->IsPolyteStaged());

    REQUIRE(details.PickMenu(1, "Insert"));
    const Entry inserted[] = {first, Entry{}, second};
    CHECK(details.ShownIs(inserted));
    REQUIRE(details.PickMenu(2, "Duplicate"));
    const Entry doubled[] = {first, Entry{}, second, second};
    CHECK(details.ShownIs(doubled) && details.StoredIs(stored));
    REQUIRE(details.PickMenu(3, "Delete"));
    REQUIRE(details.PickMenu(1, "Delete"));
    CHECK(details.ShownIs(stored) && !details.layout->IsPolyteStaged());

    // 원소 수가 바뀐 뒤 옛 머리의 단추는 아무 일도 하지 않는다.
    SharedPtr<ui::Element> old = details.Head();
    REQUIRE(Maps::HeadButton(old, ClearChild) != nullptr);
    details.layout->AddDisplacementMap();
    details.view->FlushPending();
    const Entry longer[] = {first, second, Entry{}};
    CHECK(details.ShownIs(longer));
    Press(*Maps::HeadButton(old, ClearChild));
    CHECK(details.ShownIs(longer));
    SharedPtr<ui::Element> head = details.Head();
    REQUIRE(Maps::HeadButton(head, ClearChild) != nullptr);
    Press(*Maps::HeadButton(head, ClearChild));
    details.view->FlushPending();
    CHECK(details.ShownIs({}) && details.layout->IsPolyteStaged() && details.StoredIs(stored));

    WarningCapture logs;
    details.layout->RemoveDisplacementMap(0);
    details.layout->DuplicateDisplacementMap(0);
    details.layout->InsertDisplacementMap(1);
    CHECK(details.ShownIs({}) && logs.Take() == 3u);
}

// 수 칸: 친 값만 모으고, 고치지 않은 확정과 옛 칸의 확정은 모으지 않는다. 다른 길로 바뀐 값을
// 보인다.
TEST(MeshDetailsDisplacement_Numbers) {
    MapsScene scene;
    REQUIRE(scene.ready);
    const Entry stored[] = {{.magnitude = 4.0f, .center = 0.5f}};
    REQUIRE(scene.WriteMaps(stored));
    Maps details(scene);
    REQUIRE(details.ready);
    SharedPtr<ui::Element> cells[] = {details.Cell(details.MapKey(0, "magnitude")),
                                      details.Cell(details.MapKey(0, "center"))};
    auto* magnitude = ui::ElementCast<ui::NumericEntryBox>(cells[0].Get());
    auto* center = ui::ElementCast<ui::NumericEntryBox>(cells[1].Get());
    REQUIRE(magnitude != nullptr && center != nullptr);
    REQUIRE(TypeNumber(*magnitude, "4"));
    CHECK(!details.layout->IsPolyteStaged());
    REQUIRE(TypeNumber(*magnitude, "6.5"));
    REQUIRE(TypeNumber(*center, "0.25"));
    const Entry typed[] = {{.magnitude = 6.5f, .center = 0.25f}};
    CHECK(details.ShownIs(typed) && details.StoredIs(stored));

    const Entry staged[] = {{.magnitude = 8.0f, .center = 1.0f}};
    REQUIRE(details.layout->StageDisplacementMaps(staged));
    CHECK(magnitude->Value() == 8.0 && center->Value() == 1.0);

    details.layout->InsertDisplacementMap(0);
    details.view->FlushPending();
    REQUIRE(TypeNumber(*magnitude, "9"));
    const Entry shifted[] = {Entry{}, staged[0]};
    CHECK(details.ShownIs(shifted));
}

// 텍스처 칸: 메뉴로 붙여 넣고 비운다. 고르기는 텍스처를 메시에 쓰지 않는다.
TEST(MeshDetailsDisplacement_TextureBox) {
    MapsScene scene;
    REQUIRE(scene.ready);
    const Entry stored[] = {{.magnitude = 4.0f}};
    REQUIRE(scene.WriteMaps(stored));
    Maps details(scene);
    REQUIRE(details.ready);
    const auto pick = [&](StringView text) noexcept {
        SharedPtr<ui::Element> cell = details.Cell(details.MapKey(0, "texture"));
        auto* combo = FindPart<ui::ComboButton>(
            cell.Get(), [](const ui::ComboButton&) noexcept { return true; });
        if (combo == nullptr) {
            return false;
        }

        MenuBench bench(scene.allocator, cell);
        ui::MenuRow* row = bench.Open(*combo) ? bench.Row(*combo, text) : nullptr;
        if (row == nullptr || !row->IsEnabled()) {
            return false;
        }

        Press(*row);
        return true;
    };
    REQUIRE(TestClipboard().TryAssign("Texture2D'/Game/T_Brick'"));
    REQUIRE(pick("Paste"));
    const Entry picked[] = {{.texture = FixedId(BrickId), .magnitude = 4.0f}};
    CHECK(details.ShownIs(picked) && details.StoredIs(stored));
    SharedPtr<ui::Element> cell = details.Cell(details.MapKey(0, "texture"));
    CHECK(FindText(cell.Get(), "T_Brick") != nullptr);
    REQUIRE(pick("Clear"));
    CHECK(details.ShownIs(stored) && !details.layout->IsPolyteStaged());
}

// 적용: Polyte 설정과 목록을 실행 취소 하나로 쓴다. 닫혀 있던 텍스처를 연다.
TEST(MeshDetailsDisplacement_ApplyUndoRedo) {
    MapsScene scene;
    REQUIRE(scene.ready);
    const Entry stored[] = {{.texture = FixedId(AshId), .magnitude = 1.0f}};
    REQUIRE(scene.WriteMaps(stored));
    Maps details(scene);
    REQUIRE(details.ready);
    REQUIRE(details.StagePercent(0, 0.5f));
    VirtualGeometrySettings polyte = *details.layout->FindPolyte();
    polyte.trimRelativeError = 0.25f;
    REQUIRE(details.layout->StagePolyte(polyte));
    const Entry next[] = {{.texture = FixedId(BrickId), .magnitude = 3.0f, .center = 0.5f},
                          stored[0]};
    REQUIRE(details.layout->StageDisplacementMaps(next));
    details.view->FlushPending();
    const usize before = scene.boxDoc->History().UndoCount();
    WarningCapture logs;
    REQUIRE(details.layout->ApplyChanges(Scope::Polyte));
    CHECK(logs.Take() == 0u);
    CHECK(details.StoredIs(next) && details.StoredPolyte().trimRelativeError == 0.25f);
    CHECK(scene.boxDoc->History().UndoCount() == before + 1);
    CHECK(!details.layout->IsPolyteStaged() && details.layout->IsReductionStaged(0));
    CHECK(details.ShownIs(next));

    REQUIRE(details.Undo());
    CHECK(details.StoredIs(stored) && details.ShownIs(stored));
    CHECK(details.StoredPolyte().trimRelativeError != 0.25f && details.MapGroup(1) == 0u);
    REQUIRE(details.Redo());
    CHECK(details.StoredIs(next) && details.ShownIs(next) && details.MapGroup(1) != 0u);

    // LOD 쪽 적용은 목록을 쓰지 않는다.
    REQUIRE(details.layout->StageDisplacementMaps({}));
    REQUIRE(details.layout->ApplyChanges(Scope::Lods));
    CHECK(details.StoredIs(next) && details.layout->AreDisplacementMapsStaged());
    CHECK(details.StoredReduction(0).percentTriangles == 0.5f);

    // 닫기 물음의 Yes도 목록을 쓴다.
    CHECK(details.layout->HasUnapplied());
    CloseQuestion question(details);
    REQUIRE(question.Begin(*details.view) == ErrorCode::None);
    question.Answer(ui::AppReturnType::Yes);
    CHECK(question.closed && details.StoredIs({}) && !details.layout->HasUnapplied());
}

// 텍스처를 열지 못하거나 텍스처가 아니면 아무것도 쓰지 않고 모은 값이 남는다.
TEST(MeshDetailsDisplacement_TextureFailure) {
    MapsScene scene;
    REQUIRE(scene.ready);
    Maps details(scene);
    REQUIRE(details.ready);
    VirtualGeometrySettings polyte = *details.layout->FindPolyte();
    polyte.trimRelativeError = 0.25f;
    REQUIRE(details.layout->StagePolyte(polyte));
    const usize before = scene.boxDoc->History().UndoCount();
    for (const uint64 id : {MissingId, RedId}) {
        const Entry broken[] = {{.texture = FixedId(BrickId)}, {.texture = FixedId(id)}};
        REQUIRE(details.layout->StageDisplacementMaps(broken));
        WarningCapture logs;
        CHECK(!details.layout->ApplyChanges());
        CHECK(logs.Take() >= 1u);
        CHECK(details.ShownIs(broken) && details.layout->IsPolyteStaged());
        CHECK(details.StoredIs({}) && details.StoredPolyte().trimRelativeError != 0.25f);
        CHECK(scene.boxDoc->History().UndoCount() == before);
    }

    const Entry good[] = {{.texture = FixedId(BrickId)}};
    REQUIRE(details.layout->StageDisplacementMaps(good));
    CHECK(details.layout->ApplyChanges() && details.StoredIs(good));
}

// 쓰는 도중 어느 할당이 실패해도 메시는 그대로고 모은 값이 남아 다시 적용할 수 있다.
TEST(MeshDetailsDisplacement_WriteFailures) {
    SystemAllocator system;
    editor_session_test::TaggedFailAllocator failing(system);
    MapsScene scene(true, &failing);
    REQUIRE(scene.ready);
    const Entry stored[] = {{.texture = FixedId(AshId), .magnitude = 1.0f}};
    REQUIRE(scene.WriteMaps(stored));
    Maps details(scene);
    REQUIRE(details.ready);
    const Entry next[] = {
        {.texture = FixedId(BrickId), .magnitude = 3.0f}, stored[0], {.magnitude = 7.0f}};
    REQUIRE(details.StagePercent(0, 0.5f) && details.layout->StageDisplacementMaps(next));
    const usize undos = scene.boxDoc->History().UndoCount();
    WarningCapture logs;
    uint32 failures = 0;
    for (uint64 attempt = 1; !details.StoredIs(next); ++attempt) {
        REQUIRE(details.ShownIs(next) && details.layout->IsReductionStaged(0));
        REQUIRE(details.StoredIs(stored) && scene.boxDoc->History().UndoCount() == undos);
        failing.FailOnAttempt(attempt);
        const bool applied = details.layout->ApplyChanges();
        failing.DisableFailure();
        failures += applied ? 0 : 1;
        REQUIRE(applied == details.StoredIs(next));
    }

    CHECK(failures > 0u);
    CHECK(!details.layout->HasUnapplied() && details.ShownIs(next));
}

// id를 모르는 참조가 텍스처가 아니거나 없어졌으면 쓰기 전에 안다.
TEST(MeshDetailsDisplacement_UnknownTexture) {
    MapsScene scene;
    REQUIRE(scene.ready);
    Maps details(scene);
    REQUIRE(details.ready);
    const usize before = scene.boxDoc->History().UndoCount();
    for (const ObjectHandle unknown : {scene.red, ObjectHandle{1, 1u << 20, 1}}) {
        const Entry broken[] = {{.unknown = unknown, .magnitude = 2.0f}};
        REQUIRE(details.layout->StageDisplacementMaps(broken));
        CHECK(!details.layout->ApplyChanges() && details.ShownIs(broken));
        CHECK(details.StoredIs({}) && scene.boxDoc->History().UndoCount() == before);
    }
}

// 슬롯을 지우면 그 슬롯의 높이 그림도 지워 뒤 그림이 제 슬롯을 따라간다. 모은 목록도 같다. 더하기는
// 모은 값을 남기고, 까닭을 모르는 슬롯 수의 바뀜은 모은 목록만 버린다.
TEST(MeshDetailsDisplacement_SlotEdits) {
    MapsScene scene;
    REQUIRE(scene.ready);
    const Entry stored[] = {{.magnitude = 1.0f}, {.magnitude = 2.0f}, {.magnitude = 3.0f}};
    REQUIRE(scene.WriteMaps(stored));
    Maps details(scene);
    REQUIRE(details.ready);
    const Entry staged[] = {{.magnitude = 1.5f}, {.magnitude = 2.0f}, {.magnitude = 3.0f}, Entry{}};
    REQUIRE(details.layout->StageDisplacementMaps(staged));
    WarningCapture logs;
    details.layout->DeleteSlot(1);
    REQUIRE(details.layout->SlotCount() == 3u);
    const Entry kept[] = {stored[0], stored[2]};
    const Entry shifted[] = {staged[0], staged[2], staged[3]};
    CHECK(details.StoredIs(kept) && details.ShownIs(shifted) && logs.Take() == 0u);
    CHECK(details.layout->AreDisplacementMapsStaged());

    // 지우기를 되돌리면 메시의 목록이 바뀌어 모은 것을 버린다.
    REQUIRE(details.Undo());
    CHECK(details.StoredIs(stored) && details.ShownIs(stored) && logs.Take() == 1u);

    // 지운 원소만 달랐으면 남은 일이 없다.
    const Entry second[] = {stored[0], {.magnitude = 9.0f}, stored[2]};
    REQUIRE(details.layout->StageDisplacementMaps(second));
    details.layout->DeleteSlot(1);
    CHECK(details.StoredIs(kept) && !details.layout->IsPolyteStaged() && logs.Take() == 0u);

    REQUIRE(details.layout->StageDisplacementMaps(shifted));
    VirtualGeometrySettings polyte = *details.layout->FindPolyte();
    polyte.trimRelativeError += 0.25f;
    REQUIRE(details.layout->StagePolyte(polyte));
    details.layout->AddSlot();
    REQUIRE(details.layout->SlotCount() == 4u);
    CHECK(details.ShownIs(shifted) && logs.Take() == 0u);
    REQUIRE(details.Undo());
    CHECK(details.ShownIs(kept) && logs.Take() == 1u);
    CHECK(details.layout->IsPolyteStaged() && !details.layout->AreDisplacementMapsStaged());
}

// 메시가 밖에서 바뀌면 Polyte 설정과 목록을 함께 버리고 한 번 알린다. 같은 값이 됐으면 조용하다.
TEST(MeshDetailsDisplacement_OutsideChanges) {
    MapsScene scene;
    REQUIRE(scene.ready);
    Maps details(scene);
    REQUIRE(details.ready);
    const Entry staged[] = {{.texture = FixedId(BrickId), .magnitude = 2.0f}};
    const Entry other[] = {{.magnitude = 5.0f}};
    const auto stageBoth = [&]() noexcept {
        VirtualGeometrySettings polyte = *details.layout->FindPolyte();
        polyte.trimRelativeError += 0.25f;
        return details.layout->StagePolyte(polyte) && details.layout->StageDisplacementMaps(staged);
    };
    REQUIRE(stageBoth());
    WarningCapture logs;
    REQUIRE(scene.EditBox(SlotFields, [&](StaticMesh& mesh) noexcept {
        mesh.materialSlots[1].slotName = scene.Intern("Other");
    }));
    CHECK(details.layout->AreDisplacementMapsStaged() && logs.Take() == 0u);

    REQUIRE(scene.EditBox(PolyteFields,
                          [](StaticMesh& mesh) noexcept { mesh.virtualGeometry.lerpUvs = false; }));
    details.view->FlushPending();
    CHECK(!details.layout->IsPolyteStaged() && logs.Take() == 1u);
    CHECK(details.ShownIs({}));

    REQUIRE(stageBoth());
    REQUIRE(scene.WriteMaps(other));
    details.view->FlushPending();
    CHECK(!details.layout->IsPolyteStaged() && logs.Take() == 1u);
    CHECK(details.ShownIs(other) && details.MapGroup(0) != 0u && details.MapGroup(1) == 0u);

    REQUIRE(details.layout->StageDisplacementMaps(staged));
    REQUIRE(scene.WriteMaps(staged));
    CHECK(!details.layout->IsPolyteStaged() && logs.Take() == 0u && details.ShownIs(staged));
}

// 상한: 128개까지 더한다. 메시에 더 많으면 기본 필드 행이고, 줄면 묶음이 돌아온다.
TEST(MeshDetailsDisplacement_Limits) {
    MapsScene scene;
    REQUIRE(scene.ready);
    Array<Entry> many(scene.allocator);
    REQUIRE(many.TryResize(MeshDetailsLayout::MaxDisplacementMaps + 1));
    REQUIRE(scene.WriteMaps(many.View()));
    WarningCapture logs;
    Maps details(scene);
    REQUIRE(details.ready);
    CHECK(logs.Take() >= 1u);
    CHECK(details.PolyteKey("DisplacementMaps") == 0u && details.PolyteKey("ApplyChanges") == 0u);
    CHECK(details.CategoryOf("Polyte Settings") != 0u);

    REQUIRE(many.TryRemoveAt(0));
    REQUIRE(scene.WriteMaps(many.View()));
    details.view->FlushPending();
    CHECK(details.MapGroup(127) != 0u && details.PolyteKey("ApplyChanges") != 0u);
    CHECK(!Maps::HeadButton(details.Head(), AddChild)->IsEnabled());
    CHECK(!details.PickMenu(0, "Insert"));
    (void)logs.Take();
    details.layout->AddDisplacementMap();
    CHECK(logs.Take() == 1u && !details.layout->IsPolyteStaged());
}

// 거절: 읽기 전용 문서, 유한하지 않은 값, 스킨 메시.
TEST(MeshDetailsDisplacement_Rejects) {
    MapsScene scene;
    REQUIRE(scene.ready);
    Maps details(scene);
    REQUIRE(details.ready);
    WarningCapture logs;
    const Entry infinite[] = {{.magnitude = platform::PlatformMath::Infinity<float>()}};
    CHECK(!details.layout->StageDisplacementMaps(infinite) && logs.Take() == 1u);
    const Entry one[] = {Entry{}};
    scene.boxDoc->SetReadOnly(true);
    CHECK(!details.layout->StageDisplacementMaps(one) && logs.Take() == 1u);
    scene.boxDoc->SetReadOnly(false);
    CHECK(!details.layout->IsPolyteStaged());

    Sections body(scene, MeshEditorKind::Skeletal);
    REQUIRE(body.ready);
    (void)logs.Take();
    CHECK(body.layout->FindDisplacementMaps().IsEmpty());
    CHECK(!body.layout->StageDisplacementMaps(one) && logs.Take() == 1u);
}

} // namespace mesh_details_displacement_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
