#include "MaterialSceneInstanceRays.h"

#include "MaterialSceneSplineMesh.h"
#include "SceneImageDifference.h"

#include <stdio.h>

namespace sandbox {

using namespace rocks;

namespace {

constexpr usize RayImageHalves =
    static_cast<usize>(InstanceGroupSceneSize.x) * static_cast<usize>(InstanceGroupSceneSize.y) * 4;
// 색은 법선 × 0.5 + 0.5다. 정점을 float로 다시 계산한 만큼 다르다.
constexpr double RayNormalTolerance = 0.01;

SceneImageDifference CompareRayNormals(const Array<uint8>& left,
                                       const Array<uint8>& right) noexcept {
    SceneImageDifference result;
    for (usize index = 0; index < RayImageHalves; ++index) {
        result.Add(SceneHalfAt(left, index), SceneHalfAt(right, index), RayNormalTolerance);
    }

    return result;
}

} // namespace

void CheckInstanceSceneRays(const char* name, const InstanceGroupSceneReadback& expected,
                            const InstanceGroupSceneReadback& actual,
                            Span<const InstanceRayExpectation> counts,
                            InstanceGroupSceneCheck check) noexcept {
    bool isPresent = expected.present && actual.present &&
                     expected.frames.Size() == counts.Size() &&
                     actual.frames.Size() == counts.Size();
    for (usize step = 0; isPresent && step < counts.Size(); ++step) {
        isPresent = expected.frames[step].sceneColor.Size() == RayImageHalves * sizeof(uint16) &&
                    actual.frames[step].sceneColor.Size() == RayImageHalves * sizeof(uint16);
    }

    check(isPresent, "instance scene ray runs read back every frame");
    if (!isPresent) {
        return;
    }

    bool moves = false;
    for (usize step = 0; step < counts.Size(); ++step) {
        const InstanceGroupSceneReadback::Frame& left = expected.frames[step];
        const InstanceGroupSceneReadback::Frame& right = actual.frames[step];
        const SceneImageDifference normals = CompareRayNormals(left.sceneColor, right.sceneColor);
        printf("    %s rays frame %u: normals %llu (largest %.4f) beyond tolerance, %u and %u "
               "instances, %u built and %u updated\n",
               name, static_cast<uint32>(step) + 1, static_cast<unsigned long long>(normals.beyond),
               normals.largest, left.rayInstances, right.rayInstances, right.rayBuilt,
               right.rayUpdated);
        check(static_cast<double>(normals.beyond) <=
                  static_cast<double>(RayImageHalves) * SceneImageEdgeFraction,
              "instance scene rays see the same surfaces in both runs");
        check(right.rayInstances != 0 && left.rayInstances == right.rayInstances,
              "instance scene ray scenes hold the same instances in both runs");
        check(right.rayBuilt == counts[step].built && right.rayUpdated == counts[step].updated,
              "instance scene ray geometry is built once and updated only when its shape changes");
        moves =
            moves ||
            (step != 0 &&
             CompareRayNormals(actual.frames[step - 1].sceneColor, right.sceneColor).beyond != 0);
    }

    check(moves, "instance scene rays follow the changes of the scene");
}

Span<const InstanceRayExpectation> InstanceGroupRayCounts() noexcept {
    static constexpr InstanceRayExpectation Counts[InstanceGroupSceneFrames] = {
        {2, 0}, {0, 0}, {0, 0}, {0, 0}, {0, 0}};
    return Span<const InstanceRayExpectation>(Counts);
}

Span<const InstanceRayExpectation> SplineMeshRayCounts() noexcept {
    // 정점 변위가 있는 조각 하나는 프레임마다 갱신한다. 프레임 3은 그것을 포함해 셋을 옮기고,
    // 프레임 4는 나머지 셋을 다시 휜다. 프레임 5의 컴포넌트 이동은 모양을 바꾸지 않는다.
    static constexpr InstanceRayExpectation Counts[SplineMeshSceneFrames] = {
        {SplineMeshScenePieces + 1, 0}, {0, 1}, {0, 3}, {0, 4}, {0, 1}};
    return Span<const InstanceRayExpectation>(Counts);
}

} // namespace sandbox
