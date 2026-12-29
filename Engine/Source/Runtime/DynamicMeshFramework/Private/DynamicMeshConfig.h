#pragma once

#include <Base/Types.h>
#include <Config/ConfigContext.h>
#include <Core/Result.h>

namespace rocks {

class World;

namespace detail {

// `dynamic_mesh` 설정을 등록한다. 모듈의 RegisterSettings와 시험이 부른다. 오류는
// ConfigContext::Register와 같다.
ROCKS_DYNAMICMESHFRAMEWORK_API Result<void>
RegisterDynamicMeshConfig(config::ConfigContext& context) noexcept;

// 충돌 메시로 만들 수 있는 삼각형 수인지다(dynamic_mesh.max_collision_triangles).
bool FitsCollisionLimit(const World& world, usize triangles) noexcept;

} // namespace detail
} // namespace rocks
