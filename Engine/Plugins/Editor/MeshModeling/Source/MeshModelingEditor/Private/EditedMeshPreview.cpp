#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "EditedMeshPreview.h"

#include "MeshModelingEditorLog.h"
#include "SkeletalMeshEditing.h"
#include "SkeletalMeshGroupSlots.h"

#include <AnimationRuntime/SkinningMatrices.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <DynamicMesh/DynamicMesh.h>
#include <DynamicMeshFramework/DynamicMeshComponent.generated.h>
#include <DynamicMeshFramework/DynamicMeshComponent.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorMesh/MeshEditorHost.h>
#include <EditorViewport/EditorPreviewScene.h>
#include <EditorViewport/EditorPreviewViewport.h>
#include <EditorViewport/EditorViewportView.h>
#include <MeshOperations/MeshPose.h>
#include <MeshOperations/PoseMesh.h>
#include <Object/ObjectRegistry.h>
#include <Object/SoftObjectRef.h>
#include <Platform/Memory.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/World.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.h>
#include <WorldIntegration/Components/SkinnedMeshShared.h>

namespace rocks::editor {

namespace {

template <typename Value>
bool SameBytes(const Array<Value>& left, const Array<Value>& right) noexcept {
    return left.Size() == right.Size() &&
           (left.IsEmpty() ||
            platform::MemoryCompare(left.Data(), right.Data(), left.Size() * sizeof(Value)) == 0);
}

// 정점마다 색 하나를 mesh의 색 층에 쓴다. makes가 참이면 층을 그 모양으로 새로 만든다.
Result<void> PaintVertices(DynamicMesh& mesh, Span<const LinearColor> colors, bool makes) noexcept {
    MeshAttributes& attributes = mesh.Attributes();
    if (makes) {
        attributes.DisableColors();
        if (auto enabled = attributes.EnableColors(); !enabled) {
            return enabled;
        }

        if (auto created = attributes.Colors()->CreatePerVertex(); !created) {
            return created;
        }
    }

    MeshColorOverlay& overlay = *attributes.Colors();
    for (const uint32 element : overlay.Elements()) {
        const LinearColor& color = colors[overlay.ElementVertex(element)];
        if (overlay.SetValue(element, {color.r, color.g, color.b, color.a}) != MeshEditStatus::Ok) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    return Result<void>::Success();
}

// vertices의 색만 쓴다. 층은 PaintVertices가 만든 정점마다 하나인 것이다.
Result<void> RepaintVertices(DynamicMesh& mesh, Span<const LinearColor> colors,
                             Span<const uint32> vertices) noexcept {
    if (vertices.IsEmpty()) {
        return Result<void>::Success();
    }

    MeshColorOverlay& overlay = *mesh.Attributes().Colors();
    for (const uint32 vertex : vertices) {
        const LinearColor& color = colors[vertex];
        for (const uint32 triangle : mesh.VertexTriangles(vertex)) {
            if (overlay.SetValue(overlay.ElementAt(triangle, vertex),
                                 {color.r, color.g, color.b, color.a}) != MeshEditStatus::Ok) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            break;
        }
    }

    return Result<void>::Success();
}

} // namespace

EditedMeshPreview::EditedMeshPreview(Allocator& allocator, MeshEditorHost& host,
                                     SkeletalMeshEditing& editing) noexcept
    : allocator_(allocator), host_(host), editing_(editing), bones_(allocator), morphs_(allocator),
      sourceRevision_(editing.SourceRevision()) {
}

EditedMeshPreview::~EditedMeshPreview() noexcept {
    Hide();
    EditorPreviewScene* const scene = host_.Scene();
    if (scene == nullptr || actor_.IsNull()) {
        return;
    }

    World& world = scene->GetWorld();
    auto removed = world.DestroyActor(actor_);
    if (removed) {
        removed = world.Settle();
    }

    if (!removed) {
        Log::Error(LogMeshModelingEditor, "The edited mesh could not be removed ({Error})",
                   ErrorCodeName(removed.Error()));
    }
}

void EditedMeshPreview::Update() noexcept {
    const SharedPtr<const SkinnedMeshShared> loaded = LoadedMesh();
    if (!WantsEdited(loaded)) {
        Hide();
        reported_ = ErrorCode::None;
        return;
    }

    auto done = Show(loaded);
    if (done) {
        reported_ = ErrorCode::None;
        return;
    }

    Hide();
    // 메시를 아직 읽는 중이면 다음 프레임에 된다.
    if (done.Error() != ErrorCode::NotReady && done.Error() != reported_) {
        reported_ = done.Error();
        Log::Warning(LogMeshModelingEditor, "The edited mesh could not be drawn ({Error})",
                     ErrorCodeName(done.Error()));
    }
}

SharedPtr<const SkinnedMeshShared> EditedMeshPreview::LoadedMesh() const noexcept {
    SharedPtr<const SkinnedMeshShared> loaded;
    (void)host_.VisitMesh(MeshEditorHost::MeshVisit::CreateLambda(
        [&loaded](const SkeletalMeshComponent& mesh) noexcept {
            loaded = mesh.LoadedSkinnedMeshShared();
            return Result<void>::Success();
        }));
    return loaded;
}

bool EditedMeshPreview::WantsEdited(const SharedPtr<const SkinnedMeshShared>& loaded) noexcept {
    if (!editing_.IsReady()) {
        waits_ = false;
        stale_.Reset();
        sourceRevision_ = editing_.SourceRevision();
        return false;
    }

    // 사본이 보이는 동안 원본이 바뀌었으면(적용) 창의 메시는 아직 옛 것이다. 보이지 않았으면 기다릴
    // 것이 없다: 창은 늘 하던 대로 새 메시가 올 때까지 옛 메시를 그린다.
    if (editing_.SourceRevision() != sourceRevision_) {
        sourceRevision_ = editing_.SourceRevision();
        waits_ = shown_ && static_cast<bool>(loaded);
        stale_ = waits_ ? loaded : SharedPtr<const SkinnedMeshShared>();
    } else if (waits_ && loaded && loaded.Get() != stale_.Get()) {
        waits_ = false;
        stale_.Reset();
    }

    return waits_ || editing_.Session().IsActive() || editing_.UnappliedCount() != 0;
}

Result<void> EditedMeshPreview::Show(const SharedPtr<const SkinnedMeshShared>& loaded) noexcept {
    EditorPreviewScene* const scene = host_.Scene();
    if (scene == nullptr || !loaded) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    auto moved = ReadPose();
    if (!moved) {
        return Result<void>::Failure(moved.Error());
    }

    if (component_.IsNull()) {
        if (auto spawned = Spawn(); !spawned) {
            return spawned;
        }
    }

    if (materialRevision_ != sourceRevision_ || materialsOf_.Get() != loaded.Get()) {
        if (auto assigned = AssignMaterials(*loaded); !assigned) {
            return assigned;
        }

        materialsOf_ = loaded;
        materialRevision_ = sourceRevision_;
    }

    if (auto drawn = Redraw(moved.Value()); !drawn) {
        return drawn;
    }

    if (shown_) {
        return Result<void>::Success();
    }

    World& world = scene->GetWorld();
    auto set =
        world.With<DynamicMeshComponent>(component_, [](DynamicMeshComponent& component) noexcept {
            component.SetVisibility(true);
        });
    if (set) {
        set = host_.SetMeshShown(false);
    }

    shown_ = static_cast<bool>(set);
    return set;
}

Result<void> EditedMeshPreview::Redraw(bool moved) noexcept {
    const uint64 revision = editing_.ShownRevision();
    const uint64 colorRevision = editing_.ColorRevision();
    const DynamicMesh& mesh = editing_.ShownMesh();
    // 도구가 메시를 바꾸고 색을 아직 바꾸지 않았으면 길이가 다를 수 있다.
    const Span<const LinearColor> colors = editing_.VertexColors().Size() == mesh.VertexIdLimit()
                                               ? editing_.VertexColors()
                                               : Span<const LinearColor>();
    // 메시가 바뀌었으면 번호와 이음매까지 새로 베낀 뒤 입힌다. 색을 거둘 때도 새로 베껴 원래의 색
    // 층을 되살린다.
    const bool copies = revision != shownRevision_ || (hasColors_ && colors.IsEmpty());
    const bool poses = copies || moved || !shown_;
    const bool paints = !colors.IsEmpty() && (copies || colorRevision != colorRevision_);
    // 나머지는 도구가 바꾼 정점만 따라잡는다.
    ShownVertices& shown = editing_.Shown();
    const Span<const uint32> posedOnly = poses ? Span<const uint32>() : shown.Weights();
    const Span<const uint32> paintedOnly =
        paints || colors.IsEmpty() ? Span<const uint32>() : shown.Colors();
    if (!poses && !paints && posedOnly.IsEmpty() && paintedOnly.IsEmpty()) {
        colorRevision_ = colorRevision;
        return Result<void>::Success();
    }

    // 도는 중에 실패하면 다음에 처음부터 다시 한다.
    shownRevision_ = 0;
    const MeshPose pose{.bones = bones_.View(), .morphWeights = morphs_.View()};
    auto drawn = host_.Scene()->GetWorld().With<DynamicMeshComponent>(
        component_, [&](DynamicMeshComponent& component) noexcept -> Result<void> {
            auto edited = component.EditMesh([&](DynamicMesh& target) noexcept -> Result<void> {
                if (copies) {
                    if (auto copied = target.CopyFrom(mesh); !copied) {
                        return copied;
                    }
                }

                if (poses) {
                    if (auto posed = PoseMesh(mesh, pose, target); !posed) {
                        return posed;
                    }

                    if (auto read = shown.SetPositions(target); !read) {
                        return read;
                    }
                } else if (!posedOnly.IsEmpty()) {
                    if (auto posed = PoseVertices(mesh, pose, posedOnly, target); !posed) {
                        return posed;
                    }

                    shown.UpdatePositions(target, posedOnly);
                }

                return paints ? PaintVertices(target, colors, copies || !hasColors_)
                              : RepaintVertices(target, colors, paintedOnly);
            });
            const DynamicMeshColorMode mode =
                colors.IsEmpty() ? DynamicMeshColorMode::None : DynamicMeshColorMode::VertexColors;
            if (edited && component.ColorOverride() != mode) {
                component.SetColorOverride(mode);
            }

            return edited;
        });
    if (!drawn) {
        return drawn;
    }

    shown.ClearChanges();
    shownRevision_ = revision;
    colorRevision_ = colorRevision;
    hasColors_ = !colors.IsEmpty();
    host_.Viewport().View().RequestRedraw();
    return Result<void>::Success();
}

Result<void> EditedMeshPreview::Spawn() noexcept {
    World& world = host_.Scene()->GetWorld();
    auto actor = world.SpawnActor<Actor>();
    if (!actor) {
        return Result<void>::Failure(actor.Error());
    }

    auto component = world.AddComponent<DynamicMeshComponent>(actor.Value());
    Result<void> done =
        component ? Result<void>::Success() : Result<void>::Failure(component.Error());
    if (done) {
        const ObjectHandle root = component.Value();
        done = world.With<DynamicMeshComponent>(
            root, [](DynamicMeshComponent& mesh) noexcept -> Result<void> {
                mesh.SetMobility(ComponentMobility::Movable);
                mesh.SetVisibility(false);
                // 프레임마다 고치는 그림일 뿐이라 저장 값을 만들지 않는다.
                return mesh.SetStoresMesh(false);
            });
        if (done) {
            done = world.With<Actor>(actor.Value(), [root](Actor& value) noexcept {
                return value.SetRootComponent(root);
            });
        }
    }

    if (!done) {
        (void)world.DestroyActor(actor.Value());
        (void)world.Settle();
        return done;
    }

    actor_ = actor.Value();
    component_ = component.Value();
    materialRevision_ = 0;
    return Result<void>::Success();
}

Result<bool> EditedMeshPreview::ReadPose() noexcept {
    Array<SkinningMatrix> bones(allocator_);
    Array<float> morphs(allocator_);
    auto read = host_.VisitMesh(MeshEditorHost::MeshVisit::CreateLambda(
        [this, &bones, &morphs](const SkeletalMeshComponent& mesh) noexcept {
            return CollectPose(mesh, bones, morphs);
        }));
    if (!read) {
        return Result<bool>::Failure(read.Error());
    }

    if (hasPose_ && SameBytes(bones, bones_) && SameBytes(morphs, morphs_)) {
        return Result<bool>::Success(false);
    }

    bones_ = Move(bones);
    morphs_ = Move(morphs);
    hasPose_ = true;
    return Result<bool>::Success(true);
}

Result<void> EditedMeshPreview::CollectPose(const SkeletalMeshComponent& source,
                                            Array<SkinningMatrix>& bones,
                                            Array<float>& morphs) const noexcept {
    const SkinnedMeshShared& mesh = *source.LoadedSkinnedMesh();
    const Span<const Transform3f> component = source.ComponentSpaceTransforms();
    const usize count = mesh.bones.RawBoneCount();
    if (component.Size() != mesh.bones.BoneCount() ||
        mesh.inverseBindMatrices.Size() != count * sizeof(Mat4)) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    // LOD가 평가하지 않는 본에는 옛 값이 있다. 편집 사본은 그 본도 따를 수 있으므로 기준 자세로
    // 부모에 붙인다. 부모의 번호가 늘 작다.
    Array<Transform3f> pose(allocator_);
    if (auto copied = pose.TryAppend(component); !copied) {
        return copied;
    }

    const int32 lod = source.RenderLod();
    if (lod >= 0 && static_cast<usize>(lod) < mesh.lods.Size()) {
        const Array<uint16>& evaluated = mesh.lods[static_cast<usize>(lod)].requiredBones;
        usize next = 0;
        for (usize bone = 0; bone < count; ++bone) {
            if (next < evaluated.Size() && evaluated[next] == bone) {
                ++next;
                continue;
            }

            const int32 parent = mesh.bones.ParentIndex(static_cast<uint32>(bone));
            const Transform3f& local = mesh.bones.ReferenceLocal()[bone];
            pose[bone] =
                parent < 0
                    ? local
                    : Transform3f::MultiplyDiscardShear(local, pose[static_cast<usize>(parent)]);
        }
    }

    Array<uint16> boneMap(allocator_);
    if (auto sized = boneMap.TryResize(count); !sized) {
        return sized;
    }

    for (usize bone = 0; bone < count; ++bone) {
        boneMap[bone] = static_cast<uint16>(bone);
    }

    if (auto sized = bones.TryResize(count); !sized) {
        return sized;
    }

    ComputeSkinningMatrices(mesh.bones, pose.View(), mesh.inverseBindMatrices.View(),
                            boneMap.View(), {}, bones.View());

    // 편집 사본의 morph 층을 이름으로 찾는다. 새 층처럼 창의 메시에 없는 것은 0이다.
    const MeshAttributes& attributes = editing_.ShownMesh().Attributes();
    if (auto sized = morphs.TryResize(attributes.MorphLayerCount()); !sized) {
        return sized;
    }

    for (float& weight : morphs) {
        weight = 0.0f;
    }

    NamePool* const names = host_.Document().History().Registry().Names();
    if (names == nullptr || lod < 0 || static_cast<usize>(lod) >= mesh.lods.Size()) {
        return Result<void>::Success();
    }

    const Array<SkinnedMorphTarget>& targets = mesh.lods[static_cast<usize>(lod)].morphTargets;
    const Span<const float> weights = source.MorphWeights();
    for (usize target = 0; target < targets.Size() && target < weights.Size(); ++target) {
        auto lease = names->Acquire(targets[target].name);
        if (!lease) {
            return Result<void>::Failure(lease.Error());
        }

        const uint32 layer = attributes.FindMorphLayer(lease.Value().View());
        if (layer != InvalidMeshId) {
            morphs[layer] = weights[target];
        }
    }

    return Result<void>::Success();
}

Result<void> EditedMeshPreview::AssignMaterials(const SkinnedMeshShared& loaded) noexcept {
    Array<uint32> slots(allocator_);
    if (auto found = FindGroupSlots(host_, editing_.Lod(), editing_.Original(), slots); !found) {
        return found;
    }

    Array<SoftObjectRef<MaterialBase>> materials(allocator_);
    for (const uint32 slot : slots) {
        // 슬롯이 비었거나 메시에 없으면 null이고 엔진 기본 머티리얼이 그려진다.
        SoftObjectRef<MaterialBase> material(allocator_);
        if (slot < loaded.renderSlotMaterials.Size()) {
            if (auto assigned = material.TryAssign(loaded.renderSlotMaterials[slot], {});
                !assigned) {
                return assigned;
            }
        }

        if (auto added = materials.TryPushBack(Move(material)); !added) {
            return added;
        }
    }

    return host_.Scene()->GetWorld().With<DynamicMeshComponent>(
        component_, [&materials](DynamicMeshComponent& component) noexcept {
            return component.ConfigureMaterials(materials.View());
        });
}

void EditedMeshPreview::Hide() noexcept {
    if (!shown_) {
        return;
    }

    shown_ = false;
    (void)host_.SetMeshShown(true);
    EditorPreviewScene* const scene = host_.Scene();
    if (scene != nullptr) {
        (void)scene->GetWorld().With<DynamicMeshComponent>(
            component_,
            [](DynamicMeshComponent& component) noexcept { component.SetVisibility(false); });
    }

    host_.Viewport().View().RequestRedraw();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
