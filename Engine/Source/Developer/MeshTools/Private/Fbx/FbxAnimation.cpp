#include "FbxImportInternal.h"
#include <Animation/AnimationClip.generated.h>
#include <Animation/AnimationDiagnostic.h>
#include <Animation/Skeleton.generated.h>
#include <AnimationTools/AnimationClipImport.h>
#include <Core/Containers/HashMap.h>
#include <MeshTools/Fbx/FbxAnimationOptions.h>

namespace rocks::fbx {
namespace animation_reader {

struct Track {
    explicit Track(Allocator& allocator) noexcept
        : positions(allocator), rotations(allocator), scales(allocator) {
    }

    const ufbx_node* node = nullptr;
    const ufbx_node* parent = nullptr;
    Array<Vec3> positions;
    Array<Quat> rotations;
    Array<Vec3> scales;
};

struct RigNode {
    bool candidate = false;
    bool joint = false;
    bool matched = false;
    bool contributes = false;
};

bool IsTransformProperty(ufbx_string property) noexcept {
    const StringView name = NameOf(property);
    return name == UFBX_Lcl_Translation || name == UFBX_Lcl_Rotation || name == UFBX_Lcl_Scaling ||
           name == UFBX_PreRotation || name == UFBX_PostRotation || name == UFBX_RotationPivot ||
           name == UFBX_ScalingPivot || name == UFBX_RotationOffset || name == UFBX_ScalingOffset ||
           name == UFBX_RotationOrder;
}

void MarkRigBranch(const ufbx_node* node, Array<RigNode>& nodes) noexcept {
    while (node && !node->is_root && !nodes[node->typed_id].candidate) {
        nodes[node->typed_id].candidate = true;
        node = node->parent;
    }
}

// 클러스터와 본 속성은 애니메이션 데이터 유무와 관계없이 리그를 식별한다. 본 속성 없이
// Null 계층만 내보낸 애니메이션 파일에서는 현재 테이크의 변환 노드와 그 조상을 사용한다.
void FindRigNodes(const ufbx_scene& scene, const ufbx_anim_stack& take,
                  Array<RigNode>& nodes) noexcept {
    for (const auto* node : scene.nodes) {
        if (node->bone) {
            nodes[node->typed_id].joint = true;
            MarkRigBranch(node, nodes);
        }
    }

    for (const auto* cluster : scene.skin_clusters) {
        if (const auto* bone = cluster->bone_node) {
            nodes[bone->typed_id].joint = true;
            MarkRigBranch(bone, nodes);
        }
    }

    if (scene.bones.count || scene.skin_clusters.count) {
        return;
    }

    for (const auto* layer : take.layers) {
        for (const auto& property : layer->anim_props) {
            const auto* node = ufbx_as_node(property.element);
            if (node && (!node->attrib || node->attrib_type == UFBX_ELEMENT_EMPTY) &&
                IsTransformProperty(property.prop_name)) {
                MarkRigBranch(node, nodes);
            }
        }
    }
}

Result<void> MatchTracks(AssetImportContext& ctx, const ufbx_scene& scene, const Skeleton& skeleton,
                         Array<RigNode>& nodes, Array<Track>& tracks) noexcept {
    auto& allocator = ctx.Registry().ObjectAllocator();
    auto* names = ctx.Registry().Names();
    if (!names) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    SkeletonDiagnostic diagnostic;
    if (auto valid = ValidateBoneHierarchy(skeleton.bones, allocator, &diagnostic); !valid) {
        return diagnostic.code == AssetDiagnosticCode::None
                   ? Result<void>::Failure(valid.Error())
                   : ctx.Fail(diagnostic.code, valid.Error(), diagnostic.index);
    }

    HashMap<Name, uint32> byName(allocator);
    Array<const ufbx_node*> matched(allocator);
    const auto& bones = skeleton.bones.bones;
    if (auto sized = matched.TryResize(bones.Size()); !sized) {
        return sized;
    }

    for (uint32 i = 0; i < bones.Size(); ++i) {
        matched[i] = nullptr;
        auto inserted = byName.Insert(bones[i].name, i);
        if (!inserted) {
            return Result<void>::Failure(inserted.Error());
        }
    }

    for (const auto* node : scene.nodes) {
        if (!nodes[node->typed_id].candidate || !node->name.length) {
            continue;
        }

        auto name = names->TryFind(NameOf(node->name));
        if (!name) {
            continue;
        }

        const auto* index = byName.Find(name.Value());
        if (!index) {
            continue;
        }

        if (matched[*index]) {
            return ctx.Fail(AssetDiagnosticCode::SkeletonMismatch, ErrorCode::InvalidArgument,
                            *index);
        }

        matched[*index] = node;
        nodes[node->typed_id].matched = true;
    }

    if (matched.IsEmpty() || !matched[0]) {
        return ctx.Fail(AssetDiagnosticCode::SkeletonMismatch, ErrorCode::InvalidArgument);
    }

    for (uint32 i = 0; i < bones.Size(); ++i) {
        if (!matched[i]) {
            continue;
        }

        auto added = tracks.TryEmplaceBack(allocator);
        if (!added) {
            return Result<void>::Failure(added.Error());
        }

        auto& track = *added.Value();
        track.node = matched[i];
        const int32 parent = bones[i].parentIndex;
        track.parent = parent == NoParentBone ? nullptr : matched[parent];
        auto* ancestor = track.node->parent;
        while (ancestor && !nodes[ancestor->typed_id].matched) {
            // Armature 같은 바깥 배치 노드는 접을 수 있지만 실제 상위 본을 숨겨 다른 리그의
            // 중간 본을 루트 모션으로 저장해서는 안 된다.
            if (parent == NoParentBone && nodes[ancestor->typed_id].joint) {
                return ctx.Fail(AssetDiagnosticCode::SkeletonMismatch, ErrorCode::InvalidArgument,
                                i);
            }

            ancestor = ancestor->parent;
        }

        if (ancestor != track.parent || (parent != NoParentBone && !track.parent)) {
            return ctx.Fail(AssetDiagnosticCode::SkeletonMismatch, ErrorCode::InvalidArgument, i);
        }

        // 대상에 없는 helper의 움직임도 자식의 월드 변환에 포함된다.
        for (auto* source = track.node; source && !nodes[source->typed_id].contributes;
             source = source->parent) {
            nodes[source->typed_id].contributes = true;
        }
    }

    return Result<void>::Success();
}

bool DrivesTransform(const ufbx_constraint& constraint) noexcept {
    if (!constraint.active || constraint.weight == 0 || !constraint.node) {
        return false;
    }

    if (constraint.type == UFBX_CONSTRAINT_SINGLE_CHAIN_IK) {
        return constraint.ik_effector && constraint.ik_end_node;
    }

    for (const auto& target : constraint.targets) {
        if (target.weight != 0) {
            return true;
        }
    }

    return false;
}

Result<void> BakeFrame(AssetImportContext& ctx, const ufbx_scene& scene, const ufbx_anim& anim,
                       double time, const Array<RigNode>& nodes, Array<Track>& tracks) noexcept {
    ufbx_evaluate_opts opts{};
    opts.result_allocator = opts.temp_allocator = ParserAllocator(ctx.Registry().ObjectAllocator());
    ufbx_error error{};
    ufbx_unique_ptr<ufbx_scene> frame(ufbx_evaluate_scene(&scene, &anim, time, &opts, &error));
    if (!frame) {
        return ParserFailure(ctx, error.type, AssetDiagnosticCode::InvalidClipData);
    }

    // ufbx는 제약의 활성 상태와 가중치를 평가하지만 그 결과를 본 변환에 적용하지 않는다.
    // IK의 node는 first joint다. 그 가지와 무관한 장면·카메라 제약은 클립을 막지 않는다.
    for (const auto* constraint : frame->constraints) {
        if (DrivesTransform(*constraint) && nodes[constraint->node->typed_id].contributes) {
            return ctx.Fail(AssetDiagnosticCode::UnsupportedSourceLayout, ErrorCode::Unsupported,
                            constraint->typed_id);
        }
    }

    for (auto& track : tracks) {
        auto matrix = frame->nodes[track.node->typed_id]->node_to_world;
        if (track.parent) {
            const auto inverse =
                ufbx_matrix_invert(&frame->nodes[track.parent->typed_id]->node_to_world);
            matrix = ufbx_matrix_mul(&inverse, &matrix);
        }

        auto pose = ToTransform(matrix);
        if (!pose) {
            return ctx.Fail(AssetDiagnosticCode::InvalidClipData, pose.Error(),
                            track.node->typed_id);
        }

        const auto& value = pose.Value();
        if (auto key = track.positions.TryPushBack(Vec3(value.translation)); !key) {
            return key;
        }

        if (auto key = track.rotations.TryPushBack(Quat(value.rotation)); !key) {
            return key;
        }

        if (auto key = track.scales.TryPushBack(Vec3(value.scale)); !key) {
            return key;
        }
    }

    return Result<void>::Success();
}

// 장면 FPS보다 촘촘한 본·helper 키도 베이크한다. 원본 테이크 안에서 같은 성분의 인접 키를
// 비교해 스킨에 영향을 주지 않는 카메라·재질 커브가 클립의 샘플 수를 늘리지 않게 한다.
Result<void> SampleIntervals(AssetImportContext& ctx, const ufbx_anim_stack& take,
                             const Array<RigNode>& nodes, double fps, double duration,
                             uint32& intervals) noexcept {
    double keyIntervals = 0;
    bool hasRigKeys = false;
    bool hasOutputKeys = false;
    for (const auto* layer : take.layers) {
        for (const auto& property : layer->anim_props) {
            const auto* node = ufbx_as_node(property.element);
            if (!node || !nodes[node->typed_id].candidate ||
                !IsTransformProperty(property.prop_name)) {
                continue;
            }

            for (const auto* curve : property.anim_value->curves) {
                if (!curve || !curve->keyframes.count) {
                    continue;
                }

                hasRigKeys = true;
                if (!nodes[node->typed_id].contributes) {
                    continue;
                }

                hasOutputKeys = true;
                for (usize i = 1; i < curve->keyframes.count; ++i) {
                    const double first = curve->keyframes[i - 1].time;
                    const double last = curve->keyframes[i].time;
                    if (first >= take.time_begin && last <= take.time_end && last > first) {
                        keyIntervals = math::Max(keyIntervals, duration / (last - first));
                    }
                }
            }
        }
    }

    if (hasRigKeys && !hasOutputKeys) {
        return ctx.Fail(AssetDiagnosticCode::SkeletonMismatch, ErrorCode::InvalidArgument);
    }

    // FBX 틱의 반올림 오차로 정수 배수가 아주 조금 커져도 불필요한 프레임을 추가하지 않는다.
    constexpr double KeyIntervalTolerance = 1.e-6;
    const double base = math::Floor(duration * fps + 0.5);
    const double keyed = math::Ceil(keyIntervals * (1.0 - KeyIntervalTolerance));
    const double count = math::Max(math::Max(base, keyed), duration > 0 ? 1.0 : 0.0);
    if (!math::IsFinite(count) || count > ClipMaxFrames) {
        return ctx.Fail(AssetDiagnosticCode::InvalidClipData, ErrorCode::CapacityExceeded);
    }

    intervals = static_cast<uint32>(count);
    return Result<void>::Success();
}

// FBX 테이크의 구간 수와 실제 길이에서 엔진용 유리수 FPS를 얻는다.
// 표준 방송 프레임률을 우선 복원해 기존 타깃에서 불필요한 재샘플링을 피한다.
Result<FrameRate> SampleRate(double fps) noexcept {
    constexpr int32 NtscDenominator = 1001;
    constexpr int32 NtscNumerators[] = {24000, 30000, 60000, 120000};
    constexpr double RateTolerance = 1.e-5;
    for (int32 numerator : NtscNumerators) {
        if (math::Abs(fps - static_cast<double>(numerator) / NtscDenominator) <= RateTolerance) {
            return FrameRate::TryCreate(numerator, NtscDenominator);
        }
    }

    const auto integer = static_cast<int32>(fps + 0.5);
    if (math::Abs(fps - integer) <= RateTolerance) {
        return FrameRate::TryCreate(integer, 1);
    }

    constexpr int32 Precision = 1000000;
    const auto numerator = static_cast<int32>(fps * Precision + 0.5);
    int32 divisor = Precision;
    int32 remainder = numerator;
    while (remainder != 0) {
        const int32 next = divisor % remainder;
        divisor = remainder;
        remainder = next;
    }

    return FrameRate::TryCreate(numerator / divisor, Precision / divisor);
}

} // namespace animation_reader

Result<void> ReadAnimation(AssetImportContext& ctx, const ufbx_scene& scene) noexcept {
    using namespace animation_reader;
    const auto* options = static_cast<const FbxAnimationOptions*>(ctx.Options());
    if (!options || options->targetSkeleton.IsNull()) {
        return ctx.Fail(AssetDiagnosticCode::InvalidImportOption, ErrorCode::InvalidArgument);
    }

    const ufbx_anim_stack* take = nullptr;
    for (const auto* stack : scene.anim_stacks) {
        if (options->take.IsEmpty() || options->take.View() == NameOf(stack->name)) {
            if (take) {
                return ctx.Fail(AssetDiagnosticCode::InvalidImportOption,
                                ErrorCode::InvalidArgument);
            }

            take = stack;
        }
    }

    if (!take) {
        return ctx.Fail(AssetDiagnosticCode::InvalidImportOption, ErrorCode::NotFound);
    }

    auto& allocator = ctx.Registry().ObjectAllocator();
    Array<RigNode> nodes(allocator);
    if (auto resized = nodes.TryResize(scene.nodes.count); !resized) {
        return resized;
    }

    FindRigNodes(scene, *take, nodes);
    Array<Track> tracks(allocator);
    auto handle = ctx.OpenAsset(options->targetSkeleton);
    if (!handle) {
        return Result<void>::Failure(handle.Error());
    }

    {
        auto skeleton = ctx.Registry().Resolve<Skeleton>(ctx.Access(), handle.Value());
        if (!skeleton) {
            return ctx.Fail(AssetDiagnosticCode::TypeMismatch, skeleton.Error());
        }

        auto value = skeleton.Value().Get();
        if (!value) {
            return Result<void>::Failure(value.Error());
        }

        if (auto match = MatchTracks(ctx, scene, *value.Value(), nodes, tracks); !match) {
            return match;
        }
    }

    const double duration = take->time_end - take->time_begin;
    const double fps = scene.settings.frames_per_second;
    if (!math::IsFinite(duration) || duration < 0 || !math::IsFinite(fps) || fps <= 0 ||
        fps > ClipMaxFrameRate || duration * fps > ClipMaxFrames) {
        return ctx.Fail(AssetDiagnosticCode::InvalidClipData, ErrorCode::InvalidArgument);
    }

    uint32 frames = 0;
    if (auto result = SampleIntervals(ctx, *take, nodes, fps, duration, frames); !result) {
        return result;
    }
    // 양 끝을 모두 표본화하고 비정수 FPS도 유리수로 기록한다. 구간 수 / 지속 시간이 실제
    // 재생률이다.
    const double effectiveRate = frames && duration > 0 ? frames / duration : fps;
    if (effectiveRate > ClipMaxFrameRate) {
        return ctx.Fail(AssetDiagnosticCode::InvalidClipData, ErrorCode::InvalidArgument);
    }

    auto rate = SampleRate(effectiveRate);
    if (!rate) {
        return ctx.Fail(AssetDiagnosticCode::InvalidClipData, rate.Error());
    }

    constexpr usize MaxTrackSamples = 8u * 1024u * 1024u;
    constexpr usize MaxEvaluatedElements = 64u * 1024u * 1024u;
    if (tracks.Size() > MaxTrackSamples / (frames + 1u) ||
        scene.elements.count > MaxEvaluatedElements / (frames + 1u)) {
        return ctx.Fail(AssetDiagnosticCode::InvalidClipData, ErrorCode::CapacityExceeded);
    }

    for (auto& track : tracks) {
        if (auto reserve = track.positions.TryReserve(frames + 1); !reserve) {
            return reserve;
        }

        if (auto reserve = track.rotations.TryReserve(frames + 1); !reserve) {
            return reserve;
        }

        if (auto reserve = track.scales.TryReserve(frames + 1); !reserve) {
            return reserve;
        }
    }

    for (uint32 i = 0; i <= frames; ++i) {
        const double time = frames ? take->time_begin + duration * (static_cast<double>(i) / frames)
                                   : take->time_begin;
        if (auto sampled = BakeFrame(ctx, scene, *take->anim, time, nodes, tracks); !sampled) {
            return sampled;
        }
    }

    Array<ClipImportTrack> imported(allocator);
    for (const auto& track : tracks) {
        ClipImportTrack entry{NameOf(track.node->name), track.positions.View(),
                              track.rotations.View(), track.scales.View()};
        if (auto added = imported.TryPushBack(entry); !added) {
            return added;
        }
    }

    AnimationClipImportSpec spec;
    spec.frameRate = spec.targetFrameRate = rate.Value();
    spec.frameCount = frames;
    spec.skeleton = options->targetSkeleton;
    spec.tracks = imported.View();
    auto output = ctx.Output({}, TypeIdOf<AnimationClip>());
    if (!output) {
        return Result<void>::Failure(output.Error());
    }

    return ImportAnimationClip(ctx, output.Value(), spec);
}

} // namespace rocks::fbx
