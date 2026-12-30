#pragma once

#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <World/SceneComponent.h>
#include <WorldIntegration/Components/SplineMeshAxis.h>
#include <WorldIntegration/Components/SplineMeshParams.h>
#include <WorldIntegration/Components/SplineMeshSlice.h>

namespace rocks {

class ContentHasher;

// 메시 하나를 Hermite 곡선 한 구간에 놓는 계산이다(Docs/Design/EngineRuntime 46.3절 — UE
// FSplineMeshSceneProxyDesc). 값만 쥐는 작은 객체라 컴포넌트 없이 어느 스레드에서나 쓴다. 충돌,
// 쿠커, 라이트맵 추출과 시험이 같은 함수를 쓰고, 정점 셰이더는 같은 식을 float로 계산한다.
//
// 메시 점의 forward 축 값이 곡선의 자리를, 나머지 두 축이 단면 안의 위치를 정한다.
//
// 사용 예:
//   const SplineMeshCurve curve(params, Vec3d::UnitZ(), SplineMeshAxis::X, false, 0.0, 0.0,
//                               info.bounds, info.sourceBounds);
//   const Vec3d bent = curve.DeformPoint(vertex);
class ROCKS_WORLDINTEGRATION_API SplineMeshCurve {
public:
    // 메시 상자가 경계 값에서 멀리 벗어날 때 곡선을 잇는 한도다(UE MaxSplineExtrapolation — 곡선
    // 길이의 배수).
    static constexpr double MaxExtrapolation = 4.0;

    // 인자: params는 양 끝 값, upDir은 단면의 위쪽을 정하는 local 단위 벡터, axis는 메시의 진행 축,
    // smooth는 roll·배율·offset을 smoothstep으로 잇는지, boundaryMin·boundaryMax는 곡선 0과 1에
    // 놓을 메시 진행 축 값(cm, 둘이 같으면 sourceBounds의 양 끝)이다. meshBounds는 휜 상자의 단면이
    // 되는 메시 상자이고(bounds 확장 포함), sourceBounds는 메시를 곡선에 맞추는 상자다(확장 없음).
    // 값은 모두 유한해야 한다(NaN은 그대로 퍼진다).
    SplineMeshCurve(const SplineMeshParams& params, const Vec3d& upDir, SplineMeshAxis axis,
                    bool smooth, double boundaryMin, double boundaryMax,
                    const ComponentBounds& meshBounds,
                    const ComponentBounds& sourceBounds) noexcept;

    const SplineMeshParams& Params() const noexcept {
        return params_;
    }

    const Vec3d& UpDir() const noexcept {
        return upDir_;
    }

    SplineMeshAxis ForwardAxis() const noexcept {
        return axis_;
    }

    bool SmoothsRollAndScale() const noexcept {
        return smooth_;
    }

    // 곡선의 시작에 놓이는 메시 진행 축 값(cm)이다.
    double MeshLow() const noexcept {
        return low_;
    }

    // 곡선의 시작부터 끝까지 놓이는 메시 길이(cm)다. 음수면 메시가 곡선을 거꾸로 따라가고, 0이면
    // 메시 전체가 시작 자리에 놓인다.
    double MeshRange() const noexcept;

    // 메시 진행 축 값(cm)이 놓이는 곡선 자리다(0 = 시작, 1 = 끝). 메시 두께가 0이면 0이다.
    double RatioAlong(double distance) const noexcept;

    // 맞춤 상자가 차지하는 곡선 자리의 범위다. 경계 값이 없으면 [0, 1]이다.
    double MinRatio() const noexcept {
        return minRatio_;
    }

    double MaxRatio() const noexcept {
        return maxRatio_;
    }

    // 곡선 자리의 위치다(단면 offset은 들지 않는다). 범위 밖은 그 끝의 접선으로 곧게 잇는다.
    Vec3d PositionAtRatio(double ratio) const noexcept;

    // 곡선 자리의 단면이다. 범위 밖은 그 끝의 접선으로 곧게 잇는다.
    SplineMeshSlice SliceAtRatio(double ratio) const noexcept;

    // 메시 진행 축 값(cm)의 단면이다(UE CalcSliceTransform).
    SplineMeshSlice SliceAt(double distance) const noexcept {
        return SliceAtRatio(RatioAlong(distance));
    }

    // 메시 local 점을 휜 자리로 옮긴다(컴포넌트 local cm).
    Vec3d DeformPoint(const Vec3d& point) const noexcept;

    // 메시 진행 축 값(cm)의 자리에 있는 법선이나 tangent를 휜 방향으로 돌린다. 배율은 부호만 본다:
    // 음수인 축과, 경계 값이 뒤집힌 메시의 진행 축이 반대로 향한다. 단위 벡터를 주면 단위 벡터다.
    // 단면이 한 점으로 준 자리(SplineMeshSlice)에서는 짧아지거나 0이 된다. IsMirroredAt이 참인
    // 자리에서는 쌍법선의 부호도 바꿔야 한다.
    Vec3d DeformDirection(double distance, const Vec3d& direction) const noexcept;

    // 휜 메시가 가장 많이 커진 곳에서 원래보다 얼마나 커지는가다(1 이상): 진행 축은 곡선을 따라
    // 가장 많이 늘어난 자리의 배율, 단면은 양 끝 배율이고 그 가운데 큰 값이다. 텍스처가 덮는
    // 길이도 그만큼 늘어난다(Docs/Design/TextureStreaming 5.7.4절).
    double LargestStretch() const noexcept;

    // 휜 메시를 감싸는 상자다(46.5절). 단면 상자를 범위에 고르게 놓고, 단면 사이로 부푸는 만큼
    // 넓히고, 곡선의 x·y·z 극값 자리를 더한다. UE ComputeDistortedBounds는 양 끝과 극값만 놓아서
    // 그 사이에서 단면이 돌거나 커지는 몫이 상자 밖으로 나간다.
    ComponentBounds DeformBounds() const noexcept;

    // 메시 진행 축 값(cm)의 자리에서 메시가 거울상이 되는지다. 단면 배율 하나만 음수이거나, 경계
    // 값이 뒤집혀 메시가 곡선을 거꾸로 따라가면 그렇다(둘 다면 아니다). 그 자리의 삼각형은 순서를
    // 바꿔야 바깥이 앞면으로 남는다. 배율이 바뀌는 메시는 자리마다 다를 수 있다. 배율 0은
    // DeformDirection처럼 양수로 본다.
    bool IsMirroredAt(double distance) const noexcept;

    // 점을 옮기는 결과를 정하는 값을 모두 hasher에 더한다. 값이 같으면 DeformPoint와 IsMirroredAt의
    // 결과가 같다. 단면 상자와 Polyte cluster 배율은 들지 않는다. −0과 +0은 같은 값이다.
    void HashDeform(ContentHasher& hasher) const noexcept;

private:
    // 양 끝 값을 잇는 비율이다. 0과 1 밖에서도 직선으로 잇고 smoothstep은 스스로 자른다(UE와 같다).
    double BlendAt(double ratio) const noexcept;
    Vec2d ScaleAt(double ratio) const noexcept;

    SplineMeshParams params_;
    Vec3d upDir_;
    ComponentBounds meshBounds_;
    // 곡선 0과 1에 놓이는 메시 진행 축 값이다(경계 값 또는 상자의 양 끝).
    double low_ = 0.0;
    double range_ = 0.0;
    double minRatio_ = 0.0;
    double maxRatio_ = 1.0;
    SplineMeshAxis axis_ = SplineMeshAxis::X;
    bool smooth_ = false;
};

} // namespace rocks
