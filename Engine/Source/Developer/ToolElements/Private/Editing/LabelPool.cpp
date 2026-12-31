#include <Core/Math/MathUtility.h>
#include <ToolElements/Editing/LabelPool.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::ui {

LabelPool::LabelPool(Allocator& allocator) noexcept : allocator_(allocator), labels_(allocator) {
}

LabelPool::~LabelPool() noexcept = default;

void LabelPool::Begin() noexcept {
    used_ = 0;
}

Result<void> LabelPool::Add(TextShaper& shaper, StringView text, float fontSize, ColorRef color,
                            Vec2 at, Vec2 pivot) noexcept {
    if (used_ == labels_.Size()) {
        auto made = SharedPtr<TextLabel>::TryMake(allocator_, allocator_);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        if (auto added = labels_.TryPushBack({made.Value()}); !added) {
            return added;
        }
    }

    Placed& placed = labels_[used_];
    placed.at = at;
    placed.pivot = pivot;
    placed.label->SetColor(color);
    auto shaped = placed.label->ShapeValue(shaper, text, fontSize);
    if (shaped) {
        ++used_;
    }

    return shaped;
}

Result<void> LabelPool::AddIfClear(usize count, float right, TextShaper& shaper, StringView text,
                                   float fontSize, ColorRef color, Vec2 at, Vec2 pivot) noexcept {
    const usize before = math::Min(count, used_);
    if (auto added = Add(shaper, text, fontSize, color, at, pivot); !added) {
        return added;
    }

    const Box2<float> box = BoxAt(used_ - 1);
    if (box.max.x > right) {
        --used_;
        return Result<void>::Success();
    }

    for (usize i = 0; i < before; ++i) {
        const Box2<float> other = BoxAt(i);
        if (box.min.x < other.max.x && other.min.x < box.max.x && box.min.y < other.max.y &&
            other.min.y < box.max.y) {
            --used_;
            break;
        }
    }

    return Result<void>::Success();
}

Box2<float> LabelPool::BoxAt(usize index) const noexcept {
    const Placed& placed = labels_[index];
    const Vec2 size = SizeAt(index);
    const Vec2 min{placed.at.x - placed.pivot.x * size.x, placed.at.y - placed.pivot.y * size.y};
    return {min, min + size};
}

void LabelPool::End() noexcept {
    while (labels_.Size() > used_) {
        (void)labels_.TryRemoveAt(labels_.Size() - 1);
    }
}

usize LabelPool::Count() const noexcept {
    return used_;
}

StringView LabelPool::TextAt(usize index) const noexcept {
    return labels_[index].label->GetText();
}

Vec2 LabelPool::SizeAt(usize index) const noexcept {
    return labels_[index].label->ComputeDesiredSize(1);
}

void LabelPool::MoveTo(usize index, Vec2 at, Vec2 pivot) noexcept {
    labels_[index].at = at;
    labels_[index].pivot = pivot;
}

Result<void> LabelPool::Arrange(const Geometry& geometry) noexcept {
    for (usize i = 0; i < used_; ++i) {
        const Placed& placed = labels_[i];
        const Vec2 at = BoxAt(i).min;
        if (auto arranged = placed.label->Arrange(
                geometry.MakeChild(SizeAt(i), {1, 0, 0, 1, at.x, at.y}, {}, {}));
            !arranged) {
            return arranged;
        }
    }

    return Result<void>::Success();
}

Result<void> LabelPool::Paint(PaintList& list, int32 layer) const noexcept {
    for (usize i = 0; i < used_; ++i) {
        if (auto painted = PaintOne(list, i, layer); !painted) {
            return painted;
        }
    }

    return Result<void>::Success();
}

Result<void> LabelPool::PaintOne(PaintList& list, usize index, int32 layer) const noexcept {
    return labels_[index].label->OnPaint(list, layer);
}

} // namespace rocks::ui
