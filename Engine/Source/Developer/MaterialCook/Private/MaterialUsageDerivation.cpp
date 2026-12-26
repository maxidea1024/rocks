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

// entry의 VertexInputType 태그 값을 out에 더한다.
Result<void> UsageDerivationAddInputTags(const AssetIndexEntry& entry,
                                         Array<String>& out) noexcept {
    for (const PackageTag& tag : entry.tags) {
        if (!(tag.key.View() == material::VertexInputTypeTagKey) || tag.value.IsEmpty()) {
            continue;
        }

        if (auto added = UsageDerivationAddName(out, tag.value.View()); !added) {
            return added;
        }
    }

    return Result<void>::Success();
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
    // 미리보기 사본은 아무도 가리키지 않는다. 원본을 쓰는 것들이 이 머티리얼의 용도다.
    auto entry = index.FindById(material);
    const AssetId start =
        entry && !entry.Value()->copyOf.IsNull() ? entry.Value()->copyOf : material;
    if (auto pushed = pending.TryPushBack(start); !pushed) {
        return pushed;
    }

    // 사본을 보이는 메시도 이 머티리얼을 쓴다(색인에 없거나 id가 겹친 메시는 화면에도 보이지
    // 않으므로 더할 것이 없다).
    if (entry && !entry.Value()->copyUse.shownOn.IsNull()) {
        if (auto shown = index.FindById(entry.Value()->copyUse.shownOn)) {
            if (auto added = UsageDerivationAddInputTags(*shown.Value(), out); !added) {
                return added;
            }
        }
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

            if (auto added = UsageDerivationAddInputTags(*referencer, out); !added) {
                return added;
            }
        }
    }

    algo::Sort(out.View(), [](const String& left, const String& right) noexcept {
        return StringView::CompareBytes(left.View(), right.View()) < 0;
    });
    return Result<void>::Success();
}

} // namespace rocks
