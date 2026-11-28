#include "FbxImportInternal.h"

#include <Core/Algorithms.h>
#include <Core/Containers/HashMap.h>
#include <Core/Hash/Sha256.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringBuilder.h>

namespace rocks::fbx {
namespace {

constexpr StringView LayoutTag = "fbx.DuplicateMaterials";

StringView MaterialName(const ufbx_material* material) noexcept {
    const auto name = material ? NameOf(material->name) : StringView{};
    return name.IsEmpty() || NameTextEquals(name, "None") ? StringView("DefaultMaterial") : name;
}

// 순회 순서가 바뀌어도 동일한 중복 슬롯 집합은 같은 지문이다. 내보내기가 ID를
// 재발급하면 편집된 머티리얼이 다른 섹션에 붙기 전에 재임포트를 중단한다.
Result<void> CheckMaterialLayout(AssetImportContext& ctx, Array<StringView>& duplicates) noexcept {
    StringView previous;
    for (const auto& tag : ctx.PreviousTags()) {
        if (tag.key.View() == LayoutTag) {
            previous = tag.value.View();
            break;
        }
    }

    char hex[Sha256Digest::HexBytes + 1]{};
    StringView current;
    if (!duplicates.IsEmpty()) {
        algo::Sort(duplicates.View(), [](StringView a, StringView b) noexcept {
            return StringView::CompareBytes(a, b) < 0;
        });

        Sha256 hash;
        constexpr uint8 separator = 0;
        for (const auto name : duplicates) {
            hash.Update({reinterpret_cast<const uint8*>(name.Data()), name.ByteCount()});
            hash.Update({&separator, 1});
        }

        hash.Finish().ToHex(hex);
        current = {hex, Sha256Digest::HexBytes};
    }

    if (ctx.IsReimport() && previous != current) {
        return ctx.Fail(AssetDiagnosticCode::UnsupportedSourceLayout, ErrorCode::InvalidArgument);
    }

    return current.IsEmpty() ? Result<void>::Success() : ctx.AddTag(LayoutTag, current);
}

} // namespace

Result<void> PrepareMaterials(AssetImportContext& ctx, const ufbx_scene& scene, Geometry& out,
                              uint32 attribute) noexcept {
    auto& allocator = out.source.GetAllocator();
    auto* pool = ctx.Registry().Names();
    if (!pool) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 마지막 칸은 재질 연결이 없는 면의 기본 슬롯이다. 여러 인스턴스가 참조하는
    // 같은 FBX 재질은 한 번만 이름 충돌 판정에 포함한다.
    if (auto sized = out.materialGroups.TryResize(scene.materials.count + 1); !sized) {
        return sized;
    }

    for (auto& group : out.materialGroups) {
        group = MeshNoIndex;
    }

    Array<const ufbx_material*> used(allocator);
    HashMap<Name, uint32> counts(allocator);
    for (const auto* node : scene.nodes) {
        if (!IsRenderNode(*node)) {
            continue;
        }

        const usize count = node->materials.count ? node->materials.count : 1;
        for (usize slot = 0; slot < count; ++slot) {
            const auto* material = node->materials.count ? node->materials[slot] : nullptr;
            auto& group = out.materialGroups[material ? material->typed_id : scene.materials.count];
            if (group != MeshNoIndex) {
                continue;
            }

            if (used.Size() >= MeshMaxPolygonGroups) {
                return ctx.Fail(AssetDiagnosticCode::InvalidMeshData, ErrorCode::CapacityExceeded);
            }

            group = static_cast<uint32>(used.Size());
            if (auto added = used.TryPushBack(material); !added) {
                return added;
            }

            auto name = pool->TryIntern(MaterialName(material));
            if (!name) {
                return Result<void>::Failure(name.Error());
            }

            auto found = counts.FindOrAdd(name.Value(), 0u);
            if (!found) {
                return Result<void>::Failure(found.Error());
            }

            ++*found.Value().value;
        }
    }

    // 아래에서 생성하는 StringView는 형식별 임포트 서비스가 반환할 때까지 유효하다.
    if (auto reserved = out.slotNames.TryReserve(used.Size()); !reserved) {
        return reserved;
    }

    Array<StringView> duplicates(allocator);
    HashMap<Name, bool> slotKeys(allocator);
    for (const auto* material : used) {
        auto label = MaterialName(material);
        auto original = pool->TryFind(label);
        if (!original) {
            return Result<void>::Failure(original.Error());
        }

        const auto* count = counts.Find(original.Value());
        if (count && *count > 1) {
            if (material && !material->fbx_object_id) {
                return ctx.Fail(AssetDiagnosticCode::UnsupportedSourceLayout,
                                ErrorCode::Unsupported);
            }

            auto key =
                TryFormat(allocator, "{}__fbx_{}", label, material ? material->fbx_object_id : 0);
            if (!key) {
                return Result<void>::Failure(key.Error());
            }

            auto saved = out.slotNames.TryEmplaceBack(Move(key.Value()));
            if (!saved) {
                return Result<void>::Failure(saved.Error());
            }

            label = saved.Value()->View();
            if (auto added = duplicates.TryPushBack(label); !added) {
                return added;
            }
        }

        auto key = pool->TryIntern(label);
        if (!key) {
            return Result<void>::Failure(key.Error());
        }

        auto inserted = slotKeys.Insert(key.Value(), true);
        if (!inserted) {
            return Result<void>::Failure(inserted.Error());
        }

        if (inserted.Value() == InsertOutcome::AlreadyPresent) {
            return ctx.Fail(AssetDiagnosticCode::UnsupportedSourceLayout,
                            ErrorCode::InvalidArgument);
        }

        auto group = out.source.AddPolygonGroup();
        if (!group) {
            return Result<void>::Failure(group.Error());
        }

        if (auto named = out.source.SetNameValue(attribute, 0, group.Value(), label); !named) {
            return named;
        }

        StaticMeshImportSlot slot;
        slot.slotName = slot.importedSlotName = label;
        if (auto added = out.slots.TryPushBack(slot); !added) {
            return added;
        }
    }

    return CheckMaterialLayout(ctx, duplicates);
}

} // namespace rocks::fbx
