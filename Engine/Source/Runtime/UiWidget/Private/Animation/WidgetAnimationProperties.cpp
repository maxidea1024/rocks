#include "WidgetAnimationProperties.h"
#include <UiWidget/Controls/ButtonWidget.generated.h>
#include <UiWidget/Controls/ImageWidget.generated.h>
#include <UiWidget/Core/AlignedWidgetSlot.generated.h>
#include <UiWidget/Layout/BorderWidget.generated.h>
#include <UiWidget/Layout/GridWidgetSlot.generated.h>
#include <UiWidget/Text/TextLabelWidget.generated.h>

namespace rocks::ui {

namespace {

Vec4 AnimationColorValue(LinearColor color) noexcept {
    return {color.r, color.g, color.b, color.a};
}

LinearColor AnimationColorOf(Vec4 value) noexcept {
    return {value.x, value.y, value.z, value.w};
}

// Owner를 읽기로 빌려 get의 값을 돌려준다.
template <class Owner, class Get>
Result<Vec4> ReadAnimationProperty(ObjectRegistry& objects, ObjectHandle owner, Get get) noexcept {
    const auto access = objects.OwnerAccess();
    auto borrowed = objects.Resolve<Owner>(access, owner);
    if (!borrowed) {
        return Result<Vec4>::Failure(borrowed.Error());
    }

    return Result<Vec4>::Success(get(*borrowed.Value().Get().Value()));
}

// Owner를 쓰기로 빌려 set을 부른다.
template <class Owner, class Set>
Result<void> WriteAnimationProperty(ObjectRegistry& objects, ObjectHandle owner, Set set) noexcept {
    const auto access = objects.OwnerAccess();
    auto borrowed = objects.ResolveForWrite<Owner>(access, owner);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    return set(*borrowed.Value().Get().Value());
}

struct AnimationPropertyEntry {
    TypeId type;
    bool slot;
    StringView name;
    WidgetAnimationProperty property;
};

// 테이블 이름이다(UE 속성 이름 — slot Padding, Button·Border Padding, ColorAndOpacity·BrushColor
// → tint).
constexpr StringView AnimationPaddingName = "padding";
constexpr StringView AnimationTintName = "tint";

} // namespace

Result<WidgetAnimationProperty> FindWidgetAnimationProperty(const TypeLease& owner, bool slot,
                                                            StringView name) noexcept {
    using Kind = WidgetAnimationPropertyKind;
    static const AnimationPropertyEntry entries[] = {
        {GeneratedType<AlignedWidgetSlot>::Id(),
         true,
         AnimationPaddingName,
         {Kind::Margin,
          [](ObjectRegistry& objects, ObjectHandle handle) noexcept {
              return ReadAnimationProperty<AlignedWidgetSlot>(
                  objects, handle,
                  [](const AlignedWidgetSlot& value) noexcept { return value.Layout().padding; });
          },
          [](ObjectRegistry& objects, ObjectHandle handle, Vec4 value) noexcept {
              return WriteAnimationProperty<AlignedWidgetSlot>(
                  objects, handle, [&objects, value](AlignedWidgetSlot& target) noexcept {
                      return target.SetPadding(objects, value);
                  });
          }}},
        {GeneratedType<GridWidgetSlot>::Id(),
         true,
         AnimationPaddingName,
         {Kind::Margin,
          [](ObjectRegistry& objects, ObjectHandle handle) noexcept {
              return ReadAnimationProperty<GridWidgetSlot>(
                  objects, handle,
                  [](const GridWidgetSlot& value) noexcept { return value.Layout().padding; });
          },
          [](ObjectRegistry& objects, ObjectHandle handle, Vec4 value) noexcept {
              return WriteAnimationProperty<GridWidgetSlot>(
                  objects, handle, [&objects, value](GridWidgetSlot& target) noexcept {
                      return target.SetPadding(objects, value);
                  });
          }}},
        {GeneratedType<ButtonWidget>::Id(),
         false,
         AnimationPaddingName,
         {Kind::Margin,
          [](ObjectRegistry& objects, ObjectHandle handle) noexcept {
              return ReadAnimationProperty<ButtonWidget>(
                  objects, handle,
                  [](const ButtonWidget& value) noexcept { return value.Padding(); });
          },
          [](ObjectRegistry& objects, ObjectHandle handle, Vec4 value) noexcept {
              return WriteAnimationProperty<ButtonWidget>(
                  objects, handle,
                  [value](ButtonWidget& target) noexcept { return target.SetPadding(value); });
          }}},
        {GeneratedType<BorderWidget>::Id(),
         false,
         AnimationPaddingName,
         {Kind::Margin,
          [](ObjectRegistry& objects, ObjectHandle handle) noexcept {
              return ReadAnimationProperty<BorderWidget>(
                  objects, handle,
                  [](const BorderWidget& value) noexcept { return value.Padding(); });
          },
          [](ObjectRegistry& objects, ObjectHandle handle, Vec4 value) noexcept {
              return WriteAnimationProperty<BorderWidget>(
                  objects, handle,
                  [value](BorderWidget& target) noexcept { return target.SetPadding(value); });
          }}},
        {GeneratedType<BorderWidget>::Id(),
         false,
         AnimationTintName,
         {Kind::Color,
          [](ObjectRegistry& objects, ObjectHandle handle) noexcept {
              return ReadAnimationProperty<BorderWidget>(
                  objects, handle, [](const BorderWidget& value) noexcept {
                      return AnimationColorValue(value.Tint());
                  });
          },
          [](ObjectRegistry& objects, ObjectHandle handle, Vec4 value) noexcept {
              return WriteAnimationProperty<BorderWidget>(
                  objects, handle, [value](BorderWidget& target) noexcept {
                      return target.SetTint(AnimationColorOf(value));
                  });
          }}},
        {GeneratedType<ImageWidget>::Id(),
         false,
         AnimationTintName,
         {Kind::Color,
          [](ObjectRegistry& objects, ObjectHandle handle) noexcept {
              return ReadAnimationProperty<ImageWidget>(
                  objects, handle, [](const ImageWidget& value) noexcept {
                      return AnimationColorValue(value.Tint());
                  });
          },
          [](ObjectRegistry& objects, ObjectHandle handle, Vec4 value) noexcept {
              return WriteAnimationProperty<ImageWidget>(
                  objects, handle, [value](ImageWidget& target) noexcept {
                      return target.SetTint(AnimationColorOf(value));
                  });
          }}},
        {GeneratedType<TextLabelWidget>::Id(),
         false,
         AnimationTintName,
         {Kind::Color,
          [](ObjectRegistry& objects, ObjectHandle handle) noexcept {
              return ReadAnimationProperty<TextLabelWidget>(
                  objects, handle, [](const TextLabelWidget& value) noexcept {
                      return AnimationColorValue(value.Tint());
                  });
          },
          [](ObjectRegistry& objects, ObjectHandle handle, Vec4 value) noexcept {
              return WriteAnimationProperty<TextLabelWidget>(
                  objects, handle, [value](TextLabelWidget& target) noexcept {
                      return target.SetTint(AnimationColorOf(value));
                  });
          }}},
    };
    for (const auto& entry : entries) {
        if (entry.slot == slot && entry.name == name && owner.IsA(entry.type)) {
            return Result<WidgetAnimationProperty>::Success(entry.property);
        }
    }

    return Result<WidgetAnimationProperty>::Failure(ErrorCode::NotFound);
}

} // namespace rocks::ui
