#pragma once

#include "JoltRuntime.h"
#include "JoltSharedShapes.h"

#include <World/Physics/PreparedShape.h>

namespace rocks::physics {

// 미리 만든 안쪽 형상과 그 형상을 만든 조건이다(Docs/Design/DynamicMesh 2.5절).
// 만든 뒤에는 밀도 말고 바꾸지 않는다. 마지막 참조는 어느 스레드에서나 놓는다.
class JoltPreparedShape final : public PreparedShape {
public:
    // key는 element의 키다. hull이면 convexRadius를 채우고 density는 0으로 둔다.
    JoltPreparedShape(JoltRuntimeLease&& runtime, const BodyShapeElement& element,
                      const SharedShapeKey& key, const JPH::Ref<JPH::Shape>& shape) noexcept;

    // key의 조건으로 만든 형상이다. 조건이 다르면 null이다. density는 보지 않는다.
    JPH::RefConst<JPH::Shape> Find(SharedShapeKey key) const noexcept;
    // Find와 같고 hull의 밀도를 정한다. 다른 밀도로 이미 쓰고 있으면 null이다. body를 만드는
    // 스레드에서만 부른다.
    JPH::RefConst<JPH::Shape> FindHull(const SharedShapeKey& key, float density) noexcept;

private:
    // 형상보다 오래 산다.
    JoltRuntimeLease runtime_;
    // 키의 소스 주소를 다른 객체가 다시 쓰지 못하게 쥔다.
    SharedPtr<ConvexHullPoints> convex_;
    SharedPtr<TriangleMeshData> triangles_;
    SharedShapeKey key_;
    JPH::Ref<JPH::Shape> shape_;
    float density_ = 0.0f;
    bool densitySet_ = false;
};

// element.prepared에서 key의 형상을 찾는다. 없거나 조건이 다르면 null이다.
JPH::RefConst<JPH::Shape> FindPreparedMesh(const BodyShapeElement& element,
                                           const SharedShapeKey& key) noexcept;
JPH::RefConst<JPH::Shape> FindPreparedHull(const BodyShapeElement& element,
                                           const SharedShapeKey& key, float density) noexcept;

} // namespace rocks::physics
