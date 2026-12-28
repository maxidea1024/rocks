#include "ClipRetargetScene.h"

#include <Animation/BoneHierarchy.h>
#include <AnimationRuntime/ClipBindingReport.h>
#include <AnimationRuntime/Pose.h>

namespace rocks::clip_retarget_test {

using retarget_test::RetargetScene;
using retarget_test::TestSkeleton;

namespace {

bool AddBone(BoneHierarchy& bones, Name name, int32 parent, const Transform3f& local) noexcept {
    BoneInfo info(bones.bones.GetAllocator());
    info.name = name;
    info.parentIndex = parent;
    const Transform3d reference = local.ToTransform3d();
    return bones.bones.TryPushBack(Move(info)).IsOk() &&
           bones.referencePose
               .TryPushBack(Transform(reference.rotation, reference.translation, reference.scale))
               .IsOk();
}

} // namespace

bool FillMesh(const TestSkeleton& from, uint32 meshOnly, SkeletalMesh& mesh,
              Skeleton& skeleton) noexcept {
    bool filled = from.ready;
    for (uint32 bone = 0; bone < from.Count(); ++bone) {
        const Name name = from.boneNames[bone];
        const int32 parent = from.parents[bone];
        const Transform3f& reference = from.reference[bone];
        filled = filled && AddBone(mesh.bones, name, parent, reference);
        if (bone + meshOnly < from.Count()) {
            filled = filled && AddBone(skeleton.bones, name, parent, reference) &&
                     skeleton.retargetModes.TryPushBack(BoneTranslationRetarget::Animation).IsOk();
        }
    }

    return filled;
}

ClipRetargetScene::ClipRetargetScene(RetargetScene& body, FrameRate rate) noexcept
    : body(body), sourceMesh(body.allocator), targetMesh(body.allocator), poses(body.allocator),
      source(body.allocator), curves(body.allocator), playback(body.allocator),
      binding(body.allocator) {
    source.frameRate = rate;
}

void ClipRetargetScene::FillMeshes() noexcept {
    ready = body.ready && sourceMesh.Fill(body.source) && targetMesh.Fill(body.target);
    isFilled_ = true;
}

void ClipRetargetScene::Build(SharedPtr<const RetargetTemplate> retarget) noexcept {
    if (!isFilled_) {
        FillMeshes();
    }

    if (!ready) {
        return;
    }

    auto made = ClipRetargetRig::Build(Move(retarget), sourceMesh.Input(), targetMesh.Input(),
                                       body.allocator);
    ready = made.IsOk();
    if (made) {
        rig = Move(made).Value();
    }
}

void ClipRetargetScene::AddKey() noexcept {
    ready = ready && poses.TryAppend(body.source.pose.View()).IsOk();
}

void ClipRetargetScene::AddCurve(StringView name, float first, float last) noexcept {
    ClipCurve curve(body.allocator);
    curve.name = body.Intern(name);
    ready = ready && curve.curve.TryAddKey(0.0f, first).IsOk() &&
            curve.curve.TryAddKey(1.0f, last).IsOk() && curves.TryPushBack(Move(curve)).IsOk();
}

bool ClipRetargetScene::Prepare() noexcept {
    const uint32 bones = body.source.Count();
    const uint32 keys = static_cast<uint32>(poses.Size()) / bones;
    ready = ready && keys != 0;
    if (!ready) {
        return false;
    }

    source.frameCount = keys - 1;
    source.tracks.Clear();
    for (uint32 bone = 0; bone < bones; ++bone) {
        ClipTrack track(body.allocator);
        track.bone = body.source.boneNames[bone];
        for (uint32 key = 0; key < keys; ++key) {
            const Transform3f& local = poses[key * bones + bone];
            ready = ready && track.translation.TryPushBack(local.translation).IsOk() &&
                    track.rotation.TryPushBack(local.rotation).IsOk() &&
                    track.scale.TryPushBack(local.scale).IsOk();
        }

        ready = ready && source.tracks.TryPushBack(Move(track)).IsOk();
    }

    ClipBuildInput input;
    input.source = &source;
    input.curves = curves.View();
    input.skeleton = &sourceMesh.skeleton;
    input.targetRate = source.frameRate;
    ClipBuildReport report(body.allocator);
    ClipBindingReport bindingReport(body.allocator);
    ready = ready && BuildClipPlayback(input, playback, report).IsOk() &&
            BuildClipBinding(rig->Source(), sourceMesh.skeleton, playback, Name{}, binding,
                             bindingReport)
                .IsOk() &&
            report.warnings.IsEmpty() && bindingReport.warnings.IsEmpty();
    return ready;
}

ClipRetargetInput ClipRetargetScene::Input() const noexcept {
    ClipRetargetInput input;
    input.rig = rig.Get();
    input.playback = &playback;
    input.binding = &binding;
    input.additiveType = additiveType;
    input.additiveBasePose = additiveBasePose;
    return input;
}

RetargetedClip ClipRetargetScene::Retarget(bool keepsOnlyMovedBones) noexcept {
    RetargetedClip clip(body.allocator);
    if (!Prepare()) {
        return clip;
    }

    ClipRetargetInput input = Input();
    input.keepsOnlyMovedBones = keepsOnlyMovedBones;
    ready = RetargetClip(input, body.allocator, clip).IsOk() &&
            ValidateClipSource(clip.source, body.allocator).IsOk();
    return clip;
}

Array<Transform3f> ClipRetargetScene::SourceComponent(uint32 key) noexcept {
    const uint32 bones = body.source.Count();
    Array<Transform3f> component(body.allocator);
    ready = ready && component.TryResize(bones).IsOk();
    if (ready) {
        FillComponentSpace(rig->Source(), poses.View().Slice(key * bones, bones),
                           rig->SourceBones().Component(), component.View());
    }

    return component;
}

Array<Transform3f> ClipRetargetScene::TargetLocal(const RetargetedClip& clip, uint32 key,
                                                  Span<const Transform3f> reference) noexcept {
    Array<Transform3f> local(body.allocator);
    ready =
        ready &&
        local.TryAppend(reference.IsEmpty() ? rig->Target().ReferenceLocal() : reference).IsOk();
    for (uint32 track = 0; ready && track < clip.source.tracks.Size(); ++track) {
        const int32 bone = rig->Target().FindBone(clip.source.tracks[track].bone);
        ready = bone >= 0;
        if (ready) {
            local[static_cast<uint32>(bone)] =
                SampleClipSource(clip.source, track, key * clip.source.frameRate.AsInterval(),
                                 ClipInterpolation::Linear);
        }
    }

    return local;
}

const ClipTrack* FindTrack(const ClipSource& source, Name name) noexcept {
    for (const ClipTrack& track : source.tracks) {
        if (track.bone == name) {
            return &track;
        }
    }

    return nullptr;
}

} // namespace rocks::clip_retarget_test
