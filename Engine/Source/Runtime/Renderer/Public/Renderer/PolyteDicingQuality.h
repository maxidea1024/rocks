#pragma once

#include <Base/Types.h>

namespace rocks::render {

// 한 프레임의 변위 표면이 넣으려 한 patch와 작은 삼각형의 수, 그리고 두 목록의 상한이다.
struct PolyteDicingDemand {
    uint32 patches = 0;
    uint32 microTriangles = 0;
    uint32 maxPatches = 1;
    uint32 maxMicroTriangles = 1;
};

// 변위 표면을 나눈 결과가 목록의 상한을 넘으면 성기게 나누는 배율이다(Docs/Design/Polyte 9.4.1절).
// 넘친 목록은 뒤의 표면을 통째로 빠뜨리므로, 빠뜨리는 대신 작은 삼각형을 키운다. 배율은 변 하나의
// 토막 수에 곱한다: 1이면 제 모양이고 0.5면 작은 삼각형의 변이 두 배로 길다.
//
// 센 수는 몇 프레임 뒤에 온다. 그동안 배율이 바뀌었을 수 있으므로 센 프레임이 쓴 배율을 함께 준다.
//
// 사용 예(카운터를 읽을 때마다):
//   quality.Update(demand, scaleOfThatFrame);
//   inputs.dicingQuality = quality.Scale();
class ROCKS_RENDERER_API PolyteDicingQuality {
public:
    // 낮췄으면 참이다. 낮출 때는 한 번에 들 만큼 낮추고, 되돌릴 때는 기다렸다가 천천히 되돌린다.
    // 아직 다 들어가는데 낮춰도 거의 줄지 않으면 더 낮추지 않는다.
    bool Update(const PolyteDicingDemand& demand, float usedScale) noexcept;

    float Scale() const noexcept {
        return scale_;
    }

    // 더 낮출 수 없는가다.
    bool IsLowest() const noexcept;

    // 한 번 낮춘 배율을 되돌리지 않는다. 결과를 여러 프레임 쓰는 그림(가상 그림자)은 프레임마다
    // 그리는 양이 크게 달라, 되돌리면 다음에 많이 그릴 때 다시 넘친다.
    void KeepLowered() noexcept {
        raises_ = false;
    }

    // 배율을 1로 되돌린다.
    void Reset() noexcept {
        scale_ = 1.0f;
        spareUpdates_ = 0;
        measures_ = false;
        helps_ = true;
        settles_ = false;
    }

    // 카메라가 한 번에 옮겨 갔다. 새 자리의 수를 알 때까지 성기게 나누고, 다음 Update가 들 만큼
    // 바로 되돌린다. 옮겨 가기 전에 센 수를 그 Update에 주면 안 된다.
    void BeginCut() noexcept;

    // BeginCut 뒤에 아직 Update가 없었는가다.
    bool IsSettling() const noexcept {
        return settles_;
    }

private:
    // 앞서 낮춘 것이 몫을 얼마나 줄였는지 본다. 그 배율로 센 첫 프레임만 본다.
    void Measure(float use, float usedScale) noexcept;

    float scale_ = 1.0f;
    uint32 spareUpdates_ = 0;
    // 마지막으로 낮추기 전 프레임의 배율과 쓴 몫이다.
    float beforeScale_ = 1.0f;
    float beforeUse_ = 0.0f;
    bool measures_ = false;
    // 거짓이면 더 낮춰도 거의 줄지 않는다. 바탕 삼각형마다 patch 하나는 늘 있다.
    bool helps_ = true;
    bool raises_ = true;
    bool settles_ = false;
};

} // namespace rocks::render
