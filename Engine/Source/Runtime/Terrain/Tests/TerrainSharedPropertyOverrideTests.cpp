// 지형 공유 속성 덮어쓰기 표지 토글 시험이다(Docs/Design/Terrain 2.2절 TN2b2b1·10장): 붙이기·떼기·
// 바뀔 것이 없으면 빠짐, 표 순서 자리(표에 없는 이름은 맨 뒤), 대소문자만 다른 중복 떼기, 떼기 뒤
// 주인 값과 component 렌더 값, 표지 없는 region 떼기도 주인 값(UE), 붙인 필드는 복사가 건너뜀,
// region 여럿을 편집 한 번에, 항목 수·origin, 표지 없는 region 떼기는 값 필드 하나의 Propagation
// 편집(TN2b2b2 — 섞이면 편집 둘·outcome 합), undo가 붙이기·떼기를 되돌림, 상속·표 밖 이름·잘못된
// origin·형·지형 GUID 거부.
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
// 다른 지형의 GUID다.
constexpr uint64 OverrideOtherGuidHigh = 0x51;
// 붙이기·떼기 둘 다다.
constexpr bool OverrideBothDirections[] = {true, false};
// 붙이기는 표지 항목 하나, 떼기는 표지와 값 필드 둘이다.
constexpr uint32 OverrideMarkItems = 1;
constexpr uint32 OverrideUnmarkItems = 2;
// 표지 없는 region의 떼기는 값 필드 하나다(Propagation — TN2b2b2).
constexpr uint32 OverrideCopyItems = 1;

// 기록하는 편집 batch 수다(시험마다 이보다 적다).
constexpr uint32 OverrideMaxBatches = 32;

// batch 하나의 발행 값이다.
struct OverrideBatch {
    EditOrigin origin = EditOrigin::Propagation;
    uint32 objects = 0;
    uint32 items = 0;
};

// 편집 발행을 기록한다(Before·After 수, 마지막 origin·객체·항목 수, batch마다의 값).
class OverrideEditRecorder final : public EditObserver {
public:
    void OnBeforeEdit(const EditBatch& batch) noexcept override {
        origin = batch.origin;
        objects = static_cast<uint32>(batch.objects.Size());
        items = static_cast<uint32>(batch.items.Size());
        if (befores < OverrideMaxBatches) {
            batches[befores] = OverrideBatch{origin, objects, items};
        }

        ++befores;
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
    OverrideBatch batches[OverrideMaxBatches]{};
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
// 바뀔 것이 없으면 빠진다(발행 없음).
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
    const Name drawDistanceName = fixture.Intern("maxDrawDistance");
    const Name legacyName = fixture.Intern("legacyOverride");
    REQUIRE(castShadowName != Name{} && castFarShadowName != Name{});
    REQUIRE(castFarShadowUpper != Name{} && holdoutName != Name{});
    REQUIRE(stencilName != Name{} && drawDistanceName != Name{} && legacyName != Name{});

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

    // 붙이기: 표 순서는 castShadow < customDepthStencilValue < holdout < maxDrawDistance라 앞 둘은
    // 불러온 holdout 앞에, maxDrawDistance는 holdout 뒤·표에 없는 이름 앞에 들어간다(이름은
    // 대소문자 무시).
    const ObjectHandle selected[] = {region.Value()};
    auto marked = SetTerrainSharedPropertyOverride(world, terrain.Value(), selected, "castShadow",
                                                   true, EditOrigin::User);
    REQUIRE(marked);
    CHECK(marked.Value().written == 1 && marked.Value().failed == 0);
    CHECK(recorder.befores == 1 && recorder.afters == 1 && recorder.cancels == 0);
    CHECK(recorder.origin == EditOrigin::User);
    CHECK(recorder.objects == 1 && recorder.items == OverrideMarkItems);
    auto stencilMarked = SetTerrainSharedPropertyOverride(
        world, terrain.Value(), selected, "CustomDepthStencilValue", true, EditOrigin::Tool);
    REQUIRE(stencilMarked);
    CHECK(stencilMarked.Value().written == 1);
    CHECK(recorder.befores == 2 && recorder.origin == EditOrigin::Tool);
    auto distanceMarked = SetTerrainSharedPropertyOverride(
        world, terrain.Value(), selected, "maxDrawDistance", true, EditOrigin::User);
    REQUIRE(distanceMarked);
    CHECK(distanceMarked.Value().written == 1);
    const Name ordered[] = {castShadowName, stencilName, holdoutName, drawDistanceName, legacyName};
    CHECK(world.With<TerrainRegion>(region.Value(), [&](TerrainRegion& value) noexcept {
        CHECK(OverrideMarksAre(value, ordered));
        // 붙이기는 값을 바꾸지 않는다.
        CHECK(value.castShadow);
        CHECK(value.customDepthStencilValue == OverrideRegionStencil);
    }));

    // 이미 붙은 이름은 빠진다(발행 없음).
    const uint32 beforeAgain = recorder.befores;
    auto again = SetTerrainSharedPropertyOverride(world, terrain.Value(), selected, "castShadow",
                                                  true, EditOrigin::User);
    REQUIRE(again);
    CHECK(again.Value().written == 0 && again.Value().unchanged == 1);
    CHECK(recorder.befores == beforeAgain);

    // 붙인 필드는 복사가 건너뛴다(castFarShadow는 표지가 없어 주인 값을 받는다).
    auto copied = CopyTerrainSharedProperties(world, terrain.Value(), selected);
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
    auto unmarked = SetTerrainSharedPropertyOverride(world, terrain.Value(), selected, "castShadow",
                                                     false, EditOrigin::User);
    REQUIRE(unmarked);
    CHECK(unmarked.Value().written == 1);
    CHECK(recorder.befores == beforeUnmark + 1);
    CHECK(recorder.items == OverrideUnmarkItems);
    const Name afterUnmark[] = {stencilName, holdoutName, drawDistanceName, legacyName};
    CHECK(world.With<TerrainRegion>(region.Value(), [&](TerrainRegion& value) noexcept {
        CHECK(OverrideMarksAre(value, afterUnmark));
        CHECK(!value.castShadow);
    }));
    CHECK(world.With<TerrainComponent>(
        component.Value(), [](TerrainComponent& value) noexcept { CHECK(!value.CastsShadow()); }));

    // 표지가 없고 값이 주인과 같으면 떼기는 빠진다.
    auto unmarkedAgain = SetTerrainSharedPropertyOverride(world, terrain.Value(), selected,
                                                          "castShadow", false, EditOrigin::User);
    REQUIRE(unmarkedAgain);
    CHECK(unmarkedAgain.Value().written == 0 && unmarkedAgain.Value().unchanged == 1);
    CHECK(recorder.befores == beforeUnmark + 1);

    // 표지가 없어도 값이 주인과 다르면 떼기가 주인 값을 쓴다(UE는 표지와 관계없이 복사한다). 값
    // 필드 하나의 Propagation 편집이라 region 잠금(TN2b2b2)에 걸리지 않는다.
    REQUIRE(world.With<TerrainRegion>(
        region.Value(), [](TerrainRegion& value) noexcept { value.castDynamicShadow = false; }));
    const uint32 beforeCopy = recorder.befores;
    auto unmarkedValue = SetTerrainSharedPropertyOverride(
        world, terrain.Value(), selected, "castDynamicShadow", false, EditOrigin::Tool);
    REQUIRE(unmarkedValue);
    CHECK(unmarkedValue.Value().written == 1 && unmarkedValue.Value().failed == 0);
    CHECK(recorder.befores == beforeCopy + 1);
    CHECK(recorder.origin == EditOrigin::Propagation && recorder.items == OverrideCopyItems);
    CHECK(world.With<TerrainRegion>(region.Value(), [&](TerrainRegion& value) noexcept {
        CHECK(value.castDynamicShadow);
        CHECK(OverrideMarksAre(value, afterUnmark));
    }));

    // 대소문자만 다른 중복 표지는 모두 뗀다(값이 이미 주인과 같아도 표지 빼기로 쓰인다).
    REQUIRE(world.With<TerrainRegion>(region.Value(), [&](TerrainRegion& value) noexcept {
        if (auto added = value.overriddenSharedProperties.TryPushBack(castFarShadowName); !added) {
            return added;
        }

        return value.overriddenSharedProperties.TryPushBack(castFarShadowUpper);
    }));
    auto duplicates = SetTerrainSharedPropertyOverride(world, terrain.Value(), selected,
                                                       "castFarShadow", false, EditOrigin::Tool);
    REQUIRE(duplicates);
    CHECK(duplicates.Value().written == 1);
    CHECK(world.With<TerrainRegion>(region.Value(), [&](TerrainRegion& value) noexcept {
        CHECK(OverrideMarksAre(value, afterUnmark));
    }));

    // 아무 region도 표시한 적 없고 값도 같은 이름을 떼면 할 일이 없다.
    auto never = SetTerrainSharedPropertyOverride(
        world, terrain.Value(), selected, "positiveZBoundsExtension", false, EditOrigin::User);
    REQUIRE(never);
    CHECK(never.Value().written == 0 && never.Value().unchanged == 1);
    CHECK(logs.Errors() == 0 && logs.Warnings() == 0);

    world.Objects().SetEditObservers(nullptr);
    observers.Remove(recorder);
    REQUIRE(world.Shutdown());
}

// region 여럿: UE Details 체크 칸처럼 고른 region 모두를 편집 한 번에 바꾸고, 이미 그 상태인
// region은 빠진다.
TEST(Terrain_SharedPropertyOverrideManyRegions) {
    TerrainTestLogs logs;
    TerrainTestWorld fixture;
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    const Name holdoutName = fixture.Intern("holdout");
    REQUIRE(holdoutName != Name{});
    auto terrain = world.SpawnActor<Terrain>();
    auto first = world.SpawnActor<TerrainRegion>();
    auto second = world.SpawnActor<TerrainRegion>();
    auto third = world.SpawnActor<TerrainRegion>();
    REQUIRE(terrain && first && second && third);
    REQUIRE(world.With<TerrainRegion>(third.Value(), [&](TerrainRegion& value) noexcept {
        return value.overriddenSharedProperties.TryPushBack(holdoutName);
    }));

    EditObservers observers(fixture.allocator);
    OverrideEditRecorder recorder;
    REQUIRE(observers.Add(recorder));
    world.Objects().SetEditObservers(&observers);

    const ObjectHandle selected[] = {first.Value(), second.Value(), third.Value()};
    auto marked = SetTerrainSharedPropertyOverride(world, terrain.Value(), selected, "holdout",
                                                   true, EditOrigin::User);
    REQUIRE(marked);
    CHECK(marked.Value().written == 2 && marked.Value().unchanged == 1);
    CHECK(recorder.befores == 1 && recorder.objects == 2);
    const Name expected[] = {holdoutName};
    for (const ObjectHandle region : selected) {
        CHECK(world.With<TerrainRegion>(region, [&](TerrainRegion& value) noexcept {
            CHECK(OverrideMarksAre(value, expected));
        }));
    }

    auto unmarked = SetTerrainSharedPropertyOverride(world, terrain.Value(), selected, "holdout",
                                                     false, EditOrigin::User);
    REQUIRE(unmarked);
    CHECK(unmarked.Value().written == 3);
    CHECK(recorder.befores == 2 && recorder.objects == 3 && recorder.items == OverrideUnmarkItems);

    // 섞인 떼기: 표시한 region(요청 가운데 — 값도 다름)은 표지·값 편집(받은 origin)이 먼저, 값만
    // 다른 region은 값 필드 하나의 Propagation 편집이 뒤, 값도 같은 region은 빠진다. outcome은 둘을
    // 더한다.
    REQUIRE(SetTerrainSharedPropertyOverride(world, terrain.Value(),
                                             Span<const ObjectHandle>(selected + 1, 1), "holdout",
                                             true, EditOrigin::User));
    for (const ObjectHandle region : Span<const ObjectHandle>(selected, 2)) {
        REQUIRE(world.With<TerrainRegion>(
            region, [](TerrainRegion& value) noexcept { value.holdout = true; }));
    }

    const uint32 beforeMixed = recorder.befores;
    auto mixed = SetTerrainSharedPropertyOverride(world, terrain.Value(), selected, "holdout",
                                                  false, EditOrigin::Tool);
    REQUIRE(mixed);
    CHECK(mixed.Value().written == 2 && mixed.Value().unchanged == 1);
    CHECK(mixed.Value().failed == 0 && mixed.Value().firstError == ErrorCode::None);
    REQUIRE(recorder.befores == beforeMixed + 2);
    const OverrideBatch& markedBatch = recorder.batches[beforeMixed];
    const OverrideBatch& copyBatch = recorder.batches[beforeMixed + 1];
    CHECK(markedBatch.origin == EditOrigin::Tool && markedBatch.objects == 1);
    CHECK(markedBatch.items == OverrideUnmarkItems);
    CHECK(copyBatch.origin == EditOrigin::Propagation && copyBatch.objects == 1);
    CHECK(copyBatch.items == OverrideCopyItems);
    for (const ObjectHandle region : selected) {
        CHECK(world.With<TerrainRegion>(region, [](TerrainRegion& value) noexcept {
            CHECK(!value.holdout);
            CHECK(value.overriddenSharedProperties.IsEmpty());
        }));
    }

    // 빈 목록은 검사만 하고 빈 결과다.
    auto none = SetTerrainSharedPropertyOverride(world, terrain.Value(), Span<const ObjectHandle>(),
                                                 "holdout", true, EditOrigin::User);
    REQUIRE(none);
    CHECK(none.Value().written == 0 && none.Value().unchanged == 0);
    CHECK(recorder.befores == beforeMixed + 2);
    CHECK(logs.Errors() == 0);

    world.Objects().SetEditObservers(nullptr);
    observers.Remove(recorder);
    REQUIRE(world.Shutdown());
}

// undo: 편집 전 필드를 기록해 되쓰면 붙이기는 표지가, 떼기는 표지와 region 값·component 렌더
// 값(AfterUndo)이 함께 돌아온다.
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

    const Guid markField = OverrideFieldId(fixture, "overriddenSharedProperties");
    const Guid castShadowField = OverrideFieldId(fixture, "castShadow");
    REQUIRE(markField != Guid{} && castShadowField != Guid{});
    const ObjectHandle selected[] = {region.Value()};

    // 붙이기 undo: 표지가 빠진다.
    DetachedValue marksBeforeMark(world.Objects().ObjectAllocator());
    REQUIRE(CaptureUndoValue(world.Objects(), world.Access(), region.Value(), markField,
                             marksBeforeMark));
    auto marked = SetTerrainSharedPropertyOverride(world, terrain.Value(), selected, "castShadow",
                                                   true, EditOrigin::User);
    REQUIRE(marked);
    CHECK(marked.Value().written == 1);
    const Guid markOnly[] = {markField};
    DetachedValue* const markBoxes[] = {&marksBeforeMark};
    const UndoTarget markUndo[] = {
        {region.Value(), Span<const Guid>(markOnly, 1), Span<DetachedValue* const>(markBoxes, 1)}};
    REQUIRE(ApplyUndo(world.Objects(), world.Access(), Span<const UndoTarget>(markUndo, 1)));
    CHECK(world.With<TerrainRegion>(region.Value(), [](TerrainRegion& value) noexcept {
        CHECK(value.overriddenSharedProperties.IsEmpty());
        CHECK(value.castShadow);
    }));

    // 떼기 undo: 표지와 값이 함께 돌아온다.
    REQUIRE(world.With<TerrainRegion>(region.Value(), [&](TerrainRegion& value) noexcept {
        return value.overriddenSharedProperties.TryPushBack(castShadowName);
    }));
    DetachedValue marksBefore(world.Objects().ObjectAllocator());
    DetachedValue castShadowBefore(world.Objects().ObjectAllocator());
    REQUIRE(
        CaptureUndoValue(world.Objects(), world.Access(), region.Value(), markField, marksBefore));
    REQUIRE(CaptureUndoValue(world.Objects(), world.Access(), region.Value(), castShadowField,
                             castShadowBefore));

    auto unmarked = SetTerrainSharedPropertyOverride(world, terrain.Value(), selected, "castShadow",
                                                     false, EditOrigin::User);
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
// InvalidArgument, 지형 GUID가 다른 region은 InvalidArgument(Error 로그 — 붙이기·떼기 모두), 형이
// 틀린 주인·region과 없는 handle은 조회 오류다(붙이기·떼기 모두). 아무것도 쓰지 않는다(발행 없음).
TEST(Terrain_SharedPropertyOverrideRejects) {
    TerrainTestLogs logs;
    TerrainTestWorld fixture;
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    auto terrain = world.SpawnActor<Terrain>();
    auto region = world.SpawnActor<TerrainRegion>();
    auto foreign = world.SpawnActor<TerrainRegion>();
    REQUIRE(terrain && region && foreign);
    REQUIRE(world.With<TerrainProxy>(terrain.Value(), [](TerrainProxy& proxy) noexcept {
        proxy.maxLodLevel = OverrideOwnerMaxLod;
        proxy.castShadow = false;
    }));
    REQUIRE(world.With<TerrainRegion>(foreign.Value(), [](TerrainRegion& value) noexcept {
        value.terrainGuid.high = OverrideOtherGuidHigh;
    }));

    EditObservers observers(fixture.allocator);
    OverrideEditRecorder recorder;
    REQUIRE(observers.Add(recorder));
    world.Objects().SetEditObservers(&observers);

    const ObjectHandle selected[] = {region.Value()};
    CHECK(SetTerrainSharedPropertyOverride(world, terrain.Value(), selected, "maxLodLevel", true,
                                           EditOrigin::User)
              .Error() == ErrorCode::InvalidArgument);
    CHECK(logs.Errors() == 1);
    CHECK(SetTerrainSharedPropertyOverride(world, terrain.Value(), selected, "sectionBase", true,
                                           EditOrigin::User)
              .Error() == ErrorCode::InvalidArgument);
    CHECK(logs.Errors() == 2);
    CHECK(SetTerrainSharedPropertyOverride(world, terrain.Value(), selected, "castShadow", true,
                                           EditOrigin::Propagation)
              .Error() == ErrorCode::InvalidArgument);
    CHECK(SetTerrainSharedPropertyOverride(world, terrain.Value(), selected, "castShadow", false,
                                           EditOrigin::Undo)
              .Error() == ErrorCode::InvalidArgument);
    CHECK(logs.Errors() == 4);

    // 다른 지형의 region이 하나라도 있으면 아무 region도 쓰지 않는다.
    const ObjectHandle mixed[] = {region.Value(), foreign.Value()};
    for (const bool overridden : OverrideBothDirections) {
        CHECK(SetTerrainSharedPropertyOverride(world, terrain.Value(), mixed, "castShadow",
                                               overridden, EditOrigin::User)
                  .Error() == ErrorCode::InvalidArgument);
    }

    CHECK(logs.Errors() == 6);

    // 형이 틀린 주인·region, 없는 handle(붙이기·떼기 모두).
    const ObjectHandle ownerAsRegion[] = {terrain.Value()};
    const ObjectHandle missing[] = {ObjectHandle{}};
    for (const bool overridden : OverrideBothDirections) {
        CHECK(SetTerrainSharedPropertyOverride(world, region.Value(), selected, "castShadow",
                                               overridden, EditOrigin::User)
                  .Error() == ErrorCode::TypeMismatch);
        CHECK(SetTerrainSharedPropertyOverride(world, terrain.Value(), ownerAsRegion, "castShadow",
                                               overridden, EditOrigin::User)
                  .Error() == ErrorCode::TypeMismatch);
        CHECK(!SetTerrainSharedPropertyOverride(world, terrain.Value(), missing, "castShadow",
                                                overridden, EditOrigin::User));
    }

    // 빈 목록도 주인 형은 본다.
    CHECK(SetTerrainSharedPropertyOverride(world, region.Value(), Span<const ObjectHandle>(),
                                           "castShadow", true, EditOrigin::User)
              .Error() == ErrorCode::TypeMismatch);
    CHECK(recorder.befores == 0);
    CHECK(world.With<TerrainRegion>(region.Value(), [](TerrainRegion& value) noexcept {
        CHECK(value.overriddenSharedProperties.IsEmpty());
        CHECK(value.maxLodLevel == -1);
        CHECK(value.castShadow);
    }));

    world.Objects().SetEditObservers(nullptr);
    observers.Remove(recorder);
    REQUIRE(world.Shutdown());
}
#endif

} // namespace rocks::test::terrain_shared_property_override_tests_file
