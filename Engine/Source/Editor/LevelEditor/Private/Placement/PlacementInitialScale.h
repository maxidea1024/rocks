#pragma once

#include <Core/Math/Vector3.h>
#include <Meta/TypeSchema.h>

namespace rocks::editor {

// type을 새로 놓을 때 루트에 주는 배율이다(Docs/Design/RocksStrata 36.3절 26 — UE는 타입마다의
// UActorFactory::PostSpawnActor가 정한다). 따로 정하지 않은 타입은 (1, 1, 1)이다.
//
// 클래스의 기본값이 아니라 놓을 때만 쓴다. 코드나 스크립트로 만든 Actor는 그대로다.
Vec3d PlacementInitialScale(TypeId type) noexcept;

} // namespace rocks::editor
