#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialLayerEdits.h"

#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <MaterialCook/MaterialLayerResolve.h>

namespace rocks::editor {

namespace {

// 문서에 저장되는 이름이라 번역하지 않는다(UE의 기본 이름과 같다).
constexpr StringView BackgroundLayerName = "Background";
constexpr usize LayerNameBytes = 32;

bool IsUpperLayer(const MaterialLayerStackView& stack, usize index) noexcept {
    return index > 0 && index < stack.layers.Size();
}

bool HasSlot(const MaterialLayerStackView& stack, usize index, MaterialLayerSlot slot) noexcept {
    return index < stack.layers.Size() && (index > 0 || slot == MaterialLayerSlot::Layer);
}

bool HasLayerName(const MaterialLayerStackView& stack, StringView name) noexcept {
    for (const MaterialLayerView& layer : stack.layers) {
        if (layer.displayName.View() == name) {
            return true;
        }
    }

    return false;
}

Result<void> AppendNewLayer(MaterialLayerStackView& stack, Guid layerId, StringView name) noexcept {
    MaterialLayerView layer(stack.layers.GetAllocator());
    layer.value.layerId = layerId;
    if (auto named = layer.displayName.TryAssign(name); !named) {
        return named;
    }

    return stack.layers.TryPushBack(Move(layer));
}

void Unlink(MaterialLayerView& layer) noexcept {
    if (layer.linkState == MaterialLayerLinkState::LinkedToParent) {
        layer.linkState = MaterialLayerLinkState::UnlinkedFromParent;
    }
}

Guid& FunctionOf(MaterialLayerView& layer, MaterialLayerSlot slot) noexcept {
    return slot == MaterialLayerSlot::Layer ? layer.value.layer : layer.value.blend;
}

} // namespace

Result<void> AddMaterialBackgroundLayer(MaterialLayerStackView& stack) noexcept {
    return stack.layers.IsEmpty()
               ? AppendNewLayer(stack, MaterialBackgroundLayerId, BackgroundLayerName)
               : Result<void>::Success();
}

Result<void> AddMaterialLayer(MaterialLayerStackView& stack, Guid layerId) noexcept {
    if (auto based = AddMaterialBackgroundLayer(stack); !based) {
        return based;
    }

    // 지우고 다시 더해도 이름이 겹치지 않게 한다.
    for (usize number = stack.layers.Size();; ++number) {
        StringBuilder<LayerNameBytes> name(stack.layers.GetAllocator());
        if (auto built = name.TryAppendFormat("Layer {}", static_cast<uint64>(number)); !built) {
            return built;
        }

        if (!HasLayerName(stack, name.View())) {
            return AppendNewLayer(stack, layerId, name.View());
        }
    }
}

Result<bool> RemoveMaterialLayer(MaterialLayerStackView& stack, usize index) noexcept {
    if (!IsUpperLayer(stack, index)) {
        return Result<bool>::Success(false);
    }

    const MaterialLayerView& layer = stack.layers[index];
    const Guid layerId = layer.value.layerId;
    if (layer.linkState != MaterialLayerLinkState::NotFromParent &&
        !stack.deletedParentLayerIds.Contains(layerId)) {
        if (auto kept = stack.deletedParentLayerIds.TryPushBack(layerId); !kept) {
            return Result<bool>::Failure(kept.Error());
        }
    }

    auto removed = stack.layers.TryRemoveAt(index);
    return removed ? Result<bool>::Success(true) : Result<bool>::Failure(removed.Error());
}

Result<bool> MoveMaterialLayer(MaterialLayerStackView& stack, usize from, usize gap) noexcept {
    if (!IsUpperLayer(stack, from) || gap == 0 || gap > stack.layers.Size() || gap == from ||
        gap == from + 1) {
        return Result<bool>::Success(false);
    }

    MaterialLayerView moved = Move(stack.layers[from]);
    if (auto removed = stack.layers.TryRemoveAt(from); !removed) {
        return Result<bool>::Failure(removed.Error());
    }

    // 지운 자리만큼 용량이 남아 있다.
    auto inserted = stack.layers.TryInsert(Move(moved), gap > from ? gap - 1 : gap);
    return inserted ? Result<bool>::Success(true) : Result<bool>::Failure(inserted.Error());
}

bool SetMaterialLayerVisible(MaterialLayerStackView& stack, usize index, bool isVisible) noexcept {
    if (!IsUpperLayer(stack, index) || stack.layers[index].value.visible == isVisible) {
        return false;
    }

    stack.layers[index].value.visible = isVisible;
    return true;
}

bool IsolateMaterialLayer(MaterialLayerStackView& stack, usize index) noexcept {
    if (!IsUpperLayer(stack, index)) {
        return false;
    }

    bool isAlone = stack.layers[index].value.visible;
    for (usize other = 1; other < stack.layers.Size(); ++other) {
        isAlone = isAlone && (other == index || !stack.layers[other].value.visible);
    }

    bool changed = false;
    for (usize other = 1; other < stack.layers.Size(); ++other) {
        changed = SetMaterialLayerVisible(stack, other, isAlone || other == index) || changed;
    }

    return changed;
}

Result<bool> RenameMaterialLayer(MaterialLayerStackView& stack, usize index,
                                 StringView name) noexcept {
    const StringView wanted = name.TrimAscii();
    if (!IsUpperLayer(stack, index) || wanted.IsEmpty() ||
        stack.layers[index].displayName.View() == wanted) {
        return Result<bool>::Success(false);
    }

    if (auto named = stack.layers[index].displayName.TryAssign(wanted); !named) {
        return Result<bool>::Failure(named.Error());
    }

    Unlink(stack.layers[index]);
    return Result<bool>::Success(true);
}

bool SetMaterialLayerFunction(MaterialLayerStackView& stack, usize index, MaterialLayerSlot slot,
                              Guid function) noexcept {
    if (!HasSlot(stack, index, slot) || FunctionOf(stack.layers[index], slot) == function) {
        return false;
    }

    FunctionOf(stack.layers[index], slot) = function;
    Unlink(stack.layers[index]);
    return true;
}

bool SetMaterialLayerRestricted(MaterialLayerStackView& stack, usize index, MaterialLayerSlot slot,
                                bool isRestricted) noexcept {
    if (!HasSlot(stack, index, slot)) {
        return false;
    }

    MaterialLayerView& layer = stack.layers[index];
    bool& flag = slot == MaterialLayerSlot::Layer ? layer.restrictsLayer : layer.restrictsBlend;
    const bool changed = flag != isRestricted;
    flag = isRestricted;
    return changed;
}

bool UnlinkMaterialLayer(MaterialLayerStackView& stack, usize index) noexcept {
    if (index >= stack.layers.Size() ||
        stack.layers[index].linkState != MaterialLayerLinkState::LinkedToParent) {
        return false;
    }

    Unlink(stack.layers[index]);
    return true;
}

Result<bool> RelinkMaterialLayers(MaterialLayerStackView& stack,
                                  const MaterialLayerStackView& parent) noexcept {
    if (!HasUnlinkedMaterialLayers(stack)) {
        return Result<bool>::Success(false);
    }

    for (MaterialLayerView& layer : stack.layers) {
        if (layer.linkState == MaterialLayerLinkState::UnlinkedFromParent) {
            layer.linkState = MaterialLayerLinkState::LinkedToParent;
        }
    }

    stack.deletedParentLayerIds.Clear();
    auto resolved = ResolveMaterialLayers(parent, stack, AssetId{});
    return resolved ? Result<bool>::Success(true) : Result<bool>::Failure(resolved.Error());
}

bool HasUnlinkedMaterialLayers(const MaterialLayerStackView& stack) noexcept {
    if (!stack.deletedParentLayerIds.IsEmpty()) {
        return true;
    }

    for (const MaterialLayerView& layer : stack.layers) {
        if (layer.linkState == MaterialLayerLinkState::UnlinkedFromParent) {
            return true;
        }
    }

    return false;
}

bool MatchesParentLayers(const MaterialLayerStackView& stack,
                         const MaterialLayerStackView& parent) noexcept {
    if (stack.layers.Size() != parent.layers.Size() || !stack.deletedParentLayerIds.IsEmpty()) {
        return false;
    }

    for (usize index = 0; index < stack.layers.Size(); ++index) {
        const MaterialLayerView& own = stack.layers[index];
        const MaterialLayerView& base = parent.layers[index];
        // 이어진 레이어의 함수와 이름은 부모의 것이다.
        if (own.linkState != MaterialLayerLinkState::LinkedToParent ||
            !(own.value.layerId == base.value.layerId) || own.value.visible != base.value.visible ||
            own.restrictsLayer != base.restrictsLayer ||
            own.restrictsBlend != base.restrictsBlend) {
            return false;
        }
    }

    return true;
}

Result<void> CollectChangedLayerScopes(const MaterialLayerStackView& before,
                                       const MaterialLayerStackView& after,
                                       Array<MaterialLayerScope>& out) noexcept {
    constexpr struct {
        MaterialLayerSlot slot;
        material::ParameterScopeKind kind;
    } Slots[] = {{MaterialLayerSlot::Layer, material::ParameterScopeKind::Layer},
                 {MaterialLayerSlot::Blend, material::ParameterScopeKind::LayerBlend}};
    for (usize index = 0; index < before.layers.Size(); ++index) {
        const Guid layerId = before.layers[index].value.layerId;
        const usize now = FindMaterialLayer(after, layerId);
        for (const auto& entry : Slots) {
            if (now != IndexNone && MaterialLayerFunctionAt(before, index, entry.slot) ==
                                        MaterialLayerFunctionAt(after, now, entry.slot)) {
                continue;
            }

            if (auto added = out.TryPushBack(MaterialLayerScope{entry.kind, layerId}); !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

Guid MaterialLayerFunctionAt(const MaterialLayerStackView& stack, usize index,
                             MaterialLayerSlot slot) noexcept {
    if (!HasSlot(stack, index, slot)) {
        return Guid{};
    }

    const material::MaterialLayerOverride& layer = stack.layers[index].value;
    return slot == MaterialLayerSlot::Layer ? layer.layer : layer.blend;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
