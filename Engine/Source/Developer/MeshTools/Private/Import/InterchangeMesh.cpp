#include <MeshTools/Import/InterchangeMesh.h>
#include <MeshTools/SkeletalMeshImport.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.generated.h>
#include <Animation/AnimationClip.generated.h>
#include <AnimationTools/AnimationClipImport.h>
#include <Core/Text/StringBuilder.h>

namespace rocks::mesh_import {

Result<uint32> InterchangeMesh::AddSlot(StringView name, ObjectHandle material) noexcept {
    using Out = Result<uint32>;
    auto group = source.AddPolygonGroup();
    if (!group) {
        return group;
    }

    auto attribute =
        source.FindAttribute(MeshElement::PolygonGroup, MeshAttributeName::MaterialSlotName);
    if (attribute == MeshNoAttribute) {
        auto added = source.AddAttribute(
            MeshElement::PolygonGroup, MeshAttributeName::MaterialSlotName, MeshValueType::Name, 1);
        if (!added) {
            return Out::Failure(added.Error());
        }
        attribute = added.Value();
    }
    if (auto set = source.SetNameValue(attribute, 0, group.Value(), name); !set) {
        return Out::Failure(set.Error());
    }
    auto owned = slotNames.TryEmplaceBack(source.GetAllocator());
    if (!owned) {
        return Out::Failure(owned.Error());
    }
    if (auto copy = owned.Value()->TryAssign(name); !copy) {
        return Out::Failure(copy.Error());
    }
    StaticMeshImportSlot slot;
    slot.slotName = owned.Value()->View();
    slot.importedSlotName = slot.slotName;
    slot.materialOutput = material;
    if (auto added = slots.TryPushBack(slot); !added) {
        return Out::Failure(added.Error());
    }
    return group;
}

Result<void> InterchangeMesh::Triangle(uint32 a, uint32 b, uint32 c, uint32 group) noexcept {
    const auto cornerVertices = source.CornerVertices();
    if (a >= cornerVertices.Size() || b >= cornerVertices.Size() || c >= cornerVertices.Size()) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }
    const uint32 corners[] = {a, b, c};
    const uint32 vertices[] = {cornerVertices[a], cornerVertices[b], cornerVertices[c]};
    constexpr usize sides = 3;
    for (usize i = 0; i < sides; ++i) {
        uint32 x = vertices[i], y = vertices[(i + 1) % sides];
        if (x >= source.Positions().Size() || y >= source.Positions().Size()) {
            return Result<void>::Failure(ErrorCode::CorruptData);
        }

        if (x == y) {
            continue;
        }

        constexpr uint32 indexBits = sizeof(uint32) * 8;
        uint64 key = (uint64(x < y ? x : y) << indexBits) | (x < y ? y : x);
        if (!edges.Find(key)) {
            auto edge = source.AddEdge(x, y);
            if (!edge) {
                return Result<void>::Failure(edge.Error());
            }

            auto inserted = edges.Insert(key, edge.Value());
            if (!inserted) {
                return Result<void>::Failure(inserted.Error());
            }
        }
    }

    auto polygon = source.AddPolygon(corners, group);
    if (!polygon) {
        return Result<void>::Failure(polygon.Error());
    }

    auto tri = source.AddTriangle(a, b, c, polygon.Value());
    return tri ? Result<void>::Success() : Result<void>::Failure(tri.Error());
}

Result<void> ImportInterchange(AssetImportContext& context, TypeId type, MeshReader read) noexcept {
    InterchangeMesh mesh(context.Registry().ObjectAllocator());
    mesh.skinned = type == TypeIdOf<SkeletalMesh>();
    mesh.context = &context;

    auto result = read(context.Sources(), mesh);
    if (!result) {
        const auto code = result.Error() == ErrorCode::Unsupported
                              ? AssetDiagnosticCode::UnsupportedSourceFormat
                              : AssetDiagnosticCode::InvalidSource;
        return context.Fail(code, result.Error());
    }

    if (mesh.discardedAttributes) {
        if (auto warned = context.Warn(AssetDiagnosticCode::UnsupportedSetting); !warned) {
            return warned;
        }
    }

    StaticMeshImportLod lod;
    lod.source = &mesh.source;
    lod.screenSize = 1;
    lod.build.recomputeNormals =
        mesh.missingNormals ||
        mesh.source.FindAttribute(MeshElement::Corner, MeshAttributeName::Normal) ==
            MeshNoAttribute;

    lod.build.recomputeTangents =
        lod.build.recomputeNormals || mesh.missingTangents ||
        mesh.source.FindAttribute(MeshElement::Corner, MeshAttributeName::Tangent) ==
            MeshNoAttribute;

    StaticMeshImportSpec spec;
    spec.lods = {&lod, 1};
    spec.slots = mesh.slots.View();

    auto output = context.Output({}, type);
    if (!output) {
        return Result<void>::Failure(output.Error());
    }

    if (mesh.skinned) {
        SkeletalMeshImportLod skinLod;
        skinLod.source = &mesh.source;
        skinLod.build.recomputeNormals = lod.build.recomputeNormals;
        skinLod.build.recomputeTangents = lod.build.recomputeTangents;
        skinLod.screenSize = 1;
        Array<SkeletonImportCurve> morphCurves(mesh.source.GetAllocator());
        for (const auto& clip : mesh.clips) {
            for (const auto& curve : clip.morphCurves) {
                bool present = false;
                for (const auto& known : morphCurves) {
                    present |= known.name == curve.name.View();
                }

                if (!present) {
                    if (auto added = morphCurves.TryPushBack({curve.name.View(), false, true});
                        !added) {
                        return added;
                    }
                }
            }
        }

        SkeletalMeshImportSpec skinSpec;
        skinSpec.skeletonCurves = morphCurves.View();
        skinSpec.bones = mesh.bones.View();
        skinSpec.slots = spec.slots;
        skinSpec.lods = {&skinLod, 1};
        if (auto imported = ImportSkeletalMesh(context, output.Value(), skinSpec); !imported) {
            return imported;
        }

        if (!mesh.clips.IsEmpty()) {
            auto object =
                context.Registry().Resolve<SkeletalMesh>(context.Access(), output.Value());
            if (!object) {
                return Result<void>::Failure(object.Error());
            }
            auto value = object.Value().Get();
            if (!value) {
                return Result<void>::Failure(value.Error());
            }
            const auto skeleton = value.Value()->skeleton.Handle();
            for (usize i = 0; i < mesh.clips.Size(); ++i) {
                auto& allocator = mesh.source.GetAllocator();
                const auto& clip = mesh.clips[i];
                Array<ClipImportTrack> tracks(allocator);
                if (clip.tracks.Size() != mesh.bones.Size()) {
                    return Result<void>::Failure(ErrorCode::CorruptData);
                }
                for (usize bone = 0; bone < clip.tracks.Size(); ++bone) {
                    const auto& track = clip.tracks[bone];
                    if (auto add =
                            tracks.TryPushBack({mesh.bones[bone].name, track.translation.View(),
                                                track.rotation.View(), track.scale.View()});
                        !add) {
                        return add;
                    }
                }
                auto key = TryFormat(allocator, "Animation_{}", i);
                if (!key) {
                    return Result<void>::Failure(key.Error());
                }
                auto animation = context.Output(key.Value().View(), TypeIdOf<AnimationClip>());
                if (!animation) {
                    return Result<void>::Failure(animation.Error());
                }
                Array<ClipImportCurve> curves(allocator);
                for (const auto& morph : clip.morphCurves) {
                    ClipImportCurve curve;
                    curve.name = morph.name.View();
                    curve.curve = &morph.curve;
                    if (auto added = curves.TryPushBack(curve); !added) {
                        return added;
                    }
                }

                AnimationClipImportSpec animationSpec;
                animationSpec.curves = curves.View();
                animationSpec.skeletonOutput = skeleton;
                animationSpec.frameRate = clip.rate;
                animationSpec.targetFrameRate = clip.rate;
                animationSpec.frameCount = clip.frames;
                animationSpec.tracks = tracks.View();
                if (auto imported = ImportAnimationClip(context, animation.Value(), animationSpec);
                    !imported) {
                    return imported;
                }
            }
        }
        return Result<void>::Success();
    }

    return ImportStaticMesh(context, output.Value(), spec);
}

} // namespace rocks::mesh_import
