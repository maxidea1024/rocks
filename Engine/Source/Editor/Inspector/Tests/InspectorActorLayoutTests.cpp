#include "InspectorNoticeWindow.h"
#include "InspectorTestFixture.h"

#include "../Private/InspectorActorLayout.h"

#include <Base/Compiler.h>
#include <Inspector/InspectorClassLayout.h>
#include <Localization/CodeTextId.h>
#include <World/ChildActorComponent.generated.h>
#include <World/ChildActorComponent.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>
#include <World/WorldSettings.generated.h>
#include <WorldTestFixtures/PlacementFixture.generated.h>
#include <WorldTestFixtures/SubobjectFixture.generated.h>

// Inspector Actor 배치·객체 구획 시험이다(Docs/Design/RocksStrata 29장 ST6d 세부 3 — 창 없이):
// Transform 범주 맨 앞·Location·Rotation·Scale 순서, Location 성분 쓰기가 루트 구성 요소에 가고
// 제목 "Set Location"·undo 하나, 여러 Actor의 다른 성분만 Multiple Values, 루트 없는 Actor가 섞이면
// Transform 없음, "Reset Location"이 기준으로 되돌림, 구획 거르기(문서 밖 객체·없는 필드·없는
// 멤버), 배치 숨김이 구획에도 적용.
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;

namespace inspector_actor_layout_tests_file {

using editor::FieldHandle;
using editor::InspectorCategoryPriority;
using editor::InspectorClassLayouts;
using editor::InspectorLayoutBuilder;
using editor::InspectorObjectSection;
using editor::InspectorSectionRow;
using editor::InspectorSource;
using inspector_test_fixture::Describe;
using inspector_test_fixture::Fixture;
using inspector_test_fixture::GermanTextContext;
using inspector_test_fixture::InspectorActor;
using inspector_test_fixture::PseudoTextContext;
using inspector_test_fixture::ShownText;

namespace {

constexpr StringView SectionTestOwner = "ActorLayoutTests";

FieldValue Float64Value(Allocator& allocator, double number) noexcept {
    FieldValue value(allocator);
    value.kind = ValueKind::Float64;
    value.float64 = number;
    return value;
}

uint64 RootNamed(const InspectorSource& source, StringView name) noexcept {
    for (uint32 index = 0; index < source.RootCount(); ++index) {
        if (Describe(source, source.RootKey(index)).displayName.text.SourcePattern() == name) {
            return source.RootKey(index);
        }
    }

    return 0;
}

uint64 ChildNamed(const InspectorSource& source, uint64 parent, StringView name) noexcept {
    for (uint32 index = 0; index < source.ChildCount(parent); ++index) {
        const uint64 key = source.ChildKey(parent, index);
        if (Describe(source, key).displayName.text.SourcePattern() == name) {
            return key;
        }
    }

    return 0;
}

// 루트 SceneComponent를 가진 시험 Actor를 만들고 루트 상대 위치를 둔다(root에 루트를 준다).
ObjectHandle MakeRootedActor(Fixture& fixture, const Vec3d& location, ObjectHandle& root) noexcept {
    auto actor = fixture.world->SpawnActor<InspectorActor>();
    if (!actor) {
        return {};
    }

    auto added = fixture.world->AddComponent<SceneComponent>(actor.Value());
    if (!added) {
        return {};
    }

    root = added.Value();
    auto rooted = fixture.world->With<Actor>(
        actor.Value(), [&](Actor& value) noexcept { return value.SetRootComponent(root); });
    auto moved = fixture.world->With<SceneComponent>(
        root, [&](SceneComponent& scene) noexcept { return scene.SetRelativeLocation(location); });
    return rooted && moved ? actor.Value() : ObjectHandle{};
}

Vec3d RootLocation(Fixture& fixture, ObjectHandle root) noexcept {
    Vec3d location{};
    (void)fixture.world->With<SceneComponent>(root, [&](SceneComponent& scene) noexcept {
        location = scene.RelativeTransform().translation;
        return Result<void>::Success();
    });
    return location;
}

// 구획 거르기 시험 배치다(파일 안 저장소 — 배치 함수는 함수 포인터).
ObjectHandle sectionOutsider{};
ObjectHandle sectionRoot{};

constexpr InspectorSectionRow SectionLocationRows[] = {
    {.member = "translation", .name = Loc("InspectorTests.Section.Where", "Where")},
    {.member = "noSuchMember", .name = Loc("InspectorTests.Section.Missing", "Missing")},
};

constexpr InspectorSectionRow SectionScaleRows[] = {
    {.member = "scale", .name = Loc("InspectorTests.Section.Size", "Size")},
};

Result<void> LayoutFilteredSections(InspectorLayoutBuilder& layout) noexcept {
    // 문서 밖 객체는 빠지고 루트만 남는다. 없는 멤버 행은 빠진다(Warning).
    const ObjectHandle objects[] = {sectionOutsider, sectionRoot, sectionRoot};
    if (auto added = layout.AddObjectSection(InspectorObjectSection{.category = "Placement",
                                                                    .objects = objects,
                                                                    .field = "relativeTransform",
                                                                    .rows = SectionLocationRows});
        !added) {
        return added;
    }

    // 없는 필드 구획은 짓지 않는다(Warning).
    const ObjectHandle roots[] = {sectionRoot};
    if (auto added = layout.AddObjectSection(InspectorObjectSection{.category = "Broken",
                                                                    .objects = roots,
                                                                    .field = "noSuchField",
                                                                    .rows = SectionScaleRows});
        !added) {
        return added;
    }

    // 숨긴 범주의 구획도 숨는다.
    if (auto added = layout.AddObjectSection(InspectorObjectSection{.category = "Hidden",
                                                                    .objects = roots,
                                                                    .field = "relativeTransform",
                                                                    .rows = SectionScaleRows});
        !added) {
        return added;
    }

    if (auto hidden = layout.HideCategory("Hidden"); !hidden) {
        return hidden;
    }

    return layout.EditCategory("Placement", InspectorCategoryPriority::Variable);
}

} // namespace

TEST(InspectorActorLayout_TransformRowsWriteRootComponent) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    ObjectHandle root;
    const ObjectHandle actor = MakeRootedActor(fixture, Vec3d(1.0, 2.0, 3.0), root);
    REQUIRE(!actor.IsNull());

    InspectorClassLayouts layouts(fixture.allocator);
    REQUIRE(editor::RegisterDefaultClassLayouts(layouts).IsOk());
    InspectorSource source(fixture.allocator);
    source.SetClassLayouts(&layouts);
    const ObjectHandle targets[] = {actor};
    REQUIRE(source.SetTargets(fixture.Targets(targets)).IsOk());

    // Transform(Transform 우선순위)이 맨 앞이고 행은 Location·Rotation·Scale 순이다.
    REQUIRE(source.RootCount() > 0u);
    const uint64 transform = source.RootKey(0);
    CHECK(Describe(source, transform).displayName.text.SourcePattern() == StringView("Transform"));
    REQUIRE(source.ChildCount(transform) >= 3u);
    CHECK(Describe(source, source.ChildKey(transform, 0)).displayName.text.SourcePattern() ==
          StringView("Location"));
    CHECK(Describe(source, source.ChildKey(transform, 1)).displayName.text.SourcePattern() ==
          StringView("Rotation"));
    CHECK(Describe(source, source.ChildKey(transform, 2)).displayName.text.SourcePattern() ==
          StringView("Scale"));
    // 구획 행 이름은 레이아웃 Loc Text다(Docs/Design/Localization 6.2절 LZ5a3b1 — 번역 문맥이면
    // 번역 글자).
    {
        const CatalogEntry entries[] = {{CodeKeyTextId("Inspector.Transform.Location"),
                                         CodeTextSourceRevision("Location"), "Position"},
                                        {CodeKeyTextId("Inspector.Category.Transform"),
                                         CodeTextSourceRevision("Transform"), "Transformation"}};
        const TextContextSnapshot german = GermanTextContext(Span<const CatalogEntry>(entries));
        CHECK(ShownText(Describe(source, source.ChildKey(transform, 0)).displayName.text, german,
                        fixture.allocator)
                  .View() == StringView("Position"));
        // 리플렉션 필드가 없는 레이아웃 범주 Transform은 배치가 준 Loc 이름이다(LZ5a3d).
        CHECK(ShownText(Describe(source, transform).displayName.text, german, fixture.allocator)
                  .View() == StringView("Transformation"));
    }

    // Location X 쓰기는 루트 구성 요소에 가고 제목 "Set Location"·undo 하나다.
    const uint64 location = source.ChildKey(transform, 0);
    const FieldHandle x = source.Handle(location).Child("x");
    REQUIRE(x.IsValid());
    auto set = x.Set(Float64Value(fixture.allocator, 50.0));
    REQUIRE(set.IsOk());
    CHECK(set.Value().IsSuccess());
    CHECK(RootLocation(fixture, root).x == 50.0);
    CHECK(RootLocation(fixture, root).y == 2.0);
    CHECK(fixture.History().UndoCount() == 1);
    CHECK(fixture.History().NextUndoTitle() == StringView("Set Location"));

    // 기준과 다른 Location은 되돌릴 수 있고 "Reset Location"이 기준(영)으로 되돌린다.
    CHECK(Describe(source, location).differsFromDefault);
    source.OnResetToDefault(location);
    CHECK(fixture.History().NextUndoTitle() == StringView("Reset Location"));
    CHECK(RootLocation(fixture, root).x == 0.0);
    CHECK(RootLocation(fixture, root).z == 0.0);

    const editor::CommandHeader header{.document = fixture.document->Id()};
    REQUIRE(fixture.commands.Undo(header).IsSuccess());
    CHECK(RootLocation(fixture, root).x == 50.0);
    REQUIRE(fixture.commands.Undo(header).IsSuccess());
    CHECK(RootLocation(fixture, root).x == 1.0);
}

namespace {

// 종류마다 확인한 행 수다(그 종류를 실제로 거쳤는지 단언한다).
struct PseudoRowCounts {
    usize categories = 0;
    usize groups = 0;
    usize properties = 0;
    usize containerHeaders = 0;
    usize toolTips = 0;
};

// pseudo 문맥으로 모든 행 이름과 비지 않은 툴팁이 pseudo 꼴이다(Docs/Design/Localization 6.2절
// LZ5a3d — 원문 그대로인 자리 찾기). 값 다리(`FromValue`)·문자열로 되돌리는 회귀를 잡는다.
// 수집되지 않은 키의 Localized Text도 pseudo 꼴로 보이므로 그 회귀는 독일어 번역 시험이 막는다.
// 원소 행(번호·키)은 값이라 뺀다.
void CheckPseudoNames(const InspectorSource& source, uint64 parent,
                      const TextContextSnapshot& pseudo, Allocator& allocator,
                      PseudoRowCounts& counts) noexcept {
    const uint32 count = parent == 0 ? source.RootCount() : source.ChildCount(parent);
    for (uint32 index = 0; index < count; ++index) {
        const uint64 key = parent == 0 ? source.RootKey(index) : source.ChildKey(parent, index);
        const ui::PropertyGridItem item = Describe(source, key);
        if (item.kind != ui::PropertyGridItemKind::ArrayElement) {
            const String shown = ShownText(item.displayName.text, pseudo, allocator);
            CHECK(shown.View().StartsWith("["));
            if (!item.toolTip.text.IsEmpty()) {
                const String tip = ShownText(item.toolTip.text, pseudo, allocator);
                CHECK(tip.View().StartsWith("["));
                ++counts.toolTips;
            }
        }

        switch (item.kind) {
        case ui::PropertyGridItemKind::Category:
            ++counts.categories;
            break;
        case ui::PropertyGridItemKind::Group:
            ++counts.groups;
            break;
        case ui::PropertyGridItemKind::Property:
            ++counts.properties;
            break;
        case ui::PropertyGridItemKind::ArrayHeader:
            ++counts.containerHeaders;
            break;
        case ui::PropertyGridItemKind::ArrayElement:
            break;
        }

        CheckPseudoNames(source, key, pseudo, allocator, counts);
    }
}

} // namespace

TEST(InspectorActorLayout_PseudoShowsEveryRowName) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    ObjectHandle root;
    const ObjectHandle actor = MakeRootedActor(fixture, Vec3d(1.0, 2.0, 3.0), root);
    REQUIRE(!actor.IsNull());

    InspectorClassLayouts layouts(fixture.allocator);
    REQUIRE(editor::RegisterDefaultClassLayouts(layouts).IsOk());
    InspectorSource source(fixture.allocator);
    source.SetClassLayouts(&layouts);
    const ObjectHandle targets[] = {actor};
    REQUIRE(source.SetTargets(fixture.Targets(targets)).IsOk());
    const TextContextSnapshot pseudo = PseudoTextContext();
    PseudoRowCounts actorRows;
    CheckPseudoNames(source, 0, pseudo, fixture.allocator, actorRows);
    // Transform 범주(레이아웃 표시 이름)·구획 행·struct 멤버와 Actor 필드 행이 있다.
    CHECK(actorRows.categories > 0u);
    CHECK(actorRows.properties > 3u);

    // 묶음(Behavior|Limits)·struct 멤버(range)·컨테이너 머리(values)·도움말 툴팁(speed)·enum이 있는
    // Component도 같다.
    const ObjectHandle probe = fixture.MakeProbe<world_fixture::InspectorProbeChildComponent>();
    REQUIRE(!probe.IsNull());
    const ObjectHandle components[] = {probe};
    REQUIRE(source.SetTargets(fixture.Targets(components)).IsOk());
    PseudoRowCounts probeRows;
    CheckPseudoNames(source, 0, pseudo, fixture.allocator, probeRows);
    CHECK(probeRows.categories > 0u);
    CHECK(probeRows.groups > 0u);
    CHECK(probeRows.properties > 6u);
    CHECK(probeRows.containerHeaders > 0u);
    CHECK(probeRows.toolTips > 0u);
}

// Mobility는 Scale 다음 행이고 루트에 쓴다. 되돌리기와 복사가 없고, 함께 바뀐 자식은 알림으로
// 보인다.
TEST(InspectorActorLayout_MobilityRow) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    ObjectHandle root;
    const ObjectHandle actor = MakeRootedActor(fixture, Vec3d(1.0, 2.0, 3.0), root);
    REQUIRE(!actor.IsNull());
    auto child = fixture.world->AddComponent<SceneComponent>(actor);
    REQUIRE(child);
    const auto setMobility = [&](ObjectHandle object, ComponentMobility mobility) noexcept {
        return fixture.world
            ->With<SceneComponent>(
                object, [&](SceneComponent& scene) noexcept { scene.SetMobility(mobility); })
            .IsOk();
    };
    const auto mobilityOf = [&](ObjectHandle object) noexcept {
        auto read = fixture.world->With<SceneComponent>(
            object, [](SceneComponent& scene) noexcept { return scene.Mobility(); });
        return read ? read.Value() : ComponentMobility::Movable;
    };
    REQUIRE(fixture.world->With<SceneComponent>(child.Value(), [&](SceneComponent& scene) noexcept {
        return scene.AttachTo(root, AttachmentRules::KeepRelativeTransform());
    }));
    REQUIRE(setMobility(root, ComponentMobility::Static));
    REQUIRE(setMobility(child.Value(), ComponentMobility::Static));

    auto shaper = SharedPtr<inspector_test_fixture::InspectorTestShaper>::TryMake(
        fixture.allocator, fixture.allocator);
    REQUIRE(shaper);
    inspector_test_fixture::NoticeWindow window(fixture.allocator, shaper.Value());
    REQUIRE(window.ready);
    InspectorClassLayouts layouts(fixture.allocator);
    REQUIRE(editor::RegisterDefaultClassLayouts(layouts).IsOk());
    InspectorSource source(fixture.allocator);
    source.SetClassLayouts(&layouts);
    source.SetNotifications(&window.notifications);
    const ObjectHandle targets[] = {actor};
    REQUIRE(source.SetTargets(fixture.Targets(targets)).IsOk());

    const uint64 transform = RootNamed(source, "Transform");
    REQUIRE(source.ChildCount(transform) >= 4u);
    const uint64 mobility = source.ChildKey(transform, 3);
    CHECK(mobility == ChildNamed(source, transform, "Mobility"));
    CHECK(RootNamed(source, "Mobility") == 0u);

    FieldValue movable(fixture.allocator);
    movable.kind = ValueKind::Enum;
    movable.type = GeneratedType<ComponentMobility>::Id();
    movable.signedInteger = static_cast<int64>(ComponentMobility::Movable);
    const auto set = source.Handle(mobility).Set(movable);
    REQUIRE(set.IsOk());
    CHECK(set.Value().IsSuccess());
    CHECK(mobilityOf(root) == ComponentMobility::Movable);
    CHECK(mobilityOf(child.Value()) == ComponentMobility::Movable);
    REQUIRE(window.list->Count() == 1u);
    CHECK(window.list->Item(0)->TextElement()->GetText() ==
          StringView("Caused 1 component to also change Mobility"));
    CHECK(!Describe(source, mobility).differsFromDefault);
    CHECK(!source.CanCopy(mobility));

    REQUIRE(fixture.commands.Undo({.document = fixture.document->Id()}).IsSuccess());
    CHECK(mobilityOf(root) == ComponentMobility::Static);
    CHECK(mobilityOf(child.Value()) == ComponentMobility::Static);
}

TEST(InspectorActorLayout_MultipleActorsAndMissingRoot) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    ObjectHandle firstRoot;
    ObjectHandle secondRoot;
    const ObjectHandle first = MakeRootedActor(fixture, Vec3d(1.0, 2.0, 3.0), firstRoot);
    const ObjectHandle second = MakeRootedActor(fixture, Vec3d(1.0, 5.0, 3.0), secondRoot);
    REQUIRE(!first.IsNull());
    REQUIRE(!second.IsNull());

    InspectorClassLayouts layouts(fixture.allocator);
    REQUIRE(editor::RegisterDefaultClassLayouts(layouts).IsOk());
    InspectorSource source(fixture.allocator);
    source.SetClassLayouts(&layouts);
    const ObjectHandle both[] = {first, second};
    REQUIRE(source.SetTargets(fixture.Targets(both)).IsOk());

    // 다른 성분(Y)만 Multiple Values다.
    const uint64 transform = RootNamed(source, "Transform");
    REQUIRE(transform != 0);
    const uint64 location = ChildNamed(source, transform, "Location");
    REQUIRE(location != 0);
    CHECK(Describe(source, ChildNamed(source, location, "X")).undetermined == false);
    CHECK(Describe(source, ChildNamed(source, location, "Y")).undetermined);

    // 두 루트에 한 번에 쓴다.
    REQUIRE(source.Handle(location).Child("z").Set(Float64Value(fixture.allocator, 7.0)).IsOk());
    CHECK(RootLocation(fixture, firstRoot).z == 7.0);
    CHECK(RootLocation(fixture, secondRoot).z == 7.0);
    CHECK(fixture.History().UndoCount() == 1);

    // 루트 없는 Actor가 섞이면 Transform 묶음이 없다.
    auto bare = fixture.world->SpawnActor<InspectorActor>();
    REQUIRE(bare.IsOk());
    const ObjectHandle mixed[] = {first, bare.Value()};
    REQUIRE(source.SetTargets(fixture.Targets(mixed)).IsOk());
    CHECK(RootNamed(source, "Transform") == 0);
}

TEST(InspectorActorLayout_SectionFilteringAndHiding) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    ObjectHandle root;
    const ObjectHandle actor = MakeRootedActor(fixture, Vec3d(4.0, 5.0, 6.0), root);
    REQUIRE(!actor.IsNull());

    // 다른 Fixture의 객체는 이 문서에 없다.
    Fixture other;
    REQUIRE(other.Start());
    ObjectHandle otherRoot;
    REQUIRE(!MakeRootedActor(other, Vec3d(), otherRoot).IsNull());
    sectionOutsider = otherRoot;
    sectionRoot = root;

    InspectorClassLayouts layouts(fixture.allocator);
    REQUIRE(
        layouts.Register(InspectorActor::StaticTypeId, SectionTestOwner, &LayoutFilteredSections)
            .IsOk());
    InspectorSource source(fixture.allocator);
    source.SetClassLayouts(&layouts);
    const ObjectHandle targets[] = {actor};
    REQUIRE(source.SetTargets(fixture.Targets(targets)).IsOk());

    // Placement(Variable 우선순위)가 맨 앞이고 있는 멤버 행 하나만 있다. 없는 필드·숨긴 범주
    // 구획은 없다.
    REQUIRE(source.RootCount() > 0u);
    const uint64 placement = source.RootKey(0);
    CHECK(Describe(source, placement).displayName.text.SourcePattern() == StringView("Placement"));
    REQUIRE(source.ChildCount(placement) == 1u);
    const uint64 where = source.ChildKey(placement, 0);
    CHECK(Describe(source, where).displayName.text.SourcePattern() == StringView("Where"));
    CHECK(RootNamed(source, "Broken") == 0);
    CHECK(RootNamed(source, "Hidden") == 0);

    // 구획 행 쓰기는 거른 객체(루트 하나)에만 간다.
    REQUIRE(source.Handle(where).Child("x").Set(Float64Value(fixture.allocator, 9.0)).IsOk());
    CHECK(RootLocation(fixture, root).x == 9.0);
    CHECK(RootLocation(other, otherRoot).x == 0.0);
    CHECK(fixture.History().NextUndoTitle() == StringView("Set Where"));
    sectionOutsider = {};
    sectionRoot = {};
}

// 자식 Actor 클래스의 후보는 놓을 수 있는 Actor만이고 이 컴포넌트를 가진 Actor의 클래스는 빠진다
// (Docs/Design/EngineRuntime 47.8절).
TEST(InspectorActorLayout_ChildActorClassChoices) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    auto owner = fixture.world->SpawnActor<world_fixture::SubobjectActor>();
    REQUIRE(owner);
    auto component = fixture.world->AddComponent<ChildActorComponent>(owner.Value());
    REQUIRE(component);
    editor::InspectorClassLayouts layouts(fixture.allocator);
    REQUIRE(editor::RegisterDefaultClassLayouts(layouts).IsOk());
    editor::InspectorSource source(fixture.allocator);
    source.SetClassLayouts(&layouts);
    const ObjectHandle targets[] = {component.Value()};
    REQUIRE(source.SetTargets(fixture.Targets(targets)).IsOk());

    Array<editor::InspectorTypeChoice> choices(fixture.allocator);
    const uint64 row = source.FindKey("ChildActorComponent/Child Actor/childActorClass");
    REQUIRE(source.Handle(row).ClassChoices(choices).IsOk());
    const auto offers = [&choices](TypeId type) noexcept {
        for (const editor::InspectorTypeChoice& choice : choices) {
            if (choice.type == type) {
                return true;
            }
        }

        return false;
    };
    CHECK(offers(GeneratedType<Actor>::Id()));
    CHECK(offers(GeneratedType<world_fixture::PlacementFixtureZoneVolume>::Id()));
    CHECK(!offers(GeneratedType<world_fixture::SubobjectActor>::Id()));
    CHECK(!offers(GeneratedType<world_fixture::PlacementFixtureFixedActor>::Id()));
    CHECK(!offers(GeneratedType<world_fixture::PlacementFixtureHiddenActor>::Id()));
    CHECK(!offers(GeneratedType<WorldSettings>::Id()));
}

} // namespace inspector_actor_layout_tests_file

#endif
