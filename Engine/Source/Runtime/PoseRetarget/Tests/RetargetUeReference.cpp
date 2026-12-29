#include "RetargetUeReference.h"

#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/VectorUtility.h>
#include <Core/Move.h>

namespace rocks::retarget_test {

namespace {

constexpr double KindaSmall = 1.0e-4;

Quatd FastLerp(const Quatd& from, const Quatd& to, double alpha) noexcept {
    const double sign = Dot(from, to) >= 0.0 ? 1.0 : -1.0;
    const double keep = (1.0 - alpha) * sign;
    const Quatd mixed(from.x * keep + to.x * alpha, from.y * keep + to.y * alpha,
                      from.z * keep + to.z * alpha, from.w * keep + to.w * alpha);
    auto normalized = mixed.TryNormalize();
    return normalized ? normalized.Value() : from;
}

Vec3d SafeNormal(const Vec3d& vector) noexcept {
    return vector.NormalizedOr(Vec3d::Zero(), 1.0e-8);
}

// UE FResolvedBoneChain이다.
struct UeChain {
    UeChain(TestSkeleton& skeleton, Span<const Transform3d> reference, uint32 start,
            uint32 end) noexcept
        : bones(skeleton.allocator), params(skeleton.allocator), poses(skeleton.allocator) {
        for (int32 bone = static_cast<int32>(end); bone >= static_cast<int32>(start);
             bone = skeleton.parents[static_cast<usize>(bone)]) {
            skeleton.ready = skeleton.ready && bones.TryPushBack(static_cast<uint32>(bone)).IsOk();
        }

        for (usize link = 0; link < bones.Size() / 2; ++link) {
            const uint32 swapped = bones[link];
            bones[link] = bones[bones.Size() - 1 - link];
            bones[bones.Size() - 1 - link] = swapped;
        }

        parent = skeleton.parents[start];
        double length = 0.0;
        for (usize link = 0; link < bones.Size(); ++link) {
            if (link > 0) {
                length += Distance(reference[bones[link]].translation,
                                   reference[bones[link - 1]].translation);
            }

            skeleton.ready = skeleton.ready && params.TryPushBack(length).IsOk() &&
                             poses.TryPushBack(reference[bones[link]]).IsOk();
        }

        for (double& param : params) {
            param = bones.Size() == 1 ? 1.0 : param / length;
        }
    }

    usize Closest(double param) const noexcept {
        double smallest = NumericLimits<double>::Max();
        usize closest = 0;
        for (usize link = 0; link < params.Size(); ++link) {
            const double distance = math::Abs(params[link] - param);
            if (distance < smallest) {
                smallest = distance;
                closest = link;
            }
        }

        return closest;
    }

    Quatd RotationAt(Span<const Transform3d> transforms, double param) const noexcept {
        if (params.Size() == 1 || param < KindaSmall) {
            return transforms[0].rotation;
        }

        for (usize link = 1; link < params.Size() && param <= 1.0 - KindaSmall; ++link) {
            if (params[link] > param) {
                const double alpha = (param - params[link - 1]) / (params[link] - params[link - 1]);
                return FastLerp(transforms[link - 1].rotation, transforms[link].rotation, alpha);
            }
        }

        return transforms[params.Size() - 1].rotation;
    }

    double StretchAt(Span<const Transform3d> current, double param) const noexcept {
        if (params.Size() <= 1 || param < KindaSmall) {
            return 1.0;
        }

        const usize closest =
            param > 1.0 - KindaSmall ? params.Size() - 1 : math::Max(Closest(param), usize{1});
        const double before = Distance(poses[closest].translation, poses[closest - 1].translation);
        const double now = Distance(current[closest].translation, current[closest - 1].translation);
        return before < KindaSmall ? 1.0 : now / before;
    }

    static double Length(Span<const Transform3d> transforms) noexcept {
        double length = 0.0;
        for (usize link = 1; link < transforms.Size(); ++link) {
            length += Distance(transforms[link].translation, transforms[link - 1].translation);
        }

        return length;
    }

    Array<uint32> bones;
    Array<double> params;
    // 리타깃 pose의 component다.
    Array<Transform3d> poses;
    int32 parent = -1;
};

Vec3d PointOnRay(const Vec3d& start, const Vec3d& direction, const Vec3d& point,
                 double distance) noexcept {
    const Vec3d projected = start + direction * Dot(point - start, direction);
    const double across = Distance(projected, point);
    return projected + direction * math::Sqrt(distance * distance - across * across);
}

// UE FChainDecoderFK::MatchChain. 비율의 위아래는 바로 했다(1.5절).
void MatchChain(bool isScaled, Span<const Transform3d> source, Span<Transform3d> target,
                Array<Vec3d>& line) noexcept {
    if (source.Size() < 3 || target.Size() < 3) {
        return;
    }

    const Vec3d origin = target[0].translation;
    const double scale = isScaled ? UeChain::Length(target) / UeChain::Length(source) : 1.0;
    for (usize point = 0; point < source.Size(); ++point) {
        line[point] = origin + (source[point].translation - source[0].translation) * scale;
    }

    usize segment = 0;
    const usize last = source.Size() - 1;
    const Vec3d lastDirection = SafeNormal(line[last] - line[last - 1]);
    Vec3d from = origin;
    for (usize link = 0; link + 1 < target.Size(); ++link) {
        const Vec3d start = target[link].translation;
        const Vec3d end = target[link + 1].translation;
        const double length = Distance(start, end);
        while (segment < last && Distance(line[segment + 1], from) < length) {
            ++segment;
        }

        from = segment < last
                   ? PointOnRay(line[segment], SafeNormal(line[segment + 1] - line[segment]), from,
                                length)
                   : PointOnRay(line[last], lastDirection, from, length);
        const Quatd swing =
            math::FindBetweenNormals(SafeNormal(end - start), SafeNormal(from - start));
        target[link].rotation = swing * target[link].rotation;
        const Vec3d moved = start + swing.RotateVector(end - start) - end;
        for (usize after = link + 1; after < target.Size(); ++after) {
            target[after].translation += moved;
        }
    }
}

} // namespace

UePelvis MovePelvisLikeUe(const PelvisRetargetSettings& settings,
                          const Transform3d& sourceReference, const Transform3d& targetReference,
                          const Transform3d& source) noexcept {
    UePelvis made;
    const Quatd delta = source.rotation * sourceReference.rotation.Conjugate();
    const Quatd turned = settings.globalRotationOffset *
                         (delta * targetReference.rotation * settings.localRotationOffset);
    made.rotation =
        FastLerp(targetReference.rotation, turned, static_cast<double>(settings.rotationAlpha));

    const Vec3d& initial = targetReference.translation;
    const Vec3d scaled = source.translation * (1.0 / sourceReference.translation.z) * initial.z;
    const Vec3d absolute = initial + (source.translation - sourceReference.translation);
    Vec3d position = scaled + (absolute - scaled) * Vec3d(settings.blendToAbsolute);
    if (settings.floorConstraintWeight != 0.0f &&
        source.translation.z <= sourceReference.translation.z) {
        const double sourceOffset = static_cast<double>(settings.sourceCrotchOffset);
        const double targetOffset = static_cast<double>(settings.targetCrotchOffset);
        const double before = sourceReference.translation.z - sourceOffset;
        const double now = source.translation.z - sourceOffset;
        const double constrained =
            (initial.z - targetOffset) * (now / math::Max(1.0, before)) + targetOffset;
        double weight = static_cast<double>(settings.floorConstraintWeight);
        if (settings.usesGroundFalloff) {
            const double start = initial.z * static_cast<double>(settings.groundFalloffPercent);
            weight *= 1.0 - math::Clamp(position.z, 0.0, start) / start;
        }

        position.z += (constrained - position.z) * weight;
    }

    const Vec3d retargeted = position;
    position += (source.translation - position) * (Vec3d(settings.blendToSourceWeights) *
                                                   static_cast<double>(settings.blendToSource));
    position.z *= static_cast<double>(settings.scaleVertical);
    const double horizontal = static_cast<double>(settings.scaleHorizontal);
    position = initial + (position - initial) * Vec3d(horizontal, horizontal, 1.0);
    position += Vec3d(settings.globalOffset);
    position += made.rotation.RotateVector(Vec3d(settings.localOffset));
    position = Lerp(initial, position, static_cast<double>(settings.translationAlpha));
    made.position = position;
    made.correction = position - retargeted;
    return made;
}

Array<Transform3d> RetargetLikeUe(RetargetScene& scene, const PelvisRetargetSettings& pelvis,
                                  const RetargetChainSettings& chains) noexcept {
    TestSkeleton& target = scene.target;
    const Array<Transform3d> source = scene.source.ComponentOf(scene.source.pose.View());
    const Array<Transform3d> sourceReference =
        scene.source.ComponentOf(scene.source.reference.View());
    const Array<Transform3d> reference = target.ComponentOf(target.reference.View());
    Array<Transform3d> local(scene.allocator);
    for (const Transform3f& bone : target.reference) {
        scene.ready = scene.ready && local.TryPushBack(bone.ToTransform3d()).IsOk();
    }

    Array<Transform3d> made(scene.allocator);
    scene.ready = scene.ready && made.TryResize(local.Size()).IsOk();
    const auto update = [&]() noexcept {
        for (usize bone = 0; bone < local.Size(); ++bone) {
            const int32 parent = target.parents[bone];
            made[bone] = parent < 0 ? local[bone]
                                    : Transform3d::MultiplyDiscardShear(
                                          local[bone], made[static_cast<usize>(parent)]);
        }
    };
    const auto parentOf = [&](int32 bone) noexcept {
        return bone < 0 ? Transform3d::Identity() : made[static_cast<usize>(bone)];
    };
    update();

    const uint32 targetPelvis = target.Find("pelvis");
    const uint32 sourcePelvis = scene.source.Find("pelvis");
    const UePelvis moved = MovePelvisLikeUe(pelvis, sourceReference[sourcePelvis],
                                            reference[targetPelvis], source[sourcePelvis]);
    local[targetPelvis] = Transform3d(moved.rotation, moved.position, Vec3d::One())
                              .RelativeToDiscardShear(parentOf(target.parents[targetPelvis]));
    update();

    const auto boneOf = [&](TestSkeleton& skeleton, Name name) noexcept {
        for (uint32 bone = 0; bone < skeleton.Count(); ++bone) {
            if (skeleton.boneNames[bone] == name) {
                return bone;
            }
        }

        scene.ready = false;
        return 0u;
    };
    const Span<const IkRigChain> sourceChains = scene.binding->Template().source.chains.View();
    const Span<const IkRigChain> targetChains = scene.binding->Template().target.chains.View();
    for (usize index = 0; index < targetChains.Size() && scene.ready; ++index) {
        const UeChain from(scene.source, sourceReference.View(),
                           boneOf(scene.source, sourceChains[index].startBone),
                           boneOf(scene.source, sourceChains[index].endBone));
        const UeChain to(target, reference.View(), boneOf(target, targetChains[index].startBone),
                         boneOf(target, targetChains[index].endBone));

        // UE TransformCurrentChainTransforms: 원본의 local을 새 부모에 다시 잇는다.
        const Transform3d parentDelta =
            sourceReference[static_cast<usize>(from.parent)].RelativeToDiscardShear(
                reference[static_cast<usize>(to.parent)]);
        const Transform3d newParent =
            Transform3d::MultiplyDiscardShear(parentDelta, parentOf(to.parent));
        Array<Transform3d> current(scene.allocator);
        Array<Vec3d> line(scene.allocator);
        Array<Transform3d> out(scene.allocator);
        scene.ready = scene.ready && current.TryResize(from.bones.Size()).IsOk() &&
                      line.TryResize(from.bones.Size()).IsOk() &&
                      out.TryResize(to.bones.Size()).IsOk();
        for (usize link = 0; link < from.bones.Size(); ++link) {
            const int32 before = scene.source.parents[from.bones[link]];
            current[link] = Transform3d::MultiplyDiscardShear(
                source[from.bones[link]].RelativeToDiscardShear(source[static_cast<usize>(before)]),
                link == 0 ? newParent : current[link - 1]);
        }

        const double stretch =
            to.bones.Size() == 1 || from.bones.Size() == 1
                ? 1.0
                : UeChain::Length(current.View()) / UeChain::Length(from.poses.View());
        for (usize link = 0; link < to.bones.Size(); ++link) {
            const Transform3d outParent = link == 0 ? parentOf(to.parent) : out[link - 1];
            const Transform3d rest = target.reference[to.bones[link]].ToTransform3d();
            const double param = to.params[link];
            Quatd now;
            Quatd before;
            const usize lastLink = from.bones.Size() - 1;
            usize seen = math::Min(link, lastLink);
            switch (chains.rotationMode) {
            case RetargetRotationMode::OneToOneReversed:
                seen = link + from.bones.Size() - to.bones.Size();
                [[fallthrough]];
            case RetargetRotationMode::OneToOne:
                now = current[seen].rotation;
                before = from.poses[seen].rotation;
                break;
            case RetargetRotationMode::CopyLocal:
                seen = from.Closest(param);
                break;
            default:
                now = from.RotationAt(current.View(), param);
                before = from.RotationAt(from.poses.View(), param);
                break;
            }

            if (chains.rotationMode == RetargetRotationMode::CopyLocal) {
                const usize bone = from.bones[seen];
                const usize parent = static_cast<usize>(scene.source.parents[bone]);
                const Quatd currentLocal =
                    source[parent].rotation.Conjugate() * source[bone].rotation;
                const Quatd initialLocal =
                    sourceReference[parent].rotation.Conjugate() * sourceReference[bone].rotation;
                out[link].rotation =
                    outParent.rotation * (currentLocal * initialLocal.Conjugate() * rest.rotation);
            } else {
                out[link].rotation = now * before.Conjugate() * to.poses[link].rotation;
            }

            double scale = 1.0;
            if (chains.translationMode == RetargetTranslationMode::StretchUniformly && link > 0) {
                scale = stretch;
            } else if (chains.translationMode == RetargetTranslationMode::StretchNonUniformly) {
                scale = from.StretchAt(current.View(), param);
            }

            out[link].translation = outParent.TransformPoint(rest.translation * scale);
            out[link].scale = Vec3d::One();
        }

        if (chains.rotationMode == RetargetRotationMode::MatchChain ||
            chains.rotationMode == RetargetRotationMode::MatchScaledChain) {
            MatchChain(chains.rotationMode == RetargetRotationMode::MatchScaledChain,
                       current.View(), out.View(), line);
        }

        for (usize link = 0; link < to.bones.Size(); ++link) {
            const Transform3d rest = target.reference[to.bones[link]].ToTransform3d();
            Transform3d blended =
                out[link].RelativeToDiscardShear(link == 0 ? parentOf(to.parent) : out[link - 1]);
            blended.translation = Lerp(rest.translation, blended.translation,
                                       static_cast<double>(chains.translationAlpha));
            blended.rotation = FastLerp(rest.rotation, blended.rotation,
                                        static_cast<double>(chains.rotationAlpha));
            local[to.bones[link]] = blended;
        }

        update();
    }

    return made;
}

} // namespace rocks::retarget_test
