#include "CookedLevelTestSupport.h"
#include "CookedStreamingLevelTestSupport.h"
#include "LevelCellCookTestSupport.h"
#include "LevelEmbedTestSupport.h"
#include "LevelStreamingTestSupport.h"

#include <AssetCooker/CookProcessor.h>
#include <AssetNugget/NuggetKey.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <AssetRuntime/PackageReader.h>
#include <Base/InitializerList.h>
#include <ContentHashing/DeriveGuid.h>
#include <Core/Math/MathUtility.h>
#include <LevelAssets/LevelAsset.generated.h>
#include <LevelAssets/LevelInstanceActor.generated.h>
#include <LevelAssets/LevelInstanceSubsystem.h>
#include <LevelAssetsEditor/LevelCook.h>
#include <World/Actor.generated.h>
#include <World/Level.generated.h>
#include <World/LevelScript.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <World/WorldSettings.generated.h>
#include <WorldTestFixtures/CookedComponentFixture.generated.h>
#include <WorldTestFixtures/EditorOnlyFixture.generated.h>
#include <WorldTestFixtures/SaveFixture.generated.h>
#include <math.h>

// 스트리밍 레벨 쿠킹이 Embedded 레벨 인스턴스의 안쪽 레벨을 바깥 레벨의 본문과 셀에 굽는
// 시험이다(Docs/Design/WorldStreaming 3.8절·WS7c): 안쪽 Actor가 바깥 자리의 셀에 레벨 인스턴스로
// 감싼 Entity ID로 한 번 들고, 인스턴스 사슬의 층·격자·공간 여부를 물려받고, WorldSettings와 레벨
// 스크립트와 인스턴스 Actor는 남지 않고, componentData 행과 의존이 따라가고, 낡은 저장·고리·깊이·
// 강한 참조를 거부하고, 에디터 객체를 바꾸지 않으며, 스트리밍을 켜지 않은 레벨은 그대로다.
namespace rocks::level_embed_cook_tests_file {

using namespace cooked_streaming_level_test;
using namespace level_cell_cook_test;
using namespace level_embed_test;
using namespace level_streaming_test;
using world_fixture::CookedPayloadComponent;
using world_fixture::EditorMarkerActor;
using world_fixture::ReferenceProbeComponent;
using world_fixture::SaveActor;
using world_fixture::SaveComponent;

namespace {

constexpr uint64 MissingLevelId = 5798;
constexpr uint64 DeepId = 5800;
// 레벨 쿠킹이 받는 가장 깊은 중첩이다(level_detail::MaxEmbeddedLevelDepth와 같은 값).
constexpr uint32 DeepestLevel = 64;
constexpr int32 SecondCellSize = 2000;
constexpr double PlaceTolerance = 1.0e-6;
constexpr uint8 OuterPayload[] = {0x31};
// 안쪽 레벨을 놓는 자리다: 안쪽 (x, y)가 바깥 (5000 - y, x)가 된다.
constexpr double InnerPlaceX = 5000.0;
// 안쪽 레벨 좌표다. 바깥에서는 (5200, 100, 30)이다.
constexpr Vec3d InnerPoint{100.0, -200.0, 30.0};
constexpr Vec3d InnerPointInMain{5200.0, 100.0, 30.0};

Transform InnerPlace() noexcept {
    Transform at;
    at.translation = Vec3d(InnerPlaceX, 0.0, 0.0);
    at.rotation = Quatd::FromUnitAxisAngle(Vec3d::Up(), math::HalfPi<double>);
    return at;
}

Transform MoveTo(double x, double y) noexcept {
    Transform at;
    at.translation = Vec3d(x, y, 0.0);
    return at;
}

// 레벨 인스턴스 Actor instance로 구운 local의 바깥 레벨 Entity ID다.
Guid Wrapped(const Guid& instance, const Guid& local) noexcept {
    return DeriveGuid(World::LevelInstanceEntityDomain,
                      LevelInstanceSubsystem::DeriveLevelInstanceGuid(instance), local);
}

bool IsAt(const Vec3d& left, const Vec3d& right) noexcept {
    return fabs(left.x - right.x) <= PlaceTolerance && fabs(left.y - right.y) <= PlaceTolerance &&
           fabs(left.z - right.z) <= PlaceTolerance;
}

// level의 location에 점 하나인 T Actor다.
template <class T>
ObjectHandle PointIn(DescriptorScene& scene, ObjectHandle level, const Vec3d& location) noexcept {
    const ObjectHandle actor = SpawnIn<T>(scene, level);
    return !actor.IsNull() && !scene.AddScene<SaveComponent>(actor, location, true).IsNull()
               ? actor
               : ObjectHandle{};
}

bool Attach(DescriptorScene& scene, ObjectHandle child, ObjectHandle parent) noexcept {
    return Done(
        scene.world->With<SceneComponent>(RootOf(scene, child), [&](SceneComponent& root) noexcept {
            return root.AttachTo(RootOf(scene, parent)).IsOk();
        }));
}

bool SetAsset(DescriptorScene& scene, ObjectHandle actor, uint64 asset) noexcept {
    return Done(scene.world->With<SaveActor>(actor, [&](SaveActor& value) noexcept {
        return value.asset.TryAssign(FixedId(asset), "").IsOk();
    }));
}

bool SetTarget(DescriptorScene& scene, ObjectHandle actor, const Guid& entity) noexcept {
    return Done(scene.world->With<SaveActor>(actor, [&](SaveActor& value) noexcept {
        value.target.entity = entity;
        return true;
    }));
}

// from에 참조 Component를 더해 to를 약한 참조로 가리킨다.
bool LinkWeak(DescriptorScene& scene, ObjectHandle from, ObjectHandle to) noexcept {
    auto probe = scene.world->AddComponent<ReferenceProbeComponent>(from);
    return probe && Done(scene.world->With<ReferenceProbeComponent>(
                        probe.Value(), [&](ReferenceProbeComponent& value) noexcept {
                            value.weak = WeakObjectRef<Object>(to);
                            return true;
                        }));
}

bool PlaceSavePlacement(DescriptorScene& scene, ObjectHandle level) noexcept {
    InstancedStruct<> element;
    if (!element.Emplace<SavePlacement>(scene.env.types, scene.env.allocator)) {
        return false;
    }

    element.Get<SavePlacement>()->instance = PlacedInstance;
    Array<InstancedStruct<>> placements(scene.env.allocator);
    return placements.TryPushBack(Move(element)) &&
           scene.world->SetLevelPlacements(level, Move(placements)).IsOk();
}

// 열린 id 레벨을 바로 고친다(저장하지 않는다 — 쿠킹은 이 객체를 읽는다).
LevelAsset* EditLevel(DescriptorScene& scene, uint64 id) noexcept {
    auto borrowed = scene.set.Registry().ResolveForWrite<LevelAsset>(
        scene.set.Access(), RepresentativeOf(scene.set, id));
    if (!borrowed) {
        return nullptr;
    }

    auto value = borrowed.Value().Get();
    return value ? value.Value() : nullptr;
}

// 쿠킹한 본문의 Actor 하나다.
struct CookedActor {
    // 든 셀이다(주 본문이면 null).
    const StreamingCellRecord* cell = nullptr;
    Guid entity;
    // root의 상대 Transform이다(root가 없으면 항등).
    Transform root;
    // SaveActor::target이다.
    Guid target;
    // ReferenceProbeComponent의 참조가 null이 아닌지다.
    bool strong = false;
    bool weak = false;
};

// Main을 쿠킹하고 모든 본문의 Actor를 모은 것이다.
struct EmbedCook {
    EmbedCook(DescriptorScene& scene, uint64 serial, const CellCookOptions& options) noexcept
        : cooked(scene.env.allocator), error(Cook(scene, cooked, options)),
          level(scene, cooked, serial), actors(scene.env.allocator),
          placements(scene.env.allocator) {
        if (error != ErrorCode::None || level.asset == nullptr) {
            return;
        }

        ready = Collect(nullptr);
        for (const StreamingCellRecord& cell : level.asset->streamingCells) {
            ready = ready && Collect(&cell);
        }
    }

    static ErrorCode Cook(DescriptorScene& scene, CellCook& out,
                          const CellCookOptions& options) noexcept {
        auto result = CookMain(scene, out, options);
        return result ? ErrorCode::None : result.Error();
    }

    bool Collect(const StreamingCellRecord* cell) noexcept {
        return level.Visit(cell, [&](ObjectRegistry& registry, const Level& body) noexcept {
            scripts += body.LevelScriptActor().IsNull() ? 0 : 1;
            for (const InstancedStruct<>& element : body.Placements()) {
                const SavePlacement* placement = element.Get<SavePlacement>();
                if (placement == nullptr || !placements.TryPushBack(placement->target.entity)) {
                    return false;
                }
            }

            for (const ObjectHandle handle : body.Actors()) {
                const Actor* actor = Pointer<Actor>(registry, handle);
                if (actor == nullptr) {
                    return false;
                }

                settings += Pointer<WorldSettings>(registry, handle) != nullptr ? 1 : 0;
                CookedActor row;
                row.cell = cell;
                row.entity = actor->GetEntityGuid();
                if (const auto* root = Pointer<SceneComponent>(registry, actor->RootComponent())) {
                    row.root = root->RelativeTransform();
                }

                if (const auto* save = Pointer<SaveActor>(registry, handle)) {
                    row.target = save->target.entity;
                }

                for (const ObjectHandle component : actor->Components()) {
                    if (const auto* probe = Pointer<ReferenceProbeComponent>(registry, component)) {
                        row.strong = !probe->strong.Handle().IsNull();
                        row.weak = !probe->weak.Handle().IsNull();
                    }
                }

                if (!actors.TryPushBack(row)) {
                    return false;
                }
            }

            return true;
        });
    }

    // entity의 Actor다. 없거나 두 번 들었으면 null이다.
    const CookedActor* Find(const Guid& entity) const noexcept {
        const CookedActor* found = nullptr;
        for (const CookedActor& actor : actors) {
            if (actor.entity == entity) {
                if (found != nullptr) {
                    return nullptr;
                }

                found = &actor;
            }
        }

        return found;
    }

    bool Has(const Guid& entity) const noexcept {
        for (const CookedActor& actor : actors) {
            if (actor.entity == entity) {
                return true;
            }
        }

        return false;
    }

    CellCook cooked;
    ErrorCode error;
    CookedStreamingLevel level;
    Array<CookedActor> actors;
    // SavePlacement마다 구운 레벨 인스턴스다(굽지 않았으면 빈 값).
    Array<Guid> placements;
    uint32 settings = 0;
    uint32 scripts = 0;
    bool ready = false;
};

// 쿠킹이 error와 code로 멈추고 진단이 asset 레벨을 가리키는지다.
bool CookFails(DescriptorScene& scene, ErrorCode error, AssetDiagnosticCode code,
               uint64 asset) noexcept {
    CellCook cooked(scene.env.allocator);
    auto result = CookMain(scene, cooked, {});
    return !result && result.Error() == error && cooked.failure.code == code &&
           cooked.failure.error == error && cooked.failure.asset == FixedId(asset);
}

// id 레벨을 edit로 고치면 그 레벨을 다시 저장하라는 오류로 멈추는지다. 끝나면 되돌린다.
template <class Edit>
bool IsStale(DescriptorScene& scene, uint64 id, Edit&& edit) noexcept {
    LevelAsset* level = EditLevel(scene, id);
    Array<StreamingActorDescriptor> descriptors(scene.env.allocator);
    Array<LevelInstanceRow> embedded(scene.env.allocator);
    if (level == nullptr ||
        !CopyStreamingDescriptors(level->streamingDescriptors.View(), descriptors) ||
        !embedded.TryAppend(level->embeddedLevels.View()) || !edit(*level)) {
        return false;
    }

    const bool stale = CookFails(scene, ErrorCode::CorruptData,
                                 AssetDiagnosticCode::StreamingDescriptorsStale, id);
    level = EditLevel(scene, id);
    if (level == nullptr) {
        return false;
    }

    level->streamingDescriptors = Move(descriptors);
    level->embeddedLevels = Move(embedded);
    return stale;
}

// 행을 쿠킹할 때의 문맥을 세는 쿠커다. 쿠킹 byte는 에디터 byte에서 판 byte를 뺀 payload다.
class ContextPayloadCooker final : public LevelComponentDataCooker {
public:
    Result<void> WriteLevelKey(NuggetKeyWriter& writer, const AssetIndexEntry&,
                               const AssetIndex&) const noexcept override {
        writer.WriteU32(1);
        return Result<void>::Success();
    }

    Result<void> WriteComponentKey(NuggetKeyWriter&,
                                   const LevelComponentCookInput&) const noexcept override {
        return Result<void>::Success();
    }

    Result<void> CookComponent(CookContext& context, const LevelComponentCookInput& input,
                               Array<uint8>& out) const noexcept override {
        main += context.entry->id == FixedId(MainId) ? 1 : 0;
        inner += context.entry->id == FixedId(InnerId) ? 1 : 0;
        // 합친 행 표는 키 순이라 자기 행을 찾는다.
        found += input.Find(input.row->entity, input.row->subPath) == input.row ? 1 : 0;
        const Span<const uint8> bytes = input.row->bytes;
        return bytes.Size() <= 1 ? Result<void>::Success()
                                 : out.TryAppend(bytes.Slice(1, bytes.Size() - 1));
    }

    mutable uint32 main = 0;
    mutable uint32 inner = 0;
    mutable uint32 found = 0;
};

// 편집 행 없이 쿠킹하는 쿠커다. 쿠킹 byte는 늘 CellPayload다.
class SourcelessEmbedCooker final : public LevelComponentDataCooker {
public:
    bool CooksWithoutEditData() const noexcept override {
        return true;
    }

    Result<void> WriteLevelKey(NuggetKeyWriter& writer, const AssetIndexEntry&,
                               const AssetIndex&) const noexcept override {
        writer.WriteU32(1);
        return Result<void>::Success();
    }

    Result<void> WriteComponentKey(NuggetKeyWriter&,
                                   const LevelComponentCookInput&) const noexcept override {
        return Result<void>::Success();
    }

    Result<void> CookComponent(CookContext& context, const LevelComponentCookInput& input,
                               Array<uint8>& out) const noexcept override {
        const bool sourceless =
            input.rowIndex == LevelComponentDataNoRow && input.row->bytes.IsEmpty();
        // 행이 없는 노드는 안쪽 레벨에서 왔어도 쿠킹하는 레벨의 문맥이다.
        main += sourceless && context.entry->id == FixedId(MainId) ? 1 : 0;
        ++calls;
        return out.TryAppend(Span<const uint8>(CellPayload));
    }

    mutable uint32 main = 0;
    mutable uint32 calls = 0;
};

// 표의 entity 행이다(없으면 null).
const LevelComponentData* DataRow(const Array<LevelComponentData>& rows,
                                  const Guid& entity) noexcept {
    for (const LevelComponentData& row : rows) {
        if (row.entity == entity) {
            return &row;
        }
    }

    return nullptr;
}

} // namespace

// 안쪽 Actor는 바깥 자리의 셀에, root 없는 Actor는 주 본문에 감싼 Entity ID로 한 번 든다. 안쪽
// 레벨 안의 Entity 값도 감싼다. 인스턴스 Actor, 안쪽 WorldSettings·레벨 스크립트·EditorOnly
// Actor는 어느 본문에도 없다. 바깥 Actor는 그대로이고, 경고가 없다.
TEST(LevelEmbedCook_PlacesInnerActors) {
    DescriptorScene scene("level-embed-cook");
    REQUIRE(scene.ready);
    REQUIRE(EnableStreaming(scene));
    World& world = *scene.world;
    const InnerLevel inner = NewInner(scene, InnerId, "/Game/Maps/Inner");
    REQUIRE(!inner.level.IsNull());
    const ObjectHandle streamed = PointIn<SaveActor>(scene, inner.level, InnerPoint);
    const ObjectHandle always = SpawnIn<SaveActor>(scene, inner.level);
    const ObjectHandle marker = PointIn<EditorMarkerActor>(scene, inner.level, InnerPoint);
    auto script = world.SetLevelScript(inner.level, ClassRef<LevelScript>::Of<LevelScript>());
    REQUIRE(!streamed.IsNull() && !always.IsNull() && !marker.IsNull() && script);
    REQUIRE(SetTarget(scene, streamed, world.GetEntityId(always)));
    REQUIRE(SaveInner(scene, inner));

    const ObjectHandle own = PointActor<SaveActor>(scene, Vec3d(100.0, 100.0, 0.0));
    const ObjectHandle placed = EmbedAt(scene, scene.level, InnerId, InnerPlace());
    REQUIRE(!own.IsNull() && !placed.IsNull());
    REQUIRE(scene.Save());

    const EmbedCook cook(scene, 1, {});
    REQUIRE(cook.error == ErrorCode::None && cook.ready);
    CHECK(cook.cooked.warnings.IsEmpty());
    const Guid instance = world.GetEntityId(placed);
    const CookedActor* moved = cook.Find(Wrapped(instance, world.GetEntityId(streamed)));
    REQUIRE(moved != nullptr);
    CHECK(moved->cell != nullptr && moved->cell == cook.level.Cell(0, true, 5, 0, 0));
    CHECK(IsAt(moved->root.translation, InnerPointInMain));
    CHECK(moved->root.rotation.Equals(InnerPlace().rotation, PlaceTolerance));
    CHECK(moved->target == Wrapped(instance, world.GetEntityId(always)));
    if (moved->cell != nullptr) {
        CHECK(IsAt(moved->cell->contentMin, InnerPointInMain) &&
              IsAt(moved->cell->contentMax, InnerPointInMain));
        CHECK(moved->cell->actorCount == 1);
    }

    const CookedActor* resident = cook.Find(Wrapped(instance, world.GetEntityId(always)));
    REQUIRE(resident != nullptr);
    CHECK(resident->cell == nullptr);
    const CookedActor* kept = cook.Find(world.GetEntityId(own));
    REQUIRE(kept != nullptr);
    CHECK(kept->cell != nullptr && kept->cell == cook.level.Cell(0, true, 0, 0, 0));
    CHECK(!cook.Has(instance));
    CHECK(!cook.Has(Wrapped(instance, world.GetEntityId(marker))));
    CHECK(!cook.Has(world.GetEntityId(streamed)));
    CHECK(cook.settings == 1 && cook.scripts == 0);
    // WorldSettings·own·streamed·always다.
    CHECK(cook.actors.Size() == 4);
    CHECK(cook.level.asset->streamingCells.Size() == 2 && cook.level.asset->actorCount == 2);
}

// 한 레벨을 두 번 구우면 인스턴스마다 다른 Entity ID로 제 자리에 든다. 배치도 인스턴스마다 하나씩
// 들고 레벨 인스턴스를 적는다(인스턴스 Guid는 둘이 같다). 바깥 배치는 그대로다.
TEST(LevelEmbedCook_TwoInstancesOfOneLevel) {
    DescriptorScene scene("level-embed-cook-twice");
    REQUIRE(scene.ready);
    REQUIRE(EnableStreaming(scene));
    World& world = *scene.world;
    const InnerLevel inner = NewInner(scene, InnerId, "/Game/Maps/Inner");
    REQUIRE(!inner.level.IsNull());
    const ObjectHandle actor = PointIn<Actor>(scene, inner.level, Vec3d(100.0, 100.0, 0.0));
    REQUIRE(!actor.IsNull() && PlaceSavePlacement(scene, inner.level) && SaveInner(scene, inner));
    REQUIRE(PlaceSavePlacement(scene, scene.level));
    const ObjectHandle first = EmbedAt(scene, scene.level, InnerId, MoveTo(1000.0, 0.0));
    const ObjectHandle second = EmbedAt(scene, scene.level, InnerId, MoveTo(3000.0, 0.0));
    REQUIRE(!first.IsNull() && !second.IsNull());
    REQUIRE(scene.Save());

    const EmbedCook cook(scene, 2, {});
    REQUIRE(cook.error == ErrorCode::None && cook.ready);
    const Guid local = world.GetEntityId(actor);
    const Guid firstInstance = world.GetEntityId(first);
    const Guid secondInstance = world.GetEntityId(second);
    const CookedActor* one = cook.Find(Wrapped(firstInstance, local));
    const CookedActor* two = cook.Find(Wrapped(secondInstance, local));
    REQUIRE(one != nullptr && two != nullptr);
    CHECK(one->cell != nullptr && one->cell == cook.level.Cell(0, true, 1, 0, 0));
    CHECK(two->cell != nullptr && two->cell == cook.level.Cell(0, true, 3, 0, 0));
    CHECK(IsAt(one->root.translation, Vec3d(1100.0, 100.0, 0.0)));
    CHECK(IsAt(two->root.translation, Vec3d(3100.0, 100.0, 0.0)));

    REQUIRE(cook.placements.Size() == 3);
    uint32 outer = 0;
    uint32 embedded = 0;
    for (const Guid& in : cook.placements) {
        outer += in == Guid{} ? 1 : 0;
        embedded += in == LevelInstanceSubsystem::DeriveLevelInstanceGuid(firstInstance) ||
                            in == LevelInstanceSubsystem::DeriveLevelInstanceGuid(secondInstance)
                        ? 1
                        : 0;
    }

    CHECK(outer == 1 && embedded == 2);
    CHECK(!(cook.placements[1] == cook.placements[2]));
}

// 중첩: 자리와 Entity ID가 인스턴스 사슬을 차례로 따른다. 중첩 인스턴스 Actor도 남지 않는다. 같은
// 레벨을 다른 가지에서 다시 굽는 것은 고리가 아니다.
TEST(LevelEmbedCook_NestedLevels) {
    DescriptorScene scene("level-embed-cook-nested");
    REQUIRE(scene.ready);
    REQUIRE(EnableStreaming(scene));
    World& world = *scene.world;
    const InnerLevel nested = NewInner(scene, NestedId, "/Game/Maps/Nested");
    const InnerLevel inner = NewInner(scene, InnerId, "/Game/Maps/Inner");
    REQUIRE(!nested.level.IsNull() && !inner.level.IsNull());
    const ObjectHandle deep = PointIn<Actor>(scene, nested.level, Vec3d(100.0, -100.0, 0.0));
    REQUIRE(!deep.IsNull() && SaveInner(scene, nested));
    const ObjectHandle middle = EmbedAt(scene, inner.level, NestedId, MoveTo(1000.0, -300.0));
    REQUIRE(!middle.IsNull() && SaveInner(scene, inner));
    const ObjectHandle outer = EmbedAt(scene, scene.level, InnerId, InnerPlace());
    const ObjectHandle direct = EmbedAt(scene, scene.level, NestedId, MoveTo(9000.0, 500.0));
    REQUIRE(!outer.IsNull() && !direct.IsNull());
    REQUIRE(scene.Save());

    const EmbedCook cook(scene, 3, {});
    REQUIRE(cook.error == ErrorCode::None && cook.ready);
    const Guid local = world.GetEntityId(deep);
    const Guid middleInstance = Wrapped(world.GetEntityId(outer), world.GetEntityId(middle));
    const CookedActor* first = cook.Find(Wrapped(middleInstance, local));
    REQUIRE(first != nullptr);
    // 안쪽 레벨의 (1100, -400)이다.
    CHECK(IsAt(first->root.translation, Vec3d(5400.0, 1100.0, 0.0)));
    CHECK(first->cell != nullptr && first->cell == cook.level.Cell(0, true, 5, 1, 0));
    const CookedActor* second = cook.Find(Wrapped(world.GetEntityId(direct), local));
    REQUIRE(second != nullptr);
    CHECK(IsAt(second->root.translation, Vec3d(9100.0, 400.0, 0.0)));
    CHECK(second->cell != nullptr && second->cell == cook.level.Cell(0, true, 9, 0, 0));
    CHECK(!cook.Has(middleInstance));
    CHECK(cook.settings == 1 && cook.actors.Size() == 3);
}

// 인스턴스의 층은 합집합으로, 공간 여부는 모두 참일 때만 참으로, 격자는 가장 바깥에서 처음으로 비지
// 않은 이름으로 물려받는다. 안쪽 레벨의 스트리밍 설정은 보지 않는다.
TEST(LevelEmbedCook_InheritsInstanceSettings) {
    DescriptorScene scene("level-embed-cook-inherit");
    REQUIRE(scene.ready);
    World& world = *scene.world;
    auto wide = scene.env.names.TryIntern("Wide");
    auto other = scene.env.names.TryIntern("Other");
    REQUIRE(wide && other);
    REQUIRE(scene.Settings([&](WorldStreamingSettings& value) noexcept {
        value.enabled = true;
        value.mainGrid.cellSize = CellSize;
        for (const Name name : {wide.Value(), other.Value()}) {
            StreamingGrid grid;
            grid.name = name;
            grid.cellSize = SecondCellSize;
            CHECK(value.additionalGrids.TryPushBack(grid));
        }
    }));
    REQUIRE(AddMapLayer(scene, NightId, 0) && AddMapLayer(scene, RainId, 0));
    const InnerLevel inner = NewInner(scene, InnerId, "/Game/Maps/Inner");
    REQUIRE(!inner.level.IsNull());
    const auto setGrid = [&](ObjectHandle actor, Name grid) noexcept {
        return Done(world.With<Actor>(
            actor, [&](Actor& value) noexcept { return value.SetRuntimeGrid(grid).IsOk(); }));
    };
    const Vec3d at(100.0, 100.0, 0.0);
    const ObjectHandle plain = PointIn<Actor>(scene, inner.level, at);
    const ObjectHandle rainy = PointIn<Actor>(scene, inner.level, at);
    const ObjectHandle gridded = PointIn<Actor>(scene, inner.level, at);
    const uint64 rain[] = {RainId};
    const uint64 night[] = {NightId};
    REQUIRE(!plain.IsNull() && !rainy.IsNull() && !gridded.IsNull());
    REQUIRE(SetLayers(scene, rainy, rain) && setGrid(gridded, other.Value()));
    REQUIRE(SaveInner(scene, inner));

    // 아무것도 정하지 않은 것, 격자, 층, 공간 밖이다.
    ObjectHandle placed[4];
    for (usize index = 0; index < 4; ++index) {
        placed[index] =
            EmbedAt(scene, scene.level, InnerId, MoveTo(10000.0 * static_cast<double>(index), 0.0));
        REQUIRE(!placed[index].IsNull());
    }

    REQUIRE(setGrid(placed[1], wide.Value()) && SetLayers(scene, placed[2], night) &&
            SetSpatial(scene, placed[3], false));
    REQUIRE(scene.Save());

    const EmbedCook cook(scene, 4, {});
    REQUIRE(cook.error == ErrorCode::None && cook.ready);
    CHECK(cook.cooked.warnings.IsEmpty());
    const struct {
        usize instance;
        ObjectHandle actor;
        // 주 본문이면 거짓이다.
        bool streamed;
        uint16 grid;
        bool spatial;
        usize layers;
    } expected[] = {
        {0, plain, true, 0, true, 0},   {0, rainy, true, 0, true, 1},
        {0, gridded, true, 2, true, 0}, {1, plain, true, 1, true, 0},
        {1, rainy, true, 1, true, 1},   {1, gridded, true, 1, true, 0},
        {2, plain, true, 0, true, 1},   {2, rainy, true, 0, true, 2},
        {2, gridded, true, 2, true, 1}, {3, plain, false, 0, false, 0},
        {3, rainy, true, 0, false, 1},  {3, gridded, false, 0, false, 0},
    };
    for (const auto& row : expected) {
        const CookedActor* actor = cook.Find(
            Wrapped(world.GetEntityId(placed[row.instance]), world.GetEntityId(row.actor)));
        REQUIRE(actor != nullptr);
        CHECK((actor->cell != nullptr) == row.streamed);
        if (actor->cell != nullptr) {
            CHECK(actor->cell->grid == row.grid && actor->cell->spatial == row.spatial &&
                  actor->cell->layers.Size() == row.layers);
        }
    }
}

// 중첩한 인스턴스는 사슬 전체의 값을 물려받는다: 가장 바깥에서 처음 정한 격자, 층의 합집합, 모두
// 참이어야 참인 공간 여부.
TEST(LevelEmbedCook_InheritsThroughNesting) {
    DescriptorScene scene("level-embed-cook-chain");
    REQUIRE(scene.ready);
    World& world = *scene.world;
    auto wide = scene.env.names.TryIntern("Wide");
    auto other = scene.env.names.TryIntern("Other");
    REQUIRE(wide && other);
    REQUIRE(scene.Settings([&](WorldStreamingSettings& value) noexcept {
        value.enabled = true;
        value.mainGrid.cellSize = CellSize;
        for (const Name name : {wide.Value(), other.Value()}) {
            StreamingGrid grid;
            grid.name = name;
            grid.cellSize = SecondCellSize;
            CHECK(value.additionalGrids.TryPushBack(grid));
        }
    }));
    REQUIRE(AddMapLayer(scene, NightId, 0) && AddMapLayer(scene, RainId, 0));
    const InnerLevel nested = NewInner(scene, NestedId, "/Game/Maps/Nested");
    const InnerLevel inner = NewInner(scene, InnerId, "/Game/Maps/Inner");
    REQUIRE(!nested.level.IsNull() && !inner.level.IsNull());
    const ObjectHandle deep = PointIn<Actor>(scene, nested.level, Vec3d(100.0, 100.0, 0.0));
    REQUIRE(!deep.IsNull() && SaveInner(scene, nested));
    const auto setGrid = [&](ObjectHandle actor, Name grid) noexcept {
        return Done(world.With<Actor>(
            actor, [&](Actor& value) noexcept { return value.SetRuntimeGrid(grid).IsOk(); }));
    };
    const uint64 rain[] = {RainId};
    const uint64 night[] = {NightId};
    // 격자와 층을 정한 것, 공간 밖인 것이다.
    const ObjectHandle rainy = EmbedAt(scene, inner.level, NestedId, MoveTo(0.0, 0.0));
    const ObjectHandle fixed = EmbedAt(scene, inner.level, NestedId, MoveTo(0.0, 0.0));
    REQUIRE(!rainy.IsNull() && !fixed.IsNull());
    REQUIRE(setGrid(rainy, other.Value()) && SetLayers(scene, rainy, rain) &&
            SetSpatial(scene, fixed, false) && SaveInner(scene, inner));
    const ObjectHandle plain = EmbedAt(scene, scene.level, InnerId, MoveTo(0.0, 0.0));
    const ObjectHandle set = EmbedAt(scene, scene.level, InnerId, MoveTo(10000.0, 0.0));
    REQUIRE(!plain.IsNull() && !set.IsNull());
    REQUIRE(setGrid(set, wide.Value()) && SetLayers(scene, set, night));
    REQUIRE(scene.Save());

    const EmbedCook cook(scene, 12, {});
    REQUIRE(cook.error == ErrorCode::None && cook.ready);
    const auto find = [&](ObjectHandle outer, ObjectHandle middle) noexcept {
        return cook.Find(Wrapped(Wrapped(world.GetEntityId(outer), world.GetEntityId(middle)),
                                 world.GetEntityId(deep)));
    };
    const CookedActor* middleSet = find(plain, rainy);
    const CookedActor* bothSet = find(set, rainy);
    const CookedActor* middleFixed = find(plain, fixed);
    const CookedActor* outerSetFixed = find(set, fixed);
    REQUIRE(middleSet != nullptr && bothSet != nullptr && middleFixed != nullptr &&
            outerSetFixed != nullptr);
    REQUIRE(middleSet->cell != nullptr && bothSet->cell != nullptr);
    CHECK(middleSet->cell->grid == 2 && middleSet->cell->layers.Size() == 1);
    CHECK(bothSet->cell->grid == 1 && bothSet->cell->layers.Size() == 2);
    CHECK(middleSet->cell->spatial && bothSet->cell->spatial);
    CHECK(middleFixed->cell == nullptr);
    REQUIRE(outerSetFixed->cell != nullptr);
    CHECK(!outerSetFixed->cell->spatial && outerSetFixed->cell->layers.Size() == 1);
}

// 크기가 있는 Actor의 내용 상자는 인스턴스의 회전과 배율을 따른다. 비균등 배율이면 가장 큰 배율로
// 넓힌 상자다.
TEST(LevelEmbedCook_ScalesContentBounds) {
    DescriptorScene scene("level-embed-cook-bounds");
    REQUIRE(scene.ready);
    REQUIRE(EnableStreaming(scene));
    const InnerLevel inner = NewInner(scene, InnerId, "/Game/Maps/Inner");
    REQUIRE(!inner.level.IsNull());
    const ObjectHandle box = SpawnIn<Actor>(scene, inner.level);
    REQUIRE(!box.IsNull() &&
            !scene.AddBox(box, InnerPoint, Vec3d(10.0, 20.0, 30.0), true).IsNull() &&
            SaveInner(scene, inner));
    const struct {
        Vec3d scale;
        double x;
        Vec3d low;
        Vec3d high;
    } expected[] = {
        {Vec3d(2.0, 2.0, 2.0), 5000.0, Vec3d(5360.0, 180.0, 0.0), Vec3d(5440.0, 220.0, 120.0)},
        {Vec3d(2.0, 1.0, 1.0), 9000.0, Vec3d(9160.0, 180.0, -30.0), Vec3d(9240.0, 220.0, 90.0)},
    };
    ObjectHandle placed[2];
    for (usize index = 0; index < 2; ++index) {
        Transform at = InnerPlace();
        at.translation = Vec3d(expected[index].x, 0.0, 0.0);
        at.scale = expected[index].scale;
        placed[index] = EmbedAt(scene, scene.level, InnerId, at);
        REQUIRE(!placed[index].IsNull());
    }

    REQUIRE(scene.Save());
    const EmbedCook cook(scene, 13, {});
    REQUIRE(cook.error == ErrorCode::None && cook.ready);
    for (usize index = 0; index < 2; ++index) {
        const CookedActor* actor = cook.Find(
            Wrapped(scene.world->GetEntityId(placed[index]), scene.world->GetEntityId(box)));
        REQUIRE(actor != nullptr && actor->cell != nullptr);
        CHECK(IsAt(actor->cell->contentMin, expected[index].low));
        CHECK(IsAt(actor->cell->contentMax, expected[index].high));
    }
}

// 리플렉션 밖 데이터 행은 감싼 Entity ID로 인스턴스마다 따라가고, 행의 쿠커는 그 행이 온 레벨의
// 문맥을 받는다. 바깥 레벨에 행이 없어도 같다.
TEST(LevelEmbedCook_MovesComponentRows) {
    DescriptorScene scene("level-embed-cook-rows");
    REQUIRE(scene.ready);
    REQUIRE(EnableStreaming(scene));
    World& world = *scene.world;
    const InnerLevel inner = NewInner(scene, InnerId, "/Game/Maps/Inner");
    REQUIRE(!inner.level.IsNull());
    const ObjectHandle streamed = PointIn<Actor>(scene, inner.level, Vec3d(100.0, 100.0, 0.0));
    const ObjectHandle always = SpawnIn<Actor>(scene, inner.level);
    REQUIRE(!streamed.IsNull() && !always.IsNull());
    REQUIRE(AddPayload(scene, streamed, CellPayload) && AddPayload(scene, always, OuterPayload) &&
            SaveInner(scene, inner));
    const ObjectHandle first = EmbedAt(scene, scene.level, InnerId, MoveTo(1000.0, 0.0));
    const ObjectHandle second = EmbedAt(scene, scene.level, InnerId, MoveTo(3000.0, 0.0));
    REQUIRE(!first.IsNull() && !second.IsNull());
    REQUIRE(scene.Save());

    ContextPayloadCooker cooker;
    LevelCookProcessor processor(scene.env.allocator);
    REQUIRE(processor.AddComponentDataCooker(GeneratedType<CookedPayloadComponent>::Id(), cooker));
    CellCookOptions options;
    options.processor = &processor;
    const auto check = [&](uint64 serial, usize mainRows) noexcept {
        EmbedCook cook(scene, serial, options);
        REQUIRE(cook.error == ErrorCode::None && cook.ready);
        REQUIRE(cook.level.asset->componentData.Size() == mainRows);
        for (const ObjectHandle placed : {first, second}) {
            const Guid instance = world.GetEntityId(placed);
            const Guid streamedEntity = Wrapped(instance, world.GetEntityId(streamed));
            const CookedActor* actor = cook.Find(streamedEntity);
            REQUIRE(actor != nullptr && actor->cell != nullptr);
            REQUIRE(actor->cell->componentData.Size() == 1);
            const LevelComponentData* cellRow = DataRow(actor->cell->componentData, streamedEntity);
            const LevelComponentData* mainRow = DataRow(
                cook.level.asset->componentData, Wrapped(instance, world.GetEntityId(always)));
            REQUIRE(cellRow != nullptr && mainRow != nullptr);
            CHECK(cook.level.RowBytesAre(*cellRow, CellPayload));
            CHECK(cook.level.RowBytesAre(*mainRow, OuterPayload));
        }
    };
    check(5, 2);
    CHECK(cooker.main == 0 && cooker.inner == 4 && cooker.found == 4);

    // 바깥 레벨의 행도 있으면 함께 든다. 인스턴스 Actor의 행은 Actor와 함께 사라진다.
    const ObjectHandle own = scene.Spawn<Actor>();
    REQUIRE(!own.IsNull() && AddPayload(scene, own, OuterPayload) &&
            AddPayload(scene, first, OuterPayload));
    REQUIRE(scene.Save());
    cooker.inner = 0;
    cooker.found = 0;
    check(6, 3);
    CHECK(cooker.main == 1 && cooker.inner == 4 && cooker.found == 5);
}

// 편집 행 없이 쿠킹하는 형은 레벨에 행이 없어도 안쪽 Actor마다 감싼 Entity ID의 행을 셀과 주
// 본문에 하나씩 만든다.
TEST(LevelEmbedCook_CooksRowsWithoutEditData) {
    DescriptorScene scene("level-embed-cook-sourceless");
    REQUIRE(scene.ready);
    REQUIRE(EnableStreaming(scene));
    World& world = *scene.world;
    const InnerLevel inner = NewInner(scene, InnerId, "/Game/Maps/Inner");
    REQUIRE(!inner.level.IsNull());
    const ObjectHandle streamed = PointIn<Actor>(scene, inner.level, Vec3d(100.0, 100.0, 0.0));
    const ObjectHandle always = SpawnIn<Actor>(scene, inner.level);
    REQUIRE(!streamed.IsNull() && !always.IsNull());
    REQUIRE(AddPayload(scene, streamed, CellPayload) && AddPayload(scene, always, OuterPayload) &&
            SaveInner(scene, inner));
    const ObjectHandle first = EmbedAt(scene, scene.level, InnerId, MoveTo(1000.0, 0.0));
    const ObjectHandle second = EmbedAt(scene, scene.level, InnerId, MoveTo(3000.0, 0.0));
    REQUIRE(!first.IsNull() && !second.IsNull());
    REQUIRE(scene.Save());
    LevelAsset* saved = EditLevel(scene, InnerId);
    REQUIRE(saved != nullptr && saved->componentData.Size() == 2);
    saved->componentData.Clear();

    SourcelessEmbedCooker cooker;
    LevelCookProcessor processor(scene.env.allocator);
    REQUIRE(processor.AddComponentDataCooker(GeneratedType<CookedPayloadComponent>::Id(), cooker));
    CellCookOptions options;
    options.processor = &processor;
    EmbedCook cook(scene, 31, options);
    REQUIRE(cook.error == ErrorCode::None && cook.ready);
    CHECK(cooker.calls == 4 && cooker.main == 4);
    REQUIRE(cook.level.asset->componentData.Size() == 2);
    for (const ObjectHandle placed : {first, second}) {
        const Guid instance = world.GetEntityId(placed);
        const Guid streamedEntity = Wrapped(instance, world.GetEntityId(streamed));
        const CookedActor* actor = cook.Find(streamedEntity);
        REQUIRE(actor != nullptr && actor->cell != nullptr);
        REQUIRE(actor->cell->componentData.Size() == 1);
        const LevelComponentData* cellRow = DataRow(actor->cell->componentData, streamedEntity);
        const LevelComponentData* mainRow =
            DataRow(cook.level.asset->componentData, Wrapped(instance, world.GetEntityId(always)));
        REQUIRE(cellRow != nullptr && mainRow != nullptr);
        CHECK(cook.level.RowBytesAre(*cellRow, CellPayload));
        CHECK(cook.level.RowBytesAre(*mainRow, CellPayload));
    }
}

// 안쪽 레벨만 쓰는 에셋도 셀의 에셋과 바깥 레벨의 의존이 된다: 셀이 쓰면 Soft, 늘 읽는 Actor가 쓰면
// Hard다. 구운 레벨 에셋 자체는 의존이 아니다.
TEST(LevelEmbedCook_InnerAssetsAreDependencies) {
    DescriptorScene scene("level-embed-cook-assets");
    REQUIRE(scene.ready);
    REQUIRE(EnableStreaming(scene));
    const InnerLevel inner = NewInner(scene, InnerId, "/Game/Maps/Inner");
    REQUIRE(!inner.level.IsNull());
    const ObjectHandle streamed = PointIn<SaveActor>(scene, inner.level, Vec3d(100.0, 100.0, 0.0));
    REQUIRE(!streamed.IsNull() && SetAsset(scene, streamed, BaseId) && SaveInner(scene, inner));
    REQUIRE(!EmbedAt(scene, scene.level, InnerId, MoveTo(1000.0, 0.0)).IsNull());
    REQUIRE(scene.Save());
    {
        const EmbedCook cook(scene, 7, {});
        REQUIRE(cook.error == ErrorCode::None && cook.ready);
        const StreamingCellRecord* cell = cook.level.Cell(0, true, 1, 0, 0);
        REQUIRE(cell != nullptr && cell->assets.Size() == 1);
        CHECK(cell->assets[0].asset == FixedId(BaseId));
        auto contents = ReadPackage(scene.env.allocator, cook.cooked.sink.Bytes(), {});
        REQUIRE(contents);
        CHECK(HasDependency(contents.Value(), BaseId, PackageDependencyKind::Soft));
        CHECK(!HasDependency(contents.Value(), BaseId, PackageDependencyKind::Hard));
        CHECK(!HasDependency(contents.Value(), InnerId, PackageDependencyKind::Soft));
        CHECK(!HasDependency(contents.Value(), InnerId, PackageDependencyKind::Hard));
    }

    const ObjectHandle always = SpawnIn<SaveActor>(scene, inner.level);
    REQUIRE(!always.IsNull() && SetAsset(scene, always, BaseId) && SaveInner(scene, inner));
    const EmbedCook cook(scene, 8, {});
    REQUIRE(cook.error == ErrorCode::None && cook.ready);
    auto contents = ReadPackage(scene.env.allocator, cook.cooked.sink.Bytes(), {});
    REQUIRE(contents);
    CHECK(HasDependency(contents.Value(), BaseId, PackageDependencyKind::Hard));
}

// 약한 참조와 SoftEntityId: 함께 구운 Actor를 가리키면 남고, 인스턴스 Actor나 안쪽 WorldSettings를
// 가리키면 빈다.
TEST(LevelEmbedCook_WeakReferences) {
    DescriptorScene scene("level-embed-cook-weak");
    REQUIRE(scene.ready);
    REQUIRE(EnableStreaming(scene));
    World& world = *scene.world;
    const InnerLevel nested = NewInner(scene, NestedId, "/Game/Maps/Nested");
    const InnerLevel inner = NewInner(scene, InnerId, "/Game/Maps/Inner");
    REQUIRE(!nested.level.IsNull() && !inner.level.IsNull() && SaveInner(scene, nested));
    const Vec3d at(100.0, 100.0, 0.0);
    const ObjectHandle target = PointIn<Actor>(scene, inner.level, at);
    const ObjectHandle toActor = PointIn<Actor>(scene, inner.level, at);
    const ObjectHandle toSettings = PointIn<Actor>(scene, inner.level, at);
    const ObjectHandle toInstance = PointIn<Actor>(scene, inner.level, at);
    const ObjectHandle middle = EmbedAt(scene, inner.level, NestedId, MoveTo(0.0, 0.0));
    const ObjectHandle softActor = PointIn<SaveActor>(scene, inner.level, at);
    const ObjectHandle softInstance = PointIn<SaveActor>(scene, inner.level, at);
    REQUIRE(!softActor.IsNull() && !softInstance.IsNull() &&
            SetTarget(scene, softActor, world.GetEntityId(target)) &&
            SetTarget(scene, softInstance, world.GetEntityId(middle)));
    REQUIRE(!target.IsNull() && !toActor.IsNull() && !toSettings.IsNull() && !toInstance.IsNull() &&
            !middle.IsNull());
    REQUIRE(LinkWeak(scene, toActor, target) &&
            LinkWeak(scene, toSettings, world.LevelWorldSettings(inner.level)) &&
            LinkWeak(scene, toInstance, middle));
    REQUIRE(SaveInner(scene, inner));
    const ObjectHandle placed = EmbedAt(scene, scene.level, InnerId, MoveTo(1000.0, 0.0));
    const ObjectHandle outside = PointActor<Actor>(scene, Vec3d(1100.0, 100.0, 0.0));
    REQUIRE(!placed.IsNull() && !outside.IsNull() && LinkWeak(scene, outside, placed));
    const ObjectHandle softOutside = PointActor<SaveActor>(scene, Vec3d(1100.0, 100.0, 0.0));
    REQUIRE(!softOutside.IsNull() && SetTarget(scene, softOutside, world.GetEntityId(placed)));
    REQUIRE(scene.Save());

    const EmbedCook cook(scene, 9, {});
    REQUIRE(cook.error == ErrorCode::None && cook.ready);
    const Guid instance = world.GetEntityId(placed);
    const CookedActor* kept = cook.Find(Wrapped(instance, world.GetEntityId(toActor)));
    const CookedActor* settings = cook.Find(Wrapped(instance, world.GetEntityId(toSettings)));
    const CookedActor* middleLink = cook.Find(Wrapped(instance, world.GetEntityId(toInstance)));
    const CookedActor* outerLink = cook.Find(world.GetEntityId(outside));
    REQUIRE(kept != nullptr && settings != nullptr && middleLink != nullptr &&
            outerLink != nullptr);
    CHECK(kept->weak);
    CHECK(!settings->weak && !middleLink->weak && !outerLink->weak);
    const CookedActor* softKept = cook.Find(Wrapped(instance, world.GetEntityId(softActor)));
    const CookedActor* softMiddle = cook.Find(Wrapped(instance, world.GetEntityId(softInstance)));
    const CookedActor* softOuter = cook.Find(world.GetEntityId(softOutside));
    REQUIRE(softKept != nullptr && softMiddle != nullptr && softOuter != nullptr);
    CHECK(softKept->target == Wrapped(instance, world.GetEntityId(target)));
    CHECK(softMiddle->target == Guid{} && softOuter->target == Guid{});
}

// 강한 참조가 남지 않는 Actor(인스턴스 Actor, 안쪽 WorldSettings)를 가리키면 쿠킹을 멈춘다. 함께
// 구운 Actor를 가리키면 그대로 남는다.
TEST(LevelEmbedCook_StrongReferences) {
    DescriptorScene scene("level-embed-cook-strong");
    REQUIRE(scene.ready);
    REQUIRE(EnableStreaming(scene));
    World& world = *scene.world;
    const InnerLevel inner = NewInner(scene, InnerId, "/Game/Maps/Inner");
    REQUIRE(!inner.level.IsNull());
    const Vec3d at(100.0, 100.0, 0.0);
    const ObjectHandle target = PointIn<Actor>(scene, inner.level, at);
    const ObjectHandle holder = PointIn<Actor>(scene, inner.level, at);
    REQUIRE(!target.IsNull() && !holder.IsNull() && LinkStrong(scene, holder, target));
    REQUIRE(SaveInner(scene, inner));
    const ObjectHandle placed = EmbedAt(scene, scene.level, InnerId, MoveTo(1000.0, 0.0));
    REQUIRE(!placed.IsNull());
    REQUIRE(scene.Save());
    {
        const EmbedCook cook(scene, 10, {});
        REQUIRE(cook.error == ErrorCode::None && cook.ready);
        const CookedActor* kept =
            cook.Find(Wrapped(world.GetEntityId(placed), world.GetEntityId(holder)));
        REQUIRE(kept != nullptr);
        CHECK(kept->strong);
    }

    const ObjectHandle outside = PointActor<Actor>(scene, at);
    REQUIRE(!outside.IsNull() && LinkStrong(scene, outside, placed));
    REQUIRE(scene.Save());
    CHECK(CookFails(scene, ErrorCode::InvalidArgument, AssetDiagnosticCode::None, MainId));

    REQUIRE(world.DestroyActor(outside));
    REQUIRE(world.Settle());

    // 인스턴스 Actor의 Component를 가리켜도 같다.
    const ObjectHandle rootHolder = PointActor<Actor>(scene, at);
    REQUIRE(!rootHolder.IsNull() && LinkStrong(scene, rootHolder, RootOf(scene, placed)));
    REQUIRE(scene.Save());
    CHECK(CookFails(scene, ErrorCode::InvalidArgument, AssetDiagnosticCode::None, MainId));
    REQUIRE(world.DestroyActor(rootHolder));
    REQUIRE(world.Settle());
    REQUIRE(scene.Save());
    {
        const EmbedCook cook(scene, 11, {});
        CHECK(cook.error == ErrorCode::None && cook.ready);
    }

    const ObjectHandle settingsHolder = PointIn<Actor>(scene, inner.level, at);
    REQUIRE(!settingsHolder.IsNull() &&
            LinkStrong(scene, settingsHolder, world.LevelWorldSettings(inner.level)));
    REQUIRE(SaveInner(scene, inner));
    CHECK(CookFails(scene, ErrorCode::InvalidArgument, AssetDiagnosticCode::None, MainId));
}

// 인스턴스가 다른 Actor에 붙어 있으면 부모를 곱한 자리에 굽고, 인스턴스에 붙어 있던 바깥 Actor는
// 레벨의 그 자리에 남는다.
TEST(LevelEmbedCook_AttachedInstance) {
    DescriptorScene scene("level-embed-cook-attached");
    REQUIRE(scene.ready);
    REQUIRE(EnableStreaming(scene));
    World& world = *scene.world;
    const InnerLevel inner = NewInner(scene, InnerId, "/Game/Maps/Inner");
    REQUIRE(!inner.level.IsNull());
    const ObjectHandle actor = PointIn<Actor>(scene, inner.level, Vec3d(100.0, -100.0, 0.0));
    REQUIRE(!actor.IsNull() && SaveInner(scene, inner));
    const ObjectHandle parent = PointActor<Actor>(scene, Vec3d(3000.0, 100.0, 0.0));
    Transform local = InnerPlace();
    local.translation = Vec3d(2100.0, 0.0, 0.0);
    const ObjectHandle placed = EmbedAt(scene, scene.level, InnerId, local);
    const ObjectHandle child = PointActor<Actor>(scene, Vec3d(10.0, 0.0, 0.0));
    REQUIRE(!parent.IsNull() && !placed.IsNull() && !child.IsNull());
    REQUIRE(Attach(scene, placed, parent) && Attach(scene, child, placed));
    REQUIRE(scene.Save());

    const EmbedCook cook(scene, 12, {});
    REQUIRE(cook.error == ErrorCode::None && cook.ready);
    const CookedActor* moved =
        cook.Find(Wrapped(world.GetEntityId(placed), world.GetEntityId(actor)));
    const CookedActor* left = cook.Find(world.GetEntityId(child));
    REQUIRE(moved != nullptr && left != nullptr);
    CHECK(IsAt(moved->root.translation, Vec3d(5200.0, 200.0, 0.0)));
    CHECK(moved->cell != nullptr && moved->cell == cook.level.Cell(0, true, 5, 0, 0));
    CHECK(IsAt(left->root.translation, Vec3d(5100.0, 110.0, 0.0)));
    CHECK(left->root.rotation.Equals(InnerPlace().rotation, PlaceTolerance));
}

// 바깥이나 안쪽 레벨의 저장한 행이 본문과 다르면 그 레벨을 가리키는 낡은 저장 오류다. 되돌리면
// 쿠킹한다.
TEST(LevelEmbedCook_RefusesStaleRows) {
    DescriptorScene scene("level-embed-cook-stale");
    REQUIRE(scene.ready);
    REQUIRE(EnableStreaming(scene));
    const InnerLevel nested = NewInner(scene, NestedId, "/Game/Maps/Nested");
    const InnerLevel inner = NewInner(scene, InnerId, "/Game/Maps/Inner");
    REQUIRE(!nested.level.IsNull() && !inner.level.IsNull() && SaveInner(scene, nested));
    const ObjectHandle actor = PointIn<Actor>(scene, inner.level, Vec3d(100.0, 100.0, 0.0));
    REQUIRE(!actor.IsNull() && !EmbedAt(scene, inner.level, NestedId, MoveTo(0.0, 0.0)).IsNull() &&
            SaveInner(scene, inner));
    REQUIRE(!EmbedAt(scene, scene.level, InnerId, MoveTo(1000.0, 0.0)).IsNull());
    REQUIRE(scene.Save());

    const Guid entity = scene.world->GetEntityId(actor);
    for (const uint64 id : {MainId, InnerId}) {
        CHECK(IsStale(scene, id, [](LevelAsset& level) noexcept {
            level.embeddedLevels.Clear();
            return true;
        }));
        CHECK(IsStale(scene, id, [](LevelAsset& level) noexcept {
            level.embeddedLevels[0].level = FixedId(MissingLevelId);
            return true;
        }));
        CHECK(IsStale(scene, id, [](LevelAsset& level) noexcept {
            level.embeddedLevels[0].transform.translation.x += 1.0;
            return true;
        }));
        CHECK(IsStale(scene, id, [](LevelAsset& level) noexcept {
            // 빈 Guid보다 큰 값 가운데 가장 작아 entity 순을 지킨다.
            LevelInstanceRow extra = level.embeddedLevels[0];
            extra.entity = Guid{0, 1};
            return level.embeddedLevels.TryInsert(extra, 0).IsOk();
        }));
        CHECK(IsStale(scene, id, [](LevelAsset& level) noexcept {
            return level.streamingDescriptors.TryRemoveAt(0, 1).IsOk();
        }));
    }

    CHECK(IsStale(scene, InnerId,
                  [&](LevelAsset& level) noexcept { return RemoveRow(level, entity); }));
    const EmbedCook cook(scene, 13, {});
    CHECK(cook.error == ErrorCode::None && cook.ready);
}

// 자기를 담는 레벨은 직접이든 중첩이든 멈춘다. 없는 레벨은 NotFound, 레벨이 아닌 에셋은 형 오류다.
TEST(LevelEmbedCook_Refusals) {
    DescriptorScene scene("level-embed-cook-refusals");
    REQUIRE(scene.ready);
    REQUIRE(EnableStreaming(scene));
    World& world = *scene.world;
    const InnerLevel inner = NewInner(scene, InnerId, "/Game/Maps/Inner");
    REQUIRE(!inner.level.IsNull() && SaveInner(scene, inner));
    const ObjectHandle placed = EmbedAt(scene, scene.level, MainId, MoveTo(0.0, 0.0));
    REQUIRE(!placed.IsNull());
    const auto retarget = [&](uint64 id) noexcept {
        return Done(world.With<LevelInstanceActor>(
                   placed,
                   [&](LevelInstanceActor& value) noexcept {
                       return value.level.TryAssign(FixedId(id), "").IsOk();
                   })) &&
               scene.Save().IsOk();
    };
    REQUIRE(scene.Save());
    CHECK(CookFails(scene, ErrorCode::InvalidArgument, AssetDiagnosticCode::UnsupportedCycle,
                    MainId));

    REQUIRE(retarget(InnerId));
    CHECK(EmbedCook(scene, 14, {}).error == ErrorCode::None);
    REQUIRE(Embed(scene, inner.level, MainId) && SaveInner(scene, inner));
    CHECK(CookFails(scene, ErrorCode::InvalidArgument, AssetDiagnosticCode::UnsupportedCycle,
                    MainId));

    REQUIRE(retarget(MissingLevelId));
    CHECK(CookFails(scene, ErrorCode::NotFound, AssetDiagnosticCode::MissingDependency, MainId));

    REQUIRE(retarget(BaseId));
    CellCook cooked(scene.env.allocator);
    CHECK(!CookMain(scene, cooked, {}));
    CHECK(cooked.failure.code == AssetDiagnosticCode::TypeMismatch);
    CHECK(cooked.failure.related == FixedId(BaseId));
}

// 중첩은 64단계까지 굽고 한 단계 더 깊으면 CapacityExceeded다.
TEST(LevelEmbedCook_DepthLimit) {
    DescriptorScene scene("level-embed-cook-depth");
    REQUIRE(scene.ready);
    REQUIRE(EnableStreaming(scene));
    World& world = *scene.world;
    // 가장 깊은 레벨부터 만든다: 번호 n의 레벨은 n + 1을 굽는다.
    InnerLevel last;
    ObjectHandle deepest;
    for (uint32 depth = DeepestLevel + 1; depth > 0; --depth) {
        auto path = TryFormat(scene.env.allocator, "/Game/Maps/Deep{}", depth);
        REQUIRE(path);
        String text(scene.env.allocator);
        REQUIRE(text.TryAssign(path.Value().View()));
        const InnerLevel level = NewInner(scene, DeepId + depth, text.CStr());
        REQUIRE(!level.level.IsNull());
        if (depth <= DeepestLevel) {
            const ObjectHandle placed =
                EmbedAt(scene, level.level, DeepId + depth + 1, MoveTo(0.0, 0.0));
            REQUIRE(!placed.IsNull());
            if (depth == DeepestLevel) {
                last = level;
                deepest = placed;
            }
        }

        REQUIRE(SaveInner(scene, level));
    }

    REQUIRE(!EmbedAt(scene, scene.level, DeepId + 1, MoveTo(0.0, 0.0)).IsNull());
    REQUIRE(scene.Save());
    CHECK(CookFails(scene, ErrorCode::CapacityExceeded, AssetDiagnosticCode::None, MainId));

    REQUIRE(world.DestroyActor(deepest));
    REQUIRE(world.Settle());
    REQUIRE(SaveInner(scene, last));
    const EmbedCook cook(scene, 15, {});
    CHECK(cook.error == ErrorCode::None && cook.ready);
}

// 다시 쿠킹하면 배치마다 같은 byte이고, 쿠킹이 두 레벨의 에디터 객체를 바꾸지 않는다.
TEST(LevelEmbedCook_DeterministicAndReadOnly) {
    DescriptorScene scene("level-embed-cook-deterministic");
    REQUIRE(scene.ready);
    REQUIRE(EnableStreaming(scene));
    const InnerLevel inner = NewInner(scene, InnerId, "/Game/Maps/Inner");
    REQUIRE(!inner.level.IsNull());
    for (const double x : {100.0, 1100.0, 2100.0}) {
        REQUIRE(!PointIn<SaveActor>(scene, inner.level, Vec3d(x, 100.0, 0.0)).IsNull());
    }

    REQUIRE(PlaceSavePlacement(scene, inner.level) && SaveInner(scene, inner));
    REQUIRE(!EmbedAt(scene, scene.level, InnerId, InnerPlace()).IsNull() &&
            !EmbedAt(scene, scene.level, InnerId, MoveTo(-3000.0, 0.0)).IsNull());
    REQUIRE(scene.Save());
    struct Snapshot {
        BulkDataRef body;
        uint32 actors = 0;
        usize descriptors = 0;
        usize embedded = 0;
    };
    const auto snapshot = [&](uint64 id) noexcept {
        Snapshot out;
        if (const LevelAsset* level = scene.Asset(id)) {
            out = {level->body, level->actorCount, level->streamingDescriptors.Size(),
                   level->embeddedLevels.Size()};
        }

        return out;
    };
    const Snapshot before[] = {snapshot(MainId), snapshot(InnerId)};
    REQUIRE(before[0].embedded == 2 && before[1].descriptors != 0);

    CellCookOptions packed;
    packed.codec = CookBulkCodec::Zstd;
    CellCookOptions inside;
    inside.sidecar = false;
    uint64 serial = 16;
    for (const CellCookOptions& options : {CellCookOptions{}, packed, inside}) {
        const EmbedCook first(scene, serial, options);
        const EmbedCook second(scene, serial + 1, options);
        serial += 2;
        REQUIRE(first.error == ErrorCode::None && first.ready && second.error == ErrorCode::None);
        CHECK(first.actors.Size() == 7 && first.placements.Size() == 2);
        CHECK(SameBytes(first.cooked.sink.Bytes(), second.cooked.sink.Bytes()));
        CHECK(SameBytes(first.cooked.sidecar.Bytes(), second.cooked.sidecar.Bytes()));
    }

    const Snapshot after[] = {snapshot(MainId), snapshot(InnerId)};
    for (usize index = 0; index < 2; ++index) {
        CHECK(after[index].body == before[index].body &&
              after[index].actors == before[index].actors &&
              after[index].descriptors == before[index].descriptors &&
              after[index].embedded == before[index].embedded);
    }
}

// 스트리밍을 켜지 않은 레벨은 굽지 않는다: 인스턴스 Actor가 본문에 남고 안쪽 Actor는 없다.
// Standalone 인스턴스는 스트리밍 레벨에서도 그대로 셀에 남는다.
TEST(LevelEmbedCook_LeavesOtherInstances) {
    DescriptorScene scene("level-embed-cook-other");
    REQUIRE(scene.ready);
    World& world = *scene.world;
    const InnerLevel inner = NewInner(scene, InnerId, "/Game/Maps/Inner");
    REQUIRE(!inner.level.IsNull());
    const ObjectHandle actor = PointIn<Actor>(scene, inner.level, Vec3d(100.0, 100.0, 0.0));
    REQUIRE(!actor.IsNull() && SaveInner(scene, inner));
    const ObjectHandle placed = EmbedAt(scene, scene.level, InnerId, MoveTo(1100.0, 100.0));
    REQUIRE(!placed.IsNull());
    REQUIRE(scene.Save());
    const Guid instance = world.GetEntityId(placed);
    const Guid embedded = Wrapped(instance, world.GetEntityId(actor));
    {
        const EmbedCook cook(scene, 30, {});
        REQUIRE(cook.error == ErrorCode::None && cook.ready);
        CHECK(cook.level.asset->streamingCells.IsEmpty());
        CHECK(cook.Has(instance) && !cook.Has(embedded));
    }

    REQUIRE(EnableStreaming(scene));
    REQUIRE(Done(world.With<LevelInstanceActor>(placed, [](LevelInstanceActor& value) noexcept {
        value.runtimeBehavior = LevelInstanceRuntimeBehavior::Standalone;
        return true;
    })));
    REQUIRE(scene.Save());
    const EmbedCook cook(scene, 31, {});
    REQUIRE(cook.error == ErrorCode::None && cook.ready);
    const CookedActor* kept = cook.Find(instance);
    REQUIRE(kept != nullptr);
    CHECK(kept->cell != nullptr && !cook.Has(embedded));
}

} // namespace rocks::level_embed_cook_tests_file
