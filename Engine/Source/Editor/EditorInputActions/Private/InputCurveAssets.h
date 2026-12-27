#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Guid.h>
#include <Core/Result.h>
#include <Meta/PropertyPathSchema.h>
#include <Object/ObjectHandle.h>
#include <Object/ObjectRegistry.h>

// 입력 에셋(InputAction·InputContext·HapticEffectAsset)의 커브 에셋 목록과, 데이터에 적힌 slot
// 번호를 함께 다룬다(Docs/Design/InputActions 9.6절). object가 그 셋이 아니면 모두 TypeMismatch다.
// 소유 스레드 전용이다.
namespace rocks::editor {

// 커브 필드 하나의 slot 필드까지의 경로다.
struct InputCurveSlotPath {
    PathStep steps[MaxPropertyPathSteps]{};
    uint32 count = 0;

    PropertyPath View() const noexcept {
        return PropertyPath{Span<const PathStep>(steps, count), {}};
    }
};

// 커브 에셋을 고칠 때 함께 바뀌는 맨 위 필드다(EditCommands::EditFields의 fields).
struct InputCurveFields {
    static constexpr usize Count = 2;

    Guid ids[Count]{};
};

// 커브 필드(InputModifier의 응답 커브, HapticChannel::curve)의 경로를 그 slot의 경로로 바꾼다.
// 오류: 커브 필드의 경로가 아님 InvalidArgument.
//
// 사용 예(값 칸 안):
//   auto slot = InputCurveSlotOf(args.handle.Path());
//   auto asset = ReadInputCurveAsset(registry, access, object, slot.Value().View());
Result<InputCurveSlotPath> InputCurveSlotOf(PropertyPath curve) noexcept;

Result<InputCurveFields> InputCurveFieldsOf(ObjectRegistry& registry,
                                            const ObjectAccessContext& access,
                                            ObjectHandle object) noexcept;

// slot이 가리키는 커브 에셋이다. 고르지 않았으면 null이다. 오류: 목록 밖의 번호 NotFound,
// 경로의 오류.
Result<ObjectHandle> ReadInputCurveAsset(ObjectRegistry& registry,
                                         const ObjectAccessContext& access, ObjectHandle object,
                                         PropertyPath slot) noexcept;

// 커브 필드 curve에 바로 적힌 키의 수다.
Result<usize> InputCurveKeyCount(ObjectRegistry& registry, const ObjectAccessContext& access,
                                 ObjectHandle object, PropertyPath curve) noexcept;

// 아래 둘은 EditFields의 apply 안에서 부르고, 바뀌었는지를 돌려준다.

// slot이 curve를 가리키게 한다(null이면 비운다). 목록에 없는 에셋은 더한다. 쓰지 않게 된 원소는
// 남는다(RemoveUnusedInputCurves가 뺀다).
Result<bool> WriteInputCurveAsset(ObjectRegistry& registry, const ObjectAccessContext& access,
                                  ObjectHandle object, PropertyPath slot,
                                  ObjectHandle curve) noexcept;
// 아무 slot도 쓰지 않는 원소를 빼고 남은 번호를 당긴다.
Result<bool> RemoveUnusedInputCurves(ObjectRegistry& registry, const ObjectAccessContext& access,
                                     ObjectHandle object) noexcept;

// RemoveUnusedInputCurves가 뺄 것이 있는지다. 아무것도 바꾸지 않는다.
Result<bool> HasUnusedInputCurves(ObjectRegistry& registry, const ObjectAccessContext& access,
                                  ObjectHandle object) noexcept;

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
