#include "GltfSkin.h"
#include <Animation/AnimationClip.h>
#include <Core/Math/MathUtility.h>

namespace rocks::mesh_import::gltf_reader {

namespace {

constexpr uint32 SamplesPerSecond = 60;

struct Curve {
    const cgltf_animation_channel* channel = nullptr;
    Array<float> times;
    usize interval = 0;

    explicit Curve(Allocator& allocator) noexcept : times(allocator) {
    }

    Result<void> Load(const cgltf_animation_channel& source) noexcept {
        channel = &source;
        auto* sampler = source.sampler;
        if (!sampler || !sampler->input || !sampler->output || !source.target_node ||
            source.target_node->has_matrix) {
            return Result<void>::Failure(ErrorCode::Unsupported);
        }

        const bool weights = source.target_path == cgltf_animation_path_type_weights;
        const bool rotation = source.target_path == cgltf_animation_path_type_rotation;
        if ((!weights && !rotation && source.target_path != cgltf_animation_path_type_translation &&
             source.target_path != cgltf_animation_path_type_scale) ||
            (sampler->interpolation != cgltf_interpolation_type_linear &&
             !(weights && sampler->interpolation == cgltf_interpolation_type_step))) {
            return Result<void>::Failure(ErrorCode::Unsupported);
        }

        const usize width = weights ? source.target_node->mesh->target_names_count : 1;
        const cgltf_type outputType =
            weights ? cgltf_type_scalar : (rotation ? cgltf_type_vec4 : cgltf_type_vec3);
        if (!width || !sampler->input->count || sampler->input->type != cgltf_type_scalar ||
            sampler->input->component_type != cgltf_component_type_r_32f ||
            sampler->output->type != outputType ||
            sampler->output->component_type != cgltf_component_type_r_32f ||
            sampler->output->count % width != 0 ||
            sampler->input->count != sampler->output->count / width) {
            return Result<void>::Failure(ErrorCode::CorruptData);
        }

        float previous = -1;
        for (usize i = 0; i < sampler->input->count; ++i) {
            float time = 0;
            if (!cgltf_accessor_read_float(sampler->input, i, &time, 1) || !math::IsFinite(time) ||
                time < 0 || time <= previous) {
                return Result<void>::Failure(ErrorCode::CorruptData);
            }

            if (auto stored = times.TryPushBack(time); !stored) {
                return stored;
            }

            previous = time;
        }

        return Result<void>::Success();
    }

    Result<void> Evaluate(double time, cgltf_node& node) noexcept {
        while (interval + 1 < times.Size() && times[interval + 1] <= time) {
            ++interval;
        }

        const usize next = interval + 1 < times.Size() ? interval + 1 : interval;
        float alpha = 0;
        if (time > times[interval] && next != interval) {
            alpha = static_cast<float>((time - times[interval]) / (times[next] - times[interval]));
        }

        const bool rotation = channel->target_path == cgltf_animation_path_type_rotation;
        usize width = rotation ? 4 : 3;
        float a[4]{}, b[4]{};
        if (!cgltf_accessor_read_float(channel->sampler->output, interval, a, width) ||
            !cgltf_accessor_read_float(channel->sampler->output, next, b, width)) {
            return Result<void>::Failure(ErrorCode::CorruptData);
        }

        if (rotation) {
            auto first = Quat(a[0], a[1], a[2], a[3]).TryNormalize();
            auto second = Quat(b[0], b[1], b[2], b[3]).TryNormalize();
            if (!first || !second) {
                return Result<void>::Failure(ErrorCode::CorruptData);
            }

            const auto q = Slerp(first.Value(), second.Value(), alpha);
            node.rotation[0] = q.x;
            node.rotation[1] = q.y;
            node.rotation[2] = q.z;
            node.rotation[3] = q.w;
        } else {
            auto* target = channel->target_path == cgltf_animation_path_type_scale
                               ? node.scale
                               : node.translation;
            for (usize i = 0; i < width; ++i) {
                target[i] = a[i] + (b[i] - a[i]) * alpha;
                if (!math::IsFinite(target[i])) {
                    return Result<void>::Failure(ErrorCode::CorruptData);
                }
            }
        }

        return Result<void>::Success();
    }
};

Result<void> ReadMorphCurves(const Curve& source, InterchangeClip& clip) noexcept {
    const auto& mesh = *source.channel->target_node->mesh;
    const auto& sampler = *source.channel->sampler;
    const bool step = sampler.interpolation == cgltf_interpolation_type_step;
    auto& allocator = clip.morphCurves.GetAllocator();
    for (usize index = 0; index < mesh.target_names_count; ++index) {
        auto added = clip.morphCurves.TryEmplaceBack(allocator);
        if (!added) {
            return Result<void>::Failure(added.Error());
        }

        auto& curve = *added.Value();
        if (auto name = curve.name.TryAssign(mesh.target_names[index]); !name) {
            return name;
        }

        for (usize frame = 0; frame < source.times.Size(); ++frame) {
            float value;
            if (!cgltf_accessor_read_float(sampler.output, frame * mesh.target_names_count + index,
                                           &value, 1) ||
                !math::IsFinite(value)) {
                return Result<void>::Failure(ErrorCode::CorruptData);
            }

            auto key = curve.curve.TryAddKey(source.times[frame], value);
            if (!key) {
                return Result<void>::Failure(key.Error());
            }

            if (step) {
                if (auto interp = curve.curve.TrySetKeyInterp(key.Value(), CurveInterp::Constant);
                    !interp) {
                    return interp;
                }
            }
        }
    }

    return Result<void>::Success();
}

Mat4d Local(const cgltf_node& node) noexcept {
    float values[16];
    cgltf_node_transform_local(&node, values);
    Mat4d result;
    for (usize i = 0; i < 16; ++i) {
        result.m[i] = values[i];
    }

    return result;
}

Result<void> ReadClip(const cgltf_data& data, const cgltf_node& meshNode,
                      const cgltf_animation& animation, Span<const uint32> remap,
                      InterchangeMesh& mesh, InterchangeClip& clip) noexcept {
    const auto& skin = *meshNode.skin;
    auto& allocator = mesh.source.GetAllocator();
    Array<Curve> curves(allocator);
    Array<cgltf_node> nodes(allocator);
    if (auto copied = nodes.TryAppend({data.nodes, data.nodes_count}); !copied) {
        return copied;
    }

    if (!animation.channels_count) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    double duration = 0;
    for (const auto& source :
         Span<const cgltf_animation_channel>(animation.channels, animation.channels_count)) {
        if (source.target_node && source.target_node->mesh) {
            for (const auto& node : Span<const cgltf_node>(data.nodes, data.nodes_count)) {
                if (node.mesh && &node != source.target_node) {
                    // 한 메시로 합친 부분들의 서로 다른 애니메이션 배치는 보존할 수 없다.
                    return Result<void>::Failure(ErrorCode::Unsupported);
                }
            }
        }

        const bool weights = source.target_path == cgltf_animation_path_type_weights;
        if (weights && (source.target_node != &meshNode || !clip.morphCurves.IsEmpty())) {
            return Result<void>::Failure(ErrorCode::Unsupported);
        }

        auto curve = curves.TryEmplaceBack(allocator);
        if (!curve) {
            return Result<void>::Failure(curve.Error());
        }

        if (auto loaded = curve.Value()->Load(source); !loaded) {
            return loaded;
        }

        const auto& times = curve.Value()->times;
        duration = math::Max(duration, static_cast<double>(times[times.Size() - 1]));
        if (weights) {
            if (auto read = ReadMorphCurves(*curve.Value(), clip); !read) {
                return read;
            }

            (void)curves.TryPopBack();
        }
    }

    const double frames = math::Ceil(duration * SamplesPerSecond - 1.0e-5);
    if (frames > ClipMaxFrames) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    clip.frames = static_cast<uint32>(frames);
    clip.rate = FrameRate::TryCreate(SamplesPerSecond, 1).Value();
    Array<bool> jointNodes(allocator);
    if (auto resized = jointNodes.TryResize(data.nodes_count); !resized) {
        return resized;
    }

    for (usize i = 0; i < skin.joints_count; ++i) {
        jointNodes[skin.joints[i] - data.nodes] = true;
        if (auto track = clip.tracks.TryEmplaceBack(allocator); !track) {
            return Result<void>::Failure(track.Error());
        }
    }

    auto relative = [&](const cgltf_node* node, bool stopAtJoint) {
        Mat4d result = Local(nodes[node - data.nodes]);
        for (auto* parent = node->parent; parent; parent = parent->parent) {
            const usize index = static_cast<usize>(parent - data.nodes);
            if (stopAtJoint && jointNodes[index]) {
                break;
            }

            result = result * Local(nodes[index]);
        }

        return result;
    };
    const Mat4d basis = InterchangeBasis(false, 100);
    auto inverseBasis = TryInverseBindTransform(basis);
    if (!inverseBasis) {
        return Result<void>::Failure(inverseBasis.Error());
    }

    for (uint32 frame = 0; frame <= clip.frames; ++frame) {
        const double time =
            frame == clip.frames ? duration : static_cast<double>(frame) / SamplesPerSecond;
        for (auto& curve : curves) {
            const usize node = static_cast<usize>(curve.channel->target_node - data.nodes);
            if (auto sampled = curve.Evaluate(time, nodes[node]); !sampled) {
                return sampled;
            }
        }

        auto inverseMesh = TryInverseBindTransform(relative(&meshNode, false));
        if (!inverseMesh) {
            return Result<void>::Failure(inverseMesh.Error());
        }

        for (usize i = 0; i < skin.joints_count; ++i) {
            const uint32 bone = remap[i];
            Mat4d local = relative(skin.joints[i], true);
            if (mesh.bones[bone].parentIndex == NoParentBone) {
                local = local * inverseMesh.Value();
            }

            const auto pose =
                Transform::TryFromMatrix(inverseBasis.Value() * local * basis, 1.0e-4);
            if (!pose) {
                return Result<void>::Failure(ErrorCode::Unsupported);
            }
            auto& track = clip.tracks[bone];
            auto added = track.translation.TryPushBack(Vec3(pose.Value().translation));
            if (added) {
                added =
                    track.rotation.TryPushBack(Quat(static_cast<float>(pose.Value().rotation.x),
                                                    static_cast<float>(pose.Value().rotation.y),
                                                    static_cast<float>(pose.Value().rotation.z),
                                                    static_cast<float>(pose.Value().rotation.w)));
            }

            if (added) {
                added = track.scale.TryPushBack(Vec3(pose.Value().scale));
            }

            if (!added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

} // namespace

Result<void> ReadAnimations(const cgltf_data& data, const cgltf_node& meshNode,
                            InterchangeMesh& mesh, Span<const uint32> remap) noexcept {
    for (const auto& animation :
         Span<const cgltf_animation>(data.animations, data.animations_count)) {
        auto clip = mesh.clips.TryEmplaceBack(mesh.source.GetAllocator());
        if (!clip) {
            return Result<void>::Failure(clip.Error());
        }

        if (auto read = ReadClip(data, meshNode, animation, remap, mesh, *clip.Value()); !read) {
            return read;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::mesh_import::gltf_reader
