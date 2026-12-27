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

} // namespace virtual_texture_volume_sender_tests_file
