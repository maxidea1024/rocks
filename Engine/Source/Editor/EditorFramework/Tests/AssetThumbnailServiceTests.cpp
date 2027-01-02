#include "AssetThumbnailTestSupport.h"

#include <Base/Compiler.h>
#include <Core/Function.h>
#include <Core/Lifetime/ModuleLease.h>
#include <EditorBackend/AssetEditing/AssetOperationReport.h>
#include <Platform/Atomics.h>
#include <Task/WorkerScheduler.h>
#include <TestSupport/Test.h>

// 에셋 썸네일 키와 서비스의 시험이다(Docs/Design/RocksStrata 52.6절): 키는 의존이 바뀌어도
// 바뀜, 파일에 있으면 만들지 않음, 먼저 요청한 것부터 하나씩, 놓은 요청은 만들지 않음, 막는 동안
// 시작하지 않음, 저장하지 않은 변경은 메모리에만, 실패는 내용이 바뀔 때까지, 새 그림이 올 때까지 앞
// 그림, 메모리 상한.
#if ROCKS_WITH_EDITOR_DATA

namespace asset_thumbnail_service_tests_file {

using namespace rocks;
using namespace asset_thumbnail_test;

TEST(AssetThumbnailKey_FollowsContentAndDependencies) {
    ThumbnailRig rig;
    REQUIRE(rig.Prepare());
    const ContentHash axle = rig.KeyOf(AxleId);
    const ContentHash wheel = rig.KeyOf(WheelId);
    const ContentHash cart = rig.KeyOf(CartId);
    CHECK(!(axle == wheel));
    CHECK(!(axle == rig.KeyOf(AxleId, 2)));
    CHECK(axle == rig.KeyOf(AxleId));

    // 쓰는 에셋이 바뀌면 쓰는 쪽의 키도 바뀐다.
    REQUIRE(rig.Save(AxleId, 5));
    CHECK(!(axle == rig.KeyOf(AxleId)));
    CHECK(wheel == rig.KeyOf(WheelId));
    CHECK(!(cart == rig.KeyOf(CartId)));

    Array<AssetId> closure(rig.env.allocator);
    REQUIRE(MakeAssetThumbnailKey(rig.Index(), FixedId(CartId), 1, closure));
    REQUIRE(closure.Size() == 2);
    CHECK(closure[0] == FixedId(AxleId));
    CHECK(closure[1] == FixedId(CartId));
    CHECK(MakeAssetThumbnailKey(rig.Index(), FixedId(FirstExtraId), 1, closure).Error() ==
          ErrorCode::NotFound);
}

// 저장하지 않은 패키지는 지금 가리키는 에셋도 따른다. 색인은 저장된 의존만 안다.
TEST(AssetThumbnailKey_FollowsUnsavedReferences) {
    ThumbnailRig rig;
    REQUIRE(rig.Prepare());
    EditorPackageSet& packages = rig.scene.session.Packages();
    Array<AssetId> closure(rig.env.allocator);
    const auto saved =
        MakeAssetThumbnailKey(rig.Index(), FixedId(CartId), 1, closure, {.packages = &packages});
    REQUIRE(saved);
    CHECK(saved.Value() == rig.KeyOf(CartId) && closure.Size() == 2);

    REQUIRE(rig.Relink(WheelId));
    const auto edited =
        MakeAssetThumbnailKey(rig.Index(), FixedId(CartId), 1, closure, {.packages = &packages});
    REQUIRE(edited && closure.Size() == 3);
    bool hasWheel = false;
    for (const AssetId& reached : closure) {
        hasWheel = hasWheel || reached == FixedId(WheelId);
    }

    CHECK(hasWheel && !(edited.Value() == saved.Value()));
}

// 대신 놓는 에셋과 거기서 닿는 에셋도 키에 들어간다.
TEST(AssetThumbnailKey_MixesSubject) {
    ThumbnailRig rig;
    REQUIRE(rig.Prepare());
    Array<AssetId> closure(rig.env.allocator);
    const auto keyWith = [&rig, &closure](uint64 subject) noexcept {
        auto key = MakeAssetThumbnailKey(rig.Index(), FixedId(WheelId), 1, closure,
                                         {.subject = FixedId(subject)});
        CHECK(key);
        return key ? key.Value() : ContentHash{};
    };
    const ContentHash withCart = keyWith(CartId);
    REQUIRE(closure.Size() == 3);
    CHECK(!(withCart == rig.KeyOf(WheelId)));
    CHECK(!(withCart == keyWith(AxleId)));

    REQUIRE(rig.Save(AxleId, 7));
    CHECK(!(withCart == keyWith(CartId)));
    // 색인에 없는 것도 "없음"으로 들어간다.
    CHECK(!(keyWith(FirstExtraId) == rig.KeyOf(WheelId)));
}

// Soft 의존은 따르라고 한 때만, 대상과 같은 타입에서만 따른다.
TEST(AssetThumbnailKey_FollowsSoftWhenAsked) {
    ThumbnailRig rig;
    REQUIRE(rig.Prepare());
    REQUIRE(rig.CreateSoftLink("/Game/Kit/Inner", InnerId, WheelId));
    REQUIRE(rig.CreateSoftLink("/Game/Kit/Outer", OuterId, InnerId));
    Array<AssetId> closure(rig.env.allocator);
    REQUIRE(MakeAssetThumbnailKey(rig.Index(), FixedId(OuterId), 1, closure));
    CHECK(closure.Size() == 1);

    auto followed =
        MakeAssetThumbnailKey(rig.Index(), FixedId(OuterId), 1, closure, {.followsSoft = true});
    REQUIRE(followed);
    CHECK(closure.Size() == 3);
    REQUIRE(rig.Save(WheelId, 9));
    auto changed =
        MakeAssetThumbnailKey(rig.Index(), FixedId(OuterId), 1, closure, {.followsSoft = true});
    REQUIRE(changed);
    CHECK(!(followed.Value() == changed.Value()));
}

// 이름을 그리는 종류만 이름을 바꾸면 키가 바뀐다. 폴더만 옮기면 그대로다.
TEST(AssetThumbnailKey_FollowsNameWhenShown) {
    ThumbnailRig rig;
    REQUIRE(rig.Prepare());
    Array<AssetId> closure(rig.env.allocator);
    const auto keyOf = [&rig, &closure](bool showsName) noexcept {
        auto key = MakeAssetThumbnailKey(rig.Index(), FixedId(WheelId), 1, closure,
                                         {.showsName = showsName});
        CHECK(key);
        return key ? key.Value() : ContentHash{};
    };
    const ContentHash named = keyOf(true);
    const ContentHash plain = keyOf(false);
    CHECK(!(named == plain) && plain == rig.KeyOf(WheelId));

    editor::AssetOperationReport report(rig.env.allocator);
    REQUIRE(rig.scene.session.Move("/Game/Kit/Wheel", "/Game/Other/Wheel", report));
    CHECK(named == keyOf(true) && plain == keyOf(false));
    REQUIRE(rig.scene.session.Rename("/Game/Other/Wheel", "Tire", report));
    CHECK(!(named == keyOf(true)) && plain == keyOf(false));
}

// 찍어 두는 그림의 키는 내용이 바뀌어도 같다.
TEST(AssetThumbnailKey_SnapshotIgnoresContent) {
    ThumbnailRig rig;
    REQUIRE(rig.Prepare());
    Array<AssetId> closure(rig.env.allocator);
    const auto keyOf = [&rig, &closure](uint64 id, uint32 version) noexcept {
        auto key =
            MakeAssetThumbnailKey(rig.Index(), FixedId(id), version, closure, {.isSnapshot = true});
        CHECK(key);
        CHECK(closure.IsEmpty());
        return key ? key.Value() : ContentHash{};
    };
    const ContentHash cart = keyOf(CartId, 1);
    CHECK(!(cart == keyOf(AxleId, 1)));
    CHECK(!(cart == keyOf(CartId, 2)));
    CHECK(!(cart == rig.KeyOf(CartId)));
    REQUIRE(rig.Save(AxleId, 8));
    CHECK(cart == keyOf(CartId, 1));
    CHECK(
        MakeAssetThumbnailKey(rig.Index(), FixedId(FirstExtraId), 1, closure, {.isSnapshot = true})
            .Error() == ErrorCode::NotFound);
}

TEST(AssetThumbnailService_PaintsOnceThenReadsFile) {
    ThumbnailRig rig;
    REQUIRE(rig.Prepare());
    CHECK(rig.StateOf(AxleId) == AssetThumbnailState::Unavailable);
    CHECK(rig.service->Request(AssetId{}).Error() == ErrorCode::InvalidArgument);

    AssetThumbnailToken axle = rig.Request(AxleId);
    CHECK(axle.IsValid());
    CHECK(rig.StateOf(AxleId) == AssetThumbnailState::Pending);
    rig.Settle();
    const auto view = rig.service->Find(FixedId(AxleId));
    CHECK(view.state == AssetThumbnailState::Ready);
    CHECK(view.texture != ui::NoUiTexture);
    CHECK(view.width == static_cast<uint32>(JobWidth));
    CHECK(view.height == static_cast<uint32>(JobHeight));
    CHECK(rig.service->PaintedCount() == 1);
    CHECK(rig.jobs.live == 0);
    CHECK(rig.store.Has(rig.KeyOf(AxleId)));
    // 렌더 타깃은 놓고 그림 하나만 남는다.
    CHECK(rig.renderer.LiveTextures() == 1);

    // 새 서비스(다시 띄운 에디터)는 파일에서 읽는다.
    axle.Reset();
    rig.service.Reset();
    CHECK(rig.renderer.LiveTextures() == 0);
    auto again = UniquePtr<AssetThumbnailService>::TryMake(
        rig.env.allocator, rig.env.allocator,
        AssetThumbnailService::Sources{.index = rig.Index(),
                                       .kinds = rig.kinds,
                                       .extensions = rig.extensions,
                                       .renderer = rig.renderer,
                                       .store = rig.store,
                                       .makeTarget = rig.MakeTarget(),
                                       .releaseTarget = rig.ReleaseTarget()});
    REQUIRE(again);
    rig.service = Move(again.Value());
    axle = rig.Request(AxleId);
    rig.Settle();
    CHECK(rig.StateOf(AxleId) == AssetThumbnailState::Ready);
    CHECK(rig.service->PaintedCount() == 0);
    CHECK(rig.jobs.made.Size() == 1);
}

// 한 번에 하나씩, 먼저 요청한 것부터 만든다. 놓은 요청은 줄에서 빠진다.
TEST(AssetThumbnailService_PaintsInRequestOrder) {
    ThumbnailRig rig;
    REQUIRE(rig.Prepare());
    rig.jobs.isReady = false;
    AssetThumbnailToken wheel = rig.Request(WheelId);
    AssetThumbnailToken axle = rig.Request(AxleId);
    AssetThumbnailToken cart = rig.Request(CartId);
    for (uint32 step = 0; step < 8; ++step) {
        rig.service->Tick(rig.now);
    }

    CHECK(rig.jobs.live == 1);
    REQUIRE(rig.jobs.made.Size() == 1);
    CHECK(rig.jobs.made[0] == FixedId(WheelId));

    axle.Reset();
    // 만들던 것은 놓아도 끝낸다.
    wheel.Reset();
    rig.jobs.isReady = true;
    rig.Settle();
    REQUIRE(rig.jobs.made.Size() == 2);
    CHECK(rig.jobs.made[1] == FixedId(CartId));
    CHECK(rig.store.Has(rig.KeyOf(WheelId)));
    CHECK(!rig.store.Has(rig.KeyOf(AxleId)));
    CHECK(rig.StateOf(CartId) == AssetThumbnailState::Ready);
}

// 파일이 없는 파생 에셋이다. 키는 레시피가 정한 내용을 따르고, 색인에서 빠지면 그림을 내린다.
TEST(AssetThumbnailService_FollowsDerivedAssets) {
    constexpr uint64 DerivedId = FirstExtraId;
    ThumbnailRig rig;
    REQUIRE(rig.Prepare());
    AssetIndex& index = rig.scene.session.Service().Index();
    const auto insert = [&index](uint8 content) noexcept {
        AssetIndexEntry entry(index.GetAllocator());
        entry.id = FixedId(DerivedId);
        entry.type = GeneratedType<EditableAsset>::Id();
        entry.derived = true;
        entry.contentHash.bytes[0] = content;
        return index.InsertDerivedAsset(Move(entry), DerivedAssetRecipe(index.GetAllocator()));
    };
    AssetThumbnailToken axle = rig.Request(AxleId);
    AssetThumbnailToken derived = rig.Request(DerivedId);
    rig.Settle();
    CHECK(rig.StateOf(DerivedId) == AssetThumbnailState::Unavailable);
    CHECK(rig.service->PaintedCount() == 1);

    REQUIRE(insert(1));
    const ContentHash first = rig.KeyOf(DerivedId);
    rig.Settle();
    CHECK(rig.StateOf(DerivedId) == AssetThumbnailState::Ready);
    CHECK(rig.service->PaintedCount() == 2 && rig.store.Has(first));

    index.RemoveUnsavedDerivedAsset(FixedId(DerivedId));
    rig.Settle();
    CHECK(rig.StateOf(DerivedId) == AssetThumbnailState::Unavailable);
    CHECK(rig.StateOf(AxleId) == AssetThumbnailState::Ready);

    // 같은 id라도 내용이 다르면 다른 그림이다(생성기의 판이 올랐을 때).
    REQUIRE(insert(2));
    CHECK(!(rig.KeyOf(DerivedId) == first));
    rig.Settle();
    CHECK(rig.service->PaintedCount() == 3);
    index.RemoveUnsavedDerivedAsset(FixedId(DerivedId));
}

TEST(AssetThumbnailService_WaitsForGate) {
    ThumbnailRig rig;
    REQUIRE(rig.Prepare());
    rig.isGateOpen = false;
    AssetThumbnailToken cart = rig.Request(CartId);
    rig.Settle();
    // 막힌 만들기는 할 일로 세지 않는다(셸이 쉰다).
    CHECK(rig.jobs.made.IsEmpty());
    CHECK(rig.StateOf(CartId) == AssetThumbnailState::Pending);

    rig.isGateOpen = true;
    rig.Settle();
    CHECK(rig.StateOf(CartId) == AssetThumbnailState::Ready);
}

// 저장하지 않은 변경은 그것을 쓰는 에셋까지 새로 만들고 메모리에만 둔다. 저장된 모습으로 돌아가면
// 파일에서 읽는다.
TEST(AssetThumbnailService_ShowsUnsavedEditsInMemoryOnly) {
    ThumbnailRig rig;
    REQUIRE(rig.Prepare());
    AssetThumbnailToken cart = rig.Request(CartId);
    AssetThumbnailToken wheel = rig.Request(WheelId);
    rig.Settle();
    REQUIRE(rig.jobs.made.Size() == 2);
    REQUIRE(rig.store.saved.Size() == 2);
    const uint32 reads = rig.store.reads;

    rig.Edit(AxleId);
    rig.Settle();
    REQUIRE(rig.jobs.made.Size() == 3);
    CHECK(rig.jobs.made[2] == FixedId(CartId));
    CHECK(rig.StateOf(CartId) == AssetThumbnailState::Ready);
    CHECK(rig.store.saved.Size() == 2);
    CHECK(rig.store.reads == reads);

    // 만드는 도중에 또 고치면 버리고 마지막 것으로 만든다.
    rig.jobs.isReady = false;
    rig.Edit(AxleId);
    rig.service->Tick(rig.now);
    REQUIRE(rig.jobs.live == 1);
    CHECK(rig.jobs.made.Size() == 4);
    rig.Edit(AxleId);
    rig.jobs.isReady = true;
    rig.Settle();
    CHECK(rig.jobs.made.Size() == 5);
    CHECK(rig.store.saved.Size() == 2);

    rig.Unedit();
    rig.Settle();
    CHECK(rig.StateOf(CartId) == AssetThumbnailState::Ready);
    CHECK(rig.jobs.made.Size() == 5);
    CHECK(rig.store.reads == reads + 1);
}

TEST(AssetThumbnailService_FailureWaitsForChange) {
    ThumbnailRig rig;
    REQUIRE(rig.Prepare());
    rig.jobs.prepareError = ErrorCode::Unsupported;
    AssetThumbnailToken axle = rig.Request(AxleId);
    rig.Settle();
    CHECK(rig.StateOf(AxleId) == AssetThumbnailState::Unavailable);
    CHECK(rig.jobs.made.Size() == 1);

    // 다시 요청해도 같은 내용은 다시 만들지 않는다.
    axle.Reset();
    rig.Settle();
    axle = rig.Request(AxleId);
    rig.Settle();
    CHECK(rig.jobs.made.Size() == 1);

    rig.jobs.prepareError = ErrorCode::None;
    REQUIRE(rig.Save(AxleId, 3));
    rig.Settle();
    CHECK(rig.jobs.made.Size() == 2);
    CHECK(rig.StateOf(AxleId) == AssetThumbnailState::Ready);
}

// 내용이 바뀌면 새 그림이 올 때까지 앞 그림을 보인다. 만들던 것은 버리고 새 내용으로 만든다.
TEST(AssetThumbnailService_KeepsOldImageUntilReplaced) {
    ThumbnailRig rig;
    REQUIRE(rig.Prepare());
    uint32 changes = 0;
    auto requested = rig.service->Request(
        FixedId(CartId),
        AssetThumbnailService::ChangeHandler::CreateLambda([&changes]() noexcept { ++changes; }));
    REQUIRE(requested);
    rig.Settle();
    CHECK(changes == 1);
    const ui::UiTextureId first = rig.service->Find(FixedId(CartId)).texture;

    rig.jobs.isReady = false;
    REQUIRE(rig.Save(AxleId, 7));
    for (uint32 step = 0; step < 8; ++step) {
        rig.service->Tick(rig.now);
    }

    REQUIRE(rig.jobs.live == 1);
    CHECK(rig.StateOf(CartId) == AssetThumbnailState::Ready);
    CHECK(rig.service->Find(FixedId(CartId)).texture == first);
    CHECK(changes == 1);

    const ContentHash middle = rig.KeyOf(CartId);
    REQUIRE(rig.Save(AxleId, 8));
    rig.jobs.isReady = true;
    rig.Settle();
    CHECK(rig.service->Find(FixedId(CartId)).texture != first);
    CHECK(changes == 2);
    CHECK(!rig.store.Has(middle));
    CHECK(rig.store.Has(rig.KeyOf(CartId)));
    CHECK(rig.renderer.LiveTextures() == 1);
}

// 끝나지 않는 일감은 기다리는 다음 것에 차례를 준다. 기다리는 것이 없으면 계속 만든다.
TEST(AssetThumbnailService_SlowPaintingYields) {
    ThumbnailRig rig;
    REQUIRE(rig.Prepare());
    rig.jobs.isReady = false;
    AssetThumbnailToken wheel = rig.Request(WheelId);
    constexpr uint32 LongEnough = 2000;
    for (uint32 step = 0; step < LongEnough; ++step) {
        rig.service->Tick(rig.now);
    }

    CHECK(rig.jobs.made.Size() == 1);
    CHECK(rig.jobs.live == 1);

    AssetThumbnailToken axle = rig.Request(AxleId);
    for (uint32 step = 0; step < 8; ++step) {
        rig.service->Tick(rig.now);
    }

    REQUIRE(rig.jobs.made.Size() == 2);
    CHECK(rig.jobs.made[1] == FixedId(AxleId));
    CHECK(rig.jobs.live == 1);

    // 넘긴 것은 뒤에서 다시 만든다.
    rig.jobs.isReady = true;
    rig.Settle();
    REQUIRE(rig.jobs.made.Size() == 3);
    CHECK(rig.jobs.made[2] == FixedId(WheelId));
    CHECK(rig.StateOf(WheelId) == AssetThumbnailState::Ready);
    CHECK(rig.StateOf(AxleId) == AssetThumbnailState::Ready);
}

// 쥔 쪽이 없는 만드는 중인 그림도 상관없는 에셋이 바뀌었다고 버리지 않는다.
TEST(AssetThumbnailService_KeepsPaintingWhenOthersChange) {
    ThumbnailRig rig;
    REQUIRE(rig.Prepare());
    rig.jobs.isReady = false;
    AssetThumbnailToken wheel = rig.Request(WheelId);
    for (uint32 step = 0; step < 8; ++step) {
        rig.service->Tick(rig.now);
    }

    REQUIRE(rig.jobs.live == 1);
    wheel.Reset();
    REQUIRE(rig.Save(AxleId, 6));
    rig.service->Tick(rig.now);
    CHECK(rig.jobs.live == 1);
    rig.jobs.isReady = true;
    rig.Settle();
    CHECK(rig.jobs.made.Size() == 1);
    CHECK(rig.store.Has(rig.KeyOf(WheelId)));
}

// 읽는 중에 만들지 못한 앞 내용으로 돌아가도 읽기 결과를 거두고 끝난 답이 나온다.
TEST(AssetThumbnailService_FailedKeyDuringReadSettles) {
    ThumbnailRig rig;
    REQUIRE(rig.Prepare());
    rig.jobs.prepareError = ErrorCode::Unsupported;
    AssetThumbnailToken axle = rig.Request(AxleId);
    rig.Settle();
    REQUIRE(rig.jobs.made.Size() == 1);
    EditorPackageSet& set = rig.scene.session.Packages();
    const auto* asset = Pointer<EditableAsset>(set.Registry(), RepresentativeOf(set, AxleId));
    REQUIRE(asset != nullptr);
    const int32 level = asset->level;
    const ContentHash failed = rig.KeyOf(AxleId);

    // 새 내용을 읽는 도중에 못 만든 내용으로 되돌린다.
    REQUIRE(rig.Save(AxleId, level + 9));
    rig.store.finishReads = false;
    rig.service->Tick(rig.now);
    REQUIRE(!rig.store.reading.IsEmpty());
    REQUIRE(rig.Save(AxleId, level));
    REQUIRE(rig.KeyOf(AxleId) == failed);
    rig.service->Tick(rig.now);
    CHECK(rig.StateOf(AxleId) == AssetThumbnailState::Pending);
    rig.store.finishReads = true;
    rig.Settle();
    CHECK(rig.StateOf(AxleId) == AssetThumbnailState::Unavailable);
    CHECK(rig.store.reading.IsEmpty());
    CHECK(rig.jobs.made.Size() == 1);
}

// 읽는 중에 내용이 바뀌면 옛 결과를 버리고 새 키로 다시 읽는다.
TEST(AssetThumbnailService_DropsStaleRead) {
    ThumbnailRig rig;
    REQUIRE(rig.Prepare());
    REQUIRE(rig.store.saved.TryPushBack(rig.KeyOf(AxleId)));
    rig.store.finishReads = false;
    AssetThumbnailToken axle = rig.Request(AxleId);
    rig.service->Tick(rig.now);
    CHECK(rig.store.reads == 1);
    REQUIRE(rig.Save(AxleId, 4));
    rig.service->Tick(rig.now);
    CHECK(rig.StateOf(AxleId) == AssetThumbnailState::Pending);

    rig.store.finishReads = true;
    rig.Settle();
    CHECK(rig.store.reads == 2);
    CHECK(rig.service->PaintedCount() == 1);
    CHECK(rig.store.Has(rig.KeyOf(AxleId)));
}

// 픽셀을 직접 채우는 일감은 렌더 타깃과 읽기 없이 끝난다. 채우지 못하면 실패다.
TEST(AssetThumbnailService_PaintsPixelsWithoutTarget) {
    ThumbnailRig rig;
    REQUIRE(rig.Prepare());
    rig.jobs.paintsPixels = true;
    rig.jobs.isReady = false;
    AssetThumbnailToken axle = rig.Request(AxleId);
    for (uint32 step = 0; step < 4; ++step) {
        rig.service->Tick(rig.now);
    }

    CHECK(rig.jobs.painted == 0);
    CHECK(rig.renderer.LiveTextures() == 0);
    rig.jobs.isReady = true;
    rig.service->Tick(rig.now);
    // 같은 Tick에 그림이 되고 텍스처는 그 그림 하나다.
    CHECK(rig.jobs.painted == 1);
    CHECK(rig.StateOf(AxleId) == AssetThumbnailState::Ready);
    CHECK(rig.renderer.LiveTextures() == 1);
    CHECK(rig.store.Has(rig.KeyOf(AxleId)));

    rig.jobs.paintError = ErrorCode::InvalidArgument;
    AssetThumbnailToken wheel = rig.Request(WheelId);
    rig.Settle();
    CHECK(rig.StateOf(WheelId) == AssetThumbnailState::Unavailable);
    CHECK(!rig.store.Has(rig.KeyOf(WheelId)));
}

// 일감이 맡긴 계산은 등록의 lease를 끝날 때까지 쥔다. 일감과 서비스가 사라지면 모두 놓인다.
TEST(AssetThumbnailService_WorkKeepsLease) {
    ThumbnailRig rig;
    REQUIRE(rig.Prepare());
    platform::Atomic<uint32> leases{0};
    platform::Atomic<uint32> ran{0};
    auto lease = ModuleLease::Acquire(
        &leases,
        [](void* count) noexcept {
            static_cast<platform::Atomic<uint32>*>(count)
                ->FetchAdd<platform::MemoryOrder::AcquireRelease>(1);
        },
        [](void* count) noexcept {
            static_cast<platform::Atomic<uint32>*>(count)
                ->FetchSub<platform::MemoryOrder::AcquireRelease>(1);
        });
    REQUIRE(lease);
    WorkerTaskHandle task;
    rig.token.Reset();
    editor::AssetThumbnailExtension extension{
        .make = AssetThumbnailMaker::CreateLambda([&](const AssetThumbnailArgs& args) noexcept {
            using Made = Result<UniquePtr<AssetThumbnailJob>>;
            auto body = Function<void(WorkerTaskContext&)>::TryCreate(
                args.allocator, [&ran](WorkerTaskContext&) noexcept {
                    ran.FetchAdd<platform::MemoryOrder::AcquireRelease>(1);
                });
            if (!body) {
                return Made::Failure(body.Error());
            }

            auto submitted = args.work.Execute(Move(body.Value()));
            if (!submitted) {
                return Made::Failure(submitted.Error());
            }

            task = Move(submitted.Value());
            auto job = UniquePtr<FakeJob>::TryMake(args.allocator, rig.jobs);
            if (!job) {
                return Made::Failure(job.Error());
            }

            return Made::Success(UniquePtr<AssetThumbnailJob>(Move(job.Value())));
        }),
        .lease = Move(lease.Value())};
    const TypeId types[] = {GeneratedType<EditableAsset>::Id()};
    auto registered = rig.extensions.RegisterAssetThumbnail(types, Move(extension));
    REQUIRE(registered);
    AssetThumbnailToken axle = rig.Request(AxleId);
    rig.Settle();
    CHECK(rig.StateOf(AxleId) == AssetThumbnailState::Ready);
    REQUIRE(task.IsValid());
    REQUIRE(task.Wait());
    CHECK(ran.Load<platform::MemoryOrder::Acquire>() == 1);

    // 등록과 서비스가 쥔 것까지 놓으면 계산이 쥔 것도 남지 않는다.
    axle.Reset();
    registered.Value().Reset();
    rig.service.Reset();
    CHECK(leases.Load<platform::MemoryOrder::Acquire>() == 0);
}

namespace {

// 취소할 때까지 끝나지 않는 계산을 맡기는 일감의 등록이다. EditableAsset의 그리는 법을 대신한다.
struct EndlessWork {
    explicit EndlessWork(ThumbnailRig& owner) noexcept : rig(owner) {
    }

    bool Register() noexcept {
        rig.token.Reset();
        const TypeId types[] = {GeneratedType<EditableAsset>::Id()};
        auto registered = rig.extensions.RegisterAssetThumbnail(
            types, {.make = AssetThumbnailMaker::CreateLambda(
                        [this](const AssetThumbnailArgs& args) noexcept { return Make(args); })});
        if (!registered) {
            return false;
        }

        rig.token = Move(registered.Value());
        return true;
    }

    Result<UniquePtr<AssetThumbnailJob>> Make(const AssetThumbnailArgs& args) noexcept {
        using Made = Result<UniquePtr<AssetThumbnailJob>>;
        ++made;
        auto body = Function<void(WorkerTaskContext&)>::TryCreate(
            args.allocator, [this](WorkerTaskContext& context) noexcept {
                running.FetchAdd<platform::MemoryOrder::AcquireRelease>(1);
                while (!context.IsCancellationRequested()) {
                    // 취소 말고는 끝나지 않는다.
                }

                running.FetchSub<platform::MemoryOrder::AcquireRelease>(1);
            });
        if (!body) {
            return Made::Failure(body.Error());
        }

        auto submitted = args.work.Execute(Move(body.Value()));
        if (!submitted) {
            return Made::Failure(submitted.Error());
        }

        auto job = UniquePtr<FakeJob>::TryMake(args.allocator, rig.jobs);
        return job ? Made::Success(UniquePtr<AssetThumbnailJob>(Move(job.Value())))
                   : Made::Failure(job.Error());
    }

    uint32 Running() const noexcept {
        return running.Load<platform::MemoryOrder::Acquire>();
    }

    ThumbnailRig& rig;
    uint32 made = 0;
    platform::Atomic<uint32> running{0};
};

// Kit 폴더를 to로 옮긴다.
bool MoveKit(ThumbnailRig& rig, StringView to) noexcept {
    auto scope = rig.scene.session.BeginWrite();
    AssetMoveResult moved(rig.env.allocator);
    return scope && rig.scene.session.Service().Move(scope.Value().Lock(), "/Game/Kit", to, moved);
}

} // namespace

// 폴더를 옮기기 전에 맡긴 읽기를 멈춘다. 돌아왔을 때 도는 계산이 없고, 다음 Tick에 다시 만든다.
TEST(AssetThumbnailService_MoveStopsWork) {
    ThumbnailRig rig;
    REQUIRE(rig.Prepare());
    EndlessWork work(rig);
    REQUIRE(work.Register());
    rig.jobs.isReady = false;
    AssetThumbnailToken axle = rig.Request(AxleId);
    while (work.Running() == 0) {
        rig.service->Tick(rig.now);
    }

    CHECK(work.made == 1);
    REQUIRE(MoveKit(rig, "/Game/Parts"));
    CHECK(work.Running() == 0);
    CHECK(rig.jobs.live == 0);

    rig.service->Tick(rig.now);
    CHECK(work.made == 2);
    CHECK(rig.StateOf(AxleId) == AssetThumbnailState::Pending);
    rig.service.Reset();
    CHECK(work.Running() == 0);
}

// 맡긴 계산이 끝나지 않은 동안은 차례를 넘기지 않는다(버리면 처음부터 다시 한다).
TEST(AssetThumbnailService_UnfinishedWorkKeepsTurn) {
    ThumbnailRig rig;
    REQUIRE(rig.Prepare());
    EndlessWork work(rig);
    REQUIRE(work.Register());
    rig.jobs.isReady = false;
    AssetThumbnailToken axle = rig.Request(AxleId);
    AssetThumbnailToken wheel = rig.Request(WheelId);
    constexpr uint32 LongEnough = 2000;
    for (uint32 step = 0; step < LongEnough; ++step) {
        rig.service->Tick(rig.now);
    }

    CHECK(work.made == 1);
    rig.service.Reset();
}

// 읽던 파일이 옮겨져 실패하면 내용이 같아도 다시 만든다. 색인이 그대로면 다시 하지 않는다.
TEST(AssetThumbnailService_RetriesReadAfterMove) {
    ThumbnailRig rig;
    REQUIRE(rig.Prepare());
    EndlessWork work(rig);
    REQUIRE(work.Register());
    rig.jobs.prepareError = ErrorCode::NotFound;
    AssetThumbnailToken axle = rig.Request(AxleId);
    rig.Settle();
    CHECK(rig.StateOf(AxleId) == AssetThumbnailState::Unavailable);
    CHECK(work.made == 1);
    rig.Settle();
    CHECK(work.made == 1);

    const ContentHash before = rig.KeyOf(AxleId);
    REQUIRE(MoveKit(rig, "/Game/Parts"));
    CHECK(rig.KeyOf(AxleId) == before);
    rig.jobs.prepareError = ErrorCode::None;
    rig.Settle();
    CHECK(work.made == 2);
    CHECK(rig.StateOf(AxleId) == AssetThumbnailState::Ready);
    rig.service.Reset();
}

// 편집본을 만들지 못한 저장하지 않은 패키지의 그림은 저장된 내용의 키로 파일에 쓰지 않는다.
TEST(AssetThumbnailService_DirtyPackageStaysInMemory) {
    ThumbnailRig rig;
    REQUIRE(rig.Prepare());
    REQUIRE(rig.scene.session.Packages().MarkDirty(FixedId(AxleId)));
    AssetThumbnailToken axle = rig.Request(AxleId);
    rig.Settle();
    CHECK(rig.StateOf(AxleId) == AssetThumbnailState::Ready);
    CHECK(!rig.store.Has(rig.KeyOf(AxleId)));
}

// 쓰는 에셋이 저장되지 않았어도 같다.
TEST(AssetThumbnailService_DirtyDependencyStaysInMemory) {
    ThumbnailRig rig;
    REQUIRE(rig.Prepare());
    REQUIRE(rig.scene.session.Packages().MarkDirty(FixedId(AxleId)));
    AssetThumbnailToken cart = rig.Request(CartId);
    AssetThumbnailToken wheel = rig.Request(WheelId);
    rig.Settle();
    CHECK(rig.StateOf(CartId) == AssetThumbnailState::Ready &&
          rig.StateOf(WheelId) == AssetThumbnailState::Ready);
    CHECK(!rig.store.Has(rig.KeyOf(CartId)) && rig.store.Has(rig.KeyOf(WheelId)));
}

// 저장하지 않은 채 새로 가리킨 에셋을 고치면 다시 만든다.
TEST(AssetThumbnailService_FollowsUnsavedReferences) {
    ThumbnailRig rig;
    REQUIRE(rig.Prepare());
    REQUIRE(rig.Relink(WheelId));
    rig.Edit(CartId);
    AssetThumbnailToken cart = rig.Request(CartId);
    rig.Settle();
    REQUIRE(rig.jobs.made.Size() == 1);
    rig.Edit(WheelId);
    rig.Settle();
    CHECK(rig.jobs.made.Size() == 2 && rig.StateOf(CartId) == AssetThumbnailState::Ready &&
          rig.store.saved.IsEmpty());
}

// 대신 놓을 에셋을 찾는 종류는, 찾지 못하면 그림이 없고 생기거나 바뀌면 다시 만든다.
TEST(AssetThumbnailService_FollowsSubject) {
    ThumbnailRig rig;
    REQUIRE(rig.Prepare());
    rig.token.Reset();
    AssetId subject;
    AssetId given;
    auto extension = rig.Extension();
    const AssetThumbnailMaker make = Move(extension.make);
    extension.make =
        AssetThumbnailMaker::CreateLambda([&make, &given](const AssetThumbnailArgs& args) noexcept {
            given = args.subject;
            return make.Execute(args);
        });
    extension.findSubject = editor::AssetThumbnailSubjectFinder::CreateLambda(
        [&subject](const AssetIndex&, AssetId asset) noexcept {
            CHECK(asset == FixedId(WheelId));
            return Result<AssetId>::Success(subject);
        });
    const TypeId types[] = {GeneratedType<EditableAsset>::Id()};
    auto registered = rig.extensions.RegisterAssetThumbnail(types, Move(extension));
    REQUIRE(registered);
    AssetThumbnailToken wheel = rig.Request(WheelId);
    rig.Settle();
    CHECK(rig.StateOf(WheelId) == AssetThumbnailState::Unavailable);
    CHECK(rig.jobs.made.IsEmpty());

    // 색인이 바뀌면 다시 찾는다.
    subject = FixedId(CartId);
    REQUIRE(rig.Save(AxleId, 3));
    rig.Settle();
    CHECK(rig.StateOf(WheelId) == AssetThumbnailState::Ready);
    CHECK(rig.jobs.made.Size() == 1);
    CHECK(given == FixedId(CartId));

    // 대신 놓는 에셋이 쓰는 것이 바뀌어도 다시 만든다.
    REQUIRE(rig.Save(AxleId, 4));
    rig.Settle();
    CHECK(rig.jobs.made.Size() == 2);

    // 놓을 것이 사라지면 앞의 그림도 내린다.
    subject = AssetId{};
    REQUIRE(rig.Save(AxleId, 5));
    rig.Settle();
    CHECK(rig.StateOf(WheelId) == AssetThumbnailState::Unavailable);
    CHECK(rig.jobs.made.Size() == 2);
}

// 찍어 두는 그림은 Refresh가 있을 때만 만들고, 찍지 못하면 앞의 그림이 남는다.
TEST(AssetThumbnailService_SnapshotPaintsOnlyOnRefresh) {
    ThumbnailRig rig;
    REQUIRE(rig.Prepare());
    rig.token.Reset();
    auto extension = rig.Extension();
    extension.isSnapshot = true;
    const TypeId types[] = {GeneratedType<EditableAsset>::Id()};
    auto registered = rig.extensions.RegisterAssetThumbnail(types, Move(extension));
    REQUIRE(registered);

    // 파일에 없으면 그림이 없다. 일감도 만들지 않는다.
    AssetThumbnailToken wheel = rig.Request(WheelId);
    CHECK(rig.StateOf(WheelId) == AssetThumbnailState::Pending);
    rig.Settle();
    CHECK(rig.StateOf(WheelId) == AssetThumbnailState::Unavailable);
    CHECK(rig.jobs.made.IsEmpty());

    REQUIRE(rig.service->Refresh(FixedId(WheelId)));
    rig.Settle();
    CHECK(rig.StateOf(WheelId) == AssetThumbnailState::Ready);
    CHECK(rig.jobs.made.Size() == 1);
    CHECK(rig.store.saved.Size() == 1);

    // 내용이 바뀌어도 그대로다.
    const ui::UiTextureId first = rig.service->Find(FixedId(WheelId)).texture;
    REQUIRE(rig.Save(WheelId, 6));
    rig.Settle();
    CHECK(rig.jobs.made.Size() == 1);
    CHECK(rig.service->Find(FixedId(WheelId)).texture == first);

    // 새로 찍는 동안에도, 찍지 못해도 앞의 그림이 보인다.
    rig.jobs.isReady = false;
    REQUIRE(rig.service->Refresh(FixedId(WheelId)));
    rig.service->Tick(rig.now);
    CHECK(rig.service->Find(FixedId(WheelId)).texture == first);
    rig.jobs.prepareError = ErrorCode::Unsupported;
    rig.Settle();
    CHECK(rig.jobs.made.Size() == 2);
    CHECK(rig.StateOf(WheelId) == AssetThumbnailState::Ready);
    CHECK(rig.service->Find(FixedId(WheelId)).texture == first);

    // 찍던 중에 다시 부르면 처음부터 다시 찍는다.
    rig.jobs.prepareError = ErrorCode::None;
    REQUIRE(rig.service->Refresh(FixedId(WheelId)));
    rig.service->Tick(rig.now);
    CHECK(rig.jobs.made.Size() == 3);
    REQUIRE(rig.service->Refresh(FixedId(WheelId)));
    CHECK(rig.jobs.live == 0);
    rig.jobs.isReady = true;
    rig.Settle();
    CHECK(rig.jobs.made.Size() == 4);
    CHECK(rig.store.saved.Size() == 2);
    CHECK(!(rig.service->Find(FixedId(WheelId)).texture == first));
    CHECK(rig.service->Refresh(AssetId{}).Error() == ErrorCode::InvalidArgument);
}

// 보는 쪽이 없어도 새로 찍어 파일에 둔다. 찍지 못하면 파일의 앞 그림이 그대로다.
TEST(AssetThumbnailService_RefreshNeedsNoHolder) {
    ThumbnailRig rig;
    REQUIRE(rig.Prepare());
    rig.token.Reset();
    auto extension = rig.Extension();
    extension.isSnapshot = true;
    const TypeId types[] = {GeneratedType<EditableAsset>::Id()};
    auto registered = rig.extensions.RegisterAssetThumbnail(types, Move(extension));
    REQUIRE(registered);
    REQUIRE(rig.service->Refresh(FixedId(WheelId)));
    CHECK(rig.service->HasPendingWork());
    rig.Settle();
    CHECK(rig.jobs.made.Size() == 1);
    CHECK(rig.store.saved.Size() == 1);

    // 저장하지 않은 변경이 있어도 찍은 것은 파일에 둔다.
    REQUIRE(rig.scene.session.Packages().MarkDirty(FixedId(WheelId)));
    REQUIRE(rig.service->Refresh(FixedId(WheelId)));
    rig.Settle();
    CHECK(rig.store.saved.Size() == 2);

    // 다시 띄운 뒤라 메모리에 그림이 없어도 파일의 앞 그림은 남는다.
    REQUIRE(rig.StartService());
    rig.jobs.prepareError = ErrorCode::Unsupported;
    REQUIRE(rig.service->Refresh(FixedId(WheelId)));
    rig.Settle();
    AssetThumbnailToken wheel = rig.Request(WheelId);
    rig.Settle();
    CHECK(rig.StateOf(WheelId) == AssetThumbnailState::Ready);
    CHECK(rig.store.saved.Size() == 2);

    // 보는 쪽이 있으면 새로 찍는 동안 파일의 앞 그림을 보인다.
    wheel.Reset();
    REQUIRE(rig.StartService());
    rig.jobs.prepareError = ErrorCode::None;
    rig.jobs.isReady = false;
    wheel = rig.Request(WheelId);
    REQUIRE(rig.service->Refresh(FixedId(WheelId)));
    for (uint32 step = 0; step < 8; ++step) {
        rig.service->Tick(rig.now);
    }

    CHECK(rig.jobs.live == 1);
    CHECK(rig.StateOf(WheelId) == AssetThumbnailState::Ready);
    rig.jobs.isReady = true;
    rig.Settle();
    CHECK(rig.store.saved.Size() == 3);

    // 그리는 법이 없는 에셋은 바로 끝난다.
    registered.Value().Reset();
    REQUIRE(rig.service->Refresh(FixedId(AxleId)));
    rig.Settle();
    CHECK(rig.StateOf(AxleId) == AssetThumbnailState::Unavailable);
}

// 등록이 없는 타입은 그 종류의 등록을 쓴다. 등록이 빠지면 일감을 놓고 그림을 내린다.
TEST(AssetThumbnailService_FollowsRegistrations) {
    ThumbnailRig rig;
    REQUIRE(rig.Prepare());
    CHECK(rig.extensions.RegisterAssetThumbnail(Span<const TypeId>{}, rig.Extension()).Error() ==
          ErrorCode::InvalidArgument);
    const TypeId axleType[] = {GeneratedType<EditableAsset>::Id()};
    CHECK(rig.extensions.RegisterAssetThumbnail(axleType, rig.Extension()).Error() ==
          ErrorCode::AlreadyExists);

    AssetThumbnailToken axle = rig.Request(AxleId);
    AssetThumbnailToken wheel = rig.Request(WheelId);
    rig.Settle();
    rig.jobs.isReady = false;
    REQUIRE(rig.Save(WheelId, 2));
    for (uint32 step = 0; step < 8; ++step) {
        rig.service->Tick(rig.now);
    }

    REQUIRE(rig.jobs.live == 1);
    rig.token.Reset();
    rig.service->Tick(rig.now);
    CHECK(rig.jobs.live == 0);
    CHECK(rig.StateOf(AxleId) == AssetThumbnailState::Unavailable);
    CHECK(rig.StateOf(WheelId) == AssetThumbnailState::Unavailable);
    CHECK(rig.renderer.LiveTextures() == 0);

    // 판을 올려 다시 등록하면 새로 만든다.
    rig.jobs.isReady = true;
    const usize made = rig.jobs.made.Size();
    auto again = rig.extensions.RegisterAssetThumbnail(axleType, rig.Extension(2));
    REQUIRE(again);
    rig.token = Move(again.Value());
    rig.Settle();
    CHECK(rig.StateOf(AxleId) == AssetThumbnailState::Ready);
    CHECK(rig.jobs.made.Size() == made + 2);
}

// 메모리 상한을 넘으면 오래전에 놓은 그림부터 버린다. 쥔 그림은 남는다.
TEST(AssetThumbnailService_TrimsUnusedImages) {
    ThumbnailRig rig;
    REQUIRE(rig.Prepare());
    AssetThumbnailToken axle = rig.Request(AxleId);
    rig.Settle();
    AssetThumbnailToken wheel = rig.Request(WheelId);
    rig.Settle();
    wheel.Reset();

    String path(rig.env.allocator);
    for (usize at = 0; at < editor::AssetThumbnailCacheCount; ++at) {
        char name[48];
        const int written =
            snprintf(name, sizeof(name), "/Game/Extra/Extra%u", static_cast<unsigned>(at));
        REQUIRE(written > 0);
        REQUIRE(rig.scene.CreateSaved(StringView(name, static_cast<usize>(written)),
                                      FirstExtraId + at));
        AssetThumbnailToken extra = rig.Request(FirstExtraId + at);
        rig.Settle();
    }

    rig.service->Tick(rig.now);
    CHECK(rig.renderer.LiveTextures() == editor::AssetThumbnailCacheCount);
    CHECK(rig.StateOf(AxleId) == AssetThumbnailState::Ready);
    CHECK(rig.StateOf(WheelId) == AssetThumbnailState::Unavailable);
    CHECK(rig.StateOf(FirstExtraId) == AssetThumbnailState::Unavailable);
    CHECK(rig.StateOf(FirstExtraId + 1) == AssetThumbnailState::Ready);
}

// 토큰은 서비스보다 오래 살아도 된다.
TEST(AssetThumbnailService_TokenOutlivesService) {
    ThumbnailRig rig;
    REQUIRE(rig.Prepare());
    AssetThumbnailToken axle = rig.Request(AxleId);
    rig.jobs.isReady = false;
    for (uint32 step = 0; step < 8; ++step) {
        rig.service->Tick(rig.now);
    }

    REQUIRE(rig.jobs.live == 1);
    rig.service.Reset();
    CHECK(rig.jobs.live == 0);
    CHECK(rig.renderer.LiveTextures() == 0);
    axle.Reset();
    CHECK(!axle.IsValid());
}

} // namespace asset_thumbnail_service_tests_file

#endif
