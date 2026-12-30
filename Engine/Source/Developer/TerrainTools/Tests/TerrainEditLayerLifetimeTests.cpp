// edit layer Create·Delete 시험이다(Docs/Design/Terrain 10장 TN2d2a3 — 에디터 데이터 빌드): 거부
// 질의와 이유 글, 종류 입력 오류, 이름 규칙(UE GenerateUniqueLayerName)·객체 이름, 주인·region
// component의 중립 항목과 기록, Delete 기록과 되돌리기, 예산 Warning, sink 기록·구조 함수 실패,
// 목록 쓰기 실패 뒤 되돌림, Busy, 편집 소스 없음·불변식 위반, 이름 pool 없음, 기록하지 않는 sink의
// Discard(CollectInners에서 빠짐).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Base/InitializerList.h>
#include <TestSupport/Test.h>

#include "TerrainEditLayerOpsTestSupport.h"

namespace rocks::test::terrain_edit_layer_ops::lifetime_tests_file {

// Create 질의는 상한(MaxLayersReached)을 먼저, 그다음 하나만 둘 수 있는
// 종류(SingleLayerKindExists)를 보고 로그를 남기지 않는다. 종류 입력 오류(추상 형·edit layer가 아닌
// 형·등록되지 않은 id)는 로그 없이 InvalidArgument다.
TEST(Terrain_EditLayerOpsCreateQueries) {
    OpsScene scene;
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    TerrainSettings settings(TerrainAllocator());
    const TypeId standard = ObjectTypeIdOf<TerrainStandardLayer>();
    const TypeId splines = ObjectTypeIdOf<TerrainSplineLayer>();
    const auto query = [&](TypeId kind) noexcept {
        return OpsRefusal(
            [&] { return CanCreateTerrainEditLayer(world, scene.owner, kind, settings); });
    };

    CHECK(query(standard) == TerrainEditLayerRefusal::None);
    CHECK(query(splines) == TerrainEditLayerRefusal::SingleLayerKindExists);
    settings.maxNumberOfLayers = static_cast<int32>(OpsLayerCount);
    CHECK(query(standard) == TerrainEditLayerRefusal::MaxLayersReached);
    CHECK(query(splines) == TerrainEditLayerRefusal::MaxLayersReached);

    const TypeId wrong[] = {GeneratedType<TerrainEditLayer>::Id(),
                            GeneratedType<TerrainComponent>::Id(), OpsMissingGuid()};
    for (const TypeId kind : wrong) {
        auto refusal = CanCreateTerrainEditLayer(world, scene.owner, kind, settings);
        REQUIRE(!refusal);
        CHECK(refusal.Error() == ErrorCode::InvalidArgument);
    }

    // spline layer가 없으면 spline도 만들 수 있다.
    OpsScene single(1);
    REQUIRE(single.ready);
    TerrainSettings defaults(TerrainAllocator());
    CHECK(OpsRefusal([&] {
              return CanCreateTerrainEditLayer(single.GetWorld(), single.owner, splines, defaults);
          }) == TerrainEditLayerRefusal::None);
    CHECK(scene.logs.ToolWarnings() == 0);
    CHECK(scene.logs.ToolErrors() == 0);
    CHECK(single.logs.ToolWarnings() == 0);
    CHECK(single.logs.ToolErrors() == 0);
}

// Create 거부는 InvalidArgument와 UE 이유 글 Warning 하나, 종류 입력 오류는 Error 하나이고 아무것도
// 바꾸지 않는다(객체·항목·기록·예약 없음). 같은 종류가 둘이면 복수 글이다.
TEST(Terrain_EditLayerOpsCreateRefusals) {
    OpsScene scene;
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    TerrainSettings settings(TerrainAllocator());
    Array<Guid> order(TerrainAllocator());
    scene.Order(order);
    OpsRecordingSink sink;
    uint32 warnings = 0;
    uint32 errors = 0;
    const auto refused = [&](const Result<Guid>& result, const char* prefix,
                             const char* contains) noexcept {
        REQUIRE(!result);
        CHECK(result.Error() == ErrorCode::InvalidArgument);
        warnings += prefix != nullptr ? 1 : 0;
        errors += prefix != nullptr ? 0 : 1;
        CHECK(scene.logs.ToolWarnings() == warnings);
        CHECK(scene.logs.ToolErrors() == errors);
        if (prefix != nullptr) {
            CHECK(OpsWarned(scene.logs, prefix));
            CHECK(scene.logs.LastToolWarning().Contains(StringView(contains),
                                                        StringComparison::CaseSensitive));
        }

        CHECK(sink.entries.IsEmpty());
        CHECK(sink.creates == 0);
        OpsCheckUnchanged(scene, order, OpsLayerCount, 0);
    };

    refused(CreateTerrainEditLayer(world, scene.owner, ObjectTypeIdOf<TerrainSplineLayer>(), Name{},
                                   settings, sink),
            "Cannot create layer of type TerrainSplineLayer : ",
            " : 1 layer of this type already exists and only 1 is allowed (terrain ");
    settings.maxNumberOfLayers = static_cast<int32>(OpsLayerCount);
    refused(CreateTerrainEditLayer(world, scene.owner, ObjectTypeIdOf<TerrainStandardLayer>(),
                                   Name{}, settings, sink),
            "Currently disabled as the max number of layers has been reached.",
            "terrain settings : maxNumberOfLayers (terrain ");
    refused(CreateTerrainEditLayer(world, scene.owner, GeneratedType<TerrainEditLayer>::Id(),
                                   Name{}, settings, sink),
            nullptr, nullptr);
    refused(CreateTerrainEditLayer(world, scene.owner, GeneratedType<TerrainComponent>::Id(),
                                   Name{}, settings, sink),
            nullptr, nullptr);
    refused(CreateTerrainEditLayer(world, scene.owner, OpsMissingGuid(), Name{}, settings, sink),
            nullptr, nullptr);

    // 주인이 아닌 handle은 읽기 오류다(로그 없음).
    auto notOwner = CreateTerrainEditLayer(
        world, scene.component, ObjectTypeIdOf<TerrainStandardLayer>(), Name{}, settings, sink);
    REQUIRE(!notOwner);
    CHECK(notOwner.Error() == ErrorCode::TypeMismatch);
    CHECK(scene.logs.ToolErrors() == errors);

    // 같은 종류의 layer가 둘이면 복수 글이다(목록만 본다 — 편집 소스는 열지 않는다).
    auto extra = world.Objects().NewObject<TerrainSplineLayer>(
        world.Access(), ObjectTypeIdOf<TerrainSplineLayer>(), scene.owner, "MoreSplines");
    REQUIRE(extra);
    const ObjectHandle second = extra.Value().Handle();
    REQUIRE(world.With<TerrainEditLayer>(
        second, [](TerrainEditLayer& layer) noexcept { layer.guid = OpsMissingGuid(); }));
    REQUIRE(world.With<Terrain>(scene.owner, [&](Terrain& terrain) noexcept {
        return world.Objects().AddReference(world.Access(), scene.owner, terrain.editLayers,
                                            second);
    }));
    TerrainSettings defaults(TerrainAllocator());
    auto plural = CreateTerrainEditLayer(world, scene.owner, ObjectTypeIdOf<TerrainSplineLayer>(),
                                         Name{}, defaults, sink);
    REQUIRE(!plural);
    CHECK(plural.Error() == ErrorCode::InvalidArgument);
    CHECK(scene.logs.ToolWarnings() == warnings + 1);
    CHECK(scene.logs.LastToolWarning().Contains(
        StringView(" : 2 layers of this type already exist and only 1 is allowed (terrain "),
        StringComparison::CaseSensitive));
    CHECK(sink.creates == 0);
}

// Create는 맨 위에 layer를 붙이고 주인·region component 모두에 중립 항목을 넣는다. 이름은 UE
// GenerateUniqueLayerName(None이면 "Layer1", 같은 이름이 없는 요청 이름은 그대로, 대소문자만 다른
// 이름은 번호, 번호 붙은 이름 "Layer_3"은 글 뒤에 번호 "Layer_31"), 객체 이름은 `<형
// 조각>_<n>`이다. component마다 Added(자리 = 끝, added null)를 기록하고 병합은 예약하지 않는다.
// 기록을 되돌리면 항목이 빠지고 다시 적용하면 중립 항목이 들어간다.
TEST(Terrain_EditLayerOpsCreate) {
    OpsScene scene(OpsLayerCount, false, true);
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    TerrainSettings settings(TerrainAllocator());
    const TypeId standard = ObjectTypeIdOf<TerrainStandardLayer>();
    const ObjectHandle components[] = {scene.component, scene.regionComponent};
    OpsRecordingSink sink;

    struct Expected {
        Name requested;
        const char* layerName;
        const char* objectName;
    };

    const Expected expected[OpsCreateSteps] = {
        {Name{}, "Layer1", "TerrainStandardLayer_0"},
        {scene.fixture.Intern("Layer"), "Layer", "TerrainStandardLayer_1"},
        {scene.fixture.Intern("layer"), "layer2", "TerrainStandardLayer_2"},
        {scene.fixture.Intern("Layer_3"), "Layer_3", "TerrainStandardLayer_3"},
        {scene.fixture.Intern("Layer_3"), "Layer_31", "TerrainStandardLayer_4"},
    };
    Guid created[OpsCreateSteps] = {};
    usize layerCount = OpsLayerCount;
    for (usize step = 0; step < OpsCreateSteps; ++step) {
        const usize recorded = sink.entries.Size();
        auto made = CreateTerrainEditLayer(world, scene.owner, standard, expected[step].requested,
                                           settings, sink);
        REQUIRE(made);
        created[step] = made.Value();
        CHECK(created[step] != Guid{});

        Array<Guid> order(TerrainAllocator());
        scene.Order(order);
        REQUIRE(order.Size() == layerCount + 1);
        CHECK(order[layerCount] == created[step]);
        const ObjectHandle layer = OpsFindLayer(world, scene.owner, created[step]);
        CHECK(OpsLayerNameText(world, layer, expected[step].layerName));
        CHECK(OpsObjectNamed(world, layer, expected[step].objectName));
        CHECK(OpsIsInner(world, scene.owner, layer));
        CHECK(world.With<TerrainEditLayer>(layer, [](TerrainEditLayer& value) noexcept {
            CHECK(value.visible);
            CHECK(!value.locked);
            CHECK(value.subtractiveLayers.IsEmpty());
        }));

        REQUIRE(sink.entries.Size() ==
                recorded + OpsClearComponents * OpsCreateRecordsPerComponent);
        for (usize index = 0; index < OpsClearComponents; ++index) {
            const OpsRecordedEntry& entry = sink.entries[recorded + index];
            CHECK(entry.component == components[index]);
            CHECK(entry.layerGuid == created[step]);
            CHECK(entry.change == TerrainLayerEntryChange::Added);
            CHECK(entry.position == layerCount);
            CHECK(!entry.hasData);

            const OpsFoundEntry found = OpsEntryOf(world, components[index], created[step]);
            REQUIRE(found.found);
            CHECK(found.position == layerCount);
            CHECK(OpsIsNeutral(found.data));
        }

        ++layerCount;
    }

    // "Layer1"은 대소문자 무시로 "layer1"과 같아 "layer"는 "layer2"다(Name 비교 — "Layer2"와 같다).
    const Name caseOnly = scene.fixture.Intern("Layer2");
    CHECK(world.With<TerrainEditLayer>(
        OpsFindLayer(world, scene.owner, created[OpsCaseOnlyStep]),
        [&](TerrainEditLayer& value) noexcept { CHECK(value.name == caseOnly); }));
    CHECK(sink.creates == OpsCreateSteps);
    CHECK(sink.destroys == 0);
    CHECK(sink.rectChanges == 0);
    CHECK(!scene.HasMerge());

    // 기록 되돌리기·다시 적용(목록·객체는 에디터 sink 몫 — TN2d4).
    OpsApplyEntries(world, sink, true);
    for (const ObjectHandle component : components) {
        CHECK(OpsEntryCount(world, component) == OpsLayerCount);
    }

    OpsApplyEntries(world, sink, false);
    for (const ObjectHandle component : components) {
        CHECK(OpsEntryCount(world, component) == layerCount);
        for (const Guid& guid : created) {
            const OpsFoundEntry found = OpsEntryOf(world, component, guid);
            REQUIRE(found.found);
            CHECK(OpsIsNeutral(found.data));
        }
    }

    CHECK(scene.logs.ToolWarnings() == 0);
    CHECK(scene.logs.ToolErrors() == 0);
}

// spline layer는 메뉴 이름 "Splines"로 만들고(같은 이름이 없으면 그대로), 만든 뒤에는 하나만 둘 수
// 있어 다시 만들기가 거부된다.
TEST(Terrain_EditLayerOpsCreateSplines) {
    OpsScene scene(1);
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    TerrainSettings settings(TerrainAllocator());
    const TypeId splines = ObjectTypeIdOf<TerrainSplineLayer>();
    TerrainDiscardChangeSink sink;
    // 이름을 주지 않으면 종류의 이름이다. 겹치면 번호가 붙는다.
    auto made = CreateTerrainEditLayer(world, scene.owner, splines, NullOpt, settings, sink);
    REQUIRE(made);
    const ObjectHandle layer = OpsFindLayer(world, scene.owner, made.Value());
    CHECK(OpsLayerNameText(world, layer, "Splines"));
    CHECK(OpsObjectNamed(world, layer, "TerrainSplineLayer_0"));
    auto type = world.Objects().AcquireType(world.Access(), layer);
    REQUIRE(type);
    CHECK(type.Value().IsA(splines));
    CHECK(OpsRefusal([&] {
              return CanCreateTerrainEditLayer(world, scene.owner, splines, settings);
          }) == TerrainEditLayerRefusal::SingleLayerKindExists);
    const TypeId standard = ObjectTypeIdOf<TerrainStandardLayer>();
    for (const char* expected : {"Layer", "Layer1"}) {
        auto next = CreateTerrainEditLayer(world, scene.owner, standard, NullOpt, settings, sink);
        REQUIRE(next);
        CHECK(OpsLayerNameText(world, OpsFindLayer(world, scene.owner, next.Value()), expected));
    }

    CHECK(scene.logs.ToolWarnings() == 0);
    CHECK(scene.logs.ToolErrors() == 0);
}

// Delete는 component마다 항목 전체를 Removed로 기록한 뒤 목록·항목에서 빼고 객체를 없애며(이름이
// 풀리고 CollectInners에서 빠진다) 전체 병합을 예약한다. 기록을 되돌리면 같은 자리에 byte까지 같은
// 항목이 돌아온다. 거부는 LastLayer·Locked 글이고, 예산을 넘으면 Warning이다.
TEST(Terrain_EditLayerOpsDelete) {
    OpsScene scene(OpsLayerCount, true, true);
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    const ObjectHandle components[] = {scene.component, scene.regionComponent};
    const Guid base = OpsLayerGuid(OpsBase);
    const Guid splines = OpsLayerGuid(OpsSplines);
    const Guid upper = OpsLayerGuid(OpsUpper);
    const TerrainEditLayerData before[] = {scene.Entry(scene.component, OpsUpper),
                                           scene.Entry(scene.regionComponent, OpsUpper)};

    OpsRecordingSink sink;
    REQUIRE(DeleteTerrainEditLayer(world, scene.owner, upper, sink));
    Array<Guid> order(TerrainAllocator());
    scene.Order(order);
    REQUIRE(order.Size() == OpsLayerCount - 1);
    CHECK(order[OpsBase] == base);
    CHECK(order[OpsSplines] == splines);
    REQUIRE(sink.entries.Size() == OpsClearComponents);
    for (usize index = 0; index < OpsClearComponents; ++index) {
        const OpsRecordedEntry& entry = sink.entries[index];
        CHECK(entry.component == components[index]);
        CHECK(entry.layerGuid == upper);
        CHECK(entry.change == TerrainLayerEntryChange::Removed);
        CHECK(entry.position == OpsUpper);
        REQUIRE(entry.hasData);
        CHECK(OpsSameEntry(entry.data, before[index]));
        CHECK(!OpsEntryOf(world, components[index], upper).found);
    }

    CHECK(sink.destroys == 1);
    CHECK(!world.With<TerrainEditLayer>(scene.layers[OpsUpper], [](TerrainEditLayer&) noexcept {}));
    CHECK(!OpsNameTaken(world, scene.owner, OpsLayerNames[OpsUpper]));
    CHECK(!OpsIsInner(world, scene.owner, scene.layers[OpsUpper]));
    CHECK(scene.TakeFullMerge());
    CHECK(scene.logs.ToolWarnings() == 0);
    CHECK(scene.logs.ToolErrors() == 0);

    // 기록 되돌리기는 같은 자리에 같은 항목을 넣고, 다시 적용하면 뺀다.
    OpsApplyEntries(world, sink, true);
    for (usize index = 0; index < OpsClearComponents; ++index) {
        const OpsFoundEntry found = OpsEntryOf(world, components[index], upper);
        REQUIRE(found.found);
        CHECK(found.position == OpsUpper);
        CHECK(OpsSameEntry(found.data, before[index]));
    }

    OpsApplyEntries(world, sink, false);
    for (const ObjectHandle component : components) {
        CHECK(!OpsEntryOf(world, component, upper).found);
    }

    // 잠긴 layer는 거부한다.
    scene.SetLocked(OpsSplines, true);
    OpsRecordingSink refusedSink;
    auto locked = DeleteTerrainEditLayer(world, scene.owner, splines, refusedSink);
    REQUIRE(!locked);
    CHECK(locked.Error() == ErrorCode::InvalidArgument);
    CHECK(scene.logs.ToolWarnings() == 1);
    CHECK(OpsWarned(scene.logs, "Cannot delete a locked edit layer (terrain "));
    scene.SetLocked(OpsSplines, false);

    // 예산을 넘는 기록은 기록이 모두 성공한 뒤 Warning이고 지우기는 한다.
    OpsRecordingSink small;
    small.budget = 1;
    REQUIRE(DeleteTerrainEditLayer(world, scene.owner, base, small));
    scene.Order(order);
    REQUIRE(order.Size() == 1);
    CHECK(order[0] == splines);
    REQUIRE(small.entries.Size() == OpsClearComponents);
    for (const OpsRecordedEntry& entry : small.entries) {
        CHECK(entry.layerGuid == base);
        CHECK(entry.change == TerrainLayerEntryChange::Removed);
        CHECK(entry.position == OpsBase);
    }

    for (const ObjectHandle component : components) {
        const OpsFoundEntry found = OpsEntryOf(world, component, splines);
        REQUIRE(found.found);
        CHECK(found.position == 0);
    }

    CHECK(scene.logs.ToolWarnings() == 2);
    CHECK(scene.logs.LastToolWarning().Contains(StringView("more than the undo budget of 1 bytes"),
                                                StringComparison::CaseSensitive));
    CHECK(scene.TakeFullMerge());

    // 남은 하나는 지울 수 없다.
    auto last = DeleteTerrainEditLayer(world, scene.owner, splines, refusedSink);
    REQUIRE(!last);
    CHECK(last.Error() == ErrorCode::InvalidArgument);
    CHECK(scene.logs.ToolWarnings() == 3);
    CHECK(OpsWarned(scene.logs, "The last layer cannot be deleted (terrain "));
    CHECK(refusedSink.entries.IsEmpty());
    CHECK(refusedSink.destroys == 0);

    // 없는 GUID는 NotFound다(로그 없음).
    auto missing = DeleteTerrainEditLayer(world, scene.owner, OpsMissingGuid(), refusedSink);
    REQUIRE(!missing);
    CHECK(missing.Error() == ErrorCode::NotFound);
    CHECK(scene.logs.ToolWarnings() == 3);
    CHECK(scene.logs.ToolErrors() == 0);
    CHECK(!scene.HasMerge());
}

// sink 기록이 두 번째 component에서 실패하면 Create는 만든 객체를 없애고(이름이 풀린다) 아무 항목도
// 넣지 않으며, Delete는 아무것도 바꾸지 않는다(예산 Warning도 없다). 객체 만들기 실패도 아무것도
// 바꾸지 않는다. 객체 없애기 실패는 Error와 그 오류이고 목록·항목은 이미 바뀌었다(호출자 Cancel).
TEST(Terrain_EditLayerOpsCreateDeleteSinkFailure) {
    OpsScene scene(OpsLayerCount, true, true);
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    TerrainSettings settings(TerrainAllocator());
    const TypeId standard = ObjectTypeIdOf<TerrainStandardLayer>();
    const Guid upper = OpsLayerGuid(OpsUpper);
    Array<Guid> order(TerrainAllocator());
    scene.Order(order);

    OpsRecordingSink failing;
    failing.failAt = 1;
    auto created = CreateTerrainEditLayer(world, scene.owner, standard, Name{}, settings, failing);
    REQUIRE(!created);
    CHECK(created.Error() == ErrorCode::Cancelled);
    CHECK(failing.entries.Size() == 1);
    CHECK(failing.creates == 1);
    CHECK(failing.destroys == 1);
    CHECK(!OpsNameTaken(world, scene.owner, "TerrainStandardLayer_0"));
    OpsCheckUnchanged(scene, order, OpsLayerCount, OpsLayerCount);
    CHECK(scene.logs.ToolErrors() == 1);

    OpsRecordingSink noObject;
    noObject.failCreate = true;
    auto unmade = CreateTerrainEditLayer(world, scene.owner, standard, Name{}, settings, noObject);
    REQUIRE(!unmade);
    CHECK(unmade.Error() == ErrorCode::Cancelled);
    CHECK(noObject.entries.IsEmpty());
    CHECK(noObject.destroys == 0);
    OpsCheckUnchanged(scene, order, OpsLayerCount, OpsLayerCount);
    CHECK(scene.logs.ToolErrors() == 2);

    const TerrainEditLayerData before[] = {scene.Entry(scene.component, OpsUpper),
                                           scene.Entry(scene.regionComponent, OpsUpper)};
    OpsRecordingSink failingDelete;
    failingDelete.failAt = 1;
    failingDelete.budget = 1;
    auto deleted = DeleteTerrainEditLayer(world, scene.owner, upper, failingDelete);
    REQUIRE(!deleted);
    CHECK(deleted.Error() == ErrorCode::Cancelled);
    CHECK(failingDelete.destroys == 0);
    OpsCheckUnchanged(scene, order, OpsLayerCount, OpsLayerCount);
    CHECK(OpsSameEntry(scene.Entry(scene.component, OpsUpper), before[0]));
    CHECK(OpsSameEntry(scene.Entry(scene.regionComponent, OpsUpper), before[1]));
    CHECK(world.With<TerrainEditLayer>(scene.layers[OpsUpper], [](TerrainEditLayer&) noexcept {}));
    CHECK(scene.logs.ToolErrors() == 3);
    CHECK(scene.logs.ToolWarnings() == 0);

    OpsRecordingSink keeps;
    keeps.failDestroy = true;
    auto kept = DeleteTerrainEditLayer(world, scene.owner, upper, keeps);
    REQUIRE(!kept);
    CHECK(kept.Error() == ErrorCode::Cancelled);
    CHECK(keeps.destroys == 1);
    CHECK(scene.logs.ToolErrors() == 4);
    Array<Guid> now(TerrainAllocator());
    scene.Order(now);
    CHECK(now.Size() == OpsLayerCount - 1);
    CHECK(!OpsEntryOf(world, scene.component, upper).found);
    CHECK(world.With<TerrainEditLayer>(scene.layers[OpsUpper], [](TerrainEditLayer&) noexcept {}));
    CHECK(!scene.HasMerge());
}

// 목록 쓰기(EditObjects)가 실패하면 Create는 넣은 항목을 빼고 객체를 없애 byte까지 그대로이고,
// Delete는 아무것도 바꾸지 않는다. 남은 기록은 되돌려도 결과가 같다(무해). 실패 주입은 마지막
// 기록 뒤 시작한 InteractiveEdit(Busy)다.
TEST(Terrain_EditLayerOpsCreateDeleteListFailure) {
    OpsScene scene(OpsLayerCount, true, true);
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    TerrainSettings settings(TerrainAllocator());
    const Guid upper = OpsLayerGuid(OpsUpper);
    const Guid heightAlphaField = OpsLayerField("heightAlpha");
    REQUIRE(heightAlphaField != Guid{});
    const ObjectHandle components[] = {scene.component, scene.regionComponent};
    Array<Guid> order(TerrainAllocator());
    scene.Order(order);
    const TerrainEditLayerData before[] = {scene.Entry(scene.component, OpsUpper),
                                           scene.Entry(scene.regionComponent, OpsUpper)};

    const auto prepare = [&](OpsRecordingSink& sink) noexcept {
        sink.busyAfter = OpsClearComponents - 1;
        sink.busyWorld = &world;
        sink.busyTarget = scene.layers[OpsBase];
        sink.busyField = heightAlphaField;
    };

    OpsRecordingSink creating;
    prepare(creating);
    auto created = CreateTerrainEditLayer(
        world, scene.owner, ObjectTypeIdOf<TerrainStandardLayer>(), Name{}, settings, creating);
    REQUIRE(!created);
    CHECK(created.Error() == ErrorCode::Busy);
    REQUIRE(creating.busy.Cancel());
    CHECK(creating.entries.Size() == OpsClearComponents);
    CHECK(creating.destroys == 1);
    CHECK(!OpsNameTaken(world, scene.owner, "TerrainStandardLayer_0"));
    OpsCheckUnchanged(scene, order, OpsLayerCount, OpsLayerCount);
    for (usize index = 0; index < OpsClearComponents; ++index) {
        CHECK(OpsSameEntry(scene.Entry(components[index], OpsUpper), before[index]));
    }

    CHECK(scene.logs.ToolErrors() == 1);

    OpsRecordingSink deleting;
    prepare(deleting);
    auto deleted = DeleteTerrainEditLayer(world, scene.owner, upper, deleting);
    REQUIRE(!deleted);
    CHECK(deleted.Error() == ErrorCode::Busy);
    REQUIRE(deleting.busy.Cancel());
    CHECK(deleting.destroys == 0);
    OpsCheckUnchanged(scene, order, OpsLayerCount, OpsLayerCount);
    CHECK(scene.logs.ToolErrors() == 2);

    // 남은 Removed 기록을 되돌려도(항목이 이미 있다) 그대로다.
    OpsApplyEntries(world, deleting, true);
    for (usize index = 0; index < OpsClearComponents; ++index) {
        const OpsFoundEntry found = OpsEntryOf(world, components[index], upper);
        REQUIRE(found.found);
        CHECK(found.position == OpsUpper);
        CHECK(OpsSameEntry(found.data, before[index]));
    }

    CHECK(OpsEntryCount(world, scene.component) == OpsLayerCount);
    CHECK(scene.logs.ToolWarnings() == 0);
}

// 진행 중 InteractiveEdit가 있으면 Create·Delete는 아무것도 바꾸기 전에 Busy다(로그·기록·객체
// 없음).
TEST(Terrain_EditLayerOpsCreateDeleteBusy) {
    OpsScene scene;
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    TerrainSettings settings(TerrainAllocator());
    Array<Guid> order(TerrainAllocator());
    scene.Order(order);
    const Guid heightAlphaField = OpsLayerField("heightAlpha");
    REQUIRE(heightAlphaField != Guid{});
    const PathStep steps[] = {{heightAlphaField}};
    const ObjectHandle targets[] = {scene.layers[OpsUpper]};
    const EditItem items[] = {
        {PropertyPath{Span<const PathStep>(steps)}, EditChangeKind::Interactive}};
    auto edit =
        InteractiveEdit::Begin(world.Objects(), world.Access(), {targets, items, EditOrigin::Tool});
    REQUIRE(edit);

    OpsRecordingSink sink;
    auto created = CreateTerrainEditLayer(
        world, scene.owner, ObjectTypeIdOf<TerrainStandardLayer>(), Name{}, settings, sink);
    REQUIRE(!created);
    CHECK(created.Error() == ErrorCode::Busy);
    auto deleted = DeleteTerrainEditLayer(world, scene.owner, OpsLayerGuid(OpsUpper), sink);
    REQUIRE(!deleted);
    CHECK(deleted.Error() == ErrorCode::Busy);
    REQUIRE(edit.Value().Cancel());

    CHECK(sink.entries.IsEmpty());
    CHECK(sink.creates == 0);
    CHECK(sink.destroys == 0);
    OpsCheckUnchanged(scene, order, OpsLayerCount, 0);
    CHECK(scene.logs.ToolWarnings() == 0);
    CHECK(scene.logs.ToolErrors() == 0);
}

// 편집 소스가 없는 component, 그 layer 항목이 없는 component(불변식 위반), 이름 pool 없는
// Registry는 Error와 오류이고 아무것도 바꾸지 않는다.
TEST(Terrain_EditLayerOpsCreateDeleteBrokenSource) {
    TerrainSettings settings(TerrainAllocator());
    const TypeId standard = ObjectTypeIdOf<TerrainStandardLayer>();
    const Guid upper = OpsLayerGuid(OpsUpper);
    {
        OpsScene scene(OpsLayerCount, false, true);
        REQUIRE(scene.ready);
        World& world = scene.GetWorld();
        Array<Guid> order(TerrainAllocator());
        scene.Order(order);
        REQUIRE(world.With<TerrainComponent>(
            scene.regionComponent,
            [](TerrainComponent& value) noexcept { value.ResetEditData(); }));
        OpsRecordingSink sink;
        auto created = CreateTerrainEditLayer(world, scene.owner, standard, Name{}, settings, sink);
        REQUIRE(!created);
        CHECK(created.Error() == ErrorCode::InvalidArgument);
        // 묶음 열기의 component Error와 조작의 Error 둘이다.
        CHECK(scene.logs.ToolErrors() == 2);
        const uint32 errors = scene.logs.ToolErrors();
        auto deleted = DeleteTerrainEditLayer(world, scene.owner, upper, sink);
        REQUIRE(!deleted);
        CHECK(deleted.Error() == ErrorCode::InvalidArgument);
        CHECK(scene.logs.ToolErrors() == errors + 2);
        CHECK(sink.entries.IsEmpty());
        CHECK(sink.creates == 0);
        CHECK(sink.destroys == 0);
        Array<Guid> now(TerrainAllocator());
        scene.Order(now);
        CHECK(now.Size() == order.Size());
        CHECK(OpsEntryCount(world, scene.component) == OpsLayerCount);
        CHECK(!scene.HasMerge());
    }

    {
        OpsScene scene(OpsLayerCount, false, true);
        REQUIRE(scene.ready);
        World& world = scene.GetWorld();
        Array<Guid> order(TerrainAllocator());
        scene.Order(order);
        REQUIRE(world.With<TerrainComponent>(
            scene.regionComponent, [&](TerrainComponent& value) noexcept -> Result<void> {
                auto removed = value.EditData()->TryRemoveLayer(upper);
                return removed ? Result<void>::Success() : Result<void>::Failure(removed.Error());
            }));
        OpsRecordingSink sink;
        auto deleted = DeleteTerrainEditLayer(world, scene.owner, upper, sink);
        REQUIRE(!deleted);
        CHECK(scene.logs.ToolErrors() == 1);
        CHECK(sink.entries.IsEmpty());
        CHECK(sink.destroys == 0);
        OpsCheckUnchanged(scene, order, OpsLayerCount, OpsLayerCount - 1);
        CHECK(world.With<TerrainEditLayer>(scene.layers[OpsUpper],
                                           [](TerrainEditLayer&) noexcept {}));
    }

    {
        OpsScene scene(OpsLayerCount, false, false, false);
        REQUIRE(scene.ready);
        World& world = scene.GetWorld();
        Array<Guid> order(TerrainAllocator());
        scene.Order(order);
        OpsRecordingSink sink;
        auto created = CreateTerrainEditLayer(world, scene.owner, standard, Name{}, settings, sink);
        REQUIRE(!created);
        CHECK(created.Error() == ErrorCode::NotReady);
        CHECK(scene.logs.ToolErrors() == 1);
        CHECK(sink.creates == 0);
        OpsCheckUnchanged(scene, order, OpsLayerCount, 0);
    }
}

// 기록하지 않는 sink의 구조 함수: 만든 layer는 주인의 Inner이고, 지우면 Discard되어
// CollectInners·이름 찾기에서 빠진다(레벨 저장에 떼어 낸 layer가 남지 않는다).
TEST(Terrain_EditLayerOpsCreateDeleteDiscardSink) {
    OpsScene scene;
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    TerrainSettings settings(TerrainAllocator());
    TerrainDiscardChangeSink sink;
    auto created = CreateTerrainEditLayer(
        world, scene.owner, ObjectTypeIdOf<TerrainStandardLayer>(), Name{}, settings, sink);
    REQUIRE(created);
    const ObjectHandle layer = OpsFindLayer(world, scene.owner, created.Value());
    CHECK(OpsIsInner(world, scene.owner, layer));
    CHECK(OpsNameTaken(world, scene.owner, "TerrainStandardLayer_0"));

    REQUIRE(DeleteTerrainEditLayer(world, scene.owner, created.Value(), sink));
    CHECK(!OpsIsInner(world, scene.owner, layer));
    CHECK(!OpsNameTaken(world, scene.owner, "TerrainStandardLayer_0"));
    CHECK(!world.With<TerrainEditLayer>(layer, [](TerrainEditLayer&) noexcept {}));
    CHECK(OpsEntryCount(world, scene.component) == OpsLayerCount);
    CHECK(scene.TakeFullMerge());
    CHECK(scene.logs.ToolWarnings() == 0);
    CHECK(scene.logs.ToolErrors() == 0);
}

} // namespace rocks::test::terrain_edit_layer_ops::lifetime_tests_file
#endif
