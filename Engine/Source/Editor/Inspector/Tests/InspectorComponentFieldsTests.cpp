#include "InspectorTestFixture.h"

#include "../Private/InspectorActorLayout.h"

#include <Base/Compiler.h>
#include <Inspector/InspectorClassLayout.h>
#include <World/LightBake/LightBakeImportanceVolume.generated.h>
#include <World/LightBake/LightBakeImportanceVolume.h>
#include <World/Lights/PointLight.generated.h>
#include <World/Lights/PointLight.h>
#include <World/Lights/PointLightComponent.generated.h>
#include <World/Lights/PointLightComponent.h>
#include <World/Primitives/BoxComponent.generated.h>
#include <World/Primitives/BoxComponent.h>

// Actor 속성에 컴포넌트 범주를 넣는 시험이다(Docs/Design/RocksStrata 47.5절 CT2 — 창 없이): 범주
// 순서와 합치기, 한 범주에 컴포넌트가 둘이면 묶음 행, 쓰기·되돌리기·기본값이 컴포넌트에 감, Actor
// 여럿, 사라진 컴포넌트와 더한 컴포넌트, 컴포넌트 배치의 범위, 고른 컴포넌트의 Transform 행,
// 작성기 오류.
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;

namespace inspector_component_fields_tests_file {

using editor::FieldHandle;
using editor::InspectorClassLayouts;
using editor::InspectorCustomGroup;
using editor::InspectorCustomRow;
using editor::InspectorLayoutBuilder;
using editor::InspectorObjectFields;
using editor::InspectorSource;
using inspector_test_fixture::Describe;
using inspector_test_fixture::Fixture;

namespace {

constexpr StringView ComponentFieldsOwner = "ComponentFieldsTests";
constexpr StringView IntensityRow = "PointLight/Light/pointLightComponent/intensity";
constexpr StringView VisibleRow = "PointLight/Rendering/pointLightComponent/visible";

FieldValue BoolValue(Allocator& allocator, bool boolean) noexcept {
    FieldValue value(allocator);
    value.kind = ValueKind::Bool;
    value.boolean = boolean;
    return value;
}

// 없는 범주면 InspectorMaxNodes다(순서 비교가 거짓이 되게 — 먼저 있는지 확인한다).
uint32 RootIndexOf(const InspectorSource& source, StringView name) noexcept {
    for (uint32 index = 0; index < source.RootCount(); ++index) {
        if (Describe(source, source.RootKey(index)).displayName.text.SourcePattern() == name) {
            return index;
        }
    }

    return editor::InspectorMaxNodes;
}

bool HasChild(const InspectorSource& source, uint64 parent, uint64 child) noexcept {
    for (uint32 index = 0; index < source.ChildCount(parent); ++index) {
        if (source.ChildKey(parent, index) == child) {
            return true;
        }
    }

    return false;
}

ObjectHandle LightComponentOf(Fixture& fixture, ObjectHandle actor) noexcept {
    ObjectHandle component;
    (void)fixture.world->With<PointLight>(actor, [&](PointLight& light) noexcept {
        component = light.LightComponentHandle();
        return Result<void>::Success();
    });
    return component;
}

bool IsShown(Fixture& fixture, ObjectHandle component) noexcept {
    bool shown = false;
    (void)fixture.world->With<SceneComponent>(component, [&](SceneComponent& scene) noexcept {
        shown = scene.GetVisibleFlag();
        return Result<void>::Success();
    });
    return shown;
}

// 배치 함수가 불린 instance 이름이 기대와 같은지다(배치 함수는 함수 포인터라 파일 저장소에 둔다).
uint32 instanceCalls = 0;
uint32 directCalls = 0;

Result<void> LayoutLightHidingRendering(InspectorLayoutBuilder& layout) noexcept {
    if (layout.Instance().IsEmpty()) {
        ++directCalls;
    } else {
        CHECK(layout.Instance() == StringView("pointLightComponent"));
        ++instanceCalls;
        // 안쪽 작성기는 다시 들어가지 않는다.
        CHECK(layout
                  .AddObjectFields(
                      InspectorObjectFields{.field = "visible", .objects = layout.Targets()})
                  .Error() == ErrorCode::Unsupported);
    }

    return layout.HideCategory("Rendering");
}

// 컴포넌트 배치가 필드 경로 행을 만든다(29장 ST6d7). 경로는 컴포넌트 타입에서 푼다.
Result<void> LayoutLightPathRows(InspectorLayoutBuilder& layout) noexcept {
    InspectorCustomRow row;
    row.tag = "Shown";
    row.field = "visible";
    if (auto added = layout.AddCustomRow("Light", Move(row)); !added) {
        return added;
    }

    InspectorCustomRow members[1];
    members[0].tag = "Radius";
    members[0].field = "sourceRadius";
    InspectorCustomGroup group;
    group.tag = "Shape";
    group.name = Text::FromValue("Shape");
    group.rows = Span<InspectorCustomRow>(members, 1);
    if (auto added = layout.AddCustomGroup("Light", Move(group)); !added) {
        return added;
    }

    return layout.SetShowAdvanced("Light", true);
}

} // namespace

TEST(InspectorComponentFields_MergeIntoActorCategories) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    auto light = fixture.world->SpawnActor<PointLight>();
    REQUIRE(light.IsOk());

    InspectorClassLayouts layouts(fixture.allocator);
    REQUIRE(editor::RegisterDefaultClassLayouts(layouts).IsOk());
    InspectorSource source(fixture.allocator);
    source.SetClassLayouts(&layouts);
    const ObjectHandle targets[] = {light.Value()};
    REQUIRE(source.SetTargets(fixture.Targets(targets)).IsOk());

    // Transform이 맨 앞, 컴포넌트 범주가 Actor 범주보다 앞이다.
    const uint32 transform = RootIndexOf(source, "Transform");
    const uint32 lightRoot = RootIndexOf(source, "Light");
    const uint32 rendering = RootIndexOf(source, "Rendering");
    const uint32 actorRoot = RootIndexOf(source, "Actor");
    CHECK(transform == 0u);
    REQUIRE(lightRoot < source.RootCount());
    REQUIRE(rendering < source.RootCount());
    REQUIRE(actorRoot < source.RootCount());
    CHECK(lightRoot < actorRoot);

    // 컴포넌트가 하나뿐이면 묶음 행 없이 범주 바로 아래다.
    const uint64 intensity = source.FindKey(IntensityRow);
    REQUIRE(intensity != 0u);
    CHECK(HasChild(source, source.RootKey(lightRoot), intensity));

    // 이름이 같은 범주는 하나이고 컴포넌트 행이 먼저다.
    const uint64 merged = source.RootKey(rendering);
    const uint64 visible = source.FindKey(VisibleRow);
    const uint64 hidden = source.FindKey("PointLight/Rendering/hidden");
    REQUIRE(visible != 0u);
    REQUIRE(hidden != 0u);
    CHECK(HasChild(source, merged, visible));
    CHECK(HasChild(source, merged, hidden));
    CHECK(source.ChildKey(merged, 0) == visible);

    // 컴포넌트의 Transform 필드는 나오지 않는다(루트의 것은 구획 행이다).
    CHECK(source.FindKey("PointLight/Transform/relativeTransform.translation") != 0u);
    CHECK(source.FindKey("PointLight/Transform/pointLightComponent/relativeTransform") == 0u);
    CHECK(source.FindKey("PointLight/Transform/pointLightComponent/absoluteLocation") == 0u);
}

// 범주의 차례는 UE Details와 같다(29장 ST6d33): 빛은 Light와 Rendering이 보통 범주보다 앞이고,
// Actor 범주는 보통 범주 뒤다.
TEST(InspectorComponentFields_CategoryOrderFollowsTheLayouts) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    auto light = fixture.world->SpawnActor<PointLight>();
    REQUIRE(light.IsOk());

    InspectorClassLayouts layouts(fixture.allocator);
    REQUIRE(editor::RegisterDefaultClassLayouts(layouts).IsOk());
    InspectorSource source(fixture.allocator);
    source.SetClassLayouts(&layouts);
    const ObjectHandle targets[] = {light.Value()};
    REQUIRE(source.SetTargets(fixture.Targets(targets)).IsOk());

    const uint32 transform = RootIndexOf(source, "Transform");
    const uint32 lightRoot = RootIndexOf(source, "Light");
    const uint32 rendering = RootIndexOf(source, "Rendering");
    const uint32 actorRoot = RootIndexOf(source, "Actor");
    REQUIRE(actorRoot < source.RootCount());
    CHECK(transform == 0u);
    CHECK(lightRoot == 1u);
    CHECK(rendering == 2u);
    CHECK(actorRoot == source.RootCount() - 1u);
}

TEST(InspectorComponentFields_WritesGoToTheComponent) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    auto first = fixture.world->SpawnActor<PointLight>();
    auto second = fixture.world->SpawnActor<PointLight>();
    REQUIRE(first.IsOk());
    REQUIRE(second.IsOk());
    const ObjectHandle components[] = {LightComponentOf(fixture, first.Value()),
                                       LightComponentOf(fixture, second.Value())};
    REQUIRE(!components[0].IsNull());
    REQUIRE(!components[1].IsNull());

    InspectorClassLayouts layouts(fixture.allocator);
    REQUIRE(editor::RegisterDefaultClassLayouts(layouts).IsOk());
    InspectorSource source(fixture.allocator);
    source.SetClassLayouts(&layouts);
    const ObjectHandle targets[] = {first.Value(), second.Value()};
    REQUIRE(source.SetTargets(fixture.Targets(targets)).IsOk());

    // 같은 필드의 컴포넌트끼리 묶여 한 번에 쓰이고 되돌리기는 하나다.
    const uint64 visible = source.FindKey(VisibleRow);
    REQUIRE(visible != 0u);
    CHECK(!Describe(source, visible).undetermined);
    CHECK(!Describe(source, visible).differsFromDefault);
    auto set = source.Handle(visible).Set(BoolValue(fixture.allocator, false));
    REQUIRE(set.IsOk());
    REQUIRE(set.Value().IsSuccess());
    CHECK(!IsShown(fixture, components[0]));
    CHECK(!IsShown(fixture, components[1]));
    CHECK(fixture.History().UndoCount() == 1);
    CHECK(fixture.History().NextUndoTitle() == StringView("Edit Visible"));
    CHECK(Describe(source, visible).differsFromDefault);

    source.OnResetToDefault(visible);
    CHECK(IsShown(fixture, components[0]));
    CHECK(IsShown(fixture, components[1]));

    const editor::CommandHeader header{.document = fixture.document->Id()};
    REQUIRE(fixture.commands.Undo(header).IsSuccess());
    CHECK(!IsShown(fixture, components[0]));
    REQUIRE(fixture.commands.Undo(header).IsSuccess());
    CHECK(IsShown(fixture, components[0]));

    // 한쪽만 다르면 Multiple Values다.
    const ObjectHandle one[] = {components[1]};
    InspectorSource single(fixture.allocator);
    single.SetClassLayouts(&layouts);
    REQUIRE(single.SetTargets(fixture.Targets(one)).IsOk());
    const uint64 own = single.FindKey("PointLightComponent/Rendering/visible");
    REQUIRE(own != 0u);
    auto hide = single.Handle(own).Set(BoolValue(fixture.allocator, false));
    REQUIRE(hide.IsOk());
    REQUIRE(source.SetTargets(fixture.Targets(targets)).IsOk());
    CHECK(Describe(source, source.FindKey(VisibleRow)).undetermined);
}

TEST(InspectorComponentFields_TwoComponentsGetGroupRows) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    auto volume = fixture.world->SpawnActor<LightBakeImportanceVolume>();
    REQUIRE(volume.IsOk());

    InspectorClassLayouts layouts(fixture.allocator);
    REQUIRE(editor::RegisterDefaultClassLayouts(layouts).IsOk());
    InspectorSource source(fixture.allocator);
    source.SetClassLayouts(&layouts);
    const ObjectHandle targets[] = {volume.Value()};
    REQUIRE(source.SetTargets(fixture.Targets(targets)).IsOk());

    const uint32 rendering = RootIndexOf(source, "Rendering");
    REQUIRE(rendering < source.RootCount());
    const uint64 bounds = source.FindKey("LightBakeImportanceVolume/Rendering/bounds");
    const uint64 role = source.FindKey("LightBakeImportanceVolume/Rendering/importanceVolume");
    REQUIRE(bounds != 0u);
    REQUIRE(role != 0u);
    CHECK(HasChild(source, source.RootKey(rendering), bounds));
    CHECK(HasChild(source, source.RootKey(rendering), role));
    CHECK(Describe(source, bounds).kind == ui::PropertyGridItemKind::Group);
    CHECK(Describe(source, bounds).displayName.text.SourcePattern() == StringView("Bounds"));

    // 두 컴포넌트의 같은 필드는 자기 묶음 아래에 있고 키와 기억 이름이 다르다.
    const uint64 boundsVisible =
        source.FindKey("LightBakeImportanceVolume/Rendering/bounds/visible");
    const uint64 roleVisible =
        source.FindKey("LightBakeImportanceVolume/Rendering/importanceVolume/visible");
    REQUIRE(boundsVisible != 0u);
    REQUIRE(roleVisible != 0u);
    CHECK(boundsVisible != roleVisible);
    CHECK(HasChild(source, bounds, boundsVisible));
    CHECK(HasChild(source, role, roleVisible));

    // 묶음 행은 처음 펼쳐 있다.
    CHECK(source.InitialExpansion(Describe(source, bounds), false, false));

    // 고급 필드는 고급 묶음 행 아래다(격자가 범주 바로 아래의 고급 행만 고급 자리로 옮긴다).
    const uint64 advanced = source.FindKey("LightBakeImportanceVolume/Rendering/bounds.advanced");
    REQUIRE(advanced != 0u);
    CHECK(Describe(source, advanced).advanced);
    CHECK(!Describe(source, bounds).advanced);
    CHECK(HasChild(source, source.RootKey(rendering), advanced));
    CHECK(source.ChildCount(advanced) > 0u);
    CHECK(source.InitialExpansion(Describe(source, advanced), false, false));

    // Actor 자신의 행은 묶음 없이 범주 바로 아래다.
    const uint64 hidden = source.FindKey("LightBakeImportanceVolume/Rendering/hidden");
    REQUIRE(hidden != 0u);
    CHECK(HasChild(source, source.RootKey(rendering), hidden));

    // 컴포넌트 하나만 가진 범주에는 묶음 행이 없다.
    const uint32 shape = RootIndexOf(source, "Shape");
    REQUIRE(shape < source.RootCount());
    CHECK(source.FindKey("LightBakeImportanceVolume/Shape/bounds") == 0u);
}

TEST(InspectorComponentFields_OnlyDeclaredLiveComponents) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    auto light = fixture.world->SpawnActor<PointLight>();
    auto other = fixture.world->SpawnActor<PointLight>();
    REQUIRE(light.IsOk());
    REQUIRE(other.IsOk());

    InspectorClassLayouts layouts(fixture.allocator);
    REQUIRE(editor::RegisterDefaultClassLayouts(layouts).IsOk());
    InspectorSource source(fixture.allocator);
    source.SetClassLayouts(&layouts);

    // 더한 컴포넌트는 필드가 아니므로 나오지 않는다(트리에서 고른다).
    REQUIRE(fixture.world->AddComponent<BoxComponent>(light.Value()).IsOk());
    const ObjectHandle one[] = {light.Value()};
    REQUIRE(source.SetTargets(fixture.Targets(one)).IsOk());
    CHECK(RootIndexOf(source, "Shape") == editor::InspectorMaxNodes);
    CHECK(source.FindKey(IntensityRow) != 0u);

    // 타입이 다른 Actor를 함께 보면 공통 타입에 선언된 것만 나온다.
    auto volume = fixture.world->SpawnActor<LightBakeImportanceVolume>();
    REQUIRE(volume.IsOk());
    const ObjectHandle mixed[] = {light.Value(), volume.Value()};
    REQUIRE(source.SetTargets(fixture.Targets(mixed)).IsOk());
    CHECK(RootIndexOf(source, "Light") == editor::InspectorMaxNodes);
    CHECK(RootIndexOf(source, "Transform") == 0u);

    // 대상 하나라도 그 컴포넌트가 없으면 빠진다.
    REQUIRE(fixture.world->DestroyComponent(LightComponentOf(fixture, other.Value())).IsOk());
    const ObjectHandle both[] = {light.Value(), other.Value()};
    REQUIRE(source.SetTargets(fixture.Targets(both)).IsOk());
    CHECK(source.FindKey(IntensityRow) == 0u);
    CHECK(source.RootCount() > 0u);

    // 파괴가 끝나 필드가 빈 뒤에도 같다.
    REQUIRE(fixture.world->Settle().IsOk());
    REQUIRE(source.SetTargets(fixture.Targets(both)).IsOk());
    CHECK(source.FindKey(IntensityRow) == 0u);
}

TEST(InspectorComponentFields_ComponentLayoutStaysInItsInstance) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    auto light = fixture.world->SpawnActor<PointLight>();
    REQUIRE(light.IsOk());

    InspectorClassLayouts layouts(fixture.allocator);
    REQUIRE(editor::RegisterDefaultClassLayouts(layouts).IsOk());
    REQUIRE(layouts
                .Register(GeneratedType<PointLightComponent>::Id(), ComponentFieldsOwner,
                          &LayoutLightHidingRendering)
                .IsOk());
    InspectorSource source(fixture.allocator);
    source.SetClassLayouts(&layouts);

    // 컴포넌트 배치가 숨긴 범주는 그 컴포넌트의 행만 뺀다.
    instanceCalls = 0;
    directCalls = 0;
    const ObjectHandle actors[] = {light.Value()};
    REQUIRE(source.SetTargets(fixture.Targets(actors)).IsOk());
    CHECK(instanceCalls == 1u);
    CHECK(directCalls == 0u);
    CHECK(source.FindKey(VisibleRow) == 0u);
    CHECK(source.FindKey("PointLight/Rendering/hidden") != 0u);
    CHECK(source.FindKey(IntensityRow) != 0u);

    // 직접 고르면 보기 대상의 배치다.
    const ObjectHandle components[] = {LightComponentOf(fixture, light.Value())};
    REQUIRE(source.SetTargets(fixture.Targets(components)).IsOk());
    CHECK(instanceCalls == 1u);
    CHECK(directCalls == 1u);
    CHECK(RootIndexOf(source, "Rendering") == editor::InspectorMaxNodes);
}

TEST(InspectorComponentFields_ComponentLayoutPathRows) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    auto light = fixture.world->SpawnActor<PointLight>();
    REQUIRE(light.IsOk());

    InspectorClassLayouts layouts(fixture.allocator);
    REQUIRE(editor::RegisterDefaultClassLayouts(layouts).IsOk());
    REQUIRE(layouts
                .Register(GeneratedType<PointLightComponent>::Id(), ComponentFieldsOwner,
                          &LayoutLightPathRows)
                .IsOk());
    InspectorSource source(fixture.allocator);
    source.SetClassLayouts(&layouts);
    const ObjectHandle actors[] = {light.Value()};
    REQUIRE(source.SetTargets(fixture.Targets(actors)).IsOk());

    // 행과 묶음 자식의 자리 이름에 컴포넌트 필드 이름이 들어간다.
    const uint64 shown = source.FindKey("PointLight/Light/pointLightComponent/Shown");
    REQUIRE(shown != 0u);
    CHECK(source.FindKey("PointLight/Light/pointLightComponent/Shape/Radius") != 0u);
    const uint32 root = RootIndexOf(source, "Light");
    REQUIRE(root < source.RootCount());
    CHECK(HasChild(source, source.RootKey(root), shown));

    // 읽기·쓰기는 Actor가 아니라 컴포넌트에 간다.
    const ObjectHandle component = LightComponentOf(fixture, light.Value());
    auto set = source.Handle(shown).Set(BoolValue(fixture.allocator, false));
    REQUIRE(set.IsOk());
    REQUIRE(set.Value().IsSuccess());
    CHECK(!IsShown(fixture, component));
    CHECK(Describe(source, shown).differsFromDefault);
    CHECK(Describe(source, source.FindKey(VisibleRow)).differsFromDefault);
    source.OnResetToDefault(shown);
    CHECK(IsShown(fixture, component));

    // 컴포넌트 배치가 정한 고급 펼침이 합쳐진 범주에 적용된다.
    const ui::PropertyGridItem category{.key = source.RootKey(root)};
    CHECK(source.InitialExpansion(category, true, false));
    CHECK(!source.InitialExpansion(category, false, false));
}

TEST(InspectorComponentFields_PickedComponentShowsTransformRows) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    auto light = fixture.world->SpawnActor<PointLight>();
    REQUIRE(light.IsOk());

    InspectorClassLayouts layouts(fixture.allocator);
    REQUIRE(editor::RegisterDefaultClassLayouts(layouts).IsOk());
    InspectorSource source(fixture.allocator);
    source.SetClassLayouts(&layouts);
    const ObjectHandle components[] = {LightComponentOf(fixture, light.Value())};
    REQUIRE(source.SetTargets(fixture.Targets(components)).IsOk());

    REQUIRE(RootIndexOf(source, "Transform") == 0u);
    const uint64 transform = source.RootKey(0);
    REQUIRE(source.ChildCount(transform) >= 3u);
    CHECK(source.ChildKey(transform, 0) ==
          source.FindKey("PointLightComponent/Transform/relativeTransform.translation"));
    CHECK(source.ChildKey(transform, 1) ==
          source.FindKey("PointLightComponent/Transform/relativeTransform.rotation"));
    CHECK(source.ChildKey(transform, 2) ==
          source.FindKey("PointLightComponent/Transform/relativeTransform.scale"));
    CHECK(source.FindKey("PointLightComponent/Transform/relativeTransform") == 0u);
    CHECK(source.FindKey("PointLightComponent/Transform/absoluteLocation") != 0u);
}

TEST(InspectorComponentFields_BuilderRejectsBadRequests) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    auto light = fixture.world->SpawnActor<PointLight>();
    REQUIRE(light.IsOk());
    auto type = fixture.world->Objects().AcquireType(fixture.world->Access(), light.Value());
    REQUIRE(type.IsOk());

    const ObjectHandle actors[] = {light.Value()};
    const ObjectHandle components[] = {LightComponentOf(fixture, light.Value())};
    InspectorLayoutBuilder layout(fixture.allocator, type.Value(), actors, fixture.world->Objects(),
                                  fixture.world->Access());
    CHECK(layout.Instance().IsEmpty());
    CHECK(layout.AddObjectFields({.field = "", .objects = components}).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(layout.AddObjectFields({.field = "pointLightComponent", .objects = {}}).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(layout.AddObjectFields({.field = "noSuchField", .objects = components}).Error() ==
          ErrorCode::NotFound);

    const auto mark = layout.Mark();
    REQUIRE(layout.AddObjectFields({.field = "pointLightComponent", .objects = components}).IsOk());
    CHECK(layout.ObjectFieldSets().Size() == 1u);
    CHECK(layout.AddObjectFields({.field = "pointLightComponent", .objects = components}).Error() ==
          ErrorCode::AlreadyExists);
    layout.Rollback(mark);
    CHECK(layout.ObjectFieldSets().IsEmpty());
}

} // namespace inspector_component_fields_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
