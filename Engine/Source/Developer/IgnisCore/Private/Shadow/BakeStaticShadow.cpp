#include <IgnisCore/Backend/BakeStaticShadow.h>

#include <IgnisCore/Backend/BakeShadowUpsample.h>
#include <IgnisCore/Backend/BakeUnitFile.h>
#include <IgnisCore/Estimate/BakeLightReach.h>
#include <IgnisCore/Estimate/BakeSampleCounts.h>

#include "../Scene/BakeLightsNear.h"
#include "BakeAreaShadow.h"
#include "BakeDistanceField.h"
#include "BakeShadowWidth.h"

namespace rocks::ignis {

namespace BakeStaticShadow_cpp {

// 그림자를 끈 광원은 texel마다 값만 쓴다.
constexpr uint64 UnshadowedWork = 1;

bool UsesArea(const BakeLight& light) noexcept {
    return light.castShadow && light.useAreaShadowsForStationaryLight;
}

// 광원 하나의 일이다(texel마다).
uint64 WorkPerTexel(const BakeScene& scene, const BakeLight& light) noexcept {
    if (!light.castShadow) {
        return UnshadowedWork;
    }

    return light.useAreaShadowsForStationaryLight ? BakeShadowSamples(scene.settings)
                                                  : BakeShadowFieldWork;
}

// 채널이 있고 인스턴스의 상자를 비추는 광원마다 action(번호)을 부른다.
template <class Action>
void ForEachLight(const BakeScene& scene, uint32 allocation, const Action& action) noexcept {
    ForEachBakeLightNear(scene, allocation, [&](uint32 light) noexcept {
        if (scene.shadowChannels[light] != NoShadowMapChannel) {
            action(light);
        }
    });
}

// 단위 하나를 굽는 상태다.
class ShadowBaker {
public:
    ShadowBaker(const BakeShadowContext& context, const BakeWorkUnit& unit) noexcept
        : context_(&context), texels_(context.Memory()), data_(context.Memory()) {
        data_.unit = unit;
    }

    ErrorCode Run() noexcept {
        if (const ErrorCode error = ListLights(); error != ErrorCode::None) {
            return error;
        }

        if (const ErrorCode error = texels_.Build(*context_, needsArea_);
            error != ErrorCode::None) {
            return error;
        }

        for (BakeShadowLight& light : data_.lights) {
            if (const ErrorCode error = BakeLightShadow(light); error != ErrorCode::None) {
                return error;
            }
        }

        return ErrorCode::None;
    }

    BakeShadowUnitData TakeData() noexcept {
        return static_cast<BakeShadowUnitData&&>(data_);
    }

private:
    ErrorCode ListLights() noexcept {
        const BakeScene& scene = context_->Scene();
        ErrorCode error = ErrorCode::None;
        RunDeterministicBody([&]() noexcept {
            ForEachLight(scene, context_->AllocationIndex(), [&](uint32 light) noexcept {
                BakeShadowLight entry;
                entry.light = light;
                entry.channel = static_cast<uint32>(scene.shadowChannels[light]);
                needsArea_ = needsArea_ || UsesArea(scene.lights[light]);
                needsField_ = needsField_ ||
                              (scene.lights[light].castShadow && !UsesArea(scene.lights[light]));
                error = data_.lights.TryPushBack(entry) ? error : ErrorCode::OutOfMemory;
            });
        });
        if (needsField_) {
            upsample_ = MeasureBakeShadowUpsample(scene, context_->AllocationIndex());
        }

        return error;
    }

    ErrorCode BakeLightShadow(BakeShadowLight& light) noexcept {
        const BakeLight& source = context_->Scene().lights[light.light];
        BakeLightEmitter emitter;
        RunDeterministicBody([&]() noexcept { emitter = MakeBakeLightEmitter(source); });
        if (!source.castShadow) {
            return WriteUnshadowed(emitter, light);
        }

        if (source.useAreaShadowsForStationaryLight) {
            BakeAreaShadow area(*context_, texels_, emitter,
                                BakeShadowSamples(context_->Scene().settings));
            return Write(area, BakeShadowState::AreaShadow, 0, light);
        }

        BakeDistanceField field(*context_, texels_, emitter, upsample_);
        return Write(field, BakeShadowState::DistanceField,
                     BakeShadowHighWork + BakeShadowSpreadWork, light);
    }

    // skippedWork는 무관할 때 하지 않는 일이다(texel마다).
    template <class Shadow>
    ErrorCode Write(Shadow& shadow, BakeShadowState state, uint64 skippedWork,
                    BakeShadowLight& light) noexcept {
        if (const ErrorCode error = shadow.FindVisibility(); error != ErrorCode::None) {
            return error;
        }

        if (!shadow.IsRelevant()) {
            context_->Splitter().AddProgress(context_->TexelCount() * skippedWork);
            return ErrorCode::None;
        }

        light.state = state;
        Array<float>& channel = data_.channels[light.channel];
        if (!PrepareChannel(channel)) {
            return ErrorCode::OutOfMemory;
        }

        // 채널에는 폭이 하나뿐이다. 가장 넓은 폭에 맞춰 이미 쓴 값과 새 값의 기울기를 키운다
        // (Docs/Design/Ignis 14.15.7절).
        const float width = context_->Scene().lights[light.light].uniformPenumbraSize;
        float& channelWidth = channelWidths_[light.channel];
        if (channelWidth > 0.0f && width > channelWidth) {
            if (const ErrorCode error = Steepen(channel, width / channelWidth);
                error != ErrorCode::None) {
                return error;
            }
        }

        channelWidth = math::Max(channelWidth, width);
        return shadow.WriteTo(channel, channelWidth / width);
    }

    ErrorCode Steepen(Array<float>& channel, float gain) const noexcept {
        const uint32 resolution = context_->Resolution();
        return context_->Splitter().ForEach(resolution, [&](usize row) noexcept {
            for (uint32 x = 0; x < resolution; ++x) {
                float& value = channel[context_->TexelAt(x, static_cast<uint32>(row))];
                if (value != BakeShadowNotCovered) {
                    value = SteepenBakeShadow(value, gain);
                }
            }

            return ErrorCode::None;
        });
    }

    // 표면을 비추지만 그림자가 없는 광원이다. 덮은 texel에 1을 쓴다(결정 IGD85).
    ErrorCode WriteUnshadowed(const BakeLightEmitter& emitter, BakeShadowLight& light) noexcept {
        const uint32 resolution = context_->Resolution();
        Array<uint8> isRowReached(context_->Memory());
        Array<float>& channel = data_.channels[light.channel];
        const bool isNewChannel = channel.IsEmpty();
        if (!isRowReached.TryResize(resolution) || !PrepareChannel(channel)) {
            return ErrorCode::OutOfMemory;
        }

        const ErrorCode error = context_->Splitter().ForEach(resolution, [&](usize row) noexcept {
            for (uint32 x = 0; x < resolution; ++x) {
                const usize texel = context_->TexelAt(x, static_cast<uint32>(row));
                if (!texels_.HasPoint(texel) ||
                    !DoesBakeLightReach(emitter, texels_.PointAt(texel).position)) {
                    continue;
                }

                isRowReached[row] = 1;
                if (channel[texel] == BakeShadowNotCovered) {
                    channel[texel] = 1.0f;
                }
            }

            context_->Splitter().AddProgress(resolution * UnshadowedWork);
            return ErrorCode::None;
        });
        for (const uint8 isReached : isRowReached) {
            light.state = isReached != 0 ? BakeShadowState::Unshadowed : light.state;
        }

        if (light.state == BakeShadowState::Irrelevant && isNewChannel) {
            channel.Clear();
        }

        return error;
    }

    bool PrepareChannel(Array<float>& channel) const noexcept {
        if (!channel.IsEmpty()) {
            return true;
        }

        if (!channel.TryResize(context_->TexelCount())) {
            return false;
        }

        for (float& value : channel) {
            value = BakeShadowNotCovered;
        }

        return true;
    }

    const BakeShadowContext* context_;
    BakeShadowTexels texels_;
    BakeShadowUnitData data_;
    // 채널에 값을 쓴 광원 가운데 가장 넓은 폭이다. 없으면 0이다.
    float channelWidths_[StaticShadowChannelCount] = {};
    uint32 upsample_ = 1;
    bool needsArea_ = false;
    bool needsField_ = false;
};

} // namespace BakeStaticShadow_cpp

Result<BakeShadowUnitData> BakeStaticShadow(const BakeScene& scene, const BakeWorkUnit& unit,
                                            const BakeTileTriangles& tiles, BakeBackend& backend,
                                            BakeWorkSplitter& splitter, const CancelToken& cancel,
                                            Allocator& allocator) noexcept {
    if (unit.kind != BakeWorkUnitKind::StaticShadow || tiles.Allocation() != unit.allocation ||
        unit.rect != WholeBakeAllocation(scene.allocations[unit.allocation]) ||
        unit.rect.width > BakeMaxShadowResolution) {
        return Result<BakeShadowUnitData>::Failure(ErrorCode::InvalidArgument);
    }

    const BakeShadowContext context(scene, tiles, backend, splitter, cancel, allocator);
    BakeStaticShadow_cpp::ShadowBaker baker(context, unit);
    const ErrorCode error = baker.Run();
    return error == ErrorCode::None ? Result<BakeShadowUnitData>::Success(baker.TakeData())
                                    : Result<BakeShadowUnitData>::Failure(error);
}

uint64 MeasureBakeShadowWork(const BakeScene& scene, const BakeWorkUnit& unit) noexcept {
    uint64 perTexel = 0;
    RunDeterministicBody([&]() noexcept {
        BakeStaticShadow_cpp::ForEachLight(scene, unit.allocation, [&](uint32 light) noexcept {
            perTexel += BakeStaticShadow_cpp::WorkPerTexel(scene, scene.lights[light]);
        });
    });
    return perTexel * unit.rect.TexelCount();
}

} // namespace rocks::ignis
