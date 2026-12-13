#include <Core/Algorithms.h>
#include <Material/MaterialInstance.generated.h>
#include <Material/MaterialInstance.h>
#include <Material/MaterialStaticVariantRule.h>
#include <MaterialCook/MaterialUsageDerivation.h>
#include <MaterialSchema/VertexInputUsage.h>

// 머티리얼 사용 대상 유도다(Docs/Design/MaterialSystem 12.8절 MS3g).
namespace rocks {

Result<void> DeriveMaterialVertexInputs(const AssetIndex& index, AssetId material,
                                        Array<String>& out) noexcept {
    out.Clear();
    Allocator& allocator = out.GetAllocator();
    const TypeId instanceType = GeneratedType<MaterialInstance>::Id();
    const uint32 hard = DependencyKindBit(PackageDependencyKind::Hard);
    Array<AssetId> pending(allocator);
    Array<AssetId> visited(allocator);
    bool needsStaticInput = false;
    bool hasStaticInput = false;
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

                const StringView input = tag.value.View();
                needsStaticInput = needsStaticInput ||
                                   input == material::SkinnedMeshVertexInputName ||
                                   input == material::SkinnedMeshMorphVertexInputName;
                hasStaticInput = hasStaticInput || input == material::StaticMeshVertexInputName;
                bool known = false;
                for (const String& name : out) {
                    known = known || name.View() == tag.value.View();
                }

                if (known) {
                    continue;
                }

                String name(allocator);
                if (auto assigned = name.TryAssign(tag.value.View()); !assigned) {
                    return assigned;
                }

                if (auto pushed = out.TryPushBack(Move(name)); !pushed) {
                    return pushed;
                }
            }
        }
    }

    // RendererGpu는 스킨 전용 패스를 열기 전에 기본 StaticMesh 패스의 완전성을 검사한다.
    // 쿠킹 키와 실제 셰이더 묶음에 같은 입력이 들어가도록 여기서 함께 유도한다.
    if (needsStaticInput && !hasStaticInput) {
        String base(allocator);
        if (auto assigned = base.TryAssign(material::StaticMeshVertexInputName); !assigned) {
            return assigned;
        }

        if (auto pushed = out.TryPushBack(Move(base)); !pushed) {
            return pushed;
        }
    }

    algo::Sort(out.View(), [](const String& left, const String& right) noexcept {
        return StringView::CompareBytes(left.View(), right.View()) < 0;
    });
    return Result<void>::Success();
}

} // namespace rocks
