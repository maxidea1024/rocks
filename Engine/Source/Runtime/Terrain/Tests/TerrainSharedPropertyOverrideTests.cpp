// 지형 공유 속성 덮어쓰기 표지 토글 시험이다(Docs/Design/Terrain 2.2절 TN2b2b1·10장): 붙이기·떼기·
// 이미 그 상태(빠짐), 표 순서 자리(표에 없는 이름은 맨 뒤), 대소문자만 다른 중복 떼기, 떼기 뒤 주인
// 값과 component 렌더 값, 붙인 필드는 복사가 건너뜀, 편집 한 번·항목 수·origin, undo가 두 필드를
// 함께 되돌림, 상속·표 밖 이름·잘못된 origin·형 거부.
#include <Base/Compiler.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Object/EditObjects.h>
#include <Object/PropertyPath.h>
#include <Terrain/Actors/Terrain.generated.h>
#include <Terrain/Actors/TerrainProxy.generated.h>
#include <Terrain/Actors/TerrainRegion.generated.h>
#include <Terrain/Actors/TerrainSharedProperties.h>
#include <Terrain/Components/TerrainComponent.generated.h>
#include <TestSupport/Test.h>
#include <World/World.h>

#include "TerrainWorldTestSupport.h"

namespace rocks::test::terrain_shared_property_override_tests_file {

#if ROCKS_WITH_EDITOR_DATA
namespace {

constexpr int32 OverrideOwnerStencil = 5;
constexpr int32 OverrideRegionStencil = 7;
constexpr int32 OverrideOwnerMaxLod = 3;
// 붙이기는 표지 항목 하나, 떼기는 표지와 값 필드 둘이다.
constexpr uint32 OverrideMarkItems = 1;
constexpr uint32 OverrideUnmarkItems = 2;

// 편집 발행을 기록한다(Before·After 수, origin, 객체·항목 수).
class OverrideEditRecorder final : public EditObserver {
public:
    void OnBeforeEdit(const EditBatch& batch) noexcept override {
        ++befores;
        origin = batch.origin;
        objects = static_cast<uint32>(batch.objects.Size());
        items = static_cast<uint32>(batch.items.Size());
    }

    void OnAfterEdit(const EditBatch& batch) noexcept override {
        (void)batch;
        ++afters;
    }

    void OnEditCancelled(const EditBatch& batch) noexcept override {
        (void)batch;
        ++cancels;
    }

    uint32 befores = 0;
    uint32 afters = 0;
    uint32 cancels = 0;
    uint32 objects = 0;
    uint32 items = 0;
    EditOrigin origin = EditOrigin::Propagation;
};

// region 표지가 expected와 같은 순서·같은 이름인지다.
bool OverrideMarksAre(const TerrainRegion& region, Span<const Name> expected) noexcept {
    if (region.overriddenSharedProperties.Size() != expected.Size()) {
        return false;
    }

    for (usize index = 0; index < expected.Size(); ++index) {
        if (region.overriddenSharedProperties[index] != expected[index]) {
            return false;
        }
    }

    return true;
}

// region의 최상위 필드 id다.
Guid OverrideFieldId(TerrainTestWorld& fixture, const char* name) noexcept {
    auto regionType = fixture.types.Acquire(ObjectTypeIdOf<TerrainRegion>());
    if (!regionType) {
        return Guid{};
    }

    PropertyPathBuffer path;
    if (!ParsePropertyPath(regionType.Value(), StringView(name), path)) {
        return Guid{};
    }

    return path.View().steps[0].fieldId;
}

} // namespace

// 붙이기·떼기(UE SetSharedPropertyOverride): 붙이기는 표지 항목 하나의 편집이고 표 순서 자리에
// 넣는다(표에 없는 불러온 이름은 맨 뒤). 붙인 필드는 복사가 건너뛴다. 떼기는 주인 값을 쓰고 표지를
// 모두 뺀 편집 하나이며(대소문자만 다른 중복 포함) AfterEdit가 component 렌더 값을 다시 넣는다.
// 이미 그 상태면 빠진다(발행 없음).
TEST(Terrain_SharedPropertyOverrideToggle) {
    TerrainTestLogs logs;
    TerrainTestWorld fixture;
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    const Name castShadowName = fixture.Intern("castShadow");
    const Name castFarShadowName = fixture.Intern("castFarShadow");
    const Name castFarShadowUpper = fixture.Intern("CASTFARSHADOW");
    const Name holdoutName = fixture.Intern("holdout");
    const Name stencilName = fixture.Intern("customDepthStencilValue");
    const Name legacyName = fixture.Intern("legacyOverride");
    REQUIRE(castShadowName != Name{} && castFarShadowName != Name{});
    REQUIRE(castFarShadowUpper != Name{} && holdoutName != Name{});
    REQUIRE(stencilName != Name{} && legacyName != Name{});

    auto terrain = world.SpawnActor<Terrain>();
    auto region = world.SpawnActor<TerrainRegion>();
    REQUIRE(terrain && region);
    auto component = world.AddComponent<TerrainComponent>(region.Value());
    REQUIRE(component);
    REQUIRE(world.With<TerrainProxy>(terrain.Value(), [](TerrainProxy& proxy) noexcept {
        proxy.castShadow = false;
        proxy.castFarShadow = false;
        proxy.customDepthStencilValue = OverrideOwnerStencil;
    }));
    // 불러온 표지: holdout과 표에 없는 이름(맨 뒤로 본다).
    REQUIRE(world.With<TerrainRegion>(region.Value(), [&](TerrainRegion& value) noexcept {
        value.customDepthStencilValue = OverrideRegionStencil;
        if (auto added = value.overriddenSharedProperties.TryPushBack(holdoutName); !added) {
            return added;
        }

        return value.overriddenSharedProperties.TryPushBack(legacyName);
    }));

    EditObservers observers(fixture.allocator);
    OverrideEditRecorder recorder;
    REQUIRE(observers.Add(recorder));
    world.Objects().SetEditObservers(&observers);

    // 붙이기: 표 순서는 castShadow < customDepthStencilValue < holdout이라 둘 다 불러온 holdout
    // 앞에 들어가고, 표에 없는 이름은 맨 뒤에 남는다(이름은 대소문자 무시).
    auto marked = SetTerrainSharedPropertyOverride(world, terrain.Value(), region.Value(),
                                                   "castShadow", true, EditOrigin::User);
    REQUIRE(marked);
    CHECK(marked.Value().written == 1 && marked.Value().failed == 0);
    CHECK(recorder.befores == 1 && recorder.afters == 1 && recorder.cancels == 0);
    CHECK(recorder.origin == EditOrigin::User);
    CHECK(recorder.objects == 1 && recorder.items == OverrideMarkItems);
    auto stencilMarked = SetTerrainSharedPropertyOverride(
        world, terrain.Value(), region.Value(), "CustomDepthStencilValue", true, EditOrigin::Tool);
    REQUIRE(stencilMarked);
    CHECK(stencilMarked.Value().written == 1);
    CHECK(recorder.befores == 2 && recorder.origin == EditOrigin::Tool);
    const Name ordered[] = {castShadowName, stencilName, holdoutName, legacyName};
    CHECK(world.With<TerrainRegion>(region.Value(), [&](TerrainRegion& value) noexcept {
        CHECK(OverrideMarksAre(value, ordered));
        // 붙이기는 값을 바꾸지 않는다.
        CHECK(value.castShadow);
        CHECK(value.customDepthStencilValue == OverrideRegionStencil);
    }));

    // 이미 붙은 이름은 빠진다(발행 없음).
    auto again = SetTerrainSharedPropertyOverride(world, terrain.Value(), region.Value(),
                                                  "castShadow", true, EditOrigin::User);
    REQUIRE(again);
    CHECK(again.Value().written == 0 && again.Value().unchanged == 1);
    CHECK(recorder.befores == 2);

    // 붙인 필드는 복사가 건너뛴다(castFarShadow는 표지가 없어 주인 값을 받는다).
    const ObjectHandle regions[] = {region.Value()};
    auto copied = CopyTerrainSharedProperties(world, terrain.Value(), regions);
    REQUIRE(copied);
    CHECK(world.With<TerrainRegion>(region.Value(), [](TerrainRegion& value) noexcept {
        CHECK(value.castShadow);
        CHECK(value.customDepthStencilValue == OverrideRegionStencil);
        CHECK(!value.castFarShadow);
    }));
    CHECK(world.With<TerrainComponent>(component.Value(), [](TerrainComponent& value) noexcept {
        CHECK(value.CastsShadow());
        CHECK(value.CustomDepthStencilValue() == OverrideRegionStencil);
    }));

    // 떼기: 주인 값을 쓰고 표지를 뺀다(항목 둘). component 렌더 값도 주인 값이 된다.
    const uint32 beforeUnmark = recorder.befores;
    auto unmarked = SetTerrainSharedPropertyOverride(world, terrain.Value(), region.Value(),
                                                     "castShadow", false, EditOrigin::User);
    REQUIRE(unmarked);
    CHECK(unmarked.Value().written == 1);
    CHECK(recorder.befores == beforeUnmark + 1);
    CHECK(recorder.items == OverrideUnmarkItems);
    const Name afterUnmark[] = {stencilName, holdoutName, legacyName};
    CHECK(world.With<TerrainRegion>(region.Value(), [&](TerrainRegion& value) noexcept {
        CHECK(OverrideMarksAre(value, afterUnmark));
        CHECK(!value.castShadow);
    }));
    CHECK(world.With<TerrainComponent>(
        component.Value(), [](TerrainComponent& value) noexcept { CHECK(!value.CastsShadow()); }));

    // 이미 뗀 이름은 빠진다.
    auto unmarkedAgain = SetTerrainSharedPropertyOverride(world, terrain.Value(), region.Value(),
                                                          "castShadow", false, EditOrigin::User);
    REQUIRE(unmarkedAgain);
    CHECK(unmarkedAgain.Value().written == 0 && unmarkedAgain.Value().unchanged == 1);
    CHECK(recorder.befores == beforeUnmark + 1);

    // 대소문자만 다른 중복 표지는 모두 뗀다(값이 이미 주인과 같아도 표지 빼기로 쓰인다).
    REQUIRE(world.With<TerrainRegion>(region.Value(), [&](TerrainRegion& value) noexcept {
        if (auto added = value.overriddenSharedProperties.TryPushBack(castFarShadowName); !added) {
            return added;
        }

        return value.overriddenSharedProperties.TryPushBack(castFarShadowUpper);
    }));
    auto duplicates = SetTerrainSharedPropertyOverride(world, terrain.Value(), region.Value(),
                                                       "castFarShadow", false, EditOrigin::Tool);
    REQUIRE(duplicates);
    CHECK(duplicates.Value().written == 1);
    CHECK(world.With<TerrainRegion>(region.Value(), [&](TerrainRegion& value) noexcept {
        CHECK(OverrideMarksAre(value, afterUnmark));
    }));

    // 아무 region도 표시한 적 없는 이름을 떼면 할 일이 없다.
    auto never =
        SetTerrainSharedPropertyOverride(world, terrain.Value(), region.Value(),
                                         "positiveZBoundsExtension", false, EditOrigin::User);
    REQUIRE(never);
    CHECK(never.Value().written == 0 && never.Value().unchanged == 1);
    CHECK(logs.Errors() == 0 && logs.Warnings() == 0);

    world.Objects().SetEditObservers(nullptr);
    observers.Remove(recorder);
    REQUIRE(world.Shutdown());
}

// 떼기 undo: 편집 전 두 필드(표지·값)를 기록해 되쓰면 표지와 region 값, component 렌더 값
// (AfterUndo)이 함께 돌아온다.
TEST(Terrain_SharedPropertyOverrideUndo) {
    TerrainTestLogs logs;
    TerrainTestWorld fixture;
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    const Name castShadowName = fixture.Intern("castShadow");
    REQUIRE(castShadowName != Name{});
    auto terrain = world.SpawnActor<Terrain>();
    auto region = world.SpawnActor<TerrainRegion>();
    REQUIRE(terrain && region);
    auto component = world.AddComponent<TerrainComponent>(region.Value());
    REQUIRE(component);
    REQUIRE(world.With<TerrainProxy>(
        terrain.Value(), [](TerrainProxy& proxy) noexcept { proxy.castShadow = false; }));
    REQUIRE(world.With<TerrainRegion>(region.Value(), [&](TerrainRegion& value) noexcept {
        return value.overriddenSharedProperties.TryPushBack(castShadowName);
    }));

    const Guid markField = OverrideFieldId(fixture, "overriddenSharedProperties");
    const Guid castShadowField = OverrideFieldId(fixture, "castShadow");
    REQUIRE(markField != Guid{} && castShadowField != Guid{});
    DetachedValue marksBefore(world.Objects().ObjectAllocator());
    DetachedValue castShadowBefore(world.Objects().ObjectAllocator());
    REQUIRE(
        CaptureUndoValue(world.Objects(), world.Access(), region.Value(), markField, marksBefore));
    REQUIRE(CaptureUndoValue(world.Objects(), world.Access(), region.Value(), castShadowField,
                             castShadowBefore));

    auto unmarked = SetTerrainSharedPropertyOverride(world, terrain.Value(), region.Value(),
                                                     "castShadow", false, EditOrigin::User);
    REQUIRE(unmarked);
    CHECK(unmarked.Value().written == 1);
    CHECK(world.With<TerrainRegion>(region.Value(), [](TerrainRegion& value) noexcept {
        CHECK(value.overriddenSharedProperties.IsEmpty());
        CHECK(!value.castShadow);
    }));

    const Guid fields[] = {markField, castShadowField};
    DetachedValue* const boxes[] = {&marksBefore, &castShadowBefore};
    const UndoTarget undo[] = {
        {region.Value(), Span<const Guid>(fields, 2), Span<DetachedValue* const>(boxes, 2)}};
    REQUIRE(ApplyUndo(world.Objects(), world.Access(), Span<const UndoTarget>(undo, 1)));
    const Name restored[] = {castShadowName};
    CHECK(world.With<TerrainRegion>(region.Value(), [&](TerrainRegion& value) noexcept {
        CHECK(OverrideMarksAre(value, restored));
        CHECK(value.castShadow);
    }));
    CHECK(world.With<TerrainComponent>(
        component.Value(), [](TerrainComponent& value) noexcept { CHECK(value.CastsShadow()); }));
    CHECK(logs.Errors() == 0);
    REQUIRE(world.Shutdown());
}

// 거부: 상속 필드·표 밖 이름은 InvalidArgument(Error 로그 하나씩), origin Propagation·Undo도
// InvalidArgument, 형이 틀린 주인·region은 조회 오류다. 아무것도 쓰지 않는다(발행 없음).
TEST(Terrain_SharedPropertyOverrideRejects) {
    TerrainTestLogs logs;
    TerrainTestWorld fixture;
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    auto terrain = world.SpawnActor<Terrain>();
    auto region = world.SpawnActor<TerrainRegion>();
    REQUIRE(terrain && region);
    REQUIRE(world.With<TerrainProxy>(terrain.Value(), [](TerrainProxy& proxy) noexcept {
        proxy.maxLodLevel = OverrideOwnerMaxLod;
    }));

    EditObservers observers(fixture.allocator);
    OverrideEditRecorder recorder;
    REQUIRE(observers.Add(recorder));
    world.Objects().SetEditObservers(&observers);

    CHECK(SetTerrainSharedPropertyOverride(world, terrain.Value(), region.Value(), "maxLodLevel",
                                           true, EditOrigin::User)
              .Error() == ErrorCode::InvalidArgument);
    CHECK(logs.Errors() == 1);
    CHECK(SetTerrainSharedPropertyOverride(world, terrain.Value(), region.Value(), "sectionBase",
                                           true, EditOrigin::User)
              .Error() == ErrorCode::InvalidArgument);
    CHECK(logs.Errors() == 2);
    CHECK(SetTerrainSharedPropertyOverride(world, terrain.Value(), region.Value(), "castShadow",
                                           true, EditOrigin::Propagation)
              .Error() == ErrorCode::InvalidArgument);
    CHECK(SetTerrainSharedPropertyOverride(world, terrain.Value(), region.Value(), "castShadow",
                                           false, EditOrigin::Undo)
              .Error() == ErrorCode::InvalidArgument);
    CHECK(logs.Errors() == 4);
    CHECK(SetTerrainSharedPropertyOverride(world, region.Value(), region.Value(), "castShadow",
                                           true, EditOrigin::User)
              .Error() == ErrorCode::TypeMismatch);
    CHECK(SetTerrainSharedPropertyOverride(world, terrain.Value(), terrain.Value(), "castShadow",
                                           true, EditOrigin::User)
              .Error() == ErrorCode::TypeMismatch);
    CHECK(recorder.befores == 0);
    CHECK(world.With<TerrainRegion>(region.Value(), [](TerrainRegion& value) noexcept {
        CHECK(value.overriddenSharedProperties.IsEmpty());
        CHECK(value.maxLodLevel == -1);
    }));

    world.Objects().SetEditObservers(nullptr);
    observers.Remove(recorder);
    REQUIRE(world.Shutdown());
}
#endif

} // namespace rocks::test::terrain_shared_property_override_tests_file
