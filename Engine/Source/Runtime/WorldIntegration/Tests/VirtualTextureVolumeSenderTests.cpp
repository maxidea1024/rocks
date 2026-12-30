#include <Core/Memory/FrameArena.h>
#include <Core/Memory/SystemAllocator.h>
#include <RenderData/SceneChangeList.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include <WorldIntegration/Rendering/VirtualTextureVolumeSender.h>

// 가상 텍스처 볼륨을 변경 목록에 싣는 시험이다(Docs/Design/VirtualTexture 5.3절).
using namespace rocks;
namespace virtual_texture_volume_sender_tests_file {

namespace {

constexpr AssetId SenderTexture{Guid{0x5654565300000000ull, 1}};
constexpr AssetId OtherSenderTexture{Guid{0x5654565300000000ull, 2}};

struct SenderRig {
    render::RenderVirtualTextureVolumeDesc Desc(AssetId texture = SenderTexture) noexcept {
        render::RenderVirtualTextureVolumeDesc desc;
        desc.texture = render::RenderVirtualTextureId{texture};
        desc.order = sender.NextOrder();
        return desc;
    }

    // 목록 하나를 만든다.
    bool Build() noexcept {
        (void)arena.Reset();
        changes = render::SceneChangeList{};
        return sender.Build(arena, changes).IsOk();
    }

    bool IsEmpty() const noexcept {
        return changes.virtualTextureVolumeAdds.IsEmpty() &&
               changes.virtualTextureVolumeUpdates.IsEmpty() &&
               changes.virtualTextureVolumeRemoves.IsEmpty();
    }

    SystemAllocator allocator;
    FrameArena arena{allocator};
    render::SceneChangeList changes;
    VirtualTextureVolumeSender sender{allocator};
};

} // namespace

TEST(VirtualTextureVolumeSender_SendsEachChangeOnce) {
    SenderRig rig;
    REQUIRE(rig.Build());
    CHECK(rig.IsEmpty());

    auto first = rig.sender.Add(rig.Desc());
    auto second = rig.sender.Add(rig.Desc(OtherSenderTexture));
    REQUIRE(first && second);
    CHECK(rig.sender.Count() == 2);
    CHECK(!(first.Value() == second.Value()));
    REQUIRE(rig.Build());
    REQUIRE(rig.changes.virtualTextureVolumeAdds.Size() == 2);
    CHECK(rig.changes.virtualTextureVolumeAdds[0].id == first.Value());
    CHECK(rig.changes.virtualTextureVolumeAdds[0].desc.order == 1);
    CHECK(rig.changes.virtualTextureVolumeAdds[1].desc.order == 2);
    CHECK(rig.changes.virtualTextureVolumeUpdates.IsEmpty());
    rig.sender.Commit(true);
    REQUIRE(rig.Build());
    CHECK(rig.IsEmpty());
    rig.sender.Commit(true);

    // 갱신은 texture와 order를 바꾸지 않는다.
    render::RenderVirtualTextureVolumeDesc changed = rig.Desc(OtherSenderTexture);
    changed.hidePrimitives = true;
    rig.sender.Update(first.Value(), changed);
    REQUIRE(rig.Build());
    REQUIRE(rig.changes.virtualTextureVolumeUpdates.Size() == 1);
    const render::RenderVirtualTextureVolumeUpdate& update =
        rig.changes.virtualTextureVolumeUpdates[0];
    CHECK(update.id == first.Value() && update.desc.hidePrimitives);
    CHECK(update.desc.texture.asset == SenderTexture && update.desc.order == 1);
    rig.sender.Commit(true);

    rig.sender.Remove(first.Value());
    CHECK(rig.sender.Count() == 1);
    REQUIRE(rig.Build());
    REQUIRE(rig.changes.virtualTextureVolumeRemoves.Size() == 1);
    CHECK(rig.changes.virtualTextureVolumeRemoves[0] == first.Value());
    CHECK(rig.changes.virtualTextureVolumeUpdates.IsEmpty());
    rig.sender.Commit(true);
    REQUIRE(rig.Build());
    CHECK(rig.IsEmpty());
}

// 렌더러가 거부한 목록은 통째로 다시 싣는다.
TEST(VirtualTextureVolumeSender_RetriesRejectedChanges) {
    SenderRig rig;
    auto kept = rig.sender.Add(rig.Desc());
    auto removed = rig.sender.Add(rig.Desc(OtherSenderTexture));
    REQUIRE(kept && removed);
    REQUIRE(rig.Build());
    rig.sender.Commit(false);
    REQUIRE(rig.Build());
    CHECK(rig.changes.virtualTextureVolumeAdds.Size() == 2);
    rig.sender.Commit(true);

    rig.sender.Update(kept.Value(), rig.Desc());
    rig.sender.Remove(removed.Value());
    for (uint32 round = 0; round < 2; ++round) {
        REQUIRE(rig.Build());
        CHECK(rig.changes.virtualTextureVolumeUpdates.Size() == 1);
        CHECK(rig.changes.virtualTextureVolumeRemoves.Size() == 1);
        rig.sender.Commit(round == 1);
    }

    REQUIRE(rig.Build());
    CHECK(rig.IsEmpty());
}

// 뺀 것을 보내기 전에 같은 볼륨을 다시 넣으면 갱신이다. 순서가 다르면 새 볼륨이다.
TEST(VirtualTextureVolumeSender_RevivesAVolumeThatComesBack) {
    SenderRig rig;
    render::RenderVirtualTextureVolumeDesc desc = rig.Desc();
    auto first = rig.sender.Add(desc);
    REQUIRE(first && rig.Build());
    rig.sender.Commit(true);

    rig.sender.Remove(first.Value());
    CHECK(rig.sender.Count() == 0);
    desc.hidePrimitives = true;
    auto back = rig.sender.Add(desc);
    REQUIRE(back);
    CHECK(back.Value() == first.Value() && rig.sender.Count() == 1);
    REQUIRE(rig.Build());
    CHECK(rig.changes.virtualTextureVolumeAdds.IsEmpty());
    CHECK(rig.changes.virtualTextureVolumeRemoves.IsEmpty());
    REQUIRE(rig.changes.virtualTextureVolumeUpdates.Size() == 1);
    CHECK(rig.changes.virtualTextureVolumeUpdates[0].desc.hidePrimitives);
    rig.sender.Commit(true);

    rig.sender.Remove(first.Value());
    desc.order = rig.sender.NextOrder();
    auto other = rig.sender.Add(desc);
    REQUIRE(other);
    CHECK(!(other.Value() == first.Value()));
    REQUIRE(rig.Build());
    CHECK(rig.changes.virtualTextureVolumeAdds.Size() == 1);
    REQUIRE(rig.changes.virtualTextureVolumeRemoves.Size() == 1);
    CHECK(rig.changes.virtualTextureVolumeRemoves[0] == first.Value());
    rig.sender.Commit(true);

    // 뺀 것을 보냈으면 되살리지 않는다.
    rig.sender.Remove(other.Value());
    REQUIRE(rig.Build());
    rig.sender.Commit(true);
    auto late = rig.sender.Add(desc);
    REQUIRE(late);
    CHECK(!(late.Value() == other.Value()));
}

// 렌더러가 받기 전에 뺀 볼륨은 알리지 않는다. 비운 자리의 id는 다시 나오지 않는다.
TEST(VirtualTextureVolumeSender_ForgetsUnsentAndOldIds) {
    SenderRig rig;
    auto unsent = rig.sender.Add(rig.Desc());
    REQUIRE(unsent);
    rig.sender.Remove(unsent.Value());
    REQUIRE(rig.Build());
    CHECK(rig.IsEmpty());

    auto next = rig.sender.Add(rig.Desc());
    REQUIRE(next);
    CHECK(!(next.Value() == unsent.Value()));
    // 옛 id로는 아무것도 하지 않는다.
    rig.sender.Remove(unsent.Value());
    CHECK(rig.sender.Count() == 1);
    REQUIRE(rig.Build());
    rig.sender.Commit(true);

    // 연결을 떼면 제거도 보내지 않는다. 순서 번호와 generation은 이어진다.
    rig.sender.Clear();
    CHECK(rig.sender.Count() == 0);
    rig.sender.Remove(next.Value());
    rig.sender.Update(next.Value(), rig.Desc());
    REQUIRE(rig.Build());
    CHECK(rig.IsEmpty());
    const render::RenderVirtualTextureVolumeDesc desc = rig.Desc();
    CHECK(desc.order == 4);
    auto after = rig.sender.Add(desc);
    REQUIRE(after);
    CHECK(!(after.Value() == next.Value()) && !(after.Value() == unsent.Value()));
    REQUIRE(rig.Build());
    CHECK(rig.changes.virtualTextureVolumeAdds.Size() == 1);
}

TEST(VirtualTextureVolumeSender_RefusesBadValuesAndSurvivesNoMemory) {
    SystemAllocator backing;
    test::NFailAllocator allocator(backing);
    VirtualTextureVolumeSender sender(allocator);
    render::RenderVirtualTextureVolumeDesc desc;
    desc.texture = render::RenderVirtualTextureId{SenderTexture};
    auto unordered = sender.Add(desc);
    CHECK(!unordered && unordered.Error() == ErrorCode::InvalidArgument);
    desc.order = sender.NextOrder();
    desc.texture = {};
    auto unnamed = sender.Add(desc);
    CHECK(!unnamed && unnamed.Error() == ErrorCode::InvalidArgument);
    desc.texture = render::RenderVirtualTextureId{SenderTexture};
    CHECK(allocator.Attempts() == 0);

    // 넣기의 할당이 하나씩 실패해도 아무것도 남지 않고, 메모리가 생기면 된다.
    bool added = false;
    for (uint32 attempt = 1; attempt < 16 && !added; ++attempt) {
        allocator.FailOnAttempt(attempt);
        auto tried = sender.Add(desc);
        added = tried.IsOk();
        CHECK(added || tried.Error() == ErrorCode::OutOfMemory);
        CHECK(sender.Count() == (added ? 1u : 0u));
    }

    allocator.DisableFailure();
    REQUIRE(added);

    // 목록을 만들지 못하면 다음에 다시 싣는다.
    test::NFailAllocator arenaBacking(backing);
    FrameArena arena(arenaBacking);
    render::SceneChangeList changes;
    arenaBacking.FailFromAttempt(1);
    CHECK(!sender.Build(arena, changes));
    CHECK(changes.virtualTextureVolumeAdds.IsEmpty());
    sender.Commit(false);
    arenaBacking.DisableFailure();
    REQUIRE(sender.Build(arena, changes));
    CHECK(changes.virtualTextureVolumeAdds.Size() == 1);
    sender.Commit(true);
}

Box<double> RequestedBox(double at) noexcept {
    return Box<double>(Vec3d(at, 0.0, 0.0), Vec3d(at + 10.0, 10.0, 10.0));
}

constexpr auto NormalPriority = render::VirtualTextureInvalidatePriority::Normal;
constexpr auto HighPriority = render::VirtualTextureInvalidatePriority::High;

// 거부된 요청은 다시 싣고, 받은 요청은 한 번만 싣는다.
TEST(VirtualTextureVolumeSender_SendsRequestsUntilAccepted) {
    SenderRig rig;
    auto volume = rig.sender.Add(rig.Desc());
    REQUIRE(volume);
    rig.sender.Invalidate(volume.Value(), RequestedBox(0.0), HighPriority);
    auto preload = rig.sender.RequestPreload(volume.Value(), RequestedBox(20.0), 3);
    REQUIRE(preload);
    for (uint32 round = 0; round < 2; ++round) {
        REQUIRE(rig.Build());
        REQUIRE(rig.changes.virtualTextureInvalidates.Size() == 1);
        const render::RenderVirtualTextureInvalidate& sent =
            rig.changes.virtualTextureInvalidates[0];
        CHECK(sent.volume == volume.Value() && !sent.everything);
        CHECK(sent.priority == HighPriority && sent.world.max.x == 10.0);
        REQUIRE(rig.changes.virtualTexturePreloads.Size() == 1);
        CHECK(rig.changes.virtualTexturePreloads[0].volume == volume.Value());
        CHECK(rig.changes.virtualTexturePreloads[0].level == 3);
        rig.sender.Commit(round == 1);
        CHECK(preload.Value()->State() == render::VirtualTexturePreloadState::Waiting);
    }

    // 이제 packet만 갖는다. packet이 사라지면 실패로 끝난다.
    REQUIRE(rig.Build());
    CHECK(rig.changes.virtualTextureInvalidates.IsEmpty());
    CHECK(rig.changes.virtualTexturePreloads.IsEmpty());
    CHECK(preload.Value()->Error() == ErrorCode::NotFound);
}

// 목록을 만들지 않은 프레임의 Commit은 요청을 지우지 않는다. 렌더러를 준비하는 동안 그렇다.
TEST(VirtualTextureVolumeSender_KeepsRequestsThatWereNotBuilt) {
    SenderRig rig;
    const render::RenderVirtualTextureVolumeDesc desc = rig.Desc();
    auto volume = rig.sender.Add(desc);
    REQUIRE(volume);
    rig.sender.InvalidateAll(volume.Value(), NormalPriority);
    rig.sender.Invalidate(volume.Value(), RequestedBox(0.0), HighPriority);
    auto preload = rig.sender.RequestPreload(volume.Value(), RequestedBox(0.0), 1);
    REQUIRE(preload);
    rig.sender.Commit(true);
    CHECK(preload.Value()->State() == render::VirtualTexturePreloadState::Waiting);

    // 렌더러가 아직 모르는 볼륨이 렌더 상태를 다시 만들어도 같은 볼륨이다.
    rig.sender.Remove(volume.Value());
    auto back = rig.sender.Add(desc);
    REQUIRE(back);
    CHECK(back.Value() == volume.Value() && rig.sender.Count() == 1);
    REQUIRE(rig.Build());
    CHECK(rig.changes.virtualTextureVolumeAdds.Size() == 1);
    CHECK(rig.changes.virtualTextureVolumeUpdates.IsEmpty());
    CHECK(rig.changes.virtualTextureInvalidates.Size() == 2);
    CHECK(rig.changes.virtualTexturePreloads.Size() == 1);

    // 받은 뒤의 Commit은 두 번 불러도 같다.
    rig.sender.Commit(true);
    rig.sender.InvalidateAll(volume.Value(), HighPriority);
    rig.sender.Commit(true);
    REQUIRE(rig.Build());
    CHECK(rig.changes.virtualTextureInvalidates.Size() == 1);
}

// 상자가 너무 많거나 메모리가 없으면 그 우선순위는 전체다. 범위를 잃지 않는다.
TEST(VirtualTextureVolumeSender_TooManyInvalidatesBecomeAll) {
    SystemAllocator backing;
    test::NFailAllocator allocator(backing);
    FrameArena arena(backing);
    VirtualTextureVolumeSender sender(allocator);
    render::RenderVirtualTextureVolumeDesc desc;
    desc.texture = render::RenderVirtualTextureId{SenderTexture};
    desc.order = sender.NextOrder();
    auto volume = sender.Add(desc);
    REQUIRE(volume);
    sender.Invalidate(volume.Value(), RequestedBox(0.0), HighPriority);
    for (usize index = 0; index < VirtualTextureVolumeSender::MaxInvalidates; ++index) {
        sender.Invalidate(volume.Value(), RequestedBox(20.0 * index), NormalPriority);
    }

    render::SceneChangeList changes;
    REQUIRE(sender.Build(arena, changes));
    CHECK(changes.virtualTextureInvalidates.Size() ==
          VirtualTextureVolumeSender::MaxInvalidates + 1);
    sender.Commit(false);
    sender.Invalidate(volume.Value(), RequestedBox(0.0), NormalPriority);
    sender.Invalidate(volume.Value(), RequestedBox(1.0), NormalPriority);
    REQUIRE(sender.Build(arena, changes));
    REQUIRE(changes.virtualTextureInvalidates.Size() == 2);
    CHECK(changes.virtualTextureInvalidates[0].everything);
    CHECK(changes.virtualTextureInvalidates[0].priority == NormalPriority);
    CHECK(!changes.virtualTextureInvalidates[1].everything);
    CHECK(changes.virtualTextureInvalidates[1].priority == HighPriority);
    sender.Commit(true);
    changes = render::SceneChangeList{};
    REQUIRE(sender.Build(arena, changes));
    CHECK(changes.virtualTextureInvalidates.IsEmpty());
    sender.Commit(true);

    VirtualTextureVolumeSender starved(allocator);
    auto other = starved.Add(desc);
    REQUIRE(other);
    allocator.FailFromAttempt(1);
    starved.Invalidate(other.Value(), RequestedBox(0.0), HighPriority);
    auto refused = starved.RequestPreload(other.Value(), RequestedBox(0.0), 0);
    allocator.DisableFailure();
    CHECK(!refused && refused.Error() == ErrorCode::OutOfMemory);
    REQUIRE(starved.Build(arena, changes));
    REQUIRE(changes.virtualTextureInvalidates.Size() == 1);
    CHECK(changes.virtualTextureInvalidates[0].everything);
    CHECK(changes.virtualTextureInvalidates[0].priority == HighPriority);
    CHECK(changes.virtualTexturePreloads.IsEmpty());
}

// 렌더 상태를 다시 만드는 볼륨은 요청을 잃지 않는다. 정말 없어진 볼륨의 것은 실패로 끝난다.
TEST(VirtualTextureVolumeSender_RequestsFollowTheVolume) {
    SenderRig rig;
    const render::RenderVirtualTextureVolumeDesc desc = rig.Desc();
    auto volume = rig.sender.Add(desc);
    REQUIRE(volume && rig.Build());
    rig.sender.Commit(true);
    rig.sender.InvalidateAll(volume.Value(), NormalPriority);
    auto kept = rig.sender.RequestPreload(volume.Value(), RequestedBox(0.0), 0);
    REQUIRE(kept);
    rig.sender.Remove(volume.Value());
    REQUIRE(rig.sender.Add(desc));
    REQUIRE(rig.Build());
    CHECK(rig.changes.virtualTextureInvalidates.Size() == 1);
    CHECK(rig.changes.virtualTexturePreloads.Size() == 1);
    CHECK(kept.Value()->State() == render::VirtualTexturePreloadState::Waiting);
    rig.sender.Commit(true);

    // 빠지는 볼륨의 요청은 싣지 않는다.
    rig.sender.InvalidateAll(volume.Value(), HighPriority);
    auto removed = rig.sender.RequestPreload(volume.Value(), RequestedBox(0.0), 0);
    REQUIRE(removed);
    rig.sender.Remove(volume.Value());
    REQUIRE(rig.Build());
    CHECK(rig.changes.virtualTextureVolumeRemoves.Size() == 1);
    CHECK(rig.changes.virtualTextureInvalidates.IsEmpty());
    CHECK(rig.changes.virtualTexturePreloads.IsEmpty());
    rig.sender.Commit(true);
    CHECK(removed.Value()->Error() == ErrorCode::NotFound);

    // 보내기 전에 뺀 것과 연결을 뗀 것이다.
    auto unsent = rig.sender.Add(rig.Desc());
    REQUIRE(unsent);
    auto early = rig.sender.RequestPreload(unsent.Value(), RequestedBox(0.0), 0);
    REQUIRE(early);
    rig.sender.Remove(unsent.Value());
    REQUIRE(rig.Build());
    CHECK(rig.changes.virtualTexturePreloads.IsEmpty());
    CHECK(early.Value()->Error() == ErrorCode::NotFound);
    auto last = rig.sender.Add(rig.Desc());
    REQUIRE(last);
    auto detached = rig.sender.RequestPreload(last.Value(), RequestedBox(0.0), 0);
    REQUIRE(detached);
    rig.sender.Clear();
    CHECK(detached.Value()->Error() == ErrorCode::NotFound);

    // 모르는 id와 잘못된 상자다.
    rig.sender.Invalidate(last.Value(), RequestedBox(0.0), NormalPriority);
    rig.sender.InvalidateAll(last.Value(), NormalPriority);
    auto stale = rig.sender.RequestPreload(last.Value(), RequestedBox(0.0), 0);
    CHECK(!stale && stale.Error() == ErrorCode::NotFound);
    auto current = rig.sender.Add(rig.Desc());
    REQUIRE(current);
    rig.sender.Invalidate(current.Value(), Box<double>::Empty(), NormalPriority);
    auto invalid = rig.sender.RequestPreload(current.Value(), Box<double>::Empty(), 0);
    CHECK(!invalid && invalid.Error() == ErrorCode::InvalidArgument);
    REQUIRE(rig.Build());
    CHECK(rig.changes.virtualTextureInvalidates.IsEmpty());
    CHECK(rig.changes.virtualTexturePreloads.IsEmpty());
}

// 가상 텍스처의 목록으로 다시 그리면 그것을 담는 볼륨에만 실린다. 빠지는 볼륨은 아니다.
TEST(VirtualTextureVolumeSender_InvalidatesByTexture) {
    SenderRig rig;
    auto first = rig.sender.Add(rig.Desc());
    auto second = rig.sender.Add(rig.Desc());
    auto other = rig.sender.Add(rig.Desc(OtherSenderTexture));
    REQUIRE(first && second && other && rig.Build());
    rig.sender.Commit(true);

    const render::RenderVirtualTextureId wanted[] = {render::RenderVirtualTextureId{SenderTexture}};
    rig.sender.InvalidateTextures({}, RequestedBox(0.0), NormalPriority);
    REQUIRE(rig.Build());
    CHECK(rig.changes.virtualTextureInvalidates.IsEmpty());
    rig.sender.Commit(true);
    rig.sender.InvalidateTextures(wanted, RequestedBox(0.0), HighPriority);
    REQUIRE(rig.Build());
    REQUIRE(rig.changes.virtualTextureInvalidates.Size() == 2);
    for (const render::RenderVirtualTextureInvalidate& sent :
         rig.changes.virtualTextureInvalidates) {
        CHECK((sent.volume == first.Value() || sent.volume == second.Value()) &&
              sent.priority == HighPriority && !sent.everything);
        CHECK(sent.world.min == RequestedBox(0.0).min);
    }

    rig.sender.Commit(true);
    rig.sender.Remove(first.Value());
    rig.sender.InvalidateTextures(wanted, RequestedBox(0.0), NormalPriority);
    REQUIRE(rig.Build());
    REQUIRE(rig.changes.virtualTextureInvalidates.Size() == 1);
    CHECK(rig.changes.virtualTextureInvalidates[0].volume == second.Value());
}

// 번호는 넣고, 바꾸고, 빼고, 모두 지울 때 달라진다. 보내기와 다시 그리기는 바꾸지 않는다.
TEST(VirtualTextureVolumeSender_RevisionFollowsVolumes) {
    SenderRig rig;
    uint64 seen = rig.sender.Revision();
    const auto changed = [&]() noexcept {
        const bool differs = rig.sender.Revision() != seen;
        seen = rig.sender.Revision();
        return differs;
    };
    const auto live = [&]() noexcept {
        usize count = 0;
        rig.sender.ForEachLive(
            [&count](render::RenderVirtualTextureVolumeId,
                     const render::RenderVirtualTextureVolumeDesc&) noexcept { ++count; });
        return count;
    };
    const render::RenderVirtualTextureVolumeDesc desc = rig.Desc();
    auto volume = rig.sender.Add(desc);
    REQUIRE(volume);
    CHECK(changed() && live() == 1);
    REQUIRE(rig.Build());
    rig.sender.Commit(true);
    rig.sender.InvalidateAll(volume.Value(), NormalPriority);
    CHECK(!changed());

    render::RenderVirtualTextureVolumeDesc wider = desc;
    wider.localToWorld.scale.x = 7.0;
    rig.sender.Update(volume.Value(), wider);
    CHECK(changed());
    rig.sender.Remove(volume.Value());
    CHECK(changed() && live() == 0);
    // 빼던 볼륨을 되살린다.
    auto again = rig.sender.Add(desc);
    REQUIRE(again);
    CHECK(changed() && live() == 1);
    rig.sender.Remove(render::RenderVirtualTextureVolumeId{});
    CHECK(!changed());
    rig.sender.Clear();
    CHECK(changed() && live() == 0);
}

} // namespace virtual_texture_volume_sender_tests_file
