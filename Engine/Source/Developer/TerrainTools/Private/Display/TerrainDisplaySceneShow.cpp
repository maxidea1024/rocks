// component 하나의 편집 표시를 정하고 보낸다(Docs/Design/Terrain 7.8.3절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../TerrainToolsLog.h"
#include "TerrainDisplayScene.h"

#include <Core/Assert.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Terrain/Components/TerrainComponent.generated.h>
#include <Terrain/Edit/TerrainComponentEditData.h>
#include <Terrain/World/TerrainInfo.h>
#include <TerrainTools/RenderData/TerrainRenderData.h>
#include <World/Materials/RenderMaterialScene.h>
#include <World/Terrain/RenderTerrainScene.h>
#include <World/World.h>

namespace rocks::terrain {

namespace {

// 표시 텍스처의 채널이다(TerrainRenderData::WriteWeightmapChannel).
constexpr int32 DisplayRegionChannel = 0;
constexpr int32 DisplayContributionChannel = 1;
// Layer Usage의 줄 너비는 component 한 변의 1/16이다.
constexpr float DisplayUsageStripes = 16.0f;
constexpr LinearColor DisplayUnknownLayerColor(1.0f, 0.0f, 1.0f, 1.0f);

// weightmap 텍스처의 한 채널만 남기는 mask다(셰이더의 R·G·B·A 순서).
LinearColor DisplayChannelMask(int32 channel) noexcept {
    return LinearColor(channel == 0 ? 1.0f : 0.0f, channel == 1 ? 1.0f : 0.0f,
                       channel == 2 ? 1.0f : 0.0f, channel == 3 ? 1.0f : 0.0f);
}

template <class T>
bool DisplaySameItems(Span<const T> left, Span<const T> right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        if (!(left[index] == right[index])) {
            return false;
        }
    }

    return true;
}

} // namespace

void TerrainDisplayScene::Show(const Frame& frame, const TerrainState& terrain,
                               const TerrainInfo& info, TerrainDisplayComponent& entry) noexcept {
    ++shown_;
    // 사라진 component는 건너뛴다(색인이 다음에 정리한다).
    Result<void> shown = Result<void>::Success();
    (void)world_.With<TerrainComponent>(entry.component, [&](TerrainComponent& component) noexcept {
        shown = ShowComponent(frame, terrain, info, entry, component);
    });
    if (!shown) {
        NoteFailure(shown.Error());
    }
}

Result<void> TerrainDisplayScene::ShowComponent(const Frame& frame, const TerrainState& terrain,
                                                const TerrainInfo& info,
                                                TerrainDisplayComponent& entry,
                                                TerrainComponent& component) noexcept {
    const TerrainSelection& selection = info.Selection();
    const bool layerMode = frame.mode == TerrainViewMode::LayerDebug ||
                           frame.mode == TerrainViewMode::LayerDensity ||
                           frame.mode == TerrainViewMode::LayerUsage;
    // 본 값은 먼저 적는다. 실패해도 같은 값으로 프레임마다 다시 하지 않는다.
    entry.regionSeen = selection.RegionRevision(entry.key);
    entry.selectedSeen = selection.IsComponentSelected(entry.component);
    entry.editSeen = info.EditRevision(entry.component);
    entry.forcedLodSeen = component.forcedLod;
    entry.weightmapsSeen =
        layerMode ? component.Weightmaps() : SharedPtr<const TerrainWeightmaps>{};

    const bool wantsRegion =
        frame.inputs.toolsActive && frame.inputs.tool.showRegion && selection.HasRegion(entry.key);
    const bool wantsContribution = frame.mode == TerrainViewMode::LayerContribution;
    if (auto updated =
            UpdateData(frame, terrain, info, entry, component, wantsRegion, wantsContribution);
        !updated) {
        return updated;
    }

    Next next;
    auto sent = AddViewMode(frame, terrain, entry, next);
    if (sent) {
        sent = AddTools(frame, terrain, entry, wantsRegion, next);
    }

    if (sent) {
        const TerrainEditorDisplayState& current = component.EditorDisplay();
        const Span<const SceneMaterialRef> base = next.base.View();
        const Span<const SceneTerrainOverlay> overlays = next.overlays.View();
        if (!DisplaySameItems(base, current.baseMaterials.View()) ||
            !DisplaySameItems(overlays, current.overlays.View())) {
            sent = component.SetEditorDisplay(base, overlays);
        }
    }

    if (!sent) {
        ReleaseUses(&frame.scene, &frame.materials, next.materials.View(), next.weightmaps.View());
        return sent;
    }

    // 새 표시를 보낸 뒤에 앞 표시가 쓰던 것을 놓는다.
    ReleaseUses(&frame.scene, &frame.materials, entry.materials.View(), entry.weightmaps.View());
    entry.materials = Move(next.materials);
    entry.weightmaps = Move(next.weightmaps);
    if (BrushMaterial* material = FindBrushMaterial(next.brush)) {
        ++material->users;
    }

    if (BrushMaterial* material = FindBrushMaterial(entry.brush)) {
        --material->users;
    }

    entry.brush = next.brush;
    if (!wantsRegion && !(wantsContribution && entry.hasContribution)) {
        ReleaseData(&frame.scene, entry);
    }

    return Result<void>::Success();
}

Result<void> TerrainDisplayScene::UpdateData(const Frame& frame, const TerrainState& terrain,
                                             const TerrainInfo& info,
                                             TerrainDisplayComponent& entry,
                                             const TerrainComponent& component, bool wantsRegion,
                                             bool wantsContribution) noexcept {
    const TerrainComponentTexels& texels = terrain.texels;
    const usize vertices = texels.VertexCount();
    const bool writesRegion = wantsRegion && entry.regionStored != entry.regionSeen;
    const bool readsContribution =
        wantsContribution && (entry.contributionTarget != frame.inputs.contributionRevision ||
                              entry.contributionEdit != entry.editSeen);
    if (writesRegion || readsContribution) {
        if (auto resized = weights_.TryResize(vertices); !resized) {
            return resized;
        }
    }

    // 기여가 있는지부터 안다. 모두 0이면 텍스처가 필요 없다.
    bool writesContribution = false;
    if (readsContribution) {
        // 실패하면 다음에 다시 계산한다.
        entry.contributionTarget = 0;
        const TerrainComponentEditData* data = component.EditData();
        if (data != nullptr && frame.inputs.contributionTerrain == terrain.guid) {
            auto read = planes_.ReadContribution(*data, frame.inputs.contribution, weights_.View());
            if (!read) {
                return Result<void>::Failure(read.Error());
            }

            writesContribution = read.Value();
        }

        entry.hasContribution = writesContribution;
    }

    if (writesRegion || writesContribution) {
        chain_.Clear();
        Result<void> filled = entry.data.texture ? chain_.TryAppend(entry.data.texture->MipChain())
                                                 : chain_.TryResize(texels.MipChainByteSize());
        if (!filled) {
            return filled;
        }

        if (writesContribution) {
            if (auto written = TerrainRenderData::WriteWeightmapChannel(
                    texels, DisplayContributionChannel, weights_.View(), chain_.View());
                !written) {
                return written;
            }
        }

        if (writesRegion) {
            const IntVec2 base(entry.key.x * info.ComponentSizeQuads(),
                               entry.key.y * info.ComponentSizeQuads());
            if (auto read = planes_.ReadRegion(info.Selection(), base, info.ComponentSizeQuads(),
                                               weights_.View());
                !read) {
                return read;
            }

            if (auto written = TerrainRenderData::WriteWeightmapChannel(
                    texels, DisplayRegionChannel, weights_.View(), chain_.View());
                !written) {
                return written;
            }
        }

        if (auto made =
                TerrainRenderData::GenerateMips(texels, TerrainMipKind::Weightmap, chain_.View());
            !made) {
            return made;
        }

        const int32 side = texels.ComponentTexels();
        if (entry.data.texture) {
            if (auto updated = entry.data.texture->UpdateRegion(&frame.scene, IntVec2(0, 0), side,
                                                                chain_.View());
                !updated) {
                return updated;
            }
        } else {
            auto made =
                TerrainRenderTexture::Create(IntVec2(side, side), texels.MipCount(), Move(chain_));
            if (!made) {
                return Result<void>::Failure(made.Error());
            }

            entry.data = TerrainDisplayTextureUse{Move(made.Value()), 0};
        }

        entry.regionStored = writesRegion ? entry.regionSeen : entry.regionStored;
    }

    if (readsContribution) {
        entry.contributionTarget = frame.inputs.contributionRevision;
        entry.contributionEdit = entry.editSeen;
    }

    // 연결이 바뀌면 텍스처를 새 연결에 다시 만든다.
    const bool usesData = wantsRegion || (wantsContribution && entry.hasContribution);
    if (usesData && entry.data.connection != frame.connection) {
        if (auto acquired = entry.data.texture->Acquire(frame.scene); !acquired) {
            return acquired;
        }

        entry.data.connection = frame.connection;
    }

    return Result<void>::Success();
}

Result<void> TerrainDisplayScene::AddViewMode(const Frame& frame, const TerrainState& terrain,
                                              const TerrainDisplayComponent& entry,
                                              Next& next) noexcept {
    switch (frame.mode) {
    case TerrainViewMode::Normal:
        return Result<void>::Success();
    case TerrainViewMode::LayerDebug:
        return AddLayerDebug(frame, terrain, entry, next);
    case TerrainViewMode::LayerUsage:
        return AddLayerUsage(frame, terrain, entry, next);
    case TerrainViewMode::LayerDensity: {
        const usize layers = entry.weightmapsSeen ? entry.weightmapsSeen->allocations.Size() : 0;
        TerrainDisplayMaterialKey key;
        key.material = TerrainDisplayMaterial::FlatColor;
        key.vectorCount = 1;
        key.vectors[0] = TerrainDisplayMaterials::DensityColor(layers);
        auto used = UseMaterial(frame, key, next);
        return used ? next.base.TryPushBack(used.Value()) : Result<void>::Failure(used.Error());
    }

    case TerrainViewMode::Lod:
        for (usize lod = 0; lod < TerrainDisplayMaterials::LodColorCount; ++lod) {
            TerrainDisplayMaterialKey key;
            key.material = TerrainDisplayMaterial::FlatColor;
            key.vectorCount = 1;
            key.vectors[0] = TerrainDisplayMaterials::LodColor(lod, entry.forcedLodSeen >= 0);
            auto used = UseMaterial(frame, key, next);
            if (!used) {
                return Result<void>::Failure(used.Error());
            }

            next.base.PushBack(used.Value());
        }

        return Result<void>::Success();
    case TerrainViewMode::WireframeOnTop:
        return next.overlays.TryPushBack(SceneTerrainOverlay{
            TerrainDisplayMaterials::Info(TerrainDisplayMaterial::Wireframe).asset, true});
    case TerrainViewMode::LayerContribution: {
        // 기여가 없으면 에셋의 기본값(모두 0인 텍스처)이 그대로 맞다.
        SceneMaterialRef material =
            TerrainDisplayMaterials::Info(TerrainDisplayMaterial::Contribution).asset;
        if (entry.hasContribution) {
            TerrainDisplayMaterialKey key;
            key.material = TerrainDisplayMaterial::Contribution;
            key.textureCount = 1;
            key.textures[0] = entry.data.texture->RenderTexture();
            key.connection = frame.connection;
            auto used = UseMaterial(frame, key, next);
            if (!used) {
                return Result<void>::Failure(used.Error());
            }

            material = used.Value();
        }

        return next.overlays.TryPushBack(SceneTerrainOverlay{material});
    }
    }

    return Result<void>::Success();
}

Result<void> TerrainDisplayScene::AddLayerDebug(const Frame& frame, const TerrainState& terrain,
                                                const TerrainDisplayComponent& entry,
                                                Next& next) noexcept {
    constexpr usize Colors = TerrainDisplayComponent::MaxWeightmaps;
    static_assert(TerrainWorldDisplay::RedChannel == 1 && TerrainWorldDisplay::GreenChannel == 2 &&
                  TerrainWorldDisplay::BlueChannel == 4);
    const TerrainWeightmapAllocation* shown[Colors]{};
    if (entry.weightmapsSeen) {
        for (const TerrainWeightmapAllocation& allocation : entry.weightmapsSeen->allocations) {
            for (const TerrainWorldDisplay::LayerChannels& layer : frame.inputs.debugChannels) {
                if (layer.terrain != terrain.guid || layer.layerName != allocation.layerName) {
                    continue;
                }

                for (usize color = 0; color < Colors; ++color) {
                    // 같은 색에 layer가 둘이면 뒤쪽이 이긴다(UE).
                    shown[color] = (layer.channels >> color & 1u) != 0 ? &allocation : shown[color];
                }
            }
        }
    }

    TerrainDisplayMaterialKey key;
    key.material = TerrainDisplayMaterial::LayerDebug;
    key.vectorCount = Colors;
    key.textureCount = Colors;
    key.connection = frame.connection;
    for (usize color = 0; color < Colors; ++color) {
        key.vectors[color] = LinearColor(0.0f, 0.0f, 0.0f, 0.0f);
        if (shown[color] == nullptr) {
            continue;
        }

        const SharedPtr<TerrainRenderTexture>& texture =
            entry.weightmapsSeen->textures[static_cast<usize>(shown[color]->textureIndex)];
        // component가 숨어 텍스처를 놓아도 표시가 가리키는 텍스처가 남게 함께 쓴다.
        if (auto acquired = texture->Acquire(frame.scene); !acquired) {
            return acquired;
        }

        next.weightmaps.PushBack(TerrainDisplayTextureUse{texture, frame.connection});
        key.vectors[color] = DisplayChannelMask(shown[color]->channel);
        key.textures[color] = texture->RenderTexture();
    }

    auto used = UseMaterial(frame, key, next);
    return used ? next.base.TryPushBack(used.Value()) : Result<void>::Failure(used.Error());
}

Result<void> TerrainDisplayScene::AddLayerUsage(const Frame& frame, const TerrainState& terrain,
                                                const TerrainDisplayComponent& entry,
                                                Next& next) noexcept {
    TerrainDisplayMaterialKey key;
    key.material = TerrainDisplayMaterial::LayerUsage;
    if (entry.weightmapsSeen) {
        for (const TerrainWeightmapAllocation& allocation : entry.weightmapsSeen->allocations) {
            if (allocation.layerInfo.asset.IsNull()) {
                continue;
            }

            if (key.vectorCount == TerrainDisplayMaterials::MaxUsageColors) {
                if (!warnedManyLayers_) {
                    Log::Warning(LogTerrainTools,
                                 "A terrain component uses more paint layers than the layer usage "
                                 "view can show; only the first {Count} are shown",
                                 TerrainDisplayMaterials::MaxUsageColors);
                }

                warnedManyLayers_ = true;
                break;
            }

            key.vectors[key.vectorCount++] = LayerColor(allocation.layerInfo.asset);
        }
    }

    // layer가 없으면 검정 한 색이다.
    key.vectorCount = key.vectorCount == 0 ? 1 : key.vectorCount;
    const int32 quads = terrain.texels.VerticesPerSide() - 1;
    // 이웃 component와 줄 방향이 달라 경계가 보인다.
    const bool vertical = ((entry.key.x ^ entry.key.y) & 1) != 0;
    key.scalarCount = 4;
    key.scalars[0] = static_cast<float>(key.vectorCount);
    key.scalars[1] = static_cast<float>(quads) / DisplayUsageStripes;
    key.scalars[2] = vertical ? 1.0f : 0.0f;
    key.scalars[3] = static_cast<float>((vertical ? entry.key.y : entry.key.x) * quads);
    auto used = UseMaterial(frame, key, next);
    return used ? next.base.TryPushBack(used.Value()) : Result<void>::Failure(used.Error());
}

Result<void> TerrainDisplayScene::AddTools(const Frame& frame, const TerrainState& terrain,
                                           const TerrainDisplayComponent& entry, bool hasRegion,
                                           Next& next) noexcept {
    if (!frame.inputs.toolsActive) {
        return Result<void>::Success();
    }

    const TerrainToolDisplay& tool = frame.inputs.tool;
    const auto addData = [&](TerrainDisplayMaterialKey& key) noexcept -> Result<void> {
        key.textureCount = 1;
        key.textures[0] = entry.data.texture->RenderTexture();
        key.connection = frame.connection;
        auto used = UseMaterial(frame, key, next);
        return used ? next.overlays.TryPushBack(SceneTerrainOverlay{used.Value()})
                    : Result<void>::Failure(used.Error());
    };

    if (hasRegion && !tool.useMask) {
        TerrainDisplayMaterialKey key;
        key.material = TerrainDisplayMaterial::SelectedRegion;
        if (auto added = addData(key); !added) {
            return added;
        }
    }

    if (tool.showComponents && entry.selectedSeen) {
        next.overlays.PushBack(SceneTerrainOverlay{
            TerrainDisplayMaterials::Info(TerrainDisplayMaterial::SelectedComponent).asset});
    }

    if (tool.showRegion && tool.useMask) {
        if (hasRegion) {
            TerrainDisplayMaterialKey key;
            key.material = TerrainDisplayMaterial::Mask;
            key.scalarCount = 1;
            key.scalars[0] = tool.invertMask ? 1.0f : 0.0f;
            if (auto added = addData(key); !added) {
                return added;
            }
        } else if (!tool.invertMask) {
            // 영역 값이 없으면 도구가 닿지 않는다. 에셋의 기본값(모두 0인 텍스처)이 그대로 맞다.
            next.overlays.PushBack(SceneTerrainOverlay{
                TerrainDisplayMaterials::Info(TerrainDisplayMaterial::Mask).asset});
        }
    }

    if (!IsUnderBrush(frame, terrain, entry)) {
        return Result<void>::Success();
    }

    next.brush = frame.brush;
    if (const BrushMaterial* material = FindBrushMaterial(frame.brush)) {
        next.overlays.PushBack(SceneTerrainOverlay{material->id});
        return Result<void>::Success();
    }

    TerrainDisplayMaterialKey key;
    key.material = TerrainDisplayMaterial::SelectedComponent;
    key.vectorCount = 1;
    key.vectors[0] = TerrainDisplayMaterials::ComponentBrushColor(frame.brush ==
                                                                  TerrainDisplayBrush::Components);
    auto used = UseMaterial(frame, key, next);
    return used ? next.overlays.TryPushBack(SceneTerrainOverlay{used.Value()})
                : Result<void>::Failure(used.Error());
}

Result<RuntimeMaterialId> TerrainDisplayScene::UseMaterial(const Frame& frame,
                                                           const TerrainDisplayMaterialKey& key,
                                                           Next& next) noexcept {
    auto used = materials_.Use(frame.materials, frame.names, key);
    if (used) {
        next.materials.PushBack(used.Value());
    }

    return used;
}

LinearColor TerrainDisplayScene::LayerColor(const AssetId& layerInfo) noexcept {
    if (const LinearColor* known = layerColors_.Find(layerInfo.value)) {
        return *known;
    }

    auto found = colors_.Find(layerInfo);
    if (!found && !warnedLayerColor_) {
        Log::Warning(LogTerrainTools,
                     "The usage color of a terrain paint layer could not be read; the layer usage "
                     "view shows it in magenta: {Error}",
                     ErrorCodeName(found.Error()));
        warnedLayerColor_ = true;
    }

    const LinearColor color = found ? found.Value() : DisplayUnknownLayerColor;
    // 적지 못하면 다음에 다시 물을 뿐이다.
    (void)layerColors_.Insert(layerInfo.value, color);
    return color;
}

void TerrainDisplayScene::ReleaseUses(RenderTerrainScene* scene, RenderMaterialScene* materials,
                                      Span<const RuntimeMaterialId> ids,
                                      Span<const TerrainDisplayTextureUse> textures) noexcept {
    for (const RuntimeMaterialId id : ids) {
        materials_.Release(materials, id);
    }

    for (const TerrainDisplayTextureUse& use : textures) {
        use.texture->Release(scene, use.connection);
    }
}

void TerrainDisplayScene::ReleaseData(RenderTerrainScene* scene,
                                      TerrainDisplayComponent& entry) noexcept {
    if (!entry.data.texture) {
        return;
    }

    if (entry.data.connection != 0) {
        entry.data.texture->Release(scene, entry.data.connection);
    }

    entry.data = TerrainDisplayTextureUse{};
    entry.regionStored = 0;
    // G에 든 기여도 함께 사라졌다. 기여가 없다는 답은 텍스처와 관계없이 그대로다.
    entry.contributionTarget = entry.hasContribution ? 0 : entry.contributionTarget;
}

} // namespace rocks::terrain

#endif // ROCKS_WITH_EDITOR_DATA
