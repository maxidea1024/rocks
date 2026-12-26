// World 지형의 weightmap 만들기와 내용 갱신(Docs/Design/Terrain 14.7.2절 TN5e2).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../TerrainToolsLog.h"
#include "TerrainWorldNames.h"
#include "TerrainWorldRenderProcess.h"

#include <Core/Algorithms.h>
#include <Core/Containers/HashSet.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Guid.h>
#include <Core/Move.h>
#include <Platform/Memory.h>
#include <Terrain/Actors/TerrainProxy.generated.h>
#include <Terrain/Components/TerrainComponent.generated.h>
#include <Terrain/Edit/TerrainComponentEditData.h>
#include <Terrain/Render/TerrainRenderTexture.h>
#include <Terrain/Render/TerrainWeightmapsAssignment.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <TerrainTools/RenderData/TerrainRenderData.h>
#include <TerrainTools/RenderData/TerrainWeightmapSharing.h>
#include <World/World.h>

namespace rocks {

namespace {

// 텍스처 하나를 component 하나가 쓰는 자리다.
struct WeightTextureUse {
    // 지금 있는 텍스처다(새로 만들 자리면 null).
    const TerrainRenderTexture* texture = nullptr;
    // component 목록의 번호와 그 component의 자기 텍스처 번호다.
    usize member = 0;
    int32 ownTexture = 0;
    // 더한 차례와 같은 텍스처를 처음 더한 차례다.
    usize order = 0;
    usize group = 0;
    // 새 텍스처의 번호다.
    int32 shared = 0;
};

// 같은 텍스처를 쓰는 자리끼리 이어 놓는다. 묶음의 순서는 처음 더한 순서라 주소와 상관없다.
void WeightGroupUses(Span<WeightTextureUse> uses) noexcept {
    for (usize index = 0; index < uses.Size(); ++index) {
        uses[index].order = index;
    }

    algo::Sort(uses, [](const WeightTextureUse& left, const WeightTextureUse& right) noexcept {
        const usize leftAddress = reinterpret_cast<usize>(left.texture);
        const usize rightAddress = reinterpret_cast<usize>(right.texture);
        return leftAddress != rightAddress ? leftAddress < rightAddress : left.order < right.order;
    });
    for (usize index = 0; index < uses.Size(); ++index) {
        const bool first = index == 0 || uses[index].texture != uses[index - 1].texture;
        uses[index].group = first ? uses[index].order : uses[index - 1].group;
    }

    algo::Sort(uses, [](const WeightTextureUse& left, const WeightTextureUse& right) noexcept {
        return left.group != right.group ? left.group < right.group : left.order < right.order;
    });
}

// first에서 시작하는 묶음의 끝이다.
usize WeightGroupEnd(Span<const WeightTextureUse> uses, usize first) noexcept {
    usize end = first + 1;
    while (end < uses.Size() && uses[end].group == uses[first].group) {
        ++end;
    }

    return end;
}

// component가 ownTexture번 자기 텍스처에 놓은 layer의 weight를 chain의 mip 0에 쓴다. 병합 결과에
// 없는 layer는 0이다. 오류: weight 평면의 크기가 틀림 CorruptData.
Result<void> WeightWriteChannels(const TerrainRenderProcess& state,
                                 const TerrainComponent& component,
                                 Span<const TerrainWeightmapAllocation> allocations,
                                 int32 ownTexture, Span<uint8> chain) noexcept {
    const TerrainComponentEditData* data = component.EditData();
    if (data == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    for (const TerrainWeightmapAllocation& allocation : allocations) {
        if (allocation.textureIndex != ownTexture) {
            continue;
        }

        Span<const uint8> weights = state.zeroWeights.View();
        for (const TerrainMergedWeights& layer : data->merged.weights) {
            if (layer.layerInfo == allocation.layerInfo.asset) {
                weights = layer.weights.View();
                break;
            }
        }

        if (weights.Size() != state.texels.VertexCount()) {
            return Result<void>::Failure(ErrorCode::CorruptData);
        }

        if (auto written = TerrainRenderData::WriteWeightmapChannel(
                state.texels, allocation.channel, weights, chain);
            !written) {
            return written;
        }
    }

    return Result<void>::Success();
}

// 새 텍스처에 만들 자리를 모은다: 바뀐 component의 모든 텍스처와, 바뀐 component와 텍스처를 나누던
// component의 그 텍스처다. channels는 uses와 같은 순서의 채널 집합이다.
Result<void> WeightCollectUses(TerrainRenderProcess& state,
                               Array<TerrainRenderWeightMember>& members,
                               Array<WeightTextureUse>& uses, Array<uint8>& channels) noexcept {
    Array<WeightTextureUse> current(TerrainAllocator());
    Array<uint8> own(TerrainAllocator());
    for (usize index = 0; index < members.Size(); ++index) {
        TerrainRenderWeightMember& member = members[index];
        auto read = state.world.With<TerrainComponent>(
            member.component, [&](TerrainComponent& value) noexcept -> Result<void> {
                member.weightmaps = value.Weightmaps();
                member.changed =
                    member.changed || !member.weightmaps ||
                    !member.weightmaps->HasAllocations(value.weightmapLayerAllocations.View());
                if (!member.changed) {
                    return Result<void>::Success();
                }

                auto channelsRead = TerrainWeightmapSharing::ReadChannels(
                    value.weightmapLayerAllocations.View(), own);
                if (!channelsRead && channelsRead.Error() == ErrorCode::InvalidArgument) {
                    own.Clear();
                    Log::Error(LogTerrainTools,
                               "Terrain {Terrain} component '{Component}' is drawn without paint "
                               "layers: its weightmap allocations are damaged",
                               state.guid,
                               TerrainWorldObjectName(state.world, member.component).View());
                    return Result<void>::Success();
                }

                return channelsRead;
            });
        if (!read) {
            return read;
        }

        if (member.weightmaps) {
            for (usize texture = 0; texture < member.weightmaps->textures.Size(); ++texture) {
                if (auto added = current.TryPushBack(
                        WeightTextureUse{.texture = member.weightmaps->textures[texture].Get(),
                                         .member = index,
                                         .ownTexture = static_cast<int32>(texture)});
                    !added) {
                    return added;
                }
            }
        }

        if (!member.changed) {
            continue;
        }

        for (usize texture = 0; texture < own.Size(); ++texture) {
            if (auto added = uses.TryPushBack(
                    WeightTextureUse{.member = index, .ownTexture = static_cast<int32>(texture)});
                !added) {
                return added;
            }

            if (auto added = channels.TryPushBack(own[texture]); !added) {
                return added;
            }
        }
    }

    // 바뀐 component와 나누던 텍스처는 바뀌지 않은 component의 몫도 새로 만든다.
    WeightGroupUses(current.View());
    for (usize first = 0; first < current.Size();) {
        const usize end = WeightGroupEnd(current.View(), first);
        bool kept = true;
        for (usize index = first; index < end; ++index) {
            kept = kept && !members[current[index].member].changed;
        }

        for (usize index = first; index < end && !kept; ++index) {
            const WeightTextureUse& use = current[index];
            const TerrainRenderWeightMember& member = members[use.member];
            if (member.changed) {
                continue;
            }

            if (auto read = TerrainWeightmapSharing::ReadChannels(
                    member.weightmaps->allocations.View(), own);
                !read) {
                return read;
            }

            if (auto added = uses.TryPushBack(
                    WeightTextureUse{.member = use.member, .ownTexture = use.ownTexture});
                !added) {
                return added;
            }

            if (auto added = channels.TryPushBack(own[static_cast<usize>(use.ownTexture)]);
                !added) {
                return added;
            }
        }

        first = end;
    }

    return Result<void>::Success();
}

// uses의 자리를 새 텍스처에 만든다. uses의 shared를 채우고 textures는 그 번호 순이다.
Result<void> WeightBuildTextures(TerrainRenderProcess& state,
                                 Span<const TerrainRenderWeightMember> members,
                                 Span<WeightTextureUse> uses, Span<const uint8> channels,
                                 Array<SharedPtr<TerrainRenderTexture>>& textures) noexcept {
    Array<int32> shared(TerrainAllocator());
    auto count = TerrainWeightmapSharing::Assign(channels, shared);
    if (!count) {
        return Result<void>::Failure(count.Error());
    }

    const usize textureCount = static_cast<usize>(count.Value());
    Array<Array<uint8>> chains(TerrainAllocator());
    if (auto reserved = chains.TryReserve(textureCount); !reserved) {
        return reserved;
    }

    if (auto reserved = textures.TryReserve(textureCount); !reserved) {
        return reserved;
    }

    for (usize index = 0; index < textureCount; ++index) {
        // TryResize는 0으로 채운다(아무도 쓰지 않는 채널은 0이다).
        Array<uint8> chain(TerrainAllocator());
        if (auto resized = chain.TryResize(state.texels.MipChainByteSize()); !resized) {
            return resized;
        }

        (void)chains.TryPushBack(Move(chain));
    }

    for (usize index = 0; index < uses.Size(); ++index) {
        WeightTextureUse& use = uses[index];
        use.shared = shared[index];
        const Span<uint8> chain = chains[static_cast<usize>(use.shared)].View();
        if (auto written = state.world.With<TerrainComponent>(
                members[use.member].component,
                [&](TerrainComponent& value) noexcept {
                    return WeightWriteChannels(state, value, value.weightmapLayerAllocations.View(),
                                               use.ownTexture, chain);
                });
            !written) {
            return written;
        }
    }

    const IntVec2 size(state.texels.ComponentTexels(), state.texels.ComponentTexels());
    for (Array<uint8>& chain : chains) {
        if (auto generated = TerrainRenderData::GenerateMips(
                state.texels, TerrainMipKind::Weightmap, chain.View());
            !generated) {
            return generated;
        }

        auto made = TerrainRenderTexture::Create(size, state.texels.MipCount(), Move(chain));
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        (void)textures.TryPushBack(Move(made.Value()));
    }

    return Result<void>::Success();
}

// uses의 자리를 새 텍스처로 바꾼 member의 묶음을 만든다. 나머지 자리는 지금 텍스처다.
Result<void> WeightReplaceSet(TerrainRenderProcess& state, TerrainRenderWeightMember& member,
                              Span<const WeightTextureUse> uses,
                              Span<const SharedPtr<TerrainRenderTexture>> built) noexcept {
    Array<SharedPtr<TerrainRenderTexture>> textures(TerrainAllocator());
    const usize count = member.changed ? uses.Size() : member.weightmaps->textures.Size();
    if (auto reserved = textures.TryReserve(count); !reserved) {
        return reserved;
    }

    for (usize own = 0; own < count; ++own) {
        SharedPtr<TerrainRenderTexture> texture;
        if (!member.changed) {
            texture = member.weightmaps->textures[own];
        }

        for (const WeightTextureUse& use : uses) {
            if (static_cast<usize>(use.ownTexture) == own) {
                texture = built[static_cast<usize>(use.shared)];
            }
        }

        (void)textures.TryPushBack(Move(texture));
    }

    return state.world.With<TerrainComponent>(
        member.component, [&](TerrainComponent& value) noexcept -> Result<void> {
            // 배치가 손상된 component는 자리도 없다(위에서 알렸다).
            const Span<const TerrainWeightmapAllocation> allocations =
                count != 0 ? value.weightmapLayerAllocations.View()
                           : Span<const TerrainWeightmapAllocation>();
            auto made = TerrainWeightmaps::Create(allocations, Move(textures));
            if (!made) {
                return Result<void>::Failure(made.Error());
            }

            member.weightmaps = Move(made.Value());
            member.replaced = true;
            return Result<void>::Success();
        });
}

// proxy의 weightmap만 다시 만들어 넣는다. requested는 이 proxy의 weight 예약 가운데 배치가 바뀐
// component다. 오류면 어느 component도 바뀌지 않았다.
Result<void> WeightRebuildProxy(TerrainRenderProcess& state, ObjectHandle proxy,
                                Span<const ObjectHandle> requested) noexcept {
    Array<TerrainRenderListed> listed(TerrainAllocator());
    if (auto found = TerrainRenderListProxy(state, proxy, listed); !found) {
        return found;
    }

    HashSet<ObjectHandle> changedComponents(TerrainAllocator());
    for (const ObjectHandle component : requested) {
        if (auto added = changedComponents.Add(component); !added) {
            return Result<void>::Failure(added.Error());
        }
    }

    Array<TerrainRenderWeightMember> members(TerrainAllocator());
    Array<ObjectHandle> skipped(TerrainAllocator());
    for (const TerrainRenderListed& entry : listed) {
        const bool changed = changedComponents.Contains(entry.component);
        if (!entry.present) {
            if (auto added =
                    changed ? skipped.TryPushBack(entry.component) : Result<void>::Success();
                !added) {
                return added;
            }

            continue;
        }

        TerrainRenderWeightMember member;
        member.component = entry.component;
        member.key = entry.key;
        member.changed = false;
        if (auto added = members.TryPushBack(Move(member)); !added) {
            return added;
        }
    }

    uint32 builtTextures = 0;
    if (auto built = TerrainRenderBuildWeightmaps(state, members, builtTextures); !built) {
        return built;
    }

    Array<TerrainWeightmapsAssignment> assignments(TerrainAllocator());
    for (TerrainRenderWeightMember& member : members) {
        if (!member.replaced) {
            continue;
        }

        if (auto added = assignments.TryPushBack(
                TerrainWeightmapsAssignment{member.component, Move(member.weightmaps)});
            !added) {
            return added;
        }
    }

    const uint32 replaced = static_cast<uint32>(assignments.Size());
    if (auto set = state.world.With<TerrainProxy>(
            proxy,
            [&](TerrainProxy& value) noexcept { return value.SetWeightmaps(assignments.View()); });
        !set) {
        return set;
    }

    for (const ObjectHandle component : skipped) {
        TerrainRenderNoteSkipped(state, component);
    }

    ++state.outcome.weightProxies;
    state.outcome.builtWeightmaps += builtTextures;
    state.outcome.replacedWeights += replaced;
    return Result<void>::Success();
}

// 내용만 갱신할 component 하나다.
struct WeightContentEntry {
    ObjectHandle component{};
    SharedPtr<const TerrainWeightmaps> weightmaps;
    ErrorCode error = ErrorCode::None;
};

// 텍스처 하나의 바뀐 채널을 다시 쓰고 mip을 만들어 올린다. uses는 그 텍스처를 쓰는 바뀐
// component다.
Result<void> WeightUpdateTexture(TerrainRenderProcess& state,
                                 Span<const WeightContentEntry> entries,
                                 Span<const WeightTextureUse> uses) noexcept {
    const WeightContentEntry& owner = entries[uses[0].member];
    TerrainRenderTexture& texture =
        *owner.weightmaps->textures[static_cast<usize>(uses[0].ownTexture)];
    // 묶음을 넣을 때 크기를 검사했다(TerrainComponent::ValidateWeightmaps).
    platform::MemoryCopy(state.chain.Data(), texture.MipChain().Data(), state.chain.Size());
    for (const WeightTextureUse& use : uses) {
        const WeightContentEntry& entry = entries[use.member];
        if (auto written = state.world.With<TerrainComponent>(
                entry.component,
                [&](TerrainComponent& value) noexcept {
                    return WeightWriteChannels(state, value, entry.weightmaps->allocations.View(),
                                               use.ownTexture, state.chain.View());
                });
            !written) {
            return written;
        }
    }

    if (auto generated = TerrainRenderData::GenerateMips(state.texels, TerrainMipKind::Weightmap,
                                                         state.chain.View());
        !generated) {
        return generated;
    }

    return texture.UpdateRegion(state.world.GetRenderTerrainScene(), IntVec2{},
                                state.texels.ComponentTexels(), state.chain.View());
}

// 배치가 그대로인 component들의 텍스처 내용을 갱신한다. 한 텍스처는 한 번만 올린다. 오류는 자리를
// 모으지 못한 할당 실패다(entries의 error에는 텍스처마다의 오류가 있다).
Result<void> WeightUpdateContents(TerrainRenderProcess& state,
                                  Array<WeightContentEntry>& entries) noexcept {
    Array<WeightTextureUse> uses(TerrainAllocator());
    for (usize index = 0; index < entries.Size(); ++index) {
        const TerrainWeightmaps& weightmaps = *entries[index].weightmaps;
        for (usize texture = 0; texture < weightmaps.textures.Size(); ++texture) {
            if (auto added =
                    uses.TryPushBack(WeightTextureUse{.texture = weightmaps.textures[texture].Get(),
                                                      .member = index,
                                                      .ownTexture = static_cast<int32>(texture)});
                !added) {
                return added;
            }
        }
    }

    WeightGroupUses(uses.View());
    for (usize first = 0; first < uses.Size();) {
        const usize end = WeightGroupEnd(uses.View(), first);
        const Span<const WeightTextureUse> group = uses.View().Slice(first, end - first);
        auto updated = WeightUpdateTexture(state, entries.View(), group);
        if (updated) {
            ++state.outcome.updatedWeightmaps;
        }

        for (const WeightTextureUse& use : group) {
            WeightContentEntry& entry = entries[use.member];
            if (!updated && entry.error == ErrorCode::None) {
                entry.error = updated.Error();
            }
        }

        first = end;
    }

    return Result<void>::Success();
}

} // namespace

Result<void> TerrainRenderBuildWeightmaps(TerrainRenderProcess& state,
                                          Array<TerrainRenderWeightMember>& members,
                                          uint32& builtTextures) noexcept {
    algo::Sort(members.View(), [](const TerrainRenderWeightMember& left,
                                  const TerrainRenderWeightMember& right) noexcept {
        return left.key.y != right.key.y ? left.key.y < right.key.y : left.key.x < right.key.x;
    });
    Array<WeightTextureUse> uses(TerrainAllocator());
    Array<uint8> channels(TerrainAllocator());
    if (auto collected = WeightCollectUses(state, members, uses, channels); !collected) {
        return collected;
    }

    Array<SharedPtr<TerrainRenderTexture>> built(TerrainAllocator());
    if (auto made = WeightBuildTextures(state, members.View(), uses.View(), channels.View(), built);
        !made) {
        return made;
    }

    // component마다 이어 놓는다. 자리가 없는 바뀐 component도 빈 묶음을 받는다.
    algo::Sort(uses.View(),
               [](const WeightTextureUse& left, const WeightTextureUse& right) noexcept {
                   return left.member != right.member ? left.member < right.member
                                                      : left.ownTexture < right.ownTexture;
               });
    usize first = 0;
    for (usize index = 0; index < members.Size(); ++index) {
        usize end = first;
        while (end < uses.Size() && uses[end].member == index) {
            ++end;
        }

        if (members[index].changed || end != first) {
            if (auto replaced = WeightReplaceSet(
                    state, members[index], uses.View().Slice(first, end - first), built.View());
                !replaced) {
                return replaced;
            }
        }

        first = end;
    }

    builtTextures = static_cast<uint32>(built.Size());
    return Result<void>::Success();
}

void TerrainRenderUpdateWeights(TerrainRenderProcess& state,
                                Span<const ObjectHandle> components) noexcept {
    // 자리를 모으지 못하면 예약을 모두 되돌린다.
    const auto failAll = [&](ErrorCode error) noexcept {
        if (!components.IsEmpty()) {
            TerrainRenderFail(state, state.failed.weightComponents, components, components[0],
                              "component weights", error);
        }
    };

    struct Pending {
        ObjectHandle component{};
        ObjectHandle owner{};
        // 필드의 배치가 그리는 묶음의 배치와 같다.
        bool sameAllocations = false;
    };

    Array<Pending> pending(TerrainAllocator());
    Array<ObjectHandle> proxies(TerrainAllocator());
    Array<WeightContentEntry> contents(TerrainAllocator());
    if (auto reserved = pending.TryReserve(components.Size()); !reserved) {
        return failAll(reserved.Error());
    }

    for (const ObjectHandle component : components) {
        Pending entry;
        entry.component = component;
        auto read =
            state.world.With<TerrainComponent>(component, [&](TerrainComponent& value) noexcept {
                entry.owner = value.GetOwner();
                entry.sameAllocations =
                    value.Weightmaps() &&
                    value.Weightmaps()->HasAllocations(value.weightmapLayerAllocations.View());
            });
        if (!read) {
            // World API 밖에서 파괴된 component는 할 일이 없다(색인 정리가 Warning을 남긴다).
            if (read.Error() != ErrorCode::StaleHandle) {
                const ObjectHandle one[] = {component};
                TerrainRenderFail(state, state.failed.weightComponents, one, component,
                                  "component weights", read.Error());
            }

            continue;
        }

        (void)pending.TryPushBack(entry);
        if (!entry.sameAllocations && !proxies.Contains(entry.owner)) {
            if (auto added = proxies.TryPushBack(entry.owner); !added) {
                return failAll(added.Error());
            }
        }
    }

    Array<ObjectHandle> requested(TerrainAllocator());
    if (auto reserved = requested.TryReserve(pending.Size()); !reserved) {
        return failAll(reserved.Error());
    }

    if (auto reserved = contents.TryReserve(pending.Size()); !reserved) {
        return failAll(reserved.Error());
    }

    for (const ObjectHandle proxy : proxies) {
        requested.Clear();
        for (const Pending& entry : pending) {
            if (entry.owner == proxy && !entry.sameAllocations) {
                (void)requested.TryPushBack(entry.component);
            }
        }

        auto rebuilt = WeightRebuildProxy(state, proxy, requested.View());
        if (rebuilt) {
            continue;
        }

        // proxy가 사라졌으면 할 일이 없다.
        auto alive = state.world.With<TerrainProxy>(proxy, [](TerrainProxy&) noexcept {});
        if (alive || alive.Error() != ErrorCode::StaleHandle) {
            TerrainRenderFail(state, state.failed.weightComponents, requested.View(), proxy,
                              "terrain actor weights", rebuilt.Error());
        }
    }

    requested.Clear();
    for (const Pending& entry : pending) {
        if (!entry.sameAllocations) {
            continue;
        }

        // 위에서 이웃과 나누던 텍스처를 새로 받았을 수 있으므로 지금 묶음을 읽는다.
        WeightContentEntry content;
        content.component = entry.component;
        bool present = false;
        (void)state.world.With<TerrainComponent>(entry.component,
                                                 [&](TerrainComponent& value) noexcept {
                                                     content.weightmaps = value.Weightmaps();
                                                     present = value.EditData() != nullptr;
                                                 });
        if (!present || !content.weightmaps) {
            TerrainRenderNoteSkipped(state, entry.component);
            continue;
        }

        (void)requested.TryPushBack(entry.component);
        (void)contents.TryPushBack(Move(content));
    }

    if (auto updated = WeightUpdateContents(state, contents); !updated) {
        if (!requested.IsEmpty()) {
            TerrainRenderFail(state, state.failed.weightComponents, requested.View(), requested[0],
                              "component weights", updated.Error());
        }

        return;
    }

    for (const WeightContentEntry& entry : contents) {
        if (entry.error != ErrorCode::None) {
            const ObjectHandle one[] = {entry.component};
            TerrainRenderFail(state, state.failed.weightComponents, one, entry.component,
                              "component weights", entry.error);
            continue;
        }

        ++state.outcome.updatedWeights;
        // 텍스처의 내용만 바뀌었으므로 보낸 값은 그대로다. 앞서 보내기에 실패한 component는 자료
        // 갱신이 다시 보낸다(TerrainComponent::UpdateHeightmap과 같다).
        (void)state.world.With<TerrainComponent>(entry.component,
                                                 [](TerrainComponent& value) noexcept {
                                                     if (!value.IsRenderSent()) {
                                                         value.ResendRenderValues();
                                                     }
                                                 });
    }
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
