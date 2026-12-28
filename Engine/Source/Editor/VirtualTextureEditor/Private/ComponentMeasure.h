#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/Span.h>
#include <Core/Error.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Shapes.h>
#include <Core/Result.h>
#include <Meta/TypeSchema.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class ComponentAssetBoundsSource;
class World;

} // namespace rocks

namespace rocks::editor {

// 이보다 짧은 길이(cm)는 0으로 본다(UE UE_KINDA_SMALL_NUMBER). 돌린 좌표계에서 본 평평한 물체의
// 두께는 반올림 때문에 꼭 0이 아니다.
inline constexpr double FlatBoundsSize = 1.0e-4;

// object가 type이나 그 파생인지다. 객체를 빌리는 범위(ObjectAccessScope) 안에서 부른다.
Result<bool> IsWorldObjectOf(World& world, ObjectHandle object, TypeId type) noexcept;

// 고르거나 모은 뒤에 지워진 객체를 읽은 오류인지다.
bool IsGoneObject(ErrorCode error) noexcept;

// 다른 좌표계에서 본 components(SceneComponent)의 상자를 합친다. toFrame은 월드에서 그 좌표계로
// 옮기는 행렬이다. 크기가 없는 것은 세지 않는다. 하나도 없으면 Box::Empty()다.
//
// 사용 예:
//   AssetBoundsReader reader(allocator);
//   (void)MeasureComponents(world, components, toFrame, reader);      // 읽지 않은 메시를 모은다
//   (void)reader.Read(packages, packages.Hooks());
//   auto box = MeasureComponents(world, components, toFrame, reader);
Result<Box<double>> MeasureComponents(World& world, Span<const ObjectHandle> components,
                                      const Mat4d& toFrame,
                                      ComponentAssetBoundsSource& source) noexcept;

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
