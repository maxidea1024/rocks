#pragma once

#include <Core/Math/Vector3.h>

namespace rocks::render {

struct ViewDesc;

} // namespace rocks::render

namespace rocks::editor {

// 칠하기 그림이 쓰는 시점이다(Docs/Design/MeshEditor 14.7절 4·5). 화면에 보이는 자리를 바꾸지
// 않고 깊이만 앞으로 당기는 일을 맡는다. 값 타입이다.
//
// 사용 예:
//   const ClothPaintEye eye(view);
//   const Vec3d start = eye.InFront(center);   // 천에 가려지지 않는다
class ClothPaintEye final {
public:
    explicit ClothPaintEye(const render::ViewDesc& view) noexcept;

    // 이 점에서 시점을 보는 방향이다(길이는 1이 아니다).
    Vec3d ToEye(const Vec3d& point) const noexcept;

    // 같은 화면 자리의 아주 조금 앞이다(원근은 거리의, 직교는 보이는 폭의 1/2000). 면 위에 얹는
    // 선이 쓴다.
    Vec3d Pull(const Vec3d& point) const noexcept;

    // 같은 화면 자리의 가까운 평면 바로 뒤다. 그래서 천의 어느 면에도 가려지지 않는다. 가까운 평면
    // 앞이나 시점 뒤의 점은 그대로다(보이지 않는다).
    Vec3d InFront(const Vec3d& point) const noexcept;

private:
    Vec3d position_{};
    // 단위 벡터다.
    Vec3d forward_{};
    // InFront가 놓는 깊이다(cm).
    double frontDepth_ = 0.0;
    // Pull의 직교 거리다(cm).
    double pull_ = 0.0;
    bool perspective_ = true;
};

} // namespace rocks::editor
