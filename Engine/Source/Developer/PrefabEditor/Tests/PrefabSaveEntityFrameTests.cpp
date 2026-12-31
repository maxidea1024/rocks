#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Prefab/PrefabAlias.h>
#include <Prefab/PrefabArchetype.h>
#include <Prefab/PrefabInstance.h>
#include <Prefab/PrefabSpawn.h>
#include "PrefabSaveTestScene.h"

// 파생 틀 있는 중첩 저장 시험이다(Docs/Design/Prefab/24-Pf7e3OneLevel.ko.md 16.33.2절 O2·O3 —
// PF7e3a): 틀 있는 추적 인스턴스를 중첩으로 저장하면 배치 기록이 틀을 지니고(저장 대조 길이 틀로
// 계산한 Entity를 받아들인다), 다시 열어도 모양 규칙을 지나며 펼친 원형의 노드 Entity가 틀을
// 따른다. 틀 + 안쪽 Entity 경로가 한도를 넘는 저장과 정규형이 아닌 배치 틀의 해석은 거부한다.
namespace rocks::prefab_placement_test::save_entity_frame_file {

namespace {

using namespace save_test;

constexpr Guid FrameHead{0x4652534156480000ull, 1};
constexpr Guid FrameTail{0x4652534156540000ull, 2};
// 틀 경계 시험의 바깥 prefab이다(OuterId를 중첩으로 담는다).
constexpr uint64 HolderId = 5761;
constexpr const char* HolderPath = "/Game/Prefabs/FrameHolder";
constexpr uint64 BoundaryId = 5762;
constexpr const char* BoundaryPath = "/Game/Prefabs/FrameBoundary";
// 긴 틀 원소의 high 값이다.
constexpr uint64 LongFrameHigh = 0x4c4f4e4746520000ull;

// 원소 count개짜리 틀이다(원소마다 다른 값).
Array<Guid> LongFrame(Allocator& allocator, usize count) noexcept {
    Array<Guid> frame(allocator);
    for (usize index = 0; index < count; ++index) {
        CHECK(frame.TryPushBack(Guid{LongFrameHigh, uint64{index} + 1}));
    }

    return frame;
}

} // namespace

// 틀 [A, B]인 추적 인스턴스를 중첩으로 저장하면 배치 기록에 틀이 남는다. 패키지를 닫고 다시 열어도
// 틀과 v2 revision이 그대로이고 Loaded 모양 규칙을 지난다. 펼친 원형의 중첩 노드는 주소 열쇠
// ([N], X)와 Entity AddressEntity([A, B], 잎 Entity)로 갈리고, 그 prefab을 놓으면 중첩 Actor
// Entity가 Derive(놓은 인스턴스, 그 Entity)다.
TEST(PrefabEditing_SaveFramedNestedPlacement) {
    SaveScene save("prefab-save-framed-nested");
    REQUIRE(save.ready);
    const Guid frame[] = {FrameHead, FrameTail};
    const Span<const Guid> frameView(frame, 2);
    auto placed = save.Place(FirstInstance, PrefabId, At(FirstX, 0.0, 0.0), nullptr, frameView);
    REQUIRE(placed);
    const PrefabInstanceRecord* leafRecord = save.side.prefabs->FindInstance(placed.Value());
    REQUIRE(leafRecord != nullptr);
    const SharedPtr<const PrefabArchetype> leaf = leafRecord->archetype;
    const PrefabInstanceId ids[] = {placed.Value()};
    REQUIRE(save.Save(save.Input(ids)));
    {
        const PrefabAsset* asset = save.Asset(OuterId);
        REQUIRE(asset != nullptr);
        REQUIRE(asset->nested.Size() == 1);
        CHECK(SamePrefabInstancePath(asset->nested[0].entityFrame.View(), frameView));
    }

    REQUIRE(save.scene.set->Close(FixedId(OuterId)));
    {
        const PrefabAsset* reopened = save.Asset(OuterId);
        REQUIRE(reopened != nullptr);
        REQUIRE(reopened->nested.Size() == 1);
        CHECK(SamePrefabInstancePath(reopened->nested[0].entityFrame.View(), frameView));
        AssetDiagnostic diagnostic;
        CHECK(ValidatePrefabComposition(save.scene.env.allocator, *reopened,
                                        PrefabOverrideSource::Loaded, &diagnostic));
        auto recount = ComputePrefabContentRevision(save.scene.env.names, Span<const uint8>(),
                                                    Span<const PrefabNodeInfo>(),
                                                    MakePrefabCompositionView(*reopened));
        REQUIRE(recount);
        CHECK(reopened->contentRevision == recount.Value());
    }

    auto archetype = save.Archetype(OuterId);
    REQUIRE(archetype);
    const PrefabArchetype& expanded = *archetype.Value().archetype;
    REQUIRE(expanded.NodeCount() == leaf->NodeCount());
    const Guid address[] = {FirstInstance};
    for (uint32 node = 0; node < leaf->NodeCount(); ++node) {
        const Guid guid = leaf->NodeInfo()[node].node;
        auto found = expanded.FindNode(Span<const Guid>(address, 1), guid);
        REQUIRE(found);
        CHECK(expanded.NodeKey(found.Value()) ==
              DerivePrefabAddressEntity(Span<const Guid>(address, 1), guid));
        CHECK(expanded.NodeEntity(found.Value()) ==
              DerivePrefabAddressEntity(frameView, leaf->NodeEntity(node)));
        CHECK(expanded.AddressEntity(Span<const Guid>(address, 1), guid) ==
              expanded.NodeEntity(found.Value()));
    }

    // 원형에 없는 주소(고아)는 가장 긴 접두 행의 Entity 경로로 계산한다.
    constexpr Guid Orphan{0x4f525048414e0000ull, 9};
    CHECK(expanded.AddressEntity(Span<const Guid>(address, 1), Orphan) ==
          DerivePrefabAddressEntity(frameView, Orphan));

    // 저장한 prefab을 놓으면 중첩 Actor Entity는 놓은 인스턴스 Guid와 틀 Entity로 정해진다.
    REQUIRE(save.NewPrefab(HolderId, HolderPath));
    auto outer = save.Place(SecondInstance, OuterId, At(0.0, SecondY, 0.0));
    REQUIRE(outer);
    PrefabNodeAddress first(save.scene.env.allocator);
    first.node = leaf->NodeInfo()[0].node;
    REQUIRE(first.instancePath.TryPushBack(FirstInstance));
    auto handle = FindPrefabNode(*save.side.prefabs, outer.Value(), first);
    REQUIRE(handle);
    auto spawnedEntity = save.side.world->GetEntityId(handle.Value());
    CHECK(spawnedEntity ==
          DerivePrefabEntityId(SecondInstance,
                               DerivePrefabAddressEntity(frameView, leaf->NodeEntity(0))));
}

// 틀 길이 + 중첩 prefab 안 가장 긴 Entity 경로가 MaxPrefabEntityPathDepth를 넘는 저장은
// InvalidArgument·PrefabDepthExceeded이고 패키지는 그대로다. 하나 짧은 틀은 저장된다(경계 대조).
TEST(PrefabEditing_SaveRejectsFramedEntityPathOverLimit) {
    SaveScene save("prefab-save-framed-limit");
    REQUIRE(save.ready);
    // OuterId = 중첩 PrefabId 하나(안쪽 Entity 경로 길이 1).
    auto inner = save.Place(FirstInstance, PrefabId, At(FirstX, 0.0, 0.0));
    REQUIRE(inner);
    const PrefabInstanceId innerIds[] = {inner.Value()};
    REQUIRE(save.Save(save.Input(innerIds)));

    REQUIRE(save.NewPrefab(HolderId, HolderPath));
    const Array<Guid> over = LongFrame(save.scene.env.allocator, MaxPrefabEntityPathDepth);
    auto tooDeep = save.Place(SecondInstance, OuterId, At(0.0, SecondY, 0.0), nullptr, over.View());
    REQUIRE(tooDeep);
    const PrefabInstanceId overIds[] = {tooDeep.Value()};
    CheckRefused(save, save.Input(overIds), HolderId, ErrorCode::InvalidArgument,
                 AssetDiagnosticCode::PrefabDepthExceeded, "framed entity path over the limit");

    REQUIRE(save.NewPrefab(BoundaryId, BoundaryPath));
    const Array<Guid> fits = LongFrame(save.scene.env.allocator, MaxPrefabEntityPathDepth - 1);
    auto boundary = save.Place(ThirdInstance, OuterId, Transform{}, nullptr, fits.View());
    REQUIRE(boundary);
    const PrefabInstanceId boundaryIds[] = {boundary.Value()};
    REQUIRE(save.Save(save.Input(boundaryIds), BoundaryId));
    const PrefabAsset* asset = save.Asset(BoundaryId);
    REQUIRE(asset != nullptr);
    REQUIRE(asset->nested.Size() == 1);
    CHECK(asset->nested[0].entityFrame.Size() == MaxPrefabEntityPathDepth - 1);
}

// 배치 해석은 정규형이 아닌 틀([instanceGuid] 한 원소·빈 원소)을 손상으로 본다
// (CorruptData·CorruptPackage).
TEST(PrefabEditing_ResolvePlacementRejectsNonCanonicalFrame) {
    SaveScene save("prefab-save-framed-resolve");
    REQUIRE(save.ready);
    PrefabPlacement placement(save.scene.env.allocator);
    placement.instanceGuid = FirstInstance;
    REQUIRE(placement.prefab.TryAssign(FixedId(PrefabId), StringView()));
    AssetDiagnostic failure;
    REQUIRE(ResolvePrefabPlacement(*save.side.placements, placement, &failure));

    REQUIRE(placement.entityFrame.TryPushBack(FirstInstance));
    auto self = ResolvePrefabPlacement(*save.side.placements, placement, &failure);
    REQUIRE(!self);
    CHECK(self.Error() == ErrorCode::CorruptData);
    CHECK(failure.code == AssetDiagnosticCode::CorruptPackage);

    placement.entityFrame.Clear();
    REQUIRE(placement.entityFrame.TryPushBack(FrameHead));
    REQUIRE(placement.entityFrame.TryPushBack(Guid{}));
    auto zero = ResolvePrefabPlacement(*save.side.placements, placement, &failure);
    REQUIRE(!zero);
    CHECK(zero.Error() == ErrorCode::CorruptData);
    CHECK(failure.code == AssetDiagnosticCode::CorruptPackage);
}

} // namespace rocks::prefab_placement_test::save_entity_frame_file
