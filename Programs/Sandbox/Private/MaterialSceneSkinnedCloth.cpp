#include "MaterialSceneSkinnedCloth.h"

#include <Base/NumericLimits.h>
#include <Cloth/ClothRenderDeform.h>
#include <Cloth/ClothRenderDeformInput.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Vector4.h>
#include <Mesh/SkeletalMesh/Clothing/ClothRenderMappingCodec.h>
#include <Mesh/SkeletalMesh/SkinnedClothSection.h>

// 장면 W 천 run 자료·CPU 참조다(Docs/Design/Renderer 38.5e절 세부 RS12e3).
namespace sandbox {

namespace {

// 천 정점의 bind z 하한(윗마디 — 본 2 구간, cm)과 그 비교 여유다.
constexpr double SkinnedClothMinZ = 80.0;
constexpr double SkinnedClothZMatch = 1.0e-6;
// 변형 비율 t = clamp((bind z − 시작) / 폭, 0, 1)의 시작·폭(cm), 결정 y 이동(cm), 법선 z 기울기다.
constexpr double SkinnedClothRampStart = 60.0;
constexpr double SkinnedClothRampSpan = 60.0;
constexpr double SkinnedClothShiftY = 32.0;
constexpr double SkinnedClothNormalTilt = 0.5;
// velocity run 이전 값의 변형 비율이다.
constexpr double SkinnedClothPreviousShift = 0.5;
// 천 공간 → 컴포넌트 변환(Z축 회전 각과 이동 cm) — 결정 값과 이전 값이다.
constexpr double SkinnedClothAngleDegrees = 20.0;
constexpr double SkinnedClothTranslation[3] = {5.0, -3.0, 10.0};
constexpr double SkinnedClothPreviousAngleDegrees = 10.0;
constexpr double SkinnedClothPreviousTranslation[3] = {2.0, -1.0, 4.0};
// 영향 다섯 run의 섞기 무게와 영향마다 무게·법선 방향 거리(cm)·정적 비율 칸이다(마지막 영향은
// skin만 — 가중 평균에서 빠지고 정적 비율 분모에는 든다).
constexpr float SkinnedClothMultipleBlend = 0.75f;
constexpr float SkinnedClothWeights[rocks::ClothRenderInfluencesMultiple] = {0.4f, 0.3f, 0.2f, 0.1f,
                                                                             0.25f};
constexpr float SkinnedClothDistances[rocks::ClothRenderInfluencesMultiple] = {0.0f, 2.0f, 4.0f,
                                                                               6.0f, 0.0f};
constexpr rocks::uint16 SkinnedClothRatios[rocks::ClothRenderInfluencesMultiple] = {
    0, 8192, 16384, 0, rocks::ClothRenderMappingSkinOnly};
// tangent 짝 찾기: 같은 면 법선 판정과 tangent 방향과 평행 판정의 문턱이다.
constexpr double SkinnedClothSameNormal = 0.999;
constexpr double SkinnedClothParallel = 1.0e-6;
// 짝 정점 쪽 tangent 끝점 무게중심이다(짝이 tangent 쪽이면 중점, 반대쪽이면 짝의 반대편 점).
constexpr float SkinnedClothForwardBary[2] = {0.5f, 0.5f};
constexpr float SkinnedClothBackwardBary[2] = {1.5f, -0.5f};
// RenderSkinBone 열 수와 열 하나의 성분 수다(행 벡터 4×3 affine — RenderSkinBone.h).
constexpr int SkinnedClothBoneColumns = 3;
constexpr int SkinnedClothBoneRows = 4;

// 정점 index의 tangent 짝이다: 같은 면(법선이 같음) 정점 중 bind 차가 tangent와 평행한 가장
// 가까운 정점(tangent 쪽을 먼저, 없으면 반대쪽)이다. forward는 짝이 tangent 쪽인지다. 짝이
// 없으면 index 자신을 돌려준다(부르는 쪽이 실패로 다룬다).
rocks::usize SkinnedClothPartner(const SkinnedSceneGeometry& geometry, rocks::usize index,
                                 bool& forward) noexcept {
    const SkinnedSceneVertex& vertex = geometry.vertices[index];
    rocks::usize best[2] = {index, index};
    double bestDistance[2] = {rocks::NumericLimits<double>::Max(),
                              rocks::NumericLimits<double>::Max()};
    for (rocks::usize other = 0; other < geometry.vertices.Size(); ++other) {
        const SkinnedSceneVertex& candidate = geometry.vertices[other];
        const rocks::Vec3d offset = candidate.position - vertex.position;
        const double distance = offset.Length();
        if (other == index || distance == 0.0 ||
            rocks::Dot(candidate.normal, vertex.normal) < SkinnedClothSameNormal ||
            rocks::Cross(offset, vertex.tangent).Length() > SkinnedClothParallel * distance) {
            continue;
        }

        const int side = rocks::Dot(offset, vertex.tangent) > 0.0 ? 0 : 1;
        if (distance < bestDistance[side]) {
            bestDistance[side] = distance;
            best[side] = other;
        }
    }

    forward = best[0] != index;
    return forward ? best[0] : best[1];
}

// 결정 pose CPU skin 결과에 변형을 더해 천 공간으로 옮긴 시뮬레이션 값이다.
bool BuildSkinnedClothState(const SkinnedSceneGeometry& geometry, double shift, double angleDegrees,
                            const double (&translation)[3], SkinnedSceneClothState& out) noexcept {
    out.clothToLocal = rocks::Transform(
        rocks::Quatd::FromUnitAxisAngle(rocks::Vec3d(0.0, 0.0, 1.0),
                                        rocks::math::DegreesToRadians(angleDegrees)),
        rocks::Vec3d(translation[0], translation[1], translation[2]), rocks::Vec3d(1.0, 1.0, 1.0));
    const rocks::usize count = geometry.vertices.Size();
    bool built = out.positions.TryResize(count) && out.normals.TryResize(count);
    rocks::render::RenderSkinBone pose[SkinnedSceneBones];
    SkinnedScenePose(1.0, pose);
    for (rocks::usize index = 0; built && index < count; ++index) {
        const SkinnedSceneVertex& vertex = geometry.vertices[index];
        rocks::Vec3d skinned;
        rocks::Vec3d normal;
        rocks::Vec3d tangent;
        SkinSkinnedSceneVertex(vertex, pose, skinned, normal, tangent);
        const double ramp = rocks::math::Clamp(
            (vertex.position.z - SkinnedClothRampStart) / SkinnedClothRampSpan, 0.0, 1.0);
        const rocks::Vec3d target =
            skinned + rocks::Vec3d(0.0, SkinnedClothShiftY * ramp * shift, 0.0);
        const rocks::Vec3d tilted = normal + rocks::Vec3d(0.0, 0.0, SkinnedClothNormalTilt * ramp);
        auto local = out.clothToLocal.TryInverseTransformPoint(target);
        auto localNormal =
            out.clothToLocal.TryInverseTransformVector(tilted * (1.0 / tilted.Length()));
        built = local && localNormal;
        if (built) {
            const rocks::Vec3d& p = local.Value();
            const rocks::Vec3d& n = localNormal.Value();
            out.positions[index] = rocks::Vec3(static_cast<float>(p.x), static_cast<float>(p.y),
                                               static_cast<float>(p.z));
            out.normals[index] = rocks::Vec3(static_cast<float>(n.x), static_cast<float>(n.y),
                                             static_cast<float>(n.z));
        }
    }

    return built;
}

} // namespace

bool BuildSkinnedSceneCloth(const SkinnedSceneGeometry& geometry, SkinnedSceneClothKind kind,
                            SkinnedSceneCloth& out) noexcept {
    const bool multiple = kind == SkinnedSceneClothKind::Multiple;
    out.influenceCount =
        multiple ? rocks::ClothRenderInfluencesMultiple : rocks::ClothRenderInfluencesSingle;
    out.blendWeight = multiple ? SkinnedClothMultipleBlend : 1.0f;
    out.requiredSimVertices = 0;
    const rocks::usize count = geometry.vertices.Size();
    bool built = out.mappings.TryResize(count * out.influenceCount) &&
                 out.mappingBytes.TryResize(out.mappings.Size() * rocks::ClothRenderMappingBytes);
    for (rocks::usize index = 0; built && index < count; ++index) {
        const bool clothVertex =
            geometry.vertices[index].position.z >= SkinnedClothMinZ - SkinnedClothZMatch;
        bool forward = true;
        const rocks::usize partner = SkinnedClothPartner(geometry, index, forward);
        // 천 정점에 tangent 짝이 없으면 tangent 끝점이 위치와 같아 기저가 퇴화한다 — 실패로 둔다.
        built = !clothVertex || partner != index;
        const float* tangentBary = forward ? SkinnedClothForwardBary : SkinnedClothBackwardBary;
        for (rocks::uint32 influence = 0; influence < out.influenceCount; ++influence) {
            rocks::ClothRenderMapping mapping;
            if (!clothVertex) {
                mapping.sourceIndices[rocks::ClothRenderMappingIndexSlots - 1] =
                    rocks::ClothRenderMappingSkinOnly;
            } else {
                const float distance = multiple ? SkinnedClothDistances[influence] : 0.0f;
                mapping.positionBaryCoordsAndDist = rocks::Vec4(1.0f, 0.0f, 0.0f, distance);
                mapping.normalBaryCoordsAndDist = rocks::Vec4(1.0f, 0.0f, 0.0f, distance + 1.0f);
                mapping.tangentBaryCoordsAndDist =
                    rocks::Vec4(tangentBary[0], tangentBary[1], 0.0f, distance);
                mapping.sourceIndices[0] = static_cast<rocks::uint16>(index);
                mapping.sourceIndices[1] = static_cast<rocks::uint16>(partner);
                mapping.sourceIndices[2] = static_cast<rocks::uint16>(index);
                mapping.sourceIndices[3] = multiple ? SkinnedClothRatios[influence] : 0;
                mapping.weight = multiple ? SkinnedClothWeights[influence] : 1.0f;
                const rocks::uint32 used =
                    static_cast<rocks::uint32>(rocks::math::Max(index, partner)) + 1;
                out.requiredSimVertices = rocks::math::Max(out.requiredSimVertices, used);
            }

            const rocks::usize at = index * out.influenceCount + influence;
            out.mappings[at] = mapping;
            rocks::WriteClothRenderMapping(mapping, out.mappingBytes.Data() +
                                                        at * rocks::ClothRenderMappingBytes);
        }
    }

    return built &&
           BuildSkinnedClothState(geometry, 1.0, SkinnedClothAngleDegrees, SkinnedClothTranslation,
                                  out.current) &&
           BuildSkinnedClothState(geometry, SkinnedClothPreviousShift,
                                  SkinnedClothPreviousAngleDegrees, SkinnedClothPreviousTranslation,
                                  out.previous);
}

bool DeformSkinnedSceneCloth(const SkinnedSceneGeometry& geometry, const SkinnedSceneCloth& cloth,
                             bool previous, rocks::Array<rocks::ClothRenderVertex>& out) noexcept {
    const rocks::usize count = geometry.vertices.Size();
    const bool sized = out.TryResize(count).IsOk();
    rocks::render::RenderSkinBone pose[SkinnedSceneBones];
    SkinnedScenePose(1.0, pose);
    for (rocks::usize index = 0; sized && index < count; ++index) {
        rocks::ClothRenderVertex& vertex = out[index];
        SkinSkinnedSceneVertex(geometry.vertices[index], pose, vertex.position, vertex.tangentZ,
                               vertex.tangentX);
        const rocks::Vec3d y = rocks::Cross(vertex.tangentZ, vertex.tangentX);
        vertex.tangentY = y * (1.0 / y.Length());
        vertex.basisSign = 1.0f;
    }

    const SkinnedSceneClothState& state = previous ? cloth.previous : cloth.current;
    rocks::ClothRenderDeformInput input;
    input.mappings = cloth.mappings.View();
    input.influenceCount = cloth.influenceCount;
    input.simPositions = state.positions.View();
    input.simNormals = state.normals.View();
    input.clothToLocal = state.clothToLocal;
    input.blendWeight = cloth.blendWeight;
    input.skinned = out.View();
    return sized && rocks::ApplyClothToRenderVertices(input, out.View()).IsOk();
}

rocks::render::RenderSkinBone SkinnedSceneClothColumns(const rocks::Transform& transform) noexcept {
    const rocks::Mat4d matrix = transform.ToMatrix();
    rocks::render::RenderSkinBone bone;
    for (int column = 0; column < SkinnedClothBoneColumns; ++column) {
        for (int row = 0; row < SkinnedClothBoneRows; ++row) {
            bone.columns[column][row] = static_cast<float>(matrix.At(row, column));
        }
    }

    return bone;
}

void CheckSkinnedClothVelocity(const char* label, const SkinnedSceneReadback& run,
                               SkinnedSceneClothKind kind, double frontSign,
                               const rocks::Vec3d& columnOrigin, bool moving,
                               rocks::Allocator& allocator, SkinnedSceneCheck check) noexcept {
    check(run.present, "scene W cloth velocity run reads back");
    if (!run.present) {
        return;
    }

    SkinnedSceneGeometry geometry(allocator);
    SkinnedSceneCloth cloth(allocator);
    rocks::Array<rocks::ClothRenderVertex> now(allocator);
    rocks::Array<rocks::ClothRenderVertex> then(allocator);
    rocks::Array<rocks::Vec3d> current(allocator);
    rocks::Array<rocks::Vec3d> previous(allocator);
    const bool built =
        BuildSkinnedSceneGeometry(SkinnedSceneClothInfluences, frontSign, geometry) &&
        BuildSkinnedSceneCloth(geometry, kind, cloth) &&
        DeformSkinnedSceneCloth(geometry, cloth, false, now) &&
        DeformSkinnedSceneCloth(geometry, cloth, true, then) &&
        current.TryResize(geometry.vertices.Size()) && previous.TryResize(geometry.vertices.Size());
    check(built, "scene W cloth velocity reference builds");
    if (!built) {
        return;
    }

    for (rocks::usize index = 0; index < geometry.vertices.Size(); ++index) {
        current[index] = now[index].position;
        previous[index] = then[index].position;
    }

    CheckColumnVelocity(label, run, geometry.indices.View(), current.View(), previous.View(),
                        columnOrigin, moving, allocator, check);
}

} // namespace sandbox
