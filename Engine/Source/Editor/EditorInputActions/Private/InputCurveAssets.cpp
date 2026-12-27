#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "CurveSlotPlan.h"
#include "InputCurveAssets.h"
#include "InputCurveSlots.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <CurveAssets/CurveAssetConstants.h>
#include <CurveAssets/FloatCurveAsset.generated.h>
#include <CurveAssets/FloatCurveAsset.h>
#include <Curves/TangentCurve.generated.h>
#include <Curves/TangentCurve.h>
#include <InputActions/Haptics/HapticChannel.generated.h>
#include <InputActions/Haptics/HapticChannel.h>
#include <InputActions/Haptics/HapticEffectAsset.generated.h>
#include <InputActions/Haptics/HapticEffectAsset.h>
#include <InputActions/InputAction.generated.h>
#include <InputActions/InputAction.h>
#include <InputActions/InputContext.generated.h>
#include <InputActions/InputContext.h>
#include <InputActions/InputModifier.generated.h>
#include <InputActions/InputModifier.h>
#include <Object/NativeClass.h>
#include <Object/PropertyPath.h>

namespace rocks::editor {

namespace {

// 커브 필드와 그 slot 필드의 이름이다.
struct CurveSlotName {
    const TypeSchema& (*schema)() noexcept;
    StringView curve;
    StringView slot;
};

constexpr CurveSlotName CurveSlotNames[] = {
    {&GeneratedType<input::InputModifier>::Schema, "responseX", "responseXAsset"},
    {&GeneratedType<input::InputModifier>::Schema, "responseY", "responseYAsset"},
    {&GeneratedType<input::InputModifier>::Schema, "responseZ", "responseZAsset"},
    {&GeneratedType<input::HapticChannel>::Schema, "curve", "curveAsset"},
};

Guid FieldIdOf(const TypeSchema& schema, StringView name) noexcept {
    for (const FieldSchema& field : schema.fields) {
        if (StringView(field.name.Data(), field.name.Size()) == name) {
            return field.id;
        }
    }

    return {};
}

input::InputActionSettings& DataOf(input::InputAction& action) noexcept {
    return action.settings;
}

input::InputContextData& DataOf(input::InputContext& context) noexcept {
    return context.data;
}

input::HapticEffect& DataOf(input::HapticEffectAsset& effect) noexcept {
    return effect.effect;
}

// 빌리는 까닭이다.
enum class CurveAccess : uint8 {
    Read,
    Write
};

template <class T, class Value, CurveAccess Access, class Visit>
Result<Value> VisitAs(ObjectRegistry& registry, const ObjectAccessContext& access,
                      ObjectHandle object, const Visit& visit) noexcept {
    auto borrowed = [&]() noexcept {
        if constexpr (Access == CurveAccess::Write) {
            return registry.ResolveForWrite<T>(access, object);
        } else {
            return registry.Resolve<T>(access, object);
        }
    }();
    auto asset = borrowed ? borrowed.Value().Get() : Result<T*>::Failure(borrowed.Error());
    return asset ? visit(*asset.Value()) : Result<Value>::Failure(asset.Error());
}

// object를 그 타입으로 빌려 visit(asset)을 부른다. 빌린 동안에는 경로 쓰기를 하지 않는다.
template <class Value, CurveAccess Access, class Visit>
Result<Value> VisitCurveOwner(ObjectRegistry& registry, const ObjectAccessContext& access,
                              ObjectHandle object, const Visit& visit) noexcept {
    auto type = registry.AcquireType(access, object);
    if (!type) {
        return Result<Value>::Failure(type.Error());
    }

    if (type.Value().IsA(ObjectTypeIdOf<input::InputAction>())) {
        return VisitAs<input::InputAction, Value, Access>(registry, access, object, visit);
    }

    if (type.Value().IsA(ObjectTypeIdOf<input::InputContext>())) {
        return VisitAs<input::InputContext, Value, Access>(registry, access, object, visit);
    }

    return type.Value().IsA(ObjectTypeIdOf<input::HapticEffectAsset>())
               ? VisitAs<input::HapticEffectAsset, Value, Access>(registry, access, object, visit)
               : Result<Value>::Failure(ErrorCode::TypeMismatch);
}

template <class T>
Result<void> PlanCurves(T& asset, CurveSlotPlan& plan) noexcept {
    SystemAllocator scratch;
    Array<uint32> slots(scratch);
    auto collected = TryCollectCurveSlots(DataOf(asset), slots);
    return collected ? plan.TryBuild(slots.View(), asset.curveAssets.Size()) : Move(collected);
}

Result<uint32> ReadSlot(ObjectRegistry& registry, const ObjectAccessContext& access,
                        ObjectHandle object, PropertyPath slot) noexcept {
    SystemAllocator scratch;
    FieldValue value(scratch);
    auto read = PathRead(registry, access, object, slot, value);
    if (!read) {
        return Result<uint32>::Failure(read.Error());
    }

    return value.kind == ValueKind::UInt32
               ? Result<uint32>::Success(static_cast<uint32>(value.unsignedInteger))
               : Result<uint32>::Failure(ErrorCode::TypeMismatch);
}

} // namespace

Result<InputCurveSlotPath> InputCurveSlotOf(PropertyPath curve) noexcept {
    using Found = Result<InputCurveSlotPath>;
    const usize count = curve.steps.Size();
    // 키로 찾는 단계는 입력 데이터에 없다.
    if (count == 0 || count > MaxPropertyPathSteps || !curve.keys.IsEmpty()) {
        return Found::Failure(ErrorCode::InvalidArgument);
    }

    for (const CurveSlotName& name : CurveSlotNames) {
        const TypeSchema& schema = name.schema();
        if (FieldIdOf(schema, name.curve) != curve.steps[count - 1].fieldId) {
            continue;
        }

        InputCurveSlotPath slot;
        slot.count = static_cast<uint32>(count);
        for (usize index = 0; index < count; ++index) {
            slot.steps[index] = curve.steps[index];
        }

        slot.steps[count - 1] = PathStep{.fieldId = FieldIdOf(schema, name.slot)};
        return Found::Success(slot);
    }

    return Found::Failure(ErrorCode::InvalidArgument);
}

Result<InputCurveFields> InputCurveFieldsOf(ObjectRegistry& registry,
                                            const ObjectAccessContext& access,
                                            ObjectHandle object) noexcept {
    using Fields = Result<InputCurveFields>;
    auto type = registry.AcquireType(access, object);
    if (!type) {
        return Fields::Failure(type.Error());
    }

    const auto make = [](const TypeSchema& schema, StringView data) noexcept {
        return Fields::Success(
            InputCurveFields{{FieldIdOf(schema, data), FieldIdOf(schema, "curveAssets")}});
    };
    if (type.Value().IsA(ObjectTypeIdOf<input::InputAction>())) {
        return make(GeneratedType<input::InputAction>::Schema(), "settings");
    }

    if (type.Value().IsA(ObjectTypeIdOf<input::InputContext>())) {
        return make(GeneratedType<input::InputContext>::Schema(), "data");
    }

    return type.Value().IsA(ObjectTypeIdOf<input::HapticEffectAsset>())
               ? make(GeneratedType<input::HapticEffectAsset>::Schema(), "effect")
               : Fields::Failure(ErrorCode::TypeMismatch);
}

Result<ObjectHandle> ReadInputCurveAsset(ObjectRegistry& registry,
                                         const ObjectAccessContext& access, ObjectHandle object,
                                         PropertyPath slot) noexcept {
    using Curve = Result<ObjectHandle>;
    const Result<uint32> number = ReadSlot(registry, access, object, slot);
    if (!number) {
        return Curve::Failure(number.Error());
    }

    return VisitCurveOwner<ObjectHandle, CurveAccess::Read>(
        registry, access, object, [&number](const auto& asset) noexcept {
            if (number.Value() == NoCurveAssetSlot) {
                return Curve::Success(ObjectHandle{});
            }

            return number.Value() < asset.curveAssets.Size()
                       ? Curve::Success(asset.curveAssets[number.Value()])
                       : Curve::Failure(ErrorCode::NotFound);
        });
}

Result<usize> InputCurveKeyCount(ObjectRegistry& registry, const ObjectAccessContext& access,
                                 ObjectHandle object, PropertyPath curve) noexcept {
    const usize count = curve.steps.Size();
    if (count >= MaxPropertyPathSteps) {
        return Result<usize>::Failure(ErrorCode::InvalidArgument);
    }

    PathStep steps[MaxPropertyPathSteps];
    for (usize index = 0; index < count; ++index) {
        steps[index] = curve.steps[index];
    }

    // 스키마의 이름은 멤버 이름이다.
    steps[count] = PathStep{.fieldId = FieldIdOf(GeneratedType<TangentCurve>::Schema(), "keys_")};
    return PathCount(registry, access, object,
                     PropertyPath{Span<const PathStep>(steps, count + 1), curve.keys});
}

Result<bool> WriteInputCurveAsset(ObjectRegistry& registry, const ObjectAccessContext& access,
                                  ObjectHandle object, PropertyPath slot,
                                  ObjectHandle curve) noexcept {
    const Result<uint32> before = ReadSlot(registry, access, object, slot);
    if (!before) {
        return Result<bool>::Failure(before.Error());
    }

    auto number =
        curve.IsNull()
            ? Result<uint32>::Success(NoCurveAssetSlot)
            : VisitCurveOwner<uint32, CurveAccess::Write>(
                  registry, access, object, [&](auto& asset) noexcept -> Result<uint32> {
                      for (uint32 index = 0; index < asset.curveAssets.Size(); ++index) {
                          if (asset.curveAssets[index] == curve) {
                              return Result<uint32>::Success(index);
                          }
                      }

                      auto added = registry.AddReference(access, object, asset.curveAssets, curve);
                      return added ? Result<uint32>::Success(
                                         static_cast<uint32>(asset.curveAssets.Size() - 1))
                                   : Result<uint32>::Failure(added.Error());
                  });
    if (!number) {
        return Result<bool>::Failure(number.Error());
    }

    if (number.Value() == before.Value()) {
        return Result<bool>::Success(false);
    }

    SystemAllocator scratch;
    FieldValue value(scratch);
    value.kind = ValueKind::UInt32;
    value.unsignedInteger = number.Value();
    auto written = PathWrite(registry, access, object, slot, value);
    return written ? Result<bool>::Success(true) : Result<bool>::Failure(written.Error());
}

Result<bool> RemoveUnusedInputCurves(ObjectRegistry& registry, const ObjectAccessContext& access,
                                     ObjectHandle object) noexcept {
    return VisitCurveOwner<bool, CurveAccess::Write>(
        registry, access, object, [&](auto& asset) noexcept -> Result<bool> {
            SystemAllocator scratch;
            CurveSlotPlan plan(scratch);
            if (auto planned = PlanCurves(asset, plan); !planned) {
                return Result<bool>::Failure(planned.Error());
            }

            // 뒤에서부터 빼면 앞의 번호가 그대로다.
            usize kept = plan.Kept().Size();
            for (usize index = asset.curveAssets.Size(); index > 0; --index) {
                if (kept > 0 && plan.Kept()[kept - 1] == index - 1) {
                    --kept;
                    continue;
                }

                auto removed =
                    registry.RemoveReferenceAt(access, object, asset.curveAssets, index - 1);
                if (!removed) {
                    return Result<bool>::Failure(removed.Error());
                }
            }

            MoveCurveSlots(DataOf(asset), plan);
            return Result<bool>::Success(plan.Changes());
        });
}

Result<bool> HasUnusedInputCurves(ObjectRegistry& registry, const ObjectAccessContext& access,
                                  ObjectHandle object) noexcept {
    return VisitCurveOwner<bool, CurveAccess::Read>(
        registry, access, object, [](auto& asset) noexcept -> Result<bool> {
            if (asset.curveAssets.Size() == 0) {
                return Result<bool>::Success(false);
            }

            SystemAllocator scratch;
            CurveSlotPlan plan(scratch);
            auto planned = PlanCurves(asset, plan);
            return planned ? Result<bool>::Success(plan.Changes())
                           : Result<bool>::Failure(planned.Error());
        });
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
