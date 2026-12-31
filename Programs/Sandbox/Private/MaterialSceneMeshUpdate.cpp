#include "MaterialSceneMeshUpdate.h"

#include "MaterialSceneRadiaCommon.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Rotator.h>
#include <Core/Math/Vector3.h>
#include <Platform/Memory.h>
#include <Platform/PlatformMath.h>
#include <Renderer/RendererGpu.h>
#include <stdio.h>
#include <string.h>

using namespace rocks;

namespace sandbox {

namespace {

// 바꾸기 시작하는 프레임이다. 그 전에 BLAS와 불투명도 테이블, 카드가 모두 준비된다.
constexpr uint32 FirstSwapFrame = 8;
// 빼고 넣는 방법이 바꾸는 간격이다.
constexpr uint32 ReplaceInterval = 4;
// 준비가 늦어도 이만큼은 바꾼다.
constexpr uint32 MinimumSwaps = 4;
constexpr double MoveStep = 3.0;
constexpr double FirstPose = 0.3;
constexpr double PoseStep = 0.02;
constexpr float FrameTime = 1.0f / 30.0f;

constexpr uint32 FloorObject = static_cast<uint32>(MeshUpdateSceneObject::Floor);
constexpr uint32 MovingObject = static_cast<uint32>(MeshUpdateSceneObject::MovingBox);
constexpr uint32 MaskedObject = static_cast<uint32>(MeshUpdateSceneObject::MaskedBox);
constexpr uint32 ColumnObject = static_cast<uint32>(MeshUpdateSceneObject::Column);

constexpr usize ColorPixelBytes = 4 * sizeof(uint16);
constexpr usize VelocityPixelBytes = 2 * sizeof(uint16);
constexpr usize PixelCount =
    static_cast<usize>(MeshUpdateSceneSize.x) * static_cast<usize>(MeshUpdateSceneSize.y);
constexpr uint32 MinimumMovingPixels = 200;

constexpr uint32 BasisBytes = 8;
constexpr uint32 InfluenceCount = 4;

int8 SnormByte(double value) noexcept {
    return static_cast<int8>(math::Round(math::Clamp(value, -1.0, 1.0) * 127.0));
}

Mat4d TransformOf(uint32 object, uint32 frame) noexcept {
    switch (object) {
    case FloorObject:
        // 윗면이 z = 0이다.
        return Mat4d::Scale(Vec3d(8.4, 8.4, 0.2)) * Mat4d::Translation(Vec3d(0.0, 0.0, -10.0));
    case MovingObject:
        return Mat4d::Translation(Vec3d(-20.0, -110.0 + MoveStep * frame, 60.0));
    case MaskedObject:
        return Mat4d::Translation(Vec3d(150.0, -60.0, 60.0));
    default:
        return Mat4d::Translation(Vec3d(40.0, 130.0, 0.0));
    }
}

void PoseAt(uint32 frame, bool reversed,
            render::RenderSkinBone (&bones)[SkinnedSceneBones]) noexcept {
    render::RenderSkinBone ordered[SkinnedSceneBones];
    SkinnedScenePose(FirstPose + PoseStep * frame, ordered);
    for (uint32 bone = 0; bone < SkinnedSceneBones; ++bone) {
        bones[bone] = ordered[reversed ? SkinnedSceneBones - 1 - bone : bone];
    }
}

// 두 화면에서 byte가 다른 픽셀의 수다.
uint32 CountDifferent(const uint8* left, const uint8* right, usize pixelBytes) noexcept {
    uint32 count = 0;
    for (usize pixel = 0; pixel < PixelCount; ++pixel) {
        const usize at = pixel * pixelBytes;
        count += platform::MemoryEquals(left + at, right + at, pixelBytes) ? 0u : 1u;
    }

    return count;
}

// 0이 아닌 velocity를 적은 픽셀의 수다.
uint32 CountMoving(const uint8* velocity) noexcept {
    uint32 count = 0;
    for (usize pixel = 0; pixel < PixelCount; ++pixel) {
        uint16 halves[2];
        memcpy(halves, velocity + pixel * VelocityPixelBytes, sizeof(halves));
        const float x = platform::PlatformMath::HalfToFloat(halves[0]);
        const float y = platform::PlatformMath::HalfToFloat(halves[1]);
        count += x < render::RendererVelocityNotWrittenMarker && (x != 0.0f || y != 0.0f) ? 1u : 0u;
    }

    return count;
}

// 프레임마다 견준 결과다.
struct RunDifference {
    // 색, velocity, 카드 캡처 수가 다른 프레임의 수다.
    uint32 color = 0;
    uint32 velocity = 0;
    uint32 captures = 0;
};

RunDifference Compare(const char* name, const MeshUpdateSceneRun& kept,
                      const MeshUpdateSceneRun& run) noexcept {
    RunDifference difference;
    for (uint32 frame = 0; frame < MeshUpdateSceneFrames; ++frame) {
        const usize colorAt = frame * PixelCount * ColorPixelBytes;
        const usize velocityAt = frame * PixelCount * VelocityPixelBytes;
        const uint32 color = CountDifferent(kept.color.Data() + colorAt, run.color.Data() + colorAt,
                                            ColorPixelBytes);
        const uint32 velocity =
            CountDifferent(kept.velocity.Data() + velocityAt, run.velocity.Data() + velocityAt,
                           VelocityPixelBytes);
        const bool sameCaptures = kept.captures[frame] == run.captures[frame];
        if (color != 0 || velocity != 0 || !sameCaptures) {
            printf("    scene MU %s frame %u: %u color pixels, %u velocity pixels, captures %llu "
                   "(kept %llu)\n",
                   name, frame, color, velocity,
                   static_cast<unsigned long long>(run.captures[frame]),
                   static_cast<unsigned long long>(kept.captures[frame]));
        }

        difference.color += color != 0 ? 1u : 0u;
        difference.velocity += velocity != 0 ? 1u : 0u;
        difference.captures += sameCaptures ? 0u : 1u;
    }

    return difference;
}

} // namespace

bool MeshUpdateSceneColumn::Build(bool reversed, double frontSign) noexcept {
    SkinnedSceneGeometry geometry(vertices.GetAllocator());
    if (!BuildSkinnedSceneGeometry(InfluenceCount, frontSign, geometry)) {
        return false;
    }

    const usize count = geometry.vertices.Size();
    vertexCount = static_cast<uint32>(count);
    normals = count * sizeof(float) * 3;
    texCoords = normals + count * BasisBytes;
    boneIndices = texCoords + count * sizeof(float) * 2;
    boneWeights = boneIndices + count * InfluenceCount;
    if (!vertices.TryResize(boneWeights + count * InfluenceCount) ||
        !indices.TryResize(geometry.indices.Size())) {
        return false;
    }

    for (usize index = 0; index < count; ++index) {
        const SkinnedSceneVertex& vertex = geometry.vertices[index];
        const float position[3] = {static_cast<float>(vertex.position.x),
                                   static_cast<float>(vertex.position.y),
                                   static_cast<float>(vertex.position.z)};
        const int8 basis[BasisBytes] = {SnormByte(vertex.tangent.x), SnormByte(vertex.tangent.y),
                                        SnormByte(vertex.tangent.z), SnormByte(1.0),
                                        SnormByte(vertex.normal.x),  SnormByte(vertex.normal.y),
                                        SnormByte(vertex.normal.z),  SnormByte(1.0)};
        const float uv[2] = {static_cast<float>(vertex.u), static_cast<float>(vertex.v)};
        memcpy(vertices.Data() + index * sizeof(position), position, sizeof(position));
        memcpy(vertices.Data() + normals + index * sizeof(basis), basis, sizeof(basis));
        memcpy(vertices.Data() + texCoords + index * sizeof(uv), uv, sizeof(uv));
        for (uint32 slot = 0; slot < InfluenceCount; ++slot) {
            const usize at = index * InfluenceCount + slot;
            const uint32 bone = vertex.bones[slot];
            vertices[boneIndices + at] =
                static_cast<uint8>(reversed ? SkinnedSceneBones - 1 - bone : bone);
            vertices[boneWeights + at] = vertex.weights[slot];
        }
    }

    memcpy(indices.Data(), geometry.indices.Data(), indices.Size() * sizeof(uint16));
    return true;
}

render::RenderMeshDesc
MeshUpdateSceneColumn::Describe(render::RenderBufferRef vertexBuffer,
                                render::RenderBufferRef indexBuffer) noexcept {
    streams[0] = {vertexBuffer, 0, sizeof(float) * 3, graphics::VertexFormat::Float3, 0};
    streams[1] = {vertexBuffer, normals, BasisBytes, graphics::VertexFormat::Byte4Snorm, 1};
    streams[2] = {vertexBuffer, normals + 4, BasisBytes, graphics::VertexFormat::Byte4Snorm, 2};
    streams[3] = {vertexBuffer, texCoords, sizeof(float) * 2, graphics::VertexFormat::Float2, 3};
    streams[4] = {vertexBuffer, boneIndices, InfluenceCount, graphics::VertexFormat::UByte4,
                  render::RenderMeshBoneIndicesLocation};
    streams[5] = {vertexBuffer, boneWeights, InfluenceCount, graphics::VertexFormat::UByte4Unorm,
                  render::RenderMeshBoneWeightsLocation};
    section = {0, static_cast<uint32>(indices.Size())};

    render::RenderMeshDesc desc;
    desc.streams = streams;
    desc.indices.buffer = indexBuffer;
    desc.sections = Span<const render::RenderMeshSection>(&section, 1);
    // 자세가 기울여도 벗어나지 않는 상자다.
    desc.bounds.center = Vec3d(0.0, 0.0, SkinnedSceneHeight * 0.5);
    desc.bounds.extent = Vec3d::Splat(SkinnedSceneHeight);
    desc.bounds.sphereRadius = SkinnedSceneHeight * 2.0;
    desc.texCoordCount = 1;
    desc.vertexCount = vertexCount;
    desc.boneCount = SkinnedSceneBones;
    desc.influencesPerVertex = InfluenceCount;
    return desc;
}

MeshUpdateScene::MeshUpdateScene(Allocator& allocator, MeshUpdateSceneMode mode,
                                 render::RenderMaterialId opaque,
                                 render::RenderMaterialId masked) noexcept
    : allocator_(&allocator), mode_(mode) {
    for (uint32 object = 0; object < MeshUpdateSceneObjectCount; ++object) {
        for (render::RenderMaterialId& material : materials_[object]) {
            material = object == MaskedObject ? masked : opaque;
        }
    }
}

bool MeshUpdateScene::Fill(uint32 frame, render::SceneChangeList& changes) noexcept {
    bool failed = false;
    const bool swaps = SwapsNow(frame, failed);
    if (failed) {
        return false;
    }

    if (swaps) {
        variant_ ^= 1u;
        ++swapCount_;
    }

    const bool replaces = swaps && mode_ == MeshUpdateSceneMode::Replaced;
    if (replaces) {
        for (uint32 index = 0; index < SwappedCount; ++index) {
            removes_[index] = IdOf(FirstSwapped + index);
        }

        changes.removes = removes_;
        ++generation_;
    }

    if (frame == 0 || replaces) {
        for (uint32 object = 0; object < MeshUpdateSceneObjectCount; ++object) {
            render::RenderInstanceAdd& add = adds_[object];
            add.id = IdOf(object);
            add.desc.kind = object == ColumnObject ? render::RenderInstanceKind::SkinnedMesh
                                                   : render::RenderInstanceKind::StaticMesh;
            add.desc.mesh = MeshOf(object, variant_);
            add.desc.localToWorld = TransformOf(object, frame);
            add.desc.actorWorldPosition = add.desc.localToWorld.GetTranslation();
            add.desc.sectionMaterials = MaterialsOf(object, variant_);
            add.desc.flags = render::RenderInstanceVisible | render::RenderInstanceCastShadow;
        }

        const uint32 first = frame == 0 ? 0u : FirstSwapped;
        changes.adds = Span<const render::RenderInstanceAdd>(adds_ + first,
                                                             MeshUpdateSceneObjectCount - first);
        FillIndirectMeshes(changes);
    } else {
        const Mat4d localToWorld = TransformOf(MovingObject, frame);
        moved_ = {IdOf(MovingObject), localToWorld, localToWorld.GetTranslation(), false};
        changes.transforms = Span<const render::RenderInstanceTransform>(&moved_, 1);
    }

    if (swaps && !replaces) {
        for (uint32 index = 0; index < SwappedCount; ++index) {
            const uint32 object = FirstSwapped + index;
            render::RenderInstanceMeshUpdate& update = updates_[index];
            update.id = IdOf(object);
            update.mesh = MeshOf(object, variant_);
            update.sectionMaterials = MaterialsOf(object, variant_);
            update.flags = render::RenderInstanceVisible | render::RenderInstanceCastShadow;
            prepares_[index] = {};
        }

        changes.meshUpdates = updates_;
    }

    FillPose(frame, swaps, changes);
    const bool requests = mode_ == MeshUpdateSceneMode::Updated && !swaps &&
                          frame + 1 >= FirstSwapFrame && !prepares_[0];
    return !requests || RequestPrepares(changes);
}

bool MeshUpdateScene::SwapsNow(uint32 frame, bool& failed) const noexcept {
    if (mode_ == MeshUpdateSceneMode::Replaced) {
        return frame >= FirstSwapFrame && (frame - FirstSwapFrame) % ReplaceInterval == 0;
    }

    if (!prepares_[0]) {
        return false;
    }

    bool ready = true;
    for (const SharedPtr<render::RenderMeshPrepare>& prepare : prepares_) {
        const render::RenderRequestState state = prepare->State();
        failed = failed || state == render::RenderRequestState::Failed ||
                 state == render::RenderRequestState::Cancelled;
        ready = ready && state == render::RenderRequestState::Done;
    }

    return ready;
}

bool MeshUpdateScene::RequestPrepares(render::SceneChangeList& changes) noexcept {
    for (uint32 index = 0; index < SwappedCount; ++index) {
        auto prepare = SharedPtr<render::RenderMeshPrepare>::TryMake(*allocator_);
        if (!prepare) {
            return false;
        }

        auto source =
            SharedPtr<render::RenderMeshPrepareSource>::TryMake(*allocator_, prepare.Value());
        if (!source) {
            return false;
        }

        const uint32 object = FirstSwapped + index;
        prepares_[index] = prepare.Value();
        requests_[index] = {IdOf(object), MeshOf(object, variant_ ^ 1u),
                            MaterialsOf(object, variant_ ^ 1u), source.Value()};
    }

    changes.meshPrepares = requests_;
    return true;
}

// 게임 lane처럼 카드에 찍을 메시를 따로 정해 둔다. 이것이 없으면 그리는 메시가 바뀔 때마다 카드를
// 다시 찍는 것이 맞다(Docs/Design/Renderer 53.14.7절).
void MeshUpdateScene::FillIndirectMeshes(render::SceneChangeList& changes) noexcept {
    for (uint32 index = 0; index < BoxCount; ++index) {
        const uint32 object = FirstSwapped + index;
        indirectMeshes_[index].id = IdOf(object);
        indirectMeshes_[index].mesh = MeshOf(object, 0);
        indirectMeshes_[index].sectionMaterials = MaterialsOf(object, 0);
    }

    changes.indirectMeshes = indirectMeshes_;
}

// 자세는 프레임마다 바뀐다. 메시를 바꾼 프레임에는 새 메시의 본 순서로 적은 지난 자세도 보낸다.
void MeshUpdateScene::FillPose(uint32 frame, bool swaps,
                               render::SceneChangeList& changes) noexcept {
    const bool reversed = variant_ != 0;
    PoseAt(frame, reversed, bones_);
    pose_ = {};
    pose_.id = IdOf(ColumnObject);
    pose_.bones = bones_;
    pose_.teleport = frame == 0 || (swaps && mode_ == MeshUpdateSceneMode::Replaced);
    if (swaps && mode_ == MeshUpdateSceneMode::Updated) {
        PoseAt(frame - 1, reversed, previousBones_);
        pose_.previousBones = previousBones_;
    }

    changes.skinPoses = Span<const render::RenderSkinPose>(&pose_, 1);
}

render::RenderInstanceId MeshUpdateScene::IdOf(uint32 object) const noexcept {
    return render::RenderInstanceId{SlotHandle{object, object < FirstSwapped ? 1u : generation_}};
}

render::RenderMeshId MeshUpdateScene::MeshOf(uint32 object, uint32 variant) const noexcept {
    constexpr MeshUpdateSceneMesh Meshes[MeshUpdateSceneObjectCount][2] = {
        {MeshUpdateSceneMesh::Cube, MeshUpdateSceneMesh::Cube},
        {MeshUpdateSceneMesh::Cube, MeshUpdateSceneMesh::SplitCube},
        {MeshUpdateSceneMesh::Cube, MeshUpdateSceneMesh::CopiedCube},
        {MeshUpdateSceneMesh::Column, MeshUpdateSceneMesh::ReversedColumn}};
    return MeshUpdateSceneMeshId(Meshes[object][variant]);
}

Span<const render::RenderMaterialId> MeshUpdateScene::MaterialsOf(uint32 object,
                                                                  uint32 variant) const noexcept {
    const bool split = object == MovingObject && variant != 0;
    return Span<const render::RenderMaterialId>(materials_[object], split ? MaxSections : 1u);
}

render::ViewDesc MakeMeshUpdateSceneView(uint32 frame) noexcept {
    render::ViewDesc view = radia_test::MakeRadiaSceneView(MeshUpdateSceneSize);
    view.cameraLocation = Vec3d(-430.0, -20.0, 330.0);
    view.cameraRotation = Rotator<double>(-32.0, 4.0, 0.0);
    view.horizontalFov = math::DegreesToRadians(50.0);
    view.renderPath = render::RenderPath::Deferred;
    view.realtimeUpdate = true;
    view.time = FrameTime * static_cast<float>(frame);
    view.realTime = view.time;
    view.deltaTime = FrameTime;
    view.realDeltaTime = FrameTime;
    return view;
}

// 크기가 0이라 그림자에 잡음이 없다. 화면의 왼쪽에서 비춰 그림자가 물체 뒤에 숨지 않는다.
render::RenderLightDesc MeshUpdateSceneLight() noexcept {
    render::RenderLightDesc light;
    light.kind = render::RenderLightKind::Directional;
    light.castShadows = true;
    light.rayShadow = render::RenderRayShadowMode::Enabled;
    light.rayShadowSamples = 1;
    light.direction = Vec3d(0.1, -0.6, 0.8).NormalizedOr(Vec3d(0.0, 0.0, 1.0));
    light.tangent = Cross(light.direction, Vec3d(1.0, 0.0, 0.0)).NormalizedOr(Vec3d(0.0, 1.0, 0.0));
    light.color = Vec3d(3.0, 2.5, 2.0);
    light.dynamicShadowDistance = 1500.0;
    return light;
}

void CheckMeshUpdateScene(Span<const MeshUpdateSceneRun* const> runs, bool tracesRays,
                          bool hasCards, MeshUpdateSceneCheck check) noexcept {
    bool sized = runs.Size() == static_cast<usize>(MeshUpdateSceneMode::Count);
    for (const MeshUpdateSceneRun* const run : runs) {
        sized = sized &&
                run->color.Size() == MeshUpdateSceneFrames * PixelCount * ColorPixelBytes &&
                run->velocity.Size() == MeshUpdateSceneFrames * PixelCount * VelocityPixelBytes;
    }

    check(sized, "scene MU every frame is read");
    if (!sized) {
        return;
    }

    const MeshUpdateSceneRun& kept = *runs[static_cast<usize>(MeshUpdateSceneMode::Kept)];
    const MeshUpdateSceneRun& updated = *runs[static_cast<usize>(MeshUpdateSceneMode::Updated)];
    const MeshUpdateSceneRun& replaced = *runs[static_cast<usize>(MeshUpdateSceneMode::Replaced)];
    uint32 leastMoving = static_cast<uint32>(PixelCount);
    for (uint32 frame = 1; frame < MeshUpdateSceneFrames; ++frame) {
        leastMoving = math::Min(leastMoving, CountMoving(kept.velocity.Data() +
                                                         frame * PixelCount * VelocityPixelBytes));
    }

    printf("    scene MU: %u swaps, at least %u moving pixels\n", updated.swapCount, leastMoving);
    check(leastMoving >= MinimumMovingPixels, "scene MU the moving objects write their velocity");
    check(updated.swapCount >= MinimumSwaps && replaced.swapCount >= MinimumSwaps,
          "scene MU the meshes are swapped many times");

    const RunDifference same = Compare("updated", kept, updated);
    check(same.color == 0, "scene MU a mesh update keeps the shading and the shadows");
    check(same.velocity == 0, "scene MU a mesh update keeps the velocity");
    check(same.captures == 0, "scene MU a mesh update captures no more cards");

    // 바꾸는 방법만 다르다. 여기서 다르지 않으면 위의 세 줄이 아무것도 보지 못한 것이다.
    const RunDifference broken = Compare("replaced", kept, replaced);
    check(broken.velocity != 0, "scene MU replacing the instances loses the velocity");
    check(!tracesRays || broken.color != 0, "scene MU replacing the instances loses ray shadows");
    check(!hasCards || broken.captures != 0, "scene MU replacing the instances captures again");
}

} // namespace sandbox
