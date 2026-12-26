#include "MaterialCookLog.h"

#include <Core/Algorithms.h>
#include <Core/Text/NamePool.h>
#include <Material/Material.h>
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

// 참조자의 TerrainMaterial 태그 값이 지금 따라가는 머티리얼·instance를 가리키는가다(12.8절 TNR4a).
// 읽지 못하는 값(빈 값 포함)과 null id는 태그를 내는 지형 코드의 결함이라 건너뛰지 않는다 — 영어
// Log Error와 InvalidArgument.
Result<bool> UsageDerivationTerrainTagMatches(const AssetIndexEntry& referencer,
                                              const PackageTag& tag, AssetId current) noexcept {
    auto parsed = AssetId::TryParse(tag.value.View());
    if (!parsed || parsed.Value().IsNull()) {
        Log::Error(LogMaterialCook,
                   "Package {Referencer} has a {Key} tag whose value '{Value}' is not an asset id",
                   referencer.id, material::TerrainMaterialTagKey, tag.value.View());
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<bool>::Success(parsed.Value() == current);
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
    // 미리보기 사본은 아무도 가리키지 않는다. 원본을 쓰는 것들이 이 머티리얼의 용도다. 원본의
    // 타입이 다르면(함수를 보이는 머티리얼 — MaterialEditor 15.6절) 원본을 쓰는 것들은 이
    // 머티리얼을 그리지 않으므로 보지 않는다.
    auto entry = index.FindById(material);
    AssetId start = material;
    if (entry && !entry.Value()->copyOf.IsNull()) {
        auto original = index.FindById(entry.Value()->copyOf);
        start = original && original.Value()->type != entry.Value()->type ? material
                                                                          : entry.Value()->copyOf;
    }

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

            for (const PackageTag& tag : referencer->tags) {
                // 지형 태그는 값이 가리키는 머티리얼 하나에만 붙는다(12.8절 TNR4a).
                if (!(tag.key.View() == material::TerrainMaterialTagKey)) {
                    continue;
                }

                auto matched = UsageDerivationTerrainTagMatches(*referencer, tag, current);
                if (!matched) {
                    // 실패면 정렬 전 중간 목록을 남기지 않는다.
                    out.Clear();
                    return Result<void>::Failure(matched.Error());
                }

                if (!matched.Value()) {
                    continue;
                }

                if (auto added = UsageDerivationAddName(out, material::TerrainVertexInputName);
                    !added) {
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

Result<void> AddVertexInputOnce(Array<shader::VertexInputTypeId>& inputs,
                                shader::VertexInputTypeId id) noexcept {
    return inputs.Contains(id) ? Result<void>::Success() : inputs.TryPushBack(id);
}

Result<void> CollectMaterialVertexInputs(NamePool& names, const Material& material,
                                         const AssetIndex* index, AssetId asset,
                                         Array<shader::VertexInputTypeId>& out,
                                         Array<shader::VertexInputTypeId>* derived) noexcept {
    out.Clear();
    if (derived != nullptr) {
        derived->Clear();
    }

    for (const Name& input : material.usage.vertexInputs) {
        auto lease = names.Acquire(input);
        if (!lease) {
            return Result<void>::Failure(lease.Error());
        }

        if (auto added = out.TryPushBack(shader::ShaderTypeNameHash(lease.Value().View()));
            !added) {
            return added;
        }
    }

    if (index == nullptr) {
        return Result<void>::Success();
    }

    Array<String> found(out.GetAllocator());
    if (auto listed = DeriveMaterialVertexInputs(*index, asset, found); !listed) {
        return listed;
    }

    for (const String& name : found) {
        const shader::VertexInputTypeId id = shader::ShaderTypeNameHash(name.View());
        if (auto added = AddVertexInputOnce(out, id); !added) {
            return added;
        }

        if (derived != nullptr) {
            if (auto added = derived->TryPushBack(id); !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> AddImpliedVertexInputs(Array<shader::VertexInputTypeId>& inputs,
                                    bool polyte) noexcept {
    const shader::VertexInputTypeId staticMesh =
        shader::ShaderTypeNameHash(material::StaticMeshVertexInputName);
    constexpr StringView Names[] = {
        material::SkinnedMeshVertexInputName,      material::SkinnedMeshMorphVertexInputName,
        material::SkinnedMeshClothVertexInputName, material::PlumeSpriteVertexInputName,
        material::PlumeRibbonVertexInputName,      material::PlumeMeshVertexInputName};
    for (const StringView name : Names) {
        if (!inputs.Contains(shader::ShaderTypeNameHash(name))) {
            continue;
        }

        if (auto added = AddVertexInputOnce(inputs, staticMesh); !added) {
            return added;
        }

        break;
    }

    return polyte && inputs.Contains(staticMesh)
               ? AddVertexInputOnce(inputs,
                                    shader::ShaderTypeNameHash(material::PolyteVertexInputName))
               : Result<void>::Success();
}

} // namespace rocks
