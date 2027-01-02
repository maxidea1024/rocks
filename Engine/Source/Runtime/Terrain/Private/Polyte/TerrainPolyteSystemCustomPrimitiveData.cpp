// 지형 component의 custom primitive data를 묶음의 Polyte 메시에 옮긴다(Docs/Design/Renderer
// 58.7절).
#include <Terrain/Components/TerrainComponent.generated.h>
#include <Terrain/Polyte/TerrainPolyteComponent.generated.h>
#include <Terrain/Polyte/TerrainPolyteComponent.h>

#include "../TerrainLog.h"
#include "TerrainPolyteSystemState.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <World/World.h>

namespace rocks {

namespace {

// 모든 번호의 값이다. component가 주지 않은 번호는 0이다.
struct PolyteCustomPrimitiveData {
    float values[PrimitiveComponent::MaxCustomPrimitiveDataFloats] = {};

    static PolyteCustomPrimitiveData Of(const TerrainComponent& component) noexcept {
        PolyteCustomPrimitiveData out;
        const Span<const float> source = component.CustomPrimitiveData();
        for (usize index = 0; index < source.Size(); ++index) {
            // 손으로 고친 파일의 값은 유한하지 않을 수 있다. 렌더러처럼 0으로 본다.
            out.values[index] = math::IsFinite(source[index]) ? source[index] : 0.0f;
        }

        return out;
    }

    bool operator==(const PolyteCustomPrimitiveData& other) const noexcept {
        bool same = true;
        for (usize index = 0; index < PrimitiveComponent::MaxCustomPrimitiveDataFloats; ++index) {
            same = same && values[index] == other.values[index];
        }

        return same;
    }

    // 마지막 0이 아닌 값까지의 수다.
    usize Count() const noexcept {
        usize count = PrimitiveComponent::MaxCustomPrimitiveDataFloats;
        while (count > 0 && values[count - 1] == 0.0f) {
            --count;
        }

        return count;
    }
};

} // namespace

void TerrainPolyteSystem::CustomPrimitiveDataChanged(ObjectHandle mesh) noexcept {
    if (!state_ || mesh.IsNull()) {
        return;
    }

    for (const UniquePtr<TerrainPolyteEntry>& entry : state_->entries) {
        if (entry->mesh == mesh) {
            entry->hasNewCustomPrimitiveData = true;
            state_->hasNewCustomPrimitiveData = true;
            return;
        }
    }
}

void TerrainPolyteSystem::State::SyncChangedCustomPrimitiveData(World& world) noexcept {
    if (!hasNewCustomPrimitiveData) {
        return;
    }

    hasNewCustomPrimitiveData = false;
    for (const UniquePtr<TerrainPolyteEntry>& entry : entries) {
        if (!entry->hasNewCustomPrimitiveData) {
            continue;
        }

        // 메시가 없거나 끊긴 묶음은 메시를 다시 보일 때 옮긴다.
        if (entry->mesh.IsNull() || !entry->isLinked) {
            entry->hasNewCustomPrimitiveData = false;
        } else if (!SyncCustomPrimitiveData(world, *entry)) {
            hasNewCustomPrimitiveData = true;
        }
    }
}

Result<void>
TerrainPolyteSystem::State::SyncCustomPrimitiveData(World& world,
                                                    TerrainPolyteEntry& entry) noexcept {
    PolyteCustomPrimitiveData shared;
    bool isMixed = false;
    for (usize index = 0; index < entry.members.Size(); ++index) {
        PolyteCustomPrimitiveData member;
        auto read = world.With<TerrainComponent>(entry.members[index],
                                                 [&](const TerrainComponent& value) noexcept {
                                                     member = PolyteCustomPrimitiveData::Of(value);
                                                 });
        if (!read) {
            return Result<void>::Failure(read.Error());
        }

        if (index == 0) {
            shared = member;
        }

        isMixed = isMixed || !(member == shared);
    }

    if (isMixed) {
        shared = PolyteCustomPrimitiveData{};
        if (!reportedCustomPrimitiveData.Contains(entry.terrain)) {
            Log::Warning(terrain::LogTerrain,
                         "Terrain {Terrain} has Polyte groups whose components hold different "
                         "custom primitive data; their Polyte meshes read zeros",
                         entry.terrain);
            // 적지 못하면 다음에 한 번 더 알린다.
            (void)reportedCustomPrimitiveData.TryPushBack(entry.terrain);
        }
    }

    auto written = world.With<TerrainPolyteComponent>(
        entry.mesh, [&](TerrainPolyteComponent& mesh) noexcept -> Result<void> {
            // 앞서 준 번호가 더 많으면 0으로 덮는다.
            const usize count = math::Max(shared.Count(), mesh.CustomPrimitiveData().Size());
            return mesh.SetCustomPrimitiveData(0, Span<const float>(shared.values, count));
        });
    if (written) {
        entry.hasNewCustomPrimitiveData = false;
    }

    return written;
}

} // namespace rocks
