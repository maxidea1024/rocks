#include <Core/Containers/Array.h>
#include <Core/Text/StringBuilder.h>
#include <Object/ObjectRegistry.h>
#include <Object/ObjectRefs.h>
#include <UiInventorySample/InventoryItemViewModel.generated.h>
#include <UiInventorySample/InventoryViewModel.generated.h>
#include <UiInventorySample/InventoryViewModel.h>

namespace rocks::inventory_sample {

namespace {

// Populate가 돌려 쓰는 아이콘 색이다(빨강·초록·파랑·노랑·보라 — 종류를 색으로 구분한다).
constexpr LinearColor InventoryIconColors[InventoryViewModel::IconColorCount] = {
    LinearColor(0.85f, 0.25f, 0.22f), LinearColor(0.30f, 0.72f, 0.35f),
    LinearColor(0.25f, 0.48f, 0.90f), LinearColor(0.92f, 0.78f, 0.25f),
    LinearColor(0.62f, 0.38f, 0.85f)};
// 항목 이름 `Item {n}`의 칸 크기다(uint32 십진 10자리 + 앞글자).
constexpr usize InventoryItemNameBytes = 32;

// 새 항목을 만들어 번호 index의 값을 넣는다(keep이 GC에서 지킨다).
Result<ObjectHandle> NewInventoryItem(ObjectRegistry& objects, const ObjectAccessContext& access,
                                      uint32 index, Array<RootRef<Object>>& keep) noexcept {
    auto made = objects.NewObject<Object>(access, GeneratedType<InventoryItemViewModel>::Id());
    if (!made) {
        return Result<ObjectHandle>::Failure(made.Error());
    }

    const ObjectHandle handle = made.Value().Handle();
    if (auto kept = keep.TryPushBack(Move(made.Value())); !kept) {
        return Result<ObjectHandle>::Failure(kept.Error());
    }

    char text[InventoryItemNameBytes] = {};
    FixedStringBuilder name{Span<char>(text)};
    if (!name.TryAppendFormat("Item {}", index)) {
        return Result<ObjectHandle>::Failure(ErrorCode::OutOfMemory);
    }

    auto item = objects.ResolveForWrite<InventoryItemViewModel>(access, handle);
    if (!item) {
        return Result<ObjectHandle>::Failure(item.Error());
    }

    InventoryItemViewModel& value = *item.Value().Get().Value();
    const int32 quantity = static_cast<int32>(index % InventoryViewModel::QuantityCycle) + 1;
    if (auto named = value.SetName(Text::FromValue(name.View())); !named) {
        return Result<ObjectHandle>::Failure(named.Error());
    }

    if (auto counted = value.SetQuantity(quantity); !counted) {
        return Result<ObjectHandle>::Failure(counted.Error());
    }

    if (auto colored = value.SetIconColor(InventoryViewModel::IconColor(index)); !colored) {
        return Result<ObjectHandle>::Failure(colored.Error());
    }

    return Result<ObjectHandle>::Success(handle);
}

} // namespace

InventoryViewModel::InventoryViewModel(Allocator& allocator) noexcept : items_(allocator) {
}

Result<void> InventoryViewModel::Populate(ObjectRegistry& objects,
                                          const ObjectAccessContext& access, ObjectHandle inventory,
                                          uint32 count) noexcept {
    Allocator& allocator = objects.ObjectAllocator();
    Array<RootRef<Object>> keep(allocator);
    Array<ObjectHandle> next(allocator);
    if (auto reserved = keep.TryReserve(count); !reserved) {
        return reserved;
    }

    if (auto reserved = next.TryReserve(count); !reserved) {
        return reserved;
    }

    for (uint32 index = 0; index < count; ++index) {
        auto made = NewInventoryItem(objects, access, index, keep);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        if (auto pushed = next.TryPushBack(made.Value()); !pushed) {
            return pushed;
        }
    }

    {
        auto owner = objects.ResolveForWrite<InventoryViewModel>(access, inventory);
        if (!owner) {
            return Result<void>::Failure(owner.Error());
        }

        InventoryViewModel& model = *owner.Value().Get().Value();
        if (auto assigned = objects.AssignReferences(access, inventory, model.items_, next.View());
            !assigned) {
            return assigned;
        }
    }

    const Guid items = GeneratedType<InventoryViewModel>::NotifyId<&InventoryViewModel::items_>();
    return objects.Notify(access, inventory, NotifyTarget{items});
}

LinearColor InventoryViewModel::IconColor(uint32 index) noexcept {
    return InventoryIconColors[index % IconColorCount];
}

Span<const ObjectHandle> InventoryViewModel::Items() const noexcept {
    return items_.View();
}

} // namespace rocks::inventory_sample
