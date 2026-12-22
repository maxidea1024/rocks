#include "CookedLevelTestSupport.h"
#include "LevelStreamingTestSupport.h"

#include <AssetCooker/CookConfig.h>
#include <AssetCooker/CookTargets.h>
#include <AssetCooker/EditorDependencyOpener.h>
#include <AssetNugget/NuggetKey.h>
#include <AssetRuntime/PackageReader.h>
#include <Base/InitializerList.h>
#include <Base/NumericLimits.h>
#include <Core/Memory/UniquePtr.h>
#include <LevelAssets/LevelAsset.generated.h>
#include <LevelAssets/StreamingCellLimits.h>
#include <LevelAssets/WorldLayerAsset.generated.h>
#include <LevelAssetsEditor/LevelCook.h>
#include <TargetProfiles/TargetProfile.h>
#include <World/Actor.generated.h>
#include <World/Level.generated.h>
#include <World/LevelScript.generated.h>
#include <World/WorldSettings.generated.h>
#include <WorldBody/WorldBody.h>
#include <WorldTestFixtures/CookedComponentFixture.generated.h>
#include <WorldTestFixtures/EditorOnlyFixture.generated.h>
#include <WorldTestFixtures/SaveFixture.generated.h>
#include <string.h>

// 스트리밍 레벨 쿠킹 시험이다(Docs/Design/WorldStreaming 3장·5.5절 WS3): Actor와 배치가 주 본문이나
// 셀 하나에 정확히 한 번 들고, 셀 자리·층·설정이 맞고, 셀의 에셋은 주 레벨의 Hard 의존이 아니고,
// 리플렉션 밖 데이터 행이 셀을 따라가고, 저장한 행이 본문과 다르면 CorruptData이고, 경고와 오류
// 진단이 맞고, 다시 쿠킹하면 같은 byte이며, 쿠킹이 에디터 객체를 바꾸지 않는다.
namespace rocks::level_streaming_cook_tests_file {

using namespace level_streaming_test;
using cooked_level_test::CookedBulkBytes;
using cooked_level_test::LoadCooked;
using cooked_level_test::LoadedCookedLevel;
using cooked_level_test::MakeLoadRegistry;
using cooked_level_test::WithCookedBody;
using world_fixture::CookedPayloadComponent;
using world_fixture::EditorMarkerActor;
using world_fixture::ReferenceProbeComponent;
using world_fixture::SaveActor;
using world_fixture::SaveComponent;

namespace {

// 시험 격자의 셀 크기(cm)다. 자리 x = 5100은 5번 칸이다.
constexpr int32 CellSize = 1000;
constexpr int32 FoliageCellSize = 2000;
constexpr int32 FoliagePriority = 3;
constexpr int32 NightPriority = 10;
constexpr uint64 MissingAssetId = 5498;
constexpr uint64 OtherLevelId = 5497;
constexpr uint64 NotesLayerId = 5496;
constexpr Guid OtherEntity{0x0e7e0000bb110000ull, 0x41};
constexpr Guid UnusedEntity{0x0e7e0000bb110000ull, 0x42};
constexpr Guid UnknownEntity{0x0e7e0000bb110000ull, 0x43};
constexpr uint8 CellPayload[] = {0x11, 0x12};
constexpr uint8 MainPayload[] = {0x21};

// 쿠킹 한 번의 결과다.
struct CellCook {
    explicit CellCook(Allocator& allocator) noexcept
        : sink(allocator), sidecar(allocator), warnings(allocator) {
    }

    uint32 Warnings(AssetDiagnosticCode code) const noexcept {
        uint32 count = 0;
        for (const CookDiagnostic& warning : warnings) {
            count += warning.warning && warning.code == code ? 1 : 0;
        }

        return count;
    }

    MemoryPackageSink sink;
    MemoryPackageSink sidecar;
    AssetDiagnostic failure;
    Array<CookDiagnostic> warnings;
};

struct CellCookOptions {
    // 거짓이면 본문이 패키지 안에 든다(서버 프로필).
    bool sidecar = true;
    CookBulkCodec codec = CookBulkCodec::None;
    // null이면 색인의 항목이다.
    const AssetIndexEntry* entry = nullptr;
    // null이면 쿠커를 더하지 않은 처리기다.
    const LevelCookProcessor* processor = nullptr;
};

Result<void> CookMain(DescriptorScene& scene, CellCook& out,
                      const CellCookOptions& options) noexcept {
    const EditorPackageInfo* info = scene.set.Find(FixedId(MainId));
    auto entry = scene.project.index.FindById(FixedId(MainId));
    TargetProfile profile(scene.env.allocator);
    if (info == nullptr || !entry || !profile.id.TryAssign("Windows")) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    profile.bulkCodec = options.codec;
    uint64 opens = 0;
    EditorDependencyOpener opener(scene.set, opens);
    LevelCookProcessor plain(scene.env.allocator);
    CookContext context;
    context.allocator = &scene.env.allocator;
    context.registry = &scene.set.Registry();
    context.access = scene.set.Registry().OwnerAccess();
    context.package = info->package;
    context.entry = options.entry != nullptr ? options.entry : entry.Value();
    context.index = &scene.project.index;
    context.hooks = &scene.hooks;
    context.profile = &profile;
    context.cookerVersion = 1;
    context.bulkSource = info->store;
    context.sink = &out.sink;
    context.sidecar = options.sidecar ? &out.sidecar : nullptr;
    context.failure = &out.failure;
    context.dependencies = &opener;
    context.warnings = &out.warnings;
    const LevelCookProcessor& processor = options.processor != nullptr ? *options.processor : plain;
    return processor.Cook(context);
}

// 본문 하나에 든 것이다.
struct CellBody {
    explicit CellBody(Allocator& allocator) noexcept : actors(allocator), placements(allocator) {
    }

    bool HasActor(const Guid& entity) const noexcept {
        for (const Guid& actor : actors) {
            if (actor == entity) {
                return true;
            }
        }

        return false;
    }

    // Actor의 entity다(actors 순).
    Array<Guid> actors;
    // SavePlacement 배치의 인스턴스 Guid다.
    Array<Guid> placements;
    bool settings = false;
    bool script = false;
};

// 쿠킹한 본문을 새 Registry로 읽는다.
bool ReadBody(AssetEnv& env, Span<const uint8> bytes, const WorldBodyTables& tables,
              CellBody& out) noexcept {
    return WithCookedBody(
        env, bytes, tables, [&](ObjectRegistry& registry, const Level& level) noexcept {
            bool read = true;
            out.script = !level.LevelScriptActor().IsNull();
            for (const ObjectHandle handle : level.Actors()) {
                const Actor* actor = Pointer<Actor>(registry, handle);
                auto type = registry.AcquireType(registry.OwnerAccess(), handle);
                read = read && actor != nullptr && type &&
                       out.actors.TryPushBack(actor->GetEntityGuid());
                out.settings =
                    out.settings || (type && type.Value().IsA(ObjectTypeIdOf<WorldSettings>()));
            }

            for (const InstancedStruct<>& element : level.Placements()) {
                const SavePlacement* placement = element.Get<SavePlacement>();
                read =
                    read && placement != nullptr && out.placements.TryPushBack(placement->instance);
            }

            return read;
        });
}

// 쿠킹한 패키지를 다시 읽은 레벨이다.
struct CookedStreamingLevel {
    CookedStreamingLevel(DescriptorScene& scene, const CellCook& cooked, uint64 serial) noexcept
        : env(scene.env), cook(cooked), registry(MakeLoadRegistry(scene.env, serial)) {
        if (registry.Get() != nullptr && LoadCooked(env, *registry, cook.sink.Bytes(), loaded)) {
            asset = Pointer<LevelAsset>(*registry, loaded.asset);
        }
    }

    // 자리와 층 수가 같은 셀이다(없으면 null).
    const StreamingCellRecord* Cell(uint16 grid, bool spatial, int64 x, int64 y,
                                    usize layers) const noexcept {
        if (asset == nullptr) {
            return nullptr;
        }

        for (const StreamingCellRecord& cell : asset->streamingCells) {
            if (cell.grid == grid && cell.spatial == spatial && cell.x == x && cell.y == y &&
                cell.layers.Size() == layers) {
                return &cell;
            }
        }

        return nullptr;
    }

    bool Body(const StreamingCellRecord& cell, CellBody& out) noexcept {
        return Read(cell.body, cell.bodyCodec, cell.bodyRawBytes,
                    WorldBodyTables{cell.bodyTypes.View(), cell.bodySubobjects.View()}, out);
    }

    bool MainBody(CellBody& out) noexcept {
        return asset != nullptr &&
               Read(asset->body, asset->bodyCodec, asset->bodyRawBytes,
                    WorldBodyTables{asset->bodyTypes.View(), asset->bodySubobjects.View()}, out);
    }

    // entity가 든 본문 수다. 읽지 못하면 최댓값이다.
    uint32 BodiesWith(const Guid& entity) noexcept {
        uint32 count = 0;
        CellBody main(env.allocator);
        if (!MainBody(main)) {
            return NumericLimits<uint32>::Max();
        }

        count += main.HasActor(entity) ? 1 : 0;
        for (const StreamingCellRecord& cell : asset->streamingCells) {
            CellBody body(env.allocator);
            if (!Body(cell, body)) {
                return NumericLimits<uint32>::Max();
            }

            count += body.HasActor(entity) ? 1 : 0;
        }

        return count;
    }

    // 마지막에 읽은 본문이 패키지 안에 있었는지다.
    bool inPackage = false;
    AssetEnv& env;
    const CellCook& cook;
    UniquePtr<ObjectRegistry> registry;
    LoadedCookedLevel loaded;
    const LevelAsset* asset = nullptr;

private:
    bool Read(const BulkDataRef& data, WorldBodyCodec codec, uint64 rawBytes,
              const WorldBodyTables& tables, CellBody& out) noexcept {
        Array<uint8> bytes(env.allocator);
        return CookedBulkBytes(env, *registry, loaded, cook.sink.Bytes(), cook.sidecar.Bytes(),
                               data, codec, rawBytes, bytes, inPackage) &&
               ReadBody(env, bytes.View(), tables, out);
    }
};

// 시험 격자로 스트리밍을 켠다.
bool EnableStreaming(DescriptorScene& scene) noexcept {
    return scene.Settings([](WorldStreamingSettings& value) noexcept {
        value.enabled = true;
        value.mainGrid.cellSize = CellSize;
    });
}

// 맵 층 목록 끝에 층을 더한다.
bool AddMapLayer(DescriptorScene& scene, uint64 layer, int32 priority) noexcept {
    bool added = false;
    return scene.Settings([&](WorldStreamingSettings& value) noexcept {
        WorldLayerEntry entry(scene.env.allocator);
        entry.priority = priority;
        added = entry.layer.TryAssign(FixedId(layer), "").IsOk() &&
                value.layers.TryPushBack(Move(entry)).IsOk();
    }) && added;
}

// location에 점 하나인 T Actor다.
template <class T>
ObjectHandle PointActor(DescriptorScene& scene, const Vec3d& location) noexcept {
    const ObjectHandle actor = scene.Spawn<T>();
    return !actor.IsNull() && !scene.AddScene<SaveComponent>(actor, location, true).IsNull()
               ? actor
               : ObjectHandle{};
}

bool SetSpatial(DescriptorScene& scene, ObjectHandle actor, bool spatial) noexcept {
    return Done(scene.world->With<Actor>(
        actor, [&](Actor& value) noexcept { return value.SetSpatiallyLoaded(spatial).IsOk(); }));
}

// from에 참조 Component를 더해 to를 강한 참조로 가리킨다.
bool LinkStrong(DescriptorScene& scene, ObjectHandle from, ObjectHandle to) noexcept {
    World& world = *scene.world;
    auto probe = world.AddComponent<ReferenceProbeComponent>(from);
    return probe && Done(world.With<ReferenceProbeComponent>(
                        probe.Value(), [&](ReferenceProbeComponent& value) noexcept {
                            return world.Objects()
                                .SetReference(world.Access(), probe.Value(), value.strong, to)
                                .IsOk();
                        }));
}

// 열린 LevelAsset을 바로 고친다(저장하지 않는다 — 쿠킹은 이 객체를 읽는다).
LevelAsset* EditAsset(DescriptorScene& scene) noexcept {
    auto borrowed = scene.set.Registry().ResolveForWrite<LevelAsset>(
        scene.set.Access(), RepresentativeOf(scene.set, MainId));
    if (!borrowed) {
        return nullptr;
    }

    auto value = borrowed.Value().Get();
    return value ? value.Value() : nullptr;
}

StreamingActorDescriptor* EditRow(LevelAsset& level, const Guid& entity) noexcept {
    for (StreamingActorDescriptor& row : level.streamingDescriptors) {
        if (row.entity == entity) {
            return &row;
        }
    }

    return nullptr;
}

bool RemoveRow(LevelAsset& level, const Guid& entity) noexcept {
    for (usize index = 0; index < level.streamingDescriptors.Size(); ++index) {
        if (level.streamingDescriptors[index].entity == entity) {
            return level.streamingDescriptors.TryRemoveAt(index, 1).IsOk();
        }
    }

    return false;
}

// edit로 고친 행으로 쿠킹하면 낡은 저장 오류인지 본다. 끝나면 행을 되돌린다.
template <class Edit>
bool CookIsStale(DescriptorScene& scene, Edit&& edit) noexcept {
    LevelAsset* level = EditAsset(scene);
    Array<StreamingActorDescriptor> kept(scene.env.allocator);
    if (level == nullptr || !CopyStreamingDescriptors(level->streamingDescriptors.View(), kept)) {
        return false;
    }

    const bool streaming = level->streaming;
    if (!edit(*level)) {
        return false;
    }

    CellCook cooked(scene.env.allocator);
    auto result = CookMain(scene, cooked, {});
    level = EditAsset(scene);
    level->streaming = streaming;
    level->streamingDescriptors = Move(kept);
    return result.Error() == ErrorCode::CorruptData &&
           cooked.failure.code == AssetDiagnosticCode::StreamingDescriptorsStale &&
           cooked.failure.asset == FixedId(MainId) && level->streamingCells.IsEmpty();
}

bool HasDependency(const PackageContents& contents, uint64 asset,
                   PackageDependencyKind kind) noexcept {
    for (const PackageDependencyEntry& entry : contents.dependencies) {
        if (entry.asset == FixedId(asset) && entry.kind == kind) {
            return true;
        }
    }

    return false;
}

bool SameBytes(Span<const uint8> left, Span<const uint8> right) noexcept {
    return left.Size() == right.Size() &&
           (left.Size() == 0 || memcmp(left.Data(), right.Data(), left.Size()) == 0);
}

// 쿠킹 byte가 에디터 byte에서 판 byte를 뺀 payload인 쿠커다.
class CellPayloadCooker final : public LevelComponentDataCooker {
public:
    Result<void> WriteLevelKey(NuggetKeyWriter& writer, const AssetIndexEntry&,
                               const AssetIndex&) const noexcept override {
        writer.WriteU32(1);
        return Result<void>::Success();
    }

    Result<void> WriteComponentKey(NuggetKeyWriter& writer,
                                   const LevelComponentCookInput& input) const noexcept override {
        writer.WriteU32(static_cast<uint32>(input.row->bytes.Size()));
        return Result<void>::Success();
    }

    Result<void> CookComponent(CookContext&, const LevelComponentCookInput& input,
                               Array<uint8>& out) const noexcept override {
        const Span<const uint8> bytes = input.row->bytes;
        return bytes.Size() <= 1 ? Result<void>::Success()
                                 : out.TryAppend(bytes.Slice(1, bytes.Size() - 1));
    }
};

bool AddPayload(DescriptorScene& scene, ObjectHandle actor, Span<const uint8> payload) noexcept {
    auto component = scene.world->AddComponent<CookedPayloadComponent>(actor);
    return component && Done(scene.world->With<CookedPayloadComponent>(
                            component.Value(), [&](CookedPayloadComponent& value) noexcept {
                                return value.payload.TryAppend(payload).IsOk();
                            }));
}

} // namespace

// 자리·층·격자·공간 여부마다의 셀이고, 모든 저장 Actor와 배치가 본문 하나에 한 번 든다. 셀에는
// WorldSettings와 레벨 스크립트가 없다. 셀 칸은 계획과 설정의 값이다. 에디터 객체는 그대로다.
TEST(LevelStreamingCook_SplitsActorsIntoCells) {
    DescriptorScene scene("level-streaming-cook");
    REQUIRE(scene.ready);
    World& world = *scene.world;
    auto foliage = scene.env.names.TryIntern("Foliage");
    REQUIRE(foliage);
    REQUIRE(scene.Settings([&](WorldStreamingSettings& value) noexcept {
        value.enabled = true;
        value.mainGrid.cellSize = CellSize;
        StreamingGrid grid;
        grid.name = foliage.Value();
        grid.cellSize = FoliageCellSize;
        grid.priority = FoliagePriority;
        grid.blockOnSlowStreaming = true;
        grid.clientOnlyVisible = true;
        CHECK(value.additionalGrids.TryPushBack(grid));
    }));
    REQUIRE(AddMapLayer(scene, NightId, NightPriority));

    const ObjectHandle nearby = PointActor<SaveActor>(scene, Vec3d(100.0, 100.0, 0.0));
    const ObjectHandle holder = PointActor<Actor>(scene, Vec3d(300.0, 100.0, 0.0));
    const ObjectHandle held = PointActor<Actor>(scene, Vec3d(700.0, 100.0, 50.0));
    const ObjectHandle distant = PointActor<Actor>(scene, Vec3d(5100.0, 200.0, 0.0));
    const ObjectHandle negative = PointActor<Actor>(scene, Vec3d(-100.0, -100.0, 0.0));
    const ObjectHandle night = PointActor<Actor>(scene, Vec3d(100.0, 100.0, 0.0));
    const ObjectHandle grass = PointActor<Actor>(scene, Vec3d(5100.0, 0.0, 0.0));
    const ObjectHandle dungeon = PointActor<Actor>(scene, Vec3d(100.0, 100.0, 0.0));
    const ObjectHandle rootless = scene.Spawn<Actor>();
    const ObjectHandle marker = PointActor<EditorMarkerActor>(scene, Vec3d(100.0, 0.0, 0.0));
    REQUIRE(!nearby.IsNull() && !holder.IsNull() && !held.IsNull() && !distant.IsNull() &&
            !negative.IsNull() && !night.IsNull() && !grass.IsNull() && !dungeon.IsNull() &&
            !rootless.IsNull() && !marker.IsNull());
    REQUIRE(LinkStrong(scene, holder, held));
    const uint64 layers[] = {NightId};
    REQUIRE(SetLayers(scene, night, layers));
    REQUIRE(SetLayers(scene, dungeon, layers));
    REQUIRE(SetSpatial(scene, dungeon, false));
    REQUIRE(world.With<Actor>(
        grass, [&](Actor& value) noexcept { CHECK(value.SetRuntimeGrid(foliage.Value())); }));
    auto script = world.SetLevelScript(scene.level, ClassRef<LevelScript>::Of<LevelScript>());
    REQUIRE(script);
    Array<InstancedStruct<>> placements(scene.env.allocator);
    for (const Guid& instance : {PlacedInstance, Guid{}}) {
        InstancedStruct<> element;
        REQUIRE(element.Emplace<SavePlacement>(scene.env.types, scene.env.allocator));
        element.Get<SavePlacement>()->instance = instance;
        REQUIRE(placements.TryPushBack(Move(element)));
    }

    REQUIRE(world.SetLevelPlacements(scene.level, Move(placements)));
    REQUIRE(scene.Save());

    // 펼친 Actor가 없는 배치는 자리를 모르는 행이다. 펼친 배치처럼 자리를 준다.
    LevelAsset* editor = EditAsset(scene);
    REQUIRE(editor != nullptr);
    StreamingActorDescriptor* placedRow = EditRow(*editor, PlacedInstance);
    REQUIRE(placedRow != nullptr);
    placedRow->spatiallyLoaded = true;
    placedRow->boundsMin = Vec3d(9100.0, 100.0, 0.0);
    placedRow->boundsMax = Vec3d(9200.0, 200.0, 10.0);
    const usize editorRows = editor->streamingDescriptors.Size();
    const BulkDataRef editorBody = editor->body;
    const uint32 editorActors = editor->actorCount;

    CellCook cooked(scene.env.allocator);
    REQUIRE(CookMain(scene, cooked, {}));
    CHECK(cooked.failure.code == AssetDiagnosticCode::None);
    CHECK(cooked.warnings.IsEmpty());
    editor = EditAsset(scene);
    REQUIRE(editor != nullptr);
    CHECK(editor->streamingCells.IsEmpty() && editor->body == editorBody &&
          editor->streamingDescriptors.Size() == editorRows && editor->actorCount == editorActors &&
          editor->streaming);

    CookedStreamingLevel level(scene, cooked, 1);
    REQUIRE(level.asset != nullptr);
    CHECK(level.asset->streaming);
    CHECK(level.asset->streamingDescriptors.IsEmpty());
    REQUIRE(level.asset->streamingCells.Size() == 7);

    // 표의 순서: 주 격자의 공간 셀(칸·층 순), 주 격자의 공간 밖 셀, 다음 격자다.
    const Array<StreamingCellRecord>& cells = level.asset->streamingCells;
    const struct {
        uint16 grid;
        bool spatial;
        int64 x;
        int64 y;
        usize layers;
    } order[] = {{0, true, -1, -1, 0}, {0, true, 0, 0, 0},  {0, true, 0, 0, 1}, {0, true, 5, 0, 0},
                 {0, true, 9, 0, 0},   {0, false, 0, 0, 1}, {1, true, 2, 0, 0}};
    for (usize index = 0; index < cells.Size(); ++index) {
        const StreamingCellRecord& cell = cells[index];
        CHECK(cell.grid == order[index].grid && cell.spatial == order[index].spatial &&
              cell.x == order[index].x && cell.y == order[index].y && cell.z == 0 &&
              cell.layers.Size() == order[index].layers);
        CHECK(!cell.name.IsEmpty() && !cell.hlod);
        CHECK(cell.hierarchyLevel == (cell.spatial ? 0 : NonSpatialHierarchyLevel));
        CHECK(cell.bodyCodec == WorldBodyCodec::None && cell.bodyRawBytes == 0);
    }

    CellBody main(scene.env.allocator);
    REQUIRE(level.MainBody(main));
    CHECK(main.settings && main.script);
    CHECK(main.actors.Size() == 3 && level.asset->actorCount == 3);
    CHECK(main.HasActor(world.GetEntityId(rootless)) &&
          main.HasActor(world.GetEntityId(script.Value())));
    // 인스턴스 Guid가 없는 배치는 주 본문에 남는다.
    CHECK(main.placements.Size() == 1 && main.placements[0] == Guid{});

    const struct {
        usize cell;
        ObjectHandle actor;
    } expected[] = {{0, negative}, {1, nearby},  {1, holder},  {1, held},
                    {2, night},    {3, distant}, {5, dungeon}, {6, grass}};
    uint32 cellActors = 0;
    for (usize index = 0; index < cells.Size(); ++index) {
        CellBody body(scene.env.allocator);
        REQUIRE(level.Body(cells[index], body));
        CHECK(!body.settings && !body.script);
        CHECK(body.actors.Size() == cells[index].actorCount);
        CHECK(cells[index].objectCount > cells[index].actorCount);
        CHECK(body.placements.Size() == (index == 4 ? 1 : 0));
        cellActors += cells[index].actorCount;
        for (const auto& row : expected) {
            CHECK(body.HasActor(world.GetEntityId(row.actor)) == (row.cell == index));
        }
    }

    // EditorOnly Actor는 어느 본문에도 없다.
    CHECK(cellActors == 8);
    CHECK(level.BodiesWith(world.GetEntityId(marker)) == 0);
    CHECK(level.BodiesWith(world.GetEntityId(rootless)) == 1);

    // 칸 상자와 내용 상자다.
    CHECK(cells[3].cellMin.x == 5000.0 && cells[3].cellMax.x == 6000.0 &&
          cells[3].cellMin.y == 0.0 && cells[3].cellMax.y == 1000.0);
    CHECK(cells[3].contentMin == Vec3d(5100.0, 200.0, 0.0) &&
          cells[3].contentMax == Vec3d(5100.0, 200.0, 0.0));
    CHECK(cells[1].contentMin == Vec3d(100.0, 100.0, 0.0) &&
          cells[1].contentMax == Vec3d(700.0, 100.0, 50.0));
    CHECK(cells[4].contentMin.x == 9100.0 && cells[4].contentMax.x == 9200.0);
    CHECK(cells[5].cellMin == cells[5].contentMin && cells[5].cellMax == cells[5].contentMax);

    // 격자와 층의 값이다.
    CHECK(cells[1].priority == 0 && !cells[1].blockOnSlowStreaming && !cells[1].clientOnlyVisible);
    CHECK(cells[2].priority == NightPriority && cells[2].layers[0] == 0);
    CHECK(cells[6].priority == FoliagePriority && cells[6].blockOnSlowStreaming &&
          cells[6].clientOnlyVisible);
}

// 셀만 쓰는 에셋도 레벨의 저장 의존(Hard)을 따라 쿠킹 대상이 된다(cookSoftReferences와 무관하다).
TEST(LevelStreamingCook_CellAssetsAreCookTargets) {
    DescriptorScene scene("level-streaming-cook-targets");
    REQUIRE(scene.ready);
    REQUIRE(EnableStreaming(scene));
    const ObjectHandle streamed = PointActor<SaveActor>(scene, Vec3d(100.0, 0.0, 0.0));
    REQUIRE(!streamed.IsNull());
    REQUIRE(Done(scene.world->With<SaveActor>(streamed, [](SaveActor& value) noexcept {
        return value.asset.TryAssign(FixedId(BaseId), "").IsOk();
    })));
    REQUIRE(scene.Save());

    // 정말 셀만 쓴다.
    CellCook cooked(scene.env.allocator);
    REQUIRE(CookMain(scene, cooked, {}));
    CookedStreamingLevel level(scene, cooked, 25);
    REQUIRE(level.asset != nullptr);
    REQUIRE(level.asset->assetReferences.IsEmpty() && level.asset->streamingCells.Size() == 1 &&
            level.asset->streamingCells[0].assets.Size() == 1);

    CookSettings settings(scene.env.allocator);
    EngineContentSettings engineContent(scene.env.allocator);
    String map(scene.env.allocator);
    REQUIRE(map.TryAssign("/Game/Maps/Main") && settings.alwaysCook.TryPushBack(Move(map)));
    REQUIRE(!settings.cookSoftReferences);
    TargetProfile profile(scene.env.allocator);
    REQUIRE(profile.id.TryAssign("Windows"));
    LevelCookProcessor processor(scene.env.allocator);
    DefaultCookProcessor fallback;
    CookProcessorTable table(scene.env.allocator, scene.env.types, fallback);
    REQUIRE(RegisterLevelCookProcessor(&processor, table));
    CookTargetRequest request;
    request.index = &scene.project.index;
    request.types = &scene.env.types;
    request.settings = &settings;
    request.engineContent = &engineContent;
    request.processors = &table;
    request.profile = &profile;
    CookTargetSet targets(scene.env.allocator);
    REQUIRE(ComputeCookTargets(scene.env.allocator, request, targets));
    CHECK(!targets.HasErrors());
    bool base = false;
    for (const CookTarget& target : targets.targets) {
        base = base || target.id == FixedId(BaseId);
    }

    CHECK(base);
}

// 셀 나누기가 읽는 층 에셋이 바뀌거나 지워지면 레벨의 쿠킹 키가 바뀐다. 레벨이 쓰지 않는 층은
// 키와 무관하다.
TEST(LevelStreamingCook_KeyFollowsLayerAssets) {
    DescriptorScene scene("level-streaming-cook-layer-key");
    REQUIRE(scene.ready);
    REQUIRE(EnableStreaming(scene));
    REQUIRE(AddMapLayer(scene, NightId, 0));
    REQUIRE(scene.Save());
    LevelCookProcessor processor(scene.env.allocator);
    DefaultCookProcessor fallback;
    CookProcessorTable table(scene.env.allocator, scene.env.types, fallback);
    REQUIRE(RegisterLevelCookProcessor(&processor, table));
    const auto derive = [&](ContentHash& out) noexcept {
        auto entry = scene.project.index.FindById(FixedId(MainId));
        NuggetKeyWriter writer;
        if (!entry || !processor.WriteDerivedKey(writer, *entry.Value(), scene.project.index)) {
            return false;
        }

        auto key = writer.Finish();
        if (!key) {
            return false;
        }

        out = key.Value();
        return true;
    };
    ContentHash first{};
    ContentHash same{};
    REQUIRE(derive(first) && derive(same));
    CHECK(first == same);

    REQUIRE(scene.SaveLayerType(RainId, WorldLayerType::Editor));
    ContentHash unrelated{};
    REQUIRE(derive(unrelated));
    CHECK(unrelated == first);

    REQUIRE(scene.SaveLayerType(NightId, WorldLayerType::Editor));
    ContentHash edited{};
    REQUIRE(derive(edited));
    CHECK(edited != first);

    scene.project.files.Remove("Layers/Night.rasset");
    REQUIRE(scene.project.Rebuild());
    REQUIRE(scene.project.index.FindById(FixedId(NightId)).Error() == ErrorCode::NotFound);
    ContentHash deleted{};
    REQUIRE(derive(deleted));
    CHECK(deleted != first && deleted != edited);
}

// 배치마다(sidecar·sidecar Zstd·패키지 안) 셀 본문을 읽을 수 있고 다시 쿠킹하면 같은 byte다.
TEST(LevelStreamingCook_ProfilesAndDeterminism) {
    DescriptorScene scene("level-streaming-cook-profiles");
    REQUIRE(scene.ready);
    REQUIRE(EnableStreaming(scene));
    ObjectHandle actors[4];
    for (usize index = 0; index < 4; ++index) {
        actors[index] =
            PointActor<Actor>(scene, Vec3d(100.0 + 1000.0 * static_cast<double>(index), 0.0, 0.0));
        REQUIRE(!actors[index].IsNull());
    }

    REQUIRE(scene.Save());
    CellCookOptions options[3];
    options[1].codec = CookBulkCodec::Zstd;
    options[2].sidecar = false;
    uint64 serial = 10;
    for (const CellCookOptions& option : options) {
        CellCook first(scene.env.allocator);
        CellCook second(scene.env.allocator);
        REQUIRE(CookMain(scene, first, option));
        REQUIRE(CookMain(scene, second, option));
        CHECK(SameBytes(first.sink.Bytes(), second.sink.Bytes()));
        CHECK(SameBytes(first.sidecar.Bytes(), second.sidecar.Bytes()));
        CHECK(first.sidecar.Bytes().IsEmpty() == !option.sidecar);

        CookedStreamingLevel level(scene, first, serial++);
        REQUIRE(level.asset != nullptr);
        REQUIRE(level.asset->streamingCells.Size() == 4);
        const bool packed = option.codec == CookBulkCodec::Zstd;
        for (usize index = 0; index < 4; ++index) {
            const StreamingCellRecord& cell = level.asset->streamingCells[index];
            CellBody body(scene.env.allocator);
            REQUIRE(level.Body(cell, body));
            CHECK(level.inPackage == !option.sidecar);
            CHECK(cell.bodyCodec == (packed ? WorldBodyCodec::Zstd : WorldBodyCodec::None));
            CHECK((cell.bodyRawBytes != 0) == packed);
            CHECK(body.actors.Size() == 1 &&
                  body.HasActor(scene.world->GetEntityId(actors[index])));
        }
    }
}

// 셀만 쓰는 에셋은 셀 목록과 Soft 의존에만 있고, 주 본문도 쓰면 Hard 의존이 된다. 색인에 없는
// 에셋은 여러 셀이 써도 경고 하나다. 저장한 의존 표에 없는 에셋을 셀이 쓰면 실패한다.
TEST(LevelStreamingCook_CellAssetsAreSoft) {
    DescriptorScene scene("level-streaming-cook-assets");
    REQUIRE(scene.ready);
    REQUIRE(EnableStreaming(scene));
    const auto assign = [&](ObjectHandle actor, uint64 asset) noexcept {
        return Done(scene.world->With<SaveActor>(actor, [&](SaveActor& value) noexcept {
            return value.asset.TryAssign(FixedId(asset), "").IsOk();
        }));
    };
    const ObjectHandle first = PointActor<SaveActor>(scene, Vec3d(100.0, 0.0, 0.0));
    const ObjectHandle second = PointActor<SaveActor>(scene, Vec3d(1100.0, 0.0, 0.0));
    const ObjectHandle lost = PointActor<SaveActor>(scene, Vec3d(2100.0, 0.0, 0.0));
    const ObjectHandle lostToo = PointActor<SaveActor>(scene, Vec3d(3100.0, 0.0, 0.0));
    REQUIRE(assign(first, BaseId) && assign(second, BaseId) && assign(lost, MissingAssetId) &&
            assign(lostToo, MissingAssetId));
    REQUIRE(scene.Save());
    {
        CellCook cooked(scene.env.allocator);
        REQUIRE(CookMain(scene, cooked, {}));
        REQUIRE(cooked.warnings.Size() == 1);
        CHECK(cooked.warnings[0].code == AssetDiagnosticCode::MissingDependency &&
              cooked.warnings[0].related == FixedId(MissingAssetId));
        auto contents = ReadPackage(scene.env.allocator, cooked.sink.Bytes(), {});
        REQUIRE(contents);
        CHECK(!HasDependency(contents.Value(), BaseId, PackageDependencyKind::Hard));
        CHECK(HasDependency(contents.Value(), BaseId, PackageDependencyKind::Soft));
        CHECK(contents.Value().imports.IsEmpty());
        CookedStreamingLevel level(scene, cooked, 20);
        REQUIRE(level.asset != nullptr);
        CHECK(level.asset->softReferences.IsEmpty());
        for (const int64 x : {0, 1, 2, 3}) {
            const StreamingCellRecord* cell = level.Cell(0, true, x, 0, 0);
            REQUIRE(cell != nullptr);
            const usize expected = x < 2 ? 1 : 0;
            REQUIRE(cell->assets.Size() == expected);
            CHECK(expected == 0 || cell->assets[0].asset == FixedId(BaseId));
            CHECK(cell->softReferences.IsEmpty());
        }
    }

    // 색인의 저장 의존이 비면(낡은 색인) 셀의 에셋을 쿠킹 대상에 넣을 수 없다.
    {
        AssetIndexEntry stale(scene.env.allocator);
        stale.id = FixedId(MainId);
        CellCookOptions options;
        options.entry = &stale;
        CellCook cooked(scene.env.allocator);
        CHECK(CookMain(scene, cooked, options).Error() == ErrorCode::NotFound);
        CHECK(cooked.failure.code == AssetDiagnosticCode::MissingDependency &&
              cooked.failure.related == FixedId(BaseId));
    }

    // 늘 읽는 Actor도 쓰면 주 레벨의 Hard 의존이다.
    const ObjectHandle always = scene.Spawn<SaveActor>();
    REQUIRE(assign(always, BaseId));
    REQUIRE(scene.Save());
    CellCook cooked(scene.env.allocator);
    REQUIRE(CookMain(scene, cooked, {}));
    auto contents = ReadPackage(scene.env.allocator, cooked.sink.Bytes(), {});
    REQUIRE(contents);
    CHECK(HasDependency(contents.Value(), BaseId, PackageDependencyKind::Hard));
    CookedStreamingLevel level(scene, cooked, 21);
    REQUIRE(level.asset != nullptr);
    const StreamingCellRecord* cell = level.Cell(0, true, 0, 0, 0);
    REQUIRE(cell != nullptr);
    CHECK(cell->assets.Size() == 1);
}

// 리플렉션 밖 데이터 행은 Actor의 셀로 가고, 다른 레벨 행은 셀만 써도 주 레벨 표에 남는다.
TEST(LevelStreamingCook_MovesRowsWithActors) {
    DescriptorScene scene("level-streaming-cook-rows");
    REQUIRE(scene.ready);
    REQUIRE(EnableStreaming(scene));
    const ObjectHandle streamed = PointActor<SaveActor>(scene, Vec3d(100.0, 0.0, 0.0));
    const ObjectHandle always = scene.Spawn<Actor>();
    REQUIRE(!streamed.IsNull() && !always.IsNull());
    REQUIRE(AddPayload(scene, streamed, CellPayload));
    REQUIRE(AddPayload(scene, always, MainPayload));
    REQUIRE(scene.world->With<SaveActor>(
        streamed, [](SaveActor& value) noexcept { value.target.entity = OtherEntity; }));
    REQUIRE(scene.Save());
    LevelAsset* editor = EditAsset(scene);
    REQUIRE(editor != nullptr);
    REQUIRE(editor->componentData.Size() == 2);
    editor->entityLevels.Clear();
    for (const Guid& entity : {OtherEntity, UnusedEntity}) {
        LevelEntityLevel row(scene.env.allocator);
        row.entity = entity;
        REQUIRE(row.level.TryAssign(FixedId(OtherLevelId), ""));
        REQUIRE(editor->entityLevels.TryPushBack(Move(row)));
    }

    const CellPayloadCooker cooker;
    LevelCookProcessor processor(scene.env.allocator);
    DefaultCookProcessor fallback;
    CookProcessorTable table(scene.env.allocator, scene.env.types, fallback);
    REQUIRE(RegisterLevelCookProcessor(&processor, table));
    REQUIRE(processor.AddComponentDataCooker(GeneratedType<CookedPayloadComponent>::Id(), cooker));
    CellCookOptions options;
    options.processor = &processor;
    CellCook cooked(scene.env.allocator);
    REQUIRE(CookMain(scene, cooked, options));
    CookedStreamingLevel level(scene, cooked, 30);
    REQUIRE(level.asset != nullptr);
    REQUIRE(level.asset->streamingCells.Size() == 1);
    const StreamingCellRecord& cell = level.asset->streamingCells[0];
    REQUIRE(level.asset->componentData.Size() == 1 && cell.componentData.Size() == 1);
    CHECK(level.asset->componentData[0].entity == scene.world->GetEntityId(always));
    CHECK(cell.componentData[0].entity == scene.world->GetEntityId(streamed));
    const auto bytesAre = [&](const LevelComponentData& row, Span<const uint8> expected) noexcept {
        Array<uint8> bytes(scene.env.allocator);
        bool inPackage = false;
        return CookedBulkBytes(scene.env, *level.registry, level.loaded, cooked.sink.Bytes(),
                               cooked.sidecar.Bytes(), row.data, row.codec, row.rawBytes, bytes,
                               inPackage) &&
               SameBytes(bytes.View(), expected);
    };
    CHECK(bytesAre(cell.componentData[0], CellPayload));
    CHECK(bytesAre(level.asset->componentData[0], MainPayload));
    REQUIRE(level.asset->entityLevels.Size() == 1);
    CHECK(level.asset->entityLevels[0].entity == OtherEntity);

    // 에디터 행은 그대로다.
    editor = EditAsset(scene);
    REQUIRE(editor != nullptr);
    CHECK(editor->componentData.Size() == 2 && editor->entityLevels.Size() == 2);
}

// 저장한 행이 본문과 다르면 어느 칸이든 CorruptData와 StreamingDescriptorsStale이다. 되돌리면
// 쿠킹한다.
TEST(LevelStreamingCook_RefusesStaleDescriptors) {
    DescriptorScene scene("level-streaming-cook-stale");
    REQUIRE(scene.ready);
    REQUIRE(EnableStreaming(scene));
    REQUIRE(AddMapLayer(scene, NightId, 0));
    const ObjectHandle holder = PointActor<Actor>(scene, Vec3d(100.0, 0.0, 0.0));
    const ObjectHandle held = PointActor<Actor>(scene, Vec3d(200.0, 0.0, 0.0));
    REQUIRE(!holder.IsNull() && !held.IsNull());
    REQUIRE(LinkStrong(scene, holder, held));
    auto script =
        scene.world->SetLevelScript(scene.level, ClassRef<LevelScript>::Of<LevelScript>());
    REQUIRE(script);
    Array<InstancedStruct<>> placements(scene.env.allocator);
    InstancedStruct<> element;
    REQUIRE(element.Emplace<SavePlacement>(scene.env.types, scene.env.allocator));
    element.Get<SavePlacement>()->instance = PlacedInstance;
    REQUIRE(placements.TryPushBack(Move(element)));
    REQUIRE(scene.world->SetLevelPlacements(scene.level, Move(placements)));
    REQUIRE(scene.Save());
    const Guid holderEntity = scene.world->GetEntityId(holder);
    const Guid scriptEntity = scene.world->GetEntityId(script.Value());
    const Guid settingsEntity =
        scene.world->GetEntityId(scene.world->LevelWorldSettings(scene.level));

    // 설정과 표시가 다르다.
    CHECK(CookIsStale(scene, [](LevelAsset& level) noexcept {
        level.streaming = false;
        return true;
    }));
    // Actor 행이 빠졌다·남았다·겹친다·클래스가 다르다.
    CHECK(CookIsStale(scene,
                      [&](LevelAsset& level) noexcept { return RemoveRow(level, holderEntity); }));
    CHECK(CookIsStale(scene, [&](LevelAsset& level) noexcept {
        StreamingActorDescriptor extra(scene.env.allocator);
        extra.entity = UnknownEntity;
        extra.type = ObjectTypeIdOf<Actor>();
        return level.streamingDescriptors.TryPushBack(Move(extra)).IsOk();
    }));
    CHECK(CookIsStale(scene, [&](LevelAsset& level) noexcept {
        StreamingActorDescriptor extra(scene.env.allocator);
        extra.entity = holderEntity;
        extra.type = ObjectTypeIdOf<Actor>();
        return level.streamingDescriptors.TryPushBack(Move(extra)).IsOk();
    }));
    CHECK(CookIsStale(scene, [&](LevelAsset& level) noexcept {
        EditRow(level, holderEntity)->type = ObjectTypeIdOf<SaveActor>();
        return true;
    }));
    // 배치 행이 빠졌다·남았다·타입이 다르다.
    CHECK(CookIsStale(
        scene, [&](LevelAsset& level) noexcept { return RemoveRow(level, PlacedInstance); }));
    CHECK(CookIsStale(scene, [&](LevelAsset& level) noexcept {
        StreamingActorDescriptor extra(scene.env.allocator);
        extra.kind = StreamingDescriptorKind::Placement;
        extra.entity = UnknownEntity;
        extra.type = GeneratedType<SavePlacement>::Id();
        return level.streamingDescriptors.TryPushBack(Move(extra)).IsOk();
    }));
    CHECK(CookIsStale(scene, [&](LevelAsset& level) noexcept {
        EditRow(level, PlacedInstance)->type = ObjectTypeIdOf<Actor>();
        return true;
    }));
    // 본문에 있는 참조가 행에 없다.
    CHECK(CookIsStale(scene, [&](LevelAsset& level) noexcept {
        EditRow(level, holderEntity)->references.Clear();
        return true;
    }));
    // bounds가 상자가 아니다.
    CHECK(CookIsStale(scene, [&](LevelAsset& level) noexcept {
        StreamingActorDescriptor* row = EditRow(level, holderEntity);
        row->boundsMax.x = row->boundsMin.x - 1.0;
        return true;
    }));
    // WorldSettings와 레벨 스크립트는 셀로 갈 수 없다.
    for (const Guid& fixed : {settingsEntity, scriptEntity}) {
        CHECK(CookIsStale(scene, [&](LevelAsset& level) noexcept {
            return EditRow(level, fixed)->worldLayers.TryPushBack(FixedId(NightId)).IsOk();
        }));
    }

    // 행에만 있는 참조는 묶음이 커질 뿐이라 괜찮다.
    LevelAsset* editor = EditAsset(scene);
    REQUIRE(editor != nullptr);
    REQUIRE(EditRow(*editor, scene.world->GetEntityId(held))->references.TryPushBack(holderEntity));
    CellCook cooked(scene.env.allocator);
    CHECK(CookMain(scene, cooked, {}));
}

// 스트리밍을 켜지 않은 레벨은 셀이 없고, 켰지만 모두 늘 읽는 레벨도 셀이 없다.
TEST(LevelStreamingCook_LevelsWithoutCells) {
    DescriptorScene scene("level-streaming-cook-none");
    REQUIRE(scene.ready);
    const ObjectHandle placed = PointActor<Actor>(scene, Vec3d(100.0, 0.0, 0.0));
    REQUIRE(!placed.IsNull());
    REQUIRE(scene.Save());
    {
        CellCook cooked(scene.env.allocator);
        REQUIRE(CookMain(scene, cooked, {}));
        CookedStreamingLevel level(scene, cooked, 40);
        REQUIRE(level.asset != nullptr);
        CHECK(!level.asset->streaming && level.asset->streamingCells.IsEmpty() &&
              level.asset->actorCount == 2);
    }

    REQUIRE(EnableStreaming(scene));
    REQUIRE(SetSpatial(scene, placed, false));
    REQUIRE(scene.Save());
    CellCook cooked(scene.env.allocator);
    REQUIRE(CookMain(scene, cooked, {}));
    CookedStreamingLevel level(scene, cooked, 41);
    REQUIRE(level.asset != nullptr);
    CHECK(level.asset->streaming && level.asset->streamingCells.IsEmpty() &&
          level.asset->actorCount == 2);
}

// 격자·층·묶음의 어긋남은 경고이고 쿠킹은 이어진다.
TEST(LevelStreamingCook_Warnings) {
    DescriptorScene scene("level-streaming-cook-warnings");
    REQUIRE(scene.ready);
    REQUIRE(EnableStreaming(scene));
    // Rain은 맵 층이 아니다. 색인에 없는 층과 Editor 종류 층은 셀을 나누지 않는다.
    REQUIRE(scene.NewLayer(NotesLayerId, "/Game/Layers/Notes", WorldLayerType::Editor));
    REQUIRE(AddMapLayer(scene, NightId, 0));
    REQUIRE(AddMapLayer(scene, MissingLayerId, 0));
    REQUIRE(AddMapLayer(scene, NotesLayerId, 0));
    auto unknown = scene.env.names.TryIntern("NoSuchGrid");
    REQUIRE(unknown);
    const ObjectHandle lostGrid = PointActor<Actor>(scene, Vec3d(100.0, 0.0, 0.0));
    const ObjectHandle lostLayer = PointActor<Actor>(scene, Vec3d(1100.0, 0.0, 0.0));
    const ObjectHandle deletedLayer = PointActor<Actor>(scene, Vec3d(2100.0, 0.0, 0.0));
    const ObjectHandle mixed = PointActor<Actor>(scene, Vec3d(3100.0, 0.0, 0.0));
    const ObjectHandle mixedTarget = PointActor<Actor>(scene, Vec3d(3200.0, 0.0, 0.0));
    const ObjectHandle editorLayer = PointActor<Actor>(scene, Vec3d(4100.0, 0.0, 0.0));
    REQUIRE(!lostGrid.IsNull() && !lostLayer.IsNull() && !deletedLayer.IsNull() &&
            !mixed.IsNull() && !mixedTarget.IsNull() && !editorLayer.IsNull());
    REQUIRE(scene.world->With<Actor>(
        lostGrid, [&](Actor& value) noexcept { CHECK(value.SetRuntimeGrid(unknown.Value())); }));
    const uint64 rain[] = {RainId};
    const uint64 missing[] = {MissingLayerId};
    REQUIRE(SetLayers(scene, lostLayer, rain));
    REQUIRE(SetLayers(scene, deletedLayer, missing));
    const uint64 notes[] = {NotesLayerId};
    REQUIRE(SetLayers(scene, editorLayer, notes));
    REQUIRE(LinkStrong(scene, mixed, mixedTarget));
    REQUIRE(SetSpatial(scene, mixedTarget, false));
    REQUIRE(scene.Save());

    CellCook cooked(scene.env.allocator);
    REQUIRE(CookMain(scene, cooked, {}));
    CHECK(cooked.Warnings(AssetDiagnosticCode::StreamingUnknownGrid) == 1);
    CHECK(cooked.Warnings(AssetDiagnosticCode::StreamingUnknownLayer) == 1);
    CHECK(cooked.Warnings(AssetDiagnosticCode::StreamingClusterFixed) == 1);
    for (const CookDiagnostic& warning : cooked.warnings) {
        CHECK(warning.asset == FixedId(MainId));
        CHECK(warning.code != AssetDiagnosticCode::StreamingUnknownLayer ||
              warning.related == FixedId(RainId));
    }

    CookedStreamingLevel level(scene, cooked, 50);
    REQUIRE(level.asset != nullptr);
    CHECK(level.asset->streamingCells.Size() == 4);
    for (const int64 x : {0, 1, 2, 4}) {
        CHECK(level.Cell(0, true, x, 0, 0) != nullptr);
    }

    // 묶음의 하나라도 늘 읽으면 모두 늘 읽는다.
    CellBody main(scene.env.allocator);
    REQUIRE(level.MainBody(main));
    CHECK(main.HasActor(scene.world->GetEntityId(mixed)) &&
          main.HasActor(scene.world->GetEntityId(mixedTarget)));
}

// 격자에 놓을 수 없는 묶음과 층이 아닌 층 에셋은 쿠킹을 멈춘다.
TEST(LevelStreamingCook_Refusals) {
    DescriptorScene scene("level-streaming-cook-refusals");
    REQUIRE(scene.ready);
    REQUIRE(EnableStreaming(scene));
    const ObjectHandle actor = PointActor<Actor>(scene, Vec3d(100.0, 0.0, 0.0));
    REQUIRE(!actor.IsNull());
    REQUIRE(scene.Save());
    const Guid entity = scene.world->GetEntityId(actor);
    LevelAsset* editor = EditAsset(scene);
    REQUIRE(editor != nullptr);
    const double edge = EditRow(*editor, entity)->boundsMax.x;
    EditRow(*editor, entity)->boundsMax.x = 1.0e30;
    {
        CellCook cooked(scene.env.allocator);
        CHECK(CookMain(scene, cooked, {}).Error() == ErrorCode::InvalidArgument);
        CHECK(cooked.failure.code == AssetDiagnosticCode::StreamingCellTooLarge &&
              cooked.failure.asset == FixedId(MainId));
    }

    editor = EditAsset(scene);
    REQUIRE(editor != nullptr);
    CHECK(editor->streamingCells.IsEmpty());
    EditRow(*editor, entity)->boundsMax.x = edge;
    {
        CellCook cooked(scene.env.allocator);
        CHECK(CookMain(scene, cooked, {}));
    }

    REQUIRE(AddMapLayer(scene, BaseId, 0));
    REQUIRE(scene.Save());
    CellCook cooked(scene.env.allocator);
    CHECK(CookMain(scene, cooked, {}).Error() == ErrorCode::TypeMismatch);
    CHECK(cooked.failure.code == AssetDiagnosticCode::TypeMismatch &&
          cooked.failure.asset == FixedId(MainId) && cooked.failure.related == FixedId(BaseId));
}

// Actor가 자기 Level 객체를 가리키면: weak는 셀에서 null이 된다고 알리고, 강한 참조는 셀 본문에
// 주 Level이 딸려 오므로 실패한다.
TEST(LevelStreamingCook_LevelObjectReferences) {
    DescriptorScene scene("level-streaming-cook-level-reference");
    REQUIRE(scene.ready);
    REQUIRE(EnableStreaming(scene));
    World& world = *scene.world;
    const ObjectHandle actor = PointActor<Actor>(scene, Vec3d(100.0, 0.0, 0.0));
    REQUIRE(!actor.IsNull());
    auto probe = world.AddComponent<ReferenceProbeComponent>(actor);
    REQUIRE(probe);
    REQUIRE(world.With<ReferenceProbeComponent>(probe.Value(),
                                                [&](ReferenceProbeComponent& value) noexcept {
                                                    value.weak = WeakObjectRef<Object>(scene.level);
                                                }));
    REQUIRE(scene.Save());
    {
        DescriptorLogs logs("references its level object");
        REQUIRE(logs.started);
        CellCook cooked(scene.env.allocator);
        REQUIRE(CookMain(scene, cooked, {}));
        logs.Pump();
        CHECK(logs.counter.warnings == 1);
        CookedStreamingLevel level(scene, cooked, 60);
        REQUIRE(level.asset != nullptr);
        CHECK(level.BodiesWith(world.GetEntityId(actor)) == 1);
    }

    REQUIRE(world.With<ReferenceProbeComponent>(
        probe.Value(), [&](ReferenceProbeComponent& value) noexcept {
            value.weak = WeakObjectRef<Object>();
            CHECK(world.Objects().SetReference(world.Access(), probe.Value(), value.strong,
                                               scene.level));
        }));
    REQUIRE(scene.Save());
    CellCook cooked(scene.env.allocator);
    CHECK(CookMain(scene, cooked, {}).Error() == ErrorCode::CorruptData);
    CHECK(cooked.failure.code == AssetDiagnosticCode::StreamingDescriptorsStale);
}

// WorldSettings와 레벨 스크립트에 층이 있어도 저장은 행에 적지 않는다(늘 읽는다).
TEST(LevelStreamingCook_MapSingletonsIgnoreLayers) {
    DescriptorScene scene("level-streaming-cook-singletons");
    REQUIRE(scene.ready);
    REQUIRE(EnableStreaming(scene));
    REQUIRE(AddMapLayer(scene, NightId, 0));
    auto script =
        scene.world->SetLevelScript(scene.level, ClassRef<LevelScript>::Of<LevelScript>());
    REQUIRE(script);
    const uint64 layers[] = {NightId};
    const ObjectHandle settings = scene.world->LevelWorldSettings(scene.level);
    REQUIRE(SetLayers(scene, script.Value(), layers));
    REQUIRE(SetLayers(scene, settings, layers));
    REQUIRE(scene.Save());
    const StreamingActorDescriptor* scriptRow = scene.RowOf(script.Value());
    const StreamingActorDescriptor* settingsRow = scene.RowOf(settings);
    REQUIRE(scriptRow != nullptr && settingsRow != nullptr);
    CHECK(scriptRow->worldLayers.IsEmpty() && settingsRow->worldLayers.IsEmpty());
    CellCook cooked(scene.env.allocator);
    REQUIRE(CookMain(scene, cooked, {}));
    CookedStreamingLevel level(scene, cooked, 70);
    REQUIRE(level.asset != nullptr);
    CHECK(level.asset->streamingCells.IsEmpty() && level.asset->actorCount == 2);
}

} // namespace rocks::level_streaming_cook_tests_file
