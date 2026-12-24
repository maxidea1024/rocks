#include "AnimationCompositionComponentRig.h"
#include "SlotLayerLogTestSupport.h"

#include <AnimationRuntime/Tests/CompositionClipTestSupport.h>
#include <Core/Move.h>
#include <TestSupport/MathTestSupport.h>
#include <math.h>

#include <Base/InitializerList.h>

// 클립 하나를 슬롯에 재생하는 시험이다(Docs/Design/AnimationComposition 6.10, 11.2절). 클립의
// 자료를 ApplyLoadedSlotClip으로 넣으므로 loader가 없다. 로드를 기다리는 재생은
// SkeletalMeshSlotClipLoadTests.cpp다.
namespace rocks::test {
namespace skeletal_mesh_slot_clip_tests_file {

using namespace composition_component_fixture;
using composition_test::EditClip;
using composition_test::NewCompositionClip;
using mesh_fixture::OtherSkeletonAsset;
using MutableSlotClip = SharedPtr<AnimationSlotClipShared>;

constexpr float Tolerance = 1.0e-4f;
constexpr float ClipLength = 2.0f;
// 클립의 에셋 번호다. 컴포지션(Attack, Wave)과 겹치지 않는다.
constexpr uint64 Point = 11;
constexpr uint64 Nod = 12;

struct ClipRig : Rig {
    // 내내 root x와 arm x인 2초짜리 클립이다. DefaultSlot과 UpperBody는 DefaultGroup, Mouth는 Face
    // 그룹이다.
    MutableSlotClip Clip(float rootX, float armX) noexcept {
        auto made = MutableSlotClip::TryMake(fixture.allocator, fixture.allocator);
        AnimationCompositionClip clip = NewCompositionClip(fixture.allocator);
        if (!made || !clip.data) {
            return {};
        }

        AnimationClipData& data = EditClip(clip);
        data.skeleton = SkeletonAsset;
        data.playLength = ClipLength;
        data.playback.sampleCount = 1;
        bool filled =
            data.skeletonReference.TryAppend(assets.skeleton.bones.referencePose.View()).IsOk();
        const float offsets[] = {rootX, armX};
        for (uint16 bone = 0; bone < 2; ++bone) {
            ClipPlaybackTrack track(fixture.allocator);
            filled = filled && track.translation.TryPushBack(Vec3(offsets[bone], 0.0f, 0.0f)) &&
                     track.rotation.TryPushBack(Quat::Identity()) &&
                     track.scale.TryPushBack(Vec3(1.0f, 1.0f, 1.0f)) &&
                     data.playback.trackToBone.TryPushBack(bone) &&
                     data.playback.tracks.TryPushBack(Move(track));
        }

        AnimationSlotClipShared& shared = *made.Value();
        shared.skeleton = SkeletonAsset;
        shared.section = N("Default");
        filled = filled && shared.clips.TryPushBack(clip) &&
                 shared.slots.TryPushBack({N("DefaultSlot"), N("DefaultGroup")}) &&
                 shared.slots.TryPushBack({N("UpperBody"), N("DefaultGroup")}) &&
                 shared.slots.TryPushBack({N("Mouth"), N("Face")});
        return filled ? Move(made.Value()) : MutableSlotClip{};
    }

    ErrorCode ApplyClipError(uint64 id, const MutableSlotClip& clip) noexcept {
        ErrorCode error = ErrorCode::None;
        (void)With([&](SkeletalMeshComponent& c) noexcept {
            error = ErrorOf(c.ApplyLoadedSlotClip(CompositionId(id), clip));
            return true;
        });
        return error;
    }

    bool ApplyClip(uint64 id, const MutableSlotClip& clip) noexcept {
        return clip && ApplyClipError(id, clip) == ErrorCode::None;
    }

    // 실패하면 null이고 lastError가 이유다.
    Handle PlayClip(uint64 id, StringView slot, const ClipInSlotOptions& options = {}) noexcept {
        SoftObjectRef<AnimationClip> reference(fixture.allocator);
        Handle handle;
        lastError = ErrorCode::OutOfMemory;
        if (id != 0 && !reference.TryAssign(CompositionId(id), {})) {
            return handle;
        }

        (void)With([&](SkeletalMeshComponent& c) noexcept {
            auto played = c.PlayClipInSlot(reference, slot.IsEmpty() ? Name{} : N(slot), options);
            lastError = ErrorOf(played);
            handle = played ? played.Value() : Handle{};
            return true;
        });
        return handle;
    }

    ErrorCode ClipError(uint64 id, StringView slot,
                        const ClipInSlotOptions& options = {}) noexcept {
        (void)PlayClip(id, slot, options);
        return lastError;
    }

    bool IsPose(float rootX, float armX) noexcept {
        return With([&](SkeletalMeshComponent& c) noexcept {
            const Span<const Transform3f> pose = c.ComponentSpaceTransforms();
            return pose.Size() == 2 && Near(pose[0].translation.x, rootX, Tolerance) &&
                   Near(pose[1].translation.x, rootX + armX, Tolerance);
        });
    }
};

// 기본 설정으로 처음부터 끝까지: 0.25초로 블렌드하고 끝과 함께 블렌드 아웃한다.
TEST(SkeletalMeshSlotClip_WholePlay) {
    ClipRig rig;
    REQUIRE(rig.ready && rig.ApplyClip(Point, rig.Clip(2.0f, 30.0f)));
    const Handle handle = rig.PlayClip(Point, "DefaultSlot");
    REQUIRE(!handle.IsNull());
    CHECK(rig.recorder.Are({Change(handle, Kind::Started)}));
    REQUIRE(rig.Status(handle));
    CHECK(rig.Status(handle)->asset == CompositionId(Point) && rig.IsAt(handle, "Default", 0.0f));
    CHECK(rig.With([&](SkeletalMeshComponent& c) noexcept {
        return c.ActiveAnimationComposition(rig.N("DefaultGroup")) == handle;
    }));
    REQUIRE(rig.Tick(0.125));
    CHECK(rig.IsPose(1.0f, 20.0f));
    REQUIRE(rig.Tick(0.125));
    CHECK(rig.IsPose(2.0f, 30.0f));
    REQUIRE(rig.Tick(1.625));
    CHECK(rig.IsPose(1.0f, 20.0f));
    REQUIRE(rig.Tick(0.5));
    CHECK(rig.IsPose(0.0f, 10.0f) && !rig.Status(handle));
    CHECK(rig.recorder.Are({Change(handle, Kind::Started), Change(handle, Kind::BlendedIn),
                            Change(handle, Kind::BlendingOut), Change(handle, Kind::Ended),
                            AllEnded()}));
}

// 반복, 배율, 시작 위치, 블렌드 아웃을 시작하는 시간이다.
TEST(SkeletalMeshSlotClip_Options) {
    ClipRig rig;
    REQUIRE(rig.ready && rig.ApplyClip(Point, rig.Clip(2.0f, 30.0f)));
    ClipInSlotOptions options;
    options.loopCount = 2.5f;
    options.playRate = 2.0f;
    options.startPosition = 1.0f;
    options.blendOutTriggerTime = 0.5f;
    options.blendOut.time = 1.0f;
    const Handle handle = rig.PlayClip(Point, "DefaultSlot", options);
    REQUIRE(!handle.IsNull() && rig.Tick(1.25));
    CHECK(rig.IsAt(handle, "Default", 3.5f));
    CHECK(rig.Status(handle)->phase == AnimationCompositionBlendPhase::In);
    // 5초 길이를 1초부터 2배로 재생하므로 실제로 2초가 걸린다. 블렌드 아웃은 실제 시간으로 끝나기
    // 0.5초 앞에서 시작한다.
    REQUIRE(rig.Tick(0.75));
    REQUIRE(rig.Status(handle));
    CHECK(rig.Status(handle)->phase == AnimationCompositionBlendPhase::AutoOut &&
          rig.Status(handle)->blendTime == 1.0f);

    ClipInSlotOptions reversed;
    reversed.playRate = -1.0f;
    reversed.startPosition = ClipLength;
    const Handle back = rig.PlayClip(Point, "DefaultSlot", reversed);
    REQUIRE(!back.IsNull() && rig.Tick(0.5));
    CHECK(rig.IsAt(back, "Default", 1.5f));
}

// Default 섹션을 자기 자신에 연결하면 멈출 때까지 반복한다.
TEST(SkeletalMeshSlotClip_Endless) {
    ClipRig rig;
    REQUIRE(rig.ready && rig.ApplyClip(Point, rig.Clip(2.0f, 30.0f)));
    const Handle handle = rig.PlayClip(Point, "DefaultSlot");
    REQUIRE(!handle.IsNull() && rig.With([&](SkeletalMeshComponent& c) noexcept {
        const Name section = rig.N("Default");
        return c.SetNextAnimationCompositionSection(handle, section, section).IsOk();
    }));
    REQUIRE(rig.Tick(20.5));
    CHECK(rig.IsAt(handle, "Default", 0.5f) && rig.IsPose(2.0f, 30.0f));
    REQUIRE(rig.With([&](SkeletalMeshComponent& c) noexcept {
        return c.StopAnimationComposition(handle).IsOk();
    }));
    REQUIRE(rig.Tick(0.125));
    CHECK(rig.IsPose(1.0f, 20.0f));
    REQUIRE(rig.Tick(0.25));
    CHECK(rig.recorder.Has(Change(handle, Kind::Ended, true)));
}

// 컴포지션과 같은 그룹 규칙을 쓴다. 한 클립을 다른 그룹의 슬롯 둘에 함께 재생할 수 있다.
TEST(SkeletalMeshSlotClip_Groups) {
    ClipRig rig;
    REQUIRE(rig.ready && rig.ApplyClip(Point, rig.Clip(2.0f, 30.0f)) &&
            rig.Apply(Attack, rig.Make("DefaultGroup")));
    const Handle attack = rig.Play(Attack);
    REQUIRE(!attack.IsNull());
    const Handle body = rig.PlayClip(Point, "DefaultSlot");
    REQUIRE(!body.IsNull());
    CHECK(rig.recorder.Has(Change(attack, Kind::BlendingOut, true)));
    rig.recorder.Clear();
    const Handle face = rig.PlayClip(Point, "Mouth");
    CHECK(rig.recorder.Are({Change(face, Kind::Started)}));
    // UpperBody는 DefaultSlot과 같은 그룹이다.
    rig.recorder.Clear();
    const Handle upper = rig.PlayClip(Point, "UpperBody");
    CHECK(rig.recorder.Are({Change(upper, Kind::Started), Change(body, Kind::BlendingOut, true)}));
    const Handle again = rig.Play(Attack);
    CHECK(rig.recorder.Has(Change(upper, Kind::BlendingOut, true)));
    REQUIRE(rig.Tick(0.5));
    CHECK(rig.Status(again) && rig.Status(face) && !rig.Status(upper) && !rig.Status(body));
}

// 받아들이지 않는 재생은 오류만 돌려주고 아무 통지도 내지 않는다.
TEST(SkeletalMeshSlotClip_Rejections) {
    ClipRig rig;
    REQUIRE(rig.ready && rig.ApplyClip(Point, rig.Clip(2.0f, 30.0f)));
    CHECK(rig.ClipError(Point, "Unknown") == ErrorCode::NotFound);
    CHECK(rig.ClipError(Point, {}) == ErrorCode::InvalidArgument);
    CHECK(rig.ClipError(0, "DefaultSlot") == ErrorCode::InvalidArgument);
    // loader가 없는 World에서는 넣어 준 클립만 재생한다.
    CHECK(rig.ClipError(Nod, "DefaultSlot") == ErrorCode::Unsupported);

    const auto errorWith = [&](auto&& change) noexcept {
        ClipInSlotOptions options;
        change(options);
        return rig.ClipError(Point, "DefaultSlot", options);
    };
    for (const float value : {-1.0f, NAN, INFINITY}) {
        CHECK(errorWith([&](ClipInSlotOptions& o) noexcept { o.loopCount = value; }) ==
              ErrorCode::InvalidArgument);
        CHECK(errorWith([&](ClipInSlotOptions& o) noexcept { o.startPosition = value; }) ==
              ErrorCode::InvalidArgument);
        CHECK(errorWith([&](ClipInSlotOptions& o) noexcept { o.blendIn.time = value; }) ==
              ErrorCode::InvalidArgument);
        CHECK(errorWith([&](ClipInSlotOptions& o) noexcept { o.blendOut.time = value; }) ==
              ErrorCode::InvalidArgument);
    }

    CHECK(errorWith([](ClipInSlotOptions& o) noexcept { o.playRate = NAN; }) ==
          ErrorCode::InvalidArgument);
    CHECK(errorWith([](ClipInSlotOptions& o) noexcept { o.blendOutTriggerTime = NAN; }) ==
          ErrorCode::InvalidArgument);
    CHECK(errorWith([](ClipInSlotOptions& o) noexcept { o.startPosition = 2.5f; }) ==
          ErrorCode::InvalidArgument);
    CHECK(errorWith([](ClipInSlotOptions& o) noexcept {
              o.blendIn.easing = BlendEasing::Custom;
          }) == ErrorCode::InvalidArgument);

    // 같은 id를 컴포지션과 클립으로 함께 쓰지 못한다.
    CHECK(rig.PlayError(Point) == ErrorCode::TypeMismatch);
    CHECK(rig.ApplyError(Point, rig.Make()) == ErrorCode::TypeMismatch);
    REQUIRE(rig.Apply(Attack, rig.Make()));
    CHECK(rig.ClipError(Attack, "DefaultSlot") == ErrorCode::TypeMismatch);
    CHECK(rig.ApplyClipError(Attack, rig.Clip(0.0f, 0.0f)) == ErrorCode::TypeMismatch);

    const MutableSlotClip other = rig.Clip(0.0f, 0.0f);
    REQUIRE(other);
    other->skeleton = OtherSkeletonAsset;
    REQUIRE(rig.ApplyClip(Nod, other));
    CHECK(rig.ClipError(Nod, "DefaultSlot") == ErrorCode::TypeMismatch);
    CHECK(rig.ApplyClipError(Nod, {}) == ErrorCode::InvalidArgument);
    const MutableSlotClip empty = rig.Clip(0.0f, 0.0f);
    REQUIRE(empty);
    empty->clips.Clear();
    CHECK(rig.ApplyClipError(Nod, empty) == ErrorCode::InvalidArgument);

    REQUIRE(rig.With([](SkeletalMeshComponent& c) noexcept {
        c.SetEnableAnimation(false);
        return true;
    }));
    CHECK(rig.ClipError(Point, "DefaultSlot") == ErrorCode::Unsupported);
    CHECK(rig.recorder.seen.IsEmpty());
}

// 레이어가 없는 슬롯은 클립과 슬롯마다 한 번 알린다.
TEST(SkeletalMeshSlotClip_MissingLayer) {
    Logs logs;
    ClipRig rig;
    REQUIRE(logs.ready && rig.ready && rig.ApplyClip(Point, rig.Clip(2.0f, 30.0f)));
    REQUIRE(!rig.PlayClip(Point, "DefaultSlot").IsNull());
    CHECK(logs.Pumped().noLayer == 0);
    REQUIRE(!rig.PlayClip(Point, "Mouth").IsNull() && !rig.PlayClip(Point, "Mouth").IsNull());
    CHECK(logs.Pumped().noLayer == 1);
    REQUIRE(!rig.PlayClip(Point, "UpperBody").IsNull());
    CHECK(logs.Pumped().noLayer == 2);
    // 번갈아 재생해도 다시 알리지 않는다.
    REQUIRE(!rig.PlayClip(Point, "Mouth").IsNull() &&
            !rig.PlayClip(Point, "DefaultSlot").IsNull() &&
            !rig.PlayClip(Point, "UpperBody").IsNull());
    CHECK(logs.Pumped().noLayer == 2);
    // 다른 클립이거나 클립을 다시 넣으면 다시 본다.
    REQUIRE(rig.ApplyClip(Nod, rig.Clip(0.0f, 0.0f)) && !rig.PlayClip(Nod, "Mouth").IsNull());
    CHECK(logs.Pumped().noLayer == 3);
    REQUIRE(rig.ApplyClip(Point, rig.Clip(2.0f, 30.0f)) && !rig.PlayClip(Point, "Mouth").IsNull());
    CHECK(logs.Pumped().noLayer == 4);
}

// 가산 클립은 아래 pose에 더한다. 기준 클립이 없으면 pose를 바꾸지 않고 한 번 알린다.
TEST(SkeletalMeshSlotClip_Additive) {
    Logs logs;
    ClipRig rig;
    REQUIRE(logs.ready && rig.ready);
    const MutableSlotClip additive = rig.Clip(2.0f, 30.0f);
    REQUIRE(additive);
    EditClip(additive->clips[0]).additiveType = AdditiveType::LocalSpace;
    EditClip(additive->clips[0]).additiveBasePose = AdditiveBasePose::RefPose;
    REQUIRE(rig.ApplyClip(Point, additive));
    // 기준 pose와의 차이(root 2, arm 20)를 참조 pose에 더한다.
    REQUIRE(!rig.PlayClip(Point, "DefaultSlot").IsNull() && rig.Tick(0.125));
    CHECK(rig.IsPose(1.0f, 20.0f));
    REQUIRE(rig.Tick(0.25));
    CHECK(rig.IsPose(2.0f, 30.0f) && logs.Pumped().noBase == 0);

    const MutableSlotClip broken = rig.Clip(2.0f, 30.0f);
    REQUIRE(broken);
    EditClip(broken->clips[0]).additiveType = AdditiveType::LocalSpace;
    EditClip(broken->clips[0]).additiveBasePose = AdditiveBasePose::Scaled;
    REQUIRE(rig.ApplyClip(Nod, broken));
    REQUIRE(!rig.PlayClip(Nod, "DefaultSlot").IsNull() && !rig.PlayClip(Nod, "Mouth").IsNull());
    CHECK(logs.Pumped().noBase == 1);
    REQUIRE(rig.Tick(0.5));
    CHECK(rig.IsPose(0.0f, 10.0f));
}

} // namespace skeletal_mesh_slot_clip_tests_file
} // namespace rocks::test
