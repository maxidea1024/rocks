#include "MaterialCookLog.h"

#include <Core/Algorithms.h>
#include <Material/MaterialInstance.generated.h>
#include <Material/MaterialInstance.h>
#include <Material/MaterialStaticVariantRule.h>
#include <MaterialCook/MaterialUsageDerivation.h>
#include <MaterialSchema/VertexInputUsage.h>

// 머티리얼 사용 대상 유도다(Docs/Design/MaterialSystem 12.8절 MS3g).
namespace rocks {
namespace {

// out에 없는 이름이면 더한다(정렬은 유도 끝에 한 번).
Result<void> UsageDerivationAddName(Array<String>& out, StringView value) noexcept {
    for (const String& name : out) {
        if (name.View() == value) {
            return Result<void>::Success();
        }
    }

    String name(out.GetAllocator());
    if (auto assigned = name.TryAssign(value); !assigned) {
        return assigned;
    }

    return out.TryPushBack(Move(name));
}

} // namespace

Result<void> DeriveMaterialVertexInputs(const AssetIndex& index, AssetId material,
                                        Array<String>& out) noexcept {
    out.Clear();
    Allocator& allocator = out.GetAllocator();
    const TypeId instanceType = GeneratedType<MaterialInstance>::Id();
    const uint32 hard = DependencyKindBit(PackageDependencyKind::Hard);
    Array<AssetId> pending(allocator);
    Array<AssetId> visited(allocator);
    if (auto pushed = pending.TryPushBack(material); !pushed) {
        return pushed;
    }

    while (!pending.IsEmpty()) {
        auto popped = pending.TryPopBack();
        if (!popped) {
            return Result<void>::Failure(popped.Error());
        }

        const AssetId current = popped.Value();
        bool seen = false;
        for (const AssetId& earlier : visited) {
            seen = seen || earlier == current;
        }

        if (seen) {
            continue;
        }

        if (auto pushed = visited.TryPushBack(current); !pushed) {
            return pushed;
        }

        Array<const AssetIndexEntry*> referencers(allocator);
        if (auto listed = index.Referencers(current, hard, referencers); !listed) {
            return listed;
        }

        for (const AssetIndexEntry* referencer : referencers) {
            if (referencer->type == instanceType) {
                // static 변형은 자기 셰이더 집합이라 그 아래 사용 대상은 변형이 유도한다(12.10절
                // MS7c — 색인 태그).
                bool variant = false;
                for (const PackageTag& tag : referencer->tags) {
                    variant = variant || (tag.key.View() == MaterialStaticVariantTagKey &&
                                          tag.value.View() == MaterialStaticVariantTagValue);
                }

                if (variant) {
                    continue;
                }

                if (auto pushed = pending.TryPushBack(referencer->id); !pushed) {
                    return pushed;
                }

                continue;
            }

            for (const PackageTag& tag : referencer->tags) {
                if (!(tag.key.View() == material::VertexInputTypeTagKey) || tag.value.IsEmpty()) {
                    continue;
                }

                if (auto added = UsageDerivationAddName(out, tag.value.View()); !added) {
                    return added;
                }
            }
        }
    }

    algo::Sort(out.View(), [](const String& left, const String& right) noexcept {
        return StringView::CompareBytes(left.View(), right.View()) < 0;
    });
    return Result<void>::Success();
}

} // namespace rocks
