// 타일 하나가 움직이며 덮는 사각형이다(Docs/Design/Renderer 51.6.5절 PP3b). 넓히기의 gather와 그리기가 같이 쓴다.
#pragma once

// 사각형 방향과, 그 방향·수직 방향의 반 길이(타일 단위)다.
struct MotionBlurSweep {
    float2 direction;
    float2 extent;
    float reach;
};

// velocity는 타일 단위의 흐림 한쪽 벡터다. 픽셀 사각형의 투영에 반 칸을 더해 조금이라도 닿는 타일을 덮되, 움직이지
// 않는 방향의 이웃은 덮지 않게 1%를 뺀다.
MotionBlurSweep MotionBlurTileSweep(float2 velocity) {
    const float lengthSquared = dot(velocity, velocity);
    const float inverse = rsqrt(lengthSquared + 1.0e-8);
    MotionBlurSweep sweep;
    sweep.reach = lengthSquared * inverse;
    sweep.direction = velocity * inverse;
    const float side = (abs(sweep.direction.x) + abs(sweep.direction.y)) * 0.99;
    sweep.extent = float2(sweep.reach + side, side);
    return sweep;
}
