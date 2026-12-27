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

// 한 번의 유도가 따라간 머티리얼과 그 인스턴스다.
class UsageDerivationMaterials {
public:
    explicit UsageDerivationMaterials(Span<const AssetId> ids) noexcept : ids_(ids) {
    }

    bool Contains(AssetId id) const noexcept {
        for (const AssetId& own : ids_) {
            if (own == id) {
                return true;
            }
        }

        return false;
    }

    // 이 머티리얼을 쓰는 메시인지다. static 변형 인스턴스도 부모를 Hard로 참조하지만 자기 셰이더를
    // 쓰므로, 메시만 내는 태그로 가린다.
    bool AreUsedByMesh(const AssetIndexEntry& entry) const noexcept {
        bool isMesh = false;
        for (const PackageTag& tag : entry.tags) {
            isMesh = isMesh || tag.key.View() == material::VertexInputTypeTagKey;
        }

        if (!isMesh) {
            return false;
        }

        for (const PackageDependencyEntry& dependency : entry.dependencies) {
            if (dependency.kind == PackageDependencyKind::Hard && Contains(dependency.asset)) {
                return true;
            }
        }

        return false;
    }

    // id가 이 머티리얼이거나 이 머티리얼을 쓰는 메시인지다. 색인에 없는 id는 아니다.
    bool AreDrawnBy(const AssetIndex& index, AssetId id) const noexcept {
        if (Contains(id)) {
            return true;
        }

        const auto found = index.FindById(id);
        return found && AreUsedByMesh(*found.Value());
    }

    // entry(prefab)가 참조하는 것 가운데 이 머티리얼을 그리는 것이 있는지다.
    bool AreDrawnByReferencesOf(const AssetIndex& index,
                                const AssetIndexEntry& entry) const noexcept {
        for (const PackageDependencyEntry& dependency : entry.dependencies) {
            if (dependency.kind == PackageDependencyKind::Hard &&
                AreDrawnBy(index, dependency.asset)) {
                return true;
            }
        }

        return false;
    }

private:
    Span<const AssetId> ids_;
};

// 메시를 놓은 레벨과 prefab이 알린 정점 입력을 더한다(8.4절 개정 179). 메시 에셋은 자기가 어떻게
// 놓일지 모르므로 메시의 태그에는 없다. 색인을 한 번만 훑는다.
Result<void> UsageDerivationAddPlaced(const AssetIndex& index,
                                      const UsageDerivationMaterials& materials,
                                      Array<String>& out) noexcept {
    for (usize at = 0; at < index.Count(); ++at) {
        const AssetIndexEntry& entry = index.At(at);
        for (const PackageTag& tag : entry.tags) {
            if (tag.key.View() == material::MeshVertexInputTypeTagKey && !tag.value.IsEmpty()) {
                if (materials.AreDrawnByReferencesOf(index, entry)) {
                    if (auto added = UsageDerivationAddName(out, tag.value.View()); !added) {
                        return added;
                    }
                }
            } else if (tag.key.View() == material::SplineMeshAssetTagKey) {
                const auto asset = AssetId::TryParse(tag.value.View());
                if (!asset || asset.Value().IsNull()) {
                    Log::Error(LogMaterialCook,
                               "Package {Asset} has a {Key} tag whose value '{Value}' is not an "
                               "asset id",
                               entry.id, tag.key.View(), tag.value.View());
                    return Result<void>::Failure(ErrorCode::InvalidArgument);
                }

                if (materials.AreDrawnBy(index, asset.Value())) {
                    if (auto added =
                            UsageDerivationAddName(out, material::SplineMeshVertexInputName);
                        !added) {
                        return added;
                    }
                }
            }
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
        }
    }

    if (auto added = UsageDerivationAddPlaced(index, UsageDerivationMaterials(visited.View()), out);
        !added) {
        out.Clear();
        return added;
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
        material::PlumeRibbonVertexInputName,      material::PlumeMeshVertexInputName,
        material::SplineMeshVertexInputName};
    for (const StringView name : Names) {
        if (!inputs.Contains(shader::ShaderTypeNameHash(name))) {
            continue;
        }

        if (auto added = AddVertexInputOnce(inputs, staticMesh); !added) {
            return added;
        }

        break;
    }

    const shader::VertexInputTypeId polyteInput =
        shader::ShaderTypeNameHash(material::PolyteVertexInputName);
    if (polyte) {
        return inputs.Contains(staticMesh) ? AddVertexInputOnce(inputs, polyteInput)
                                           : Result<void>::Success();
    }

    for (usize index = 0; index < inputs.Size(); ++index) {
        if (inputs[index] == polyteInput) {
            return inputs.TryRemoveAt(index);
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
