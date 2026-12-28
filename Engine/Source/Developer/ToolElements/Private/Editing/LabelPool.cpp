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
        const Vec2 size = placed.label->ComputeDesiredSize(1);
        const Vec2 at{placed.at.x - placed.pivot.x * size.x, placed.at.y - placed.pivot.y * size.y};
        if (auto arranged =
                placed.label->Arrange(geometry.MakeChild(size, {1, 0, 0, 1, at.x, at.y}, {}, {}));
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
