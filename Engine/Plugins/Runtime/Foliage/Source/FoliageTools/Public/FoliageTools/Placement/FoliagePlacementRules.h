#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/Array.h>
#include <Core/Math/Color.h>
#include <Core/Math/Interval.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/RandomStream.h>
#include <Core/Math/Vector3.h>
#include <Core/Result.h>
#include <Foliage/FoliageScaling.h>
#include <Foliage/FoliageType.h>
#include <Foliage/FoliageVertexColorMasks.h>
#include <Object/AssetId.h>

namespace rocks {

// 식생 한 종류를 어디에 어떻게 놓을지 정하는 규칙이다(Docs/Design/Foliage 9.4절). 획을 시작할 때
// 타입 에셋에서 복사하므로, 획 도중에 에셋을 고치거나 에셋이 내려가도 획은 처음 값으로 끝난다.
// 세계를 보지 않는다. 난수는 모두 넘겨받은 stream에서 얻으므로 같은 seed는 같은 결과를 준다.
//
// 사용 예:
//   auto rules = FoliagePlacementRules::Capture(type);
//   if (!rules) { /* 값이 틀린 종류다 */ }
//   if (rules.Value().AcceptsHeight(hit.z) && rules.Value().AcceptsSlope(normal.z)) {
//       const Quat before = rules.Value().RandomRotation(random);
//       const Quat rotation = rules.Value().AlignedRotation(before, normal);
//   }
//
// 스레드: Capture 뒤에는 바뀌지 않으므로 여러 스레드에서 함께 읽을 수 있다(stream은 따로 둔다).
class ROCKS_FOLIAGETOOLS_API FoliagePlacementRules {
public:
    // 가중치로 후보를 나누는 묶음의 수다(UE NUM_INSTANCE_BUCKETS).
    static constexpr usize WeightBucketCount = 10;

    // type의 값을 복사한다. type을 빌린 동안 부른다. 오류: FoliageType::ValidatePlacement의
    // InvalidArgument, 할당 실패 OutOfMemory.
    static Result<FoliagePlacementRules> Capture(const FoliageType& type) noexcept;

    FoliagePlacementRules(FoliagePlacementRules&&) noexcept = default;
    FoliagePlacementRules& operator=(FoliagePlacementRules&&) noexcept = default;
    FoliagePlacementRules(const FoliagePlacementRules&) = delete;
    FoliagePlacementRules& operator=(const FoliagePlacementRules&) = delete;

    // area(cm²)에 놓을 수다. densityScale은 붓의 칠하기 밀도다. 1 이하의 수는 그 확률로 하나를
    // 준다. 그래서 작은 붓으로 여러 번 찍어도 평균 밀도가 맞는다. 음수이거나 유한하지 않은
    // 넓이와 배율은 0이다. 난수를 늘 한 번 쓴다.
    uint32 DesiredCount(double area, double densityScale, RandomStream& random) const noexcept;

    // area(cm²)에 놓을 수의 기댓값이다. 음수이거나 유한하지 않은 넓이와 배율은 0이다.
    double ExpectedCount(double area, double densityScale) const noexcept;

    // 삼각형 하나처럼 여럿으로 나뉜 면의 한 조각에 놓을 수다. DesiredCount와 달리 소수 부분을 늘
    // 확률로 바꾸므로, 면을 어떻게 나눠도 합의 평균이 같다. 난수를 늘 한 번 쓴다.
    uint32 PieceCount(double area, double densityScale, RandomStream& random) const noexcept;

    // area(cm²)를 지울 때 남길 수다. densityScale은 붓의 지우기 밀도다. 음수이거나 유한하지 않은
    // 넓이와 배율은 0이다.
    usize KeptCount(double area, double densityScale) const noexcept;

    // 다른 인스턴스와 떨어져야 하는 거리(cm)다. 0이면 보지 않는다. singleInstance는 하나씩 놓을
    // 때다.
    float Radius(bool singleInstance) const noexcept;

    // 닿은 자리의 월드 높이(cm)를 받는지다.
    bool AcceptsHeight(double z) const noexcept;
    // 닿은 면의 단위 법선의 z를 받는지다.
    bool AcceptsSlope(double normalZ) const noexcept;

    // 정점 색을 보는 종류인지다. 거짓이면 색을 찾을 필요가 없다.
    bool UsesVertexColor() const noexcept;
    // 저장된 byte 값 그대로의 색을 받는지다.
    bool AcceptsVertexColor(Color color) const noexcept;

    // 놓을 수 있는 지형 layer와 놓을 수 없는 지형 layer다. 빈 원소는 뺐다. 비면 그 규칙을 보지
    // 않는다.
    Span<const AssetId> InclusionLayers() const noexcept;
    Span<const AssetId> ExclusionLayers() const noexcept;
    // weight(0–1)는 InclusionLayers의 가중치 가운데 가장 큰 것이다. 가중치가 옅은 곳일수록 자주
    // 거절한다. 난수를 한 번 쓴다.
    bool AcceptsInclusionWeight(float weight, RandomStream& random) const noexcept;
    // weight는 ExclusionLayers의 가중치 가운데 가장 큰 것이다.
    bool AcceptsExclusionWeight(float weight) const noexcept;

    // 가중치(0–1)가 드는 묶음의 번호다.
    static usize WeightBucket(float weight) noexcept;
    // 묶음 하나에서 놓을 수다. candidates는 뽑은 후보, existing은 붓 안에 이미 있는 것, pressure는
    // 0–1이다. 0 이상 candidates 이하다.
    static usize BucketQuota(usize bucket, usize candidates, usize existing,
                             float pressure) noexcept;

    // 세 축의 크기다. 묶는 방식과 상관없이 난수를 세 번 쓴다.
    Vector3<float> RandomScale(RandomStream& random) const noexcept;
    // 위쪽 축으로 띄울 높이(cm)다.
    float RandomZOffset(RandomStream& random) const noexcept;
    // 법선에 맞추기 전의 회전이다. 난수를 두 번 쓴다.
    Quaternion<float> RandomRotation(RandomStream& random) const noexcept;
    // before의 yaw만 새로 정한다. 임의 yaw를 쓰지 않는 종류면 0이다. 난수를 한 번 쓴다.
    Quaternion<float> RandomizeYaw(const Quaternion<float>& before,
                                   RandomStream& random) const noexcept;
    // before의 yaw는 두고 pitch만 새로 뽑는다. 난수를 한 번 쓴다.
    Quaternion<float> RandomizePitch(const Quaternion<float>& before,
                                     RandomStream& random) const noexcept;
    // before를 단위 법선에 맞춘 회전이다. alignMaxAngle을 넘게 기울이지 않는다. alignToNormal은
    // 보지 않으므로 부르는 쪽이 AlignsToNormal을 먼저 본다.
    Quaternion<float> AlignedRotation(const Quaternion<float>& before,
                                      const Vec3d& normal) const noexcept;

    bool AlignsToNormal() const noexcept {
        return alignToNormal_;
    }

    bool UsesRandomYaw() const noexcept {
        return randomYaw_;
    }

private:
    FoliagePlacementRules() noexcept;

    float density_ = 0.0f;
    float radius_ = 0.0f;
    float singleInstanceRadius_ = 0.0f;
    FoliageScaling scaling_ = FoliageScaling::Uniform;
    Interval<float> scaleX_;
    Interval<float> scaleY_;
    Interval<float> scaleZ_;
    FoliageVertexColorMasks vertexColorMasks_;
    Interval<float> zOffset_;
    Interval<float> height_;
    // 받는 법선 z의 양 끝이다.
    double smallestNormalZ_ = 0.0;
    double largestNormalZ_ = 0.0;
    float alignMaxAngle_ = 0.0f;
    float randomPitchAngle_ = 0.0f;
    float minimumLayerWeight_ = 0.0f;
    float minimumExclusionLayerWeight_ = 0.0f;
    bool alignToNormal_ = false;
    bool randomYaw_ = false;
    Array<AssetId> inclusionLayers_;
    Array<AssetId> exclusionLayers_;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
