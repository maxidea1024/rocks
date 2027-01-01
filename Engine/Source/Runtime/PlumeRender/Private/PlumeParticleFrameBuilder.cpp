#include "PlumeParticleFrameBuilder.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Math/MathUtility.h>
#include <EnginePlume/PlumeSystemRuntimeData.h>
#include <Platform/Memory.h>
#include <Plume/ParticleBuffer.h>
#include <Plume/ParticleSet.h>
#include <Plume/PlumeEmitterInstance.h>
#include <Plume/PlumeLimits.h>
#include <Plume/PlumeSystemInstance.h>
#include <RenderData/RenderRibbonBatch.h>
#include <WorldIntegration/Materials/MaterialRenderInfo.h>

#include "PlumeRenderLog.h"
#include "PlumeRendererStates.h"
#include "PlumeSpriteMaterials.h"

// 입자 묶음 만들기다(Sprite: Docs/Design/Plume/10-Renderers/10.18-Pu6cRenderData.ko.md 10.18.5절 —
// UE FNiagaraRendererSprites GenerateDynamicData NRS:1238–1290, CreateViewUniformBuffer
// NRS:535–852, Ribbon: 10.21-Pu7eRenderConnection.ko.md 10.21.4절 — UE FNiagaraRendererRibbons
// GenerateDynamicData NIR:1006–1086, SetupMeshBatchAndCollectorResourceForView NIR:2232–2320).
namespace rocks {

namespace {

// 렌더러 속성이 없는 자리다(CustomSorting — 정렬로 간다).
constexpr uint8 SpriteFrameNoAttribute = 0xFF;
// 이전 자리가 아닌 자리의 원 자리 표시다.
constexpr uint8 SpriteFrameNoCurrent = 0xFF;

// layout 자리(PlumeSpriteLayoutSlot 차례)마다 렌더러 속성과 이전 자리의 원 자리다.
struct SpriteFrameSlot {
    uint8 attribute;
    uint8 current;
};

constexpr SpriteFrameSlot SpriteFrameSlots[PlumeSpriteLayoutSlotCount] = {
    {static_cast<uint8>(render::RenderSpriteAttribute::Position), SpriteFrameNoCurrent},
    {static_cast<uint8>(render::RenderSpriteAttribute::Color), SpriteFrameNoCurrent},
    {static_cast<uint8>(render::RenderSpriteAttribute::Velocity), SpriteFrameNoCurrent},
    {static_cast<uint8>(render::RenderSpriteAttribute::Rotation), SpriteFrameNoCurrent},
    {static_cast<uint8>(render::RenderSpriteAttribute::Size), SpriteFrameNoCurrent},
    {static_cast<uint8>(render::RenderSpriteAttribute::Facing), SpriteFrameNoCurrent},
    {static_cast<uint8>(render::RenderSpriteAttribute::Alignment), SpriteFrameNoCurrent},
    {static_cast<uint8>(render::RenderSpriteAttribute::SubImage), SpriteFrameNoCurrent},
    {static_cast<uint8>(render::RenderSpriteAttribute::DynamicParameter0), SpriteFrameNoCurrent},
    {static_cast<uint8>(render::RenderSpriteAttribute::DynamicParameter1), SpriteFrameNoCurrent},
    {static_cast<uint8>(render::RenderSpriteAttribute::DynamicParameter2), SpriteFrameNoCurrent},
    {static_cast<uint8>(render::RenderSpriteAttribute::DynamicParameter3), SpriteFrameNoCurrent},
    {static_cast<uint8>(render::RenderSpriteAttribute::CameraOffset), SpriteFrameNoCurrent},
    {static_cast<uint8>(render::RenderSpriteAttribute::UvScale), SpriteFrameNoCurrent},
    {static_cast<uint8>(render::RenderSpriteAttribute::Pivot), SpriteFrameNoCurrent},
    {static_cast<uint8>(render::RenderSpriteAttribute::MaterialRandom), SpriteFrameNoCurrent},
    {SpriteFrameNoAttribute, SpriteFrameNoCurrent},
    {static_cast<uint8>(render::RenderSpriteAttribute::NormalizedAge), SpriteFrameNoCurrent},
    {static_cast<uint8>(render::RenderSpriteAttribute::PreviousPosition),
     static_cast<uint8>(PlumeSpriteLayoutSlot::Position)},
    {static_cast<uint8>(render::RenderSpriteAttribute::PreviousVelocity),
     static_cast<uint8>(PlumeSpriteLayoutSlot::Velocity)},
    {static_cast<uint8>(render::RenderSpriteAttribute::PreviousRotation),
     static_cast<uint8>(PlumeSpriteLayoutSlot::Rotation)},
    {static_cast<uint8>(render::RenderSpriteAttribute::PreviousSize),
     static_cast<uint8>(PlumeSpriteLayoutSlot::Size)},
    {static_cast<uint8>(render::RenderSpriteAttribute::PreviousFacing),
     static_cast<uint8>(PlumeSpriteLayoutSlot::Facing)},
    {static_cast<uint8>(render::RenderSpriteAttribute::PreviousAlignment),
     static_cast<uint8>(PlumeSpriteLayoutSlot::Alignment)},
    {static_cast<uint8>(render::RenderSpriteAttribute::PreviousCameraOffset),
     static_cast<uint8>(PlumeSpriteLayoutSlot::CameraOffset)},
    {static_cast<uint8>(render::RenderSpriteAttribute::PreviousPivot),
     static_cast<uint8>(PlumeSpriteLayoutSlot::PivotOffset)},
};

// dynamic parameter 하나의 성분 bit다(번호 × 4 + 성분 — UE MaterialParamValidMask).
constexpr uint32 SpriteFrameParamMask = 0xFu;
constexpr uint32 SpriteFrameParamComponents = 4;

// 자리 하나가 읽는 성분 수다(CustomSorting은 float 하나).
uint32 SpriteFrameComponents(uint32 slot) noexcept {
    const uint8 attribute = SpriteFrameSlots[slot].attribute;
    if (attribute == SpriteFrameNoAttribute) {
        return 1;
    }

    return render::RenderSpriteAttributeComponents(
        static_cast<render::RenderSpriteAttribute>(attribute));
}

// 이번 묶음이 복사할 자리인가(이전 자리는 정밀 motion vector일 때만 — NRS:154·703, CustomSorting은
// custom 정렬일 때만 — UE RendererLayoutWithCustomSort, NRS:296–298).
bool SpriteFrameCopies(const PlumeSpriteLayout& layout, PlumeSortMode sortMode,
                       uint32 slot) noexcept {
    if (slot >= PlumeSpriteLayoutDefaultSlotCount && !layout.PreciseMotionVectors()) {
        return false;
    }

    if (slot == static_cast<uint32>(PlumeSpriteLayoutSlot::CustomSorting) &&
        sortMode != PlumeSortMode::CustomAscending && sortMode != PlumeSortMode::CustomDescending) {
        return false;
    }

    return layout.Column(static_cast<PlumeSpriteLayoutSlot>(slot)).Found();
}

render::RenderParticleSortMode SpriteFrameSortMode(PlumeSortMode mode) noexcept {
    switch (mode) {
    case PlumeSortMode::None:
        break;
    case PlumeSortMode::ViewDepth:
        return render::RenderParticleSortMode::ViewDepth;
    case PlumeSortMode::ViewDistance:
        return render::RenderParticleSortMode::ViewDistance;
    case PlumeSortMode::CustomAscending:
        return render::RenderParticleSortMode::CustomAscending;
    case PlumeSortMode::CustomDescending:
        return render::RenderParticleSortMode::CustomDescending;
    }

    return render::RenderParticleSortMode::None;
}

// 읽은 binding 값을 기본값으로 바꾼다(Default는 슬롯 기본값을 그대로 둔다 — UE
// GetParameterValueOrDefault).
void SpriteFrameApplyValue(render::RenderSpriteAttributes& attributes,
                           render::RenderSpriteAttribute attribute,
                           const PlumeRendererParameterValue& value) noexcept {
    if (value.state == PlumeRendererParameterState::Default) {
        return;
    }

    attributes.SetDefault(attribute,
                          Vec4(value.floats[0], value.floats[1], value.floats[2], value.floats[3]));
}

// count개 값 한 성분을 복사한다.
template <class T>
void SpriteFrameCopy(Span<T> out, uint32 first, uint32 component, uint32 count,
                     const T* source) noexcept {
    platform::MemoryCopy(out.Data() + first + static_cast<usize>(component) * count, source,
                         static_cast<usize>(count) * sizeof(T));
}

// 열 하나(components 성분, 입자 count개)를 묶음 값 배열 끝(cursor)에 복사하고 묶음 안 offset을
// 돌려준다(half 열이면 half bit를 켠 halfValues 성분 번호). 종류마다 묶음이 읽는 열을 이 함수로
// 이어 붙인다(10.21.2절 — 열 복사는 공용).
uint32 FrameCopyColumn(const ParticleBuffer& buffer, const PlumeRendererColumn& column,
                       uint32 components, uint32 count, Span<float> values, Span<uint16> halves,
                       uint32 firstValue, uint32 firstHalf, uint32& floatCursor,
                       uint32& halfCursor) noexcept {
    for (uint32 component = 0; component < components; ++component) {
        if (column.half) {
            SpriteFrameCopy(halves, firstHalf, halfCursor + component, count,
                            buffer.HalfComponent(column.column + component));
        } else {
            SpriteFrameCopy(values, firstValue, floatCursor + component, count,
                            buffer.FloatComponent(column.column + component));
        }
    }

    uint32 offset = 0;
    if (column.half) {
        offset = halfCursor | render::RenderParticleHalfAttribute;
        halfCursor += components;
    } else {
        offset = floatCursor;
        floatCursor += components;
    }

    return offset;
}

// Ribbon layout 자리(PlumeRibbonLayoutSlot 차례)마다 렌더러 속성과 이전 자리의 원 자리다(이전 넷의
// 차례가 layout과 RenderRibbonAttribute에서 다르다 — Facing·Twist).
constexpr SpriteFrameSlot RibbonFrameSlots[PlumeRibbonLayoutSlotCount] = {
    {static_cast<uint8>(render::RenderRibbonAttribute::Position), SpriteFrameNoCurrent},
    {static_cast<uint8>(render::RenderRibbonAttribute::Velocity), SpriteFrameNoCurrent},
    {static_cast<uint8>(render::RenderRibbonAttribute::Color), SpriteFrameNoCurrent},
    {static_cast<uint8>(render::RenderRibbonAttribute::Width), SpriteFrameNoCurrent},
    {static_cast<uint8>(render::RenderRibbonAttribute::Twist), SpriteFrameNoCurrent},
    {static_cast<uint8>(render::RenderRibbonAttribute::Facing), SpriteFrameNoCurrent},
    {static_cast<uint8>(render::RenderRibbonAttribute::NormalizedAge), SpriteFrameNoCurrent},
    {static_cast<uint8>(render::RenderRibbonAttribute::MaterialRandom), SpriteFrameNoCurrent},
    {static_cast<uint8>(render::RenderRibbonAttribute::DynamicParameter0), SpriteFrameNoCurrent},
    {static_cast<uint8>(render::RenderRibbonAttribute::DynamicParameter1), SpriteFrameNoCurrent},
    {static_cast<uint8>(render::RenderRibbonAttribute::DynamicParameter2), SpriteFrameNoCurrent},
    {static_cast<uint8>(render::RenderRibbonAttribute::DynamicParameter3), SpriteFrameNoCurrent},
    {static_cast<uint8>(render::RenderRibbonAttribute::DistanceFromStart), SpriteFrameNoCurrent},
    {static_cast<uint8>(render::RenderRibbonAttribute::U0Override), SpriteFrameNoCurrent},
    {static_cast<uint8>(render::RenderRibbonAttribute::V0RangeOverride), SpriteFrameNoCurrent},
    {static_cast<uint8>(render::RenderRibbonAttribute::U1Override), SpriteFrameNoCurrent},
    {static_cast<uint8>(render::RenderRibbonAttribute::V1RangeOverride), SpriteFrameNoCurrent},
    {static_cast<uint8>(render::RenderRibbonAttribute::PreviousPosition),
     static_cast<uint8>(PlumeRibbonLayoutSlot::Position)},
    {static_cast<uint8>(render::RenderRibbonAttribute::PreviousWidth),
     static_cast<uint8>(PlumeRibbonLayoutSlot::Width)},
    {static_cast<uint8>(render::RenderRibbonAttribute::PreviousFacing),
     static_cast<uint8>(PlumeRibbonLayoutSlot::Facing)},
    {static_cast<uint8>(render::RenderRibbonAttribute::PreviousTwist),
     static_cast<uint8>(PlumeRibbonLayoutSlot::Twist)},
};

// Ribbon 자리 하나가 읽는 성분 수다.
uint32 RibbonFrameComponents(uint32 slot) noexcept {
    return render::RenderRibbonAttributeComponents(
        static_cast<render::RenderRibbonAttribute>(RibbonFrameSlots[slot].attribute));
}

// 이번 Ribbon 묶음이 복사할 자리인가(이전 자리는 정밀 motion vector일 때만 — layout도 그때만
// 채운다).
bool RibbonFrameCopies(const PlumeRibbonLayout& layout, uint32 slot) noexcept {
    if (slot >= PlumeRibbonLayoutDefaultSlotCount && !layout.PreciseMotionVectors()) {
        return false;
    }

    return layout.Column(static_cast<PlumeRibbonLayoutSlot>(slot)).Found();
}

render::RenderRibbonUvDistribution
RibbonFrameDistribution(PlumeRibbonUvDistributionMode mode) noexcept {
    switch (mode) {
    case PlumeRibbonUvDistributionMode::ScaledUniformly:
        return render::RenderRibbonUvDistribution::ScaledUniformly;
    case PlumeRibbonUvDistributionMode::ScaledUsingRibbonSegmentLength:
        return render::RenderRibbonUvDistribution::ScaledUsingRibbonLength;
    case PlumeRibbonUvDistributionMode::TiledOverRibbonLength:
        return render::RenderRibbonUvDistribution::TiledOverRibbonLength;
    case PlumeRibbonUvDistributionMode::TiledFromStartOverRibbonLength:
        break;
    }

    return render::RenderRibbonUvDistribution::TiledFromStartOverRibbonLength;
}

render::RenderRibbonFacing RibbonFrameFacing(PlumeRibbonFacingMode mode) noexcept {
    switch (mode) {
    case PlumeRibbonFacingMode::Screen:
        return render::RenderRibbonFacing::Screen;
    case PlumeRibbonFacingMode::Custom:
        return render::RenderRibbonFacing::Custom;
    case PlumeRibbonFacingMode::CustomSideVector:
        break;
    }

    return render::RenderRibbonFacing::CustomSideVector;
}

// UV 채널 설정이다(V 배율·offset은 UV 설정 y — U는 리본마다 RenderRibbonInfo).
render::RenderRibbonUv RibbonFrameUv(const PlumeRibbonUvSettings& uv) noexcept {
    render::RenderRibbonUv out;
    out.distribution = RibbonFrameDistribution(uv.distributionMode);
    out.vScale = static_cast<float>(uv.scale.y);
    out.vOffset = static_cast<float>(uv.offset.y);
    return out;
}

// 나눔 설정이다(10.15.9절 — UE NIR:1939–1948, 고정 나눔 0은 1 — PUD230).
void RibbonFrameTessellation(const PlumeRibbonTessellationSettings& settings,
                             const PlumeRibbonTessellationSmoothing& smoothing,
                             render::RenderRibbonTessellation& out) noexcept {
    switch (settings.mode) {
    case PlumeRibbonTessellationMode::Automatic:
        out.automatic = true;
        out.constantFactor = false;
        break;
    case PlumeRibbonTessellationMode::Custom:
        out.automatic = false;
        out.maxFactor = static_cast<uint32>(math::Max(1, settings.customFactor));
        out.constantFactor = settings.useConstantFactor;
        out.minAngle = settings.minAngleRadians;
        out.screenSpace = settings.screenSpace && !settings.useConstantFactor;
        break;
    case PlumeRibbonTessellationMode::Disabled:
        out.automatic = false;
        out.maxFactor = 1;
        out.constantFactor = false;
        break;
    }

    out.segmentAngle = smoothing.angle;
    out.segmentCurvature = smoothing.curvature;
    out.twistAngle = smoothing.twistAngle;
    out.twistCurvature = smoothing.twistCurvature;
    // LOD 거리 덮어쓰기는 PU16이다.
    out.distanceOverride = -1.0f;
}

// 배열을 arena로 옮긴다(packet 수명 동안 남는다 — 보관 자료는 다음 tick에 바뀐다).
template <class T>
Result<Span<const T>> FrameArenaCopy(FrameArena& arena, const Array<T>& source) noexcept {
    auto made = arena.TryNewArray<T>(source.Size());
    if (!made) {
        return Result<Span<const T>>::Failure(made.Error());
    }

    if (!source.IsEmpty()) {
        platform::MemoryCopy(made.Value().Data(), source.Data(), source.Size() * sizeof(T));
    }

    return Result<Span<const T>>::Success(Span<const T>(made.Value().Data(), source.Size()));
}

} // namespace

PlumeParticleFrameBuilder::PlumeParticleFrameBuilder(Allocator& allocator) noexcept
    : planned_(allocator), inputs_(allocator), overrides_(allocator) {
}

void PlumeParticleFrameBuilder::Clear() noexcept {
    planned_.Clear();
    inputs_.Clear();
    overrides_.Clear();
}

Result<void> PlumeParticleFrameBuilder::Add(const PlumeSpriteBatchInput& input) noexcept {
    const PlumeSystemRuntimeData& data = *input.data;
    const PlumeSystemInstance& instance = *input.instance;
    // 3. 인스턴스 완료(NSRD:201).
    if (instance.IsComplete()) {
        return Result<void>::Success();
    }

    // 상태 차례(그리기 순서)로 본다. Mesh 묶음은 PU7e4가, Light 광원 목록은 PU7e6이
    // 더한다(그때까지는 상태를 만들 때 한 번 알린다 — 10.21.2절).
    for (PlumeRendererState& state : input.renderers) {
        if (state.kind == PlumeRendererKind::Ribbon) {
            const PlumeRuntimeRibbonRenderer& ribbon = data.ribbonRenderers[state.index];
            const PlumeEmitterInstance& emitter = instance.Emitter(ribbon.emitter);
            // 3. 이미터 완료.
            if (emitter.IsComplete()) {
                continue;
            }

            if (auto added =
                    AddRibbon(input, state, ribbon, emitter.Particles().CurrentData(),
                              data.emitters[ribbon.emitter].localSpace, instance.LwcTile());
                !added) {
                return added;
            }

            continue;
        }

        if (state.kind != PlumeRendererKind::Sprite) {
            continue;
        }

        const PlumeRuntimeSpriteRenderer& sprite = data.spriteRenderers[state.index];
        const PlumeEmitterInstance& emitter = instance.Emitter(sprite.emitter);
        // 3. 이미터 완료.
        if (emitter.IsComplete()) {
            continue;
        }

        if (auto added = AddRenderer(input, state, sprite, emitter.Particles().CurrentData(),
                                     data.emitters[sprite.emitter].localSpace, instance.LwcTile());
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<uint32> PlumeParticleFrameBuilder::StoreInput(const PlumeSpriteBatchInput& input) noexcept {
    if (!inputs_.IsEmpty()) {
        const PlumeSpriteBatchInput& last = inputs_[inputs_.Size() - 1];
        if (last.object == input.object && last.renderers.Data() == input.renderers.Data()) {
            return Result<uint32>::Success(static_cast<uint32>(inputs_.Size() - 1));
        }
    }

    if (auto pushed = inputs_.TryPushBack(input); !pushed) {
        return Result<uint32>::Failure(pushed.Error());
    }

    return Result<uint32>::Success(static_cast<uint32>(inputs_.Size() - 1));
}

Result<void> PlumeParticleFrameBuilder::AddRenderer(const PlumeSpriteBatchInput& input,
                                                    PlumeRendererState& state,
                                                    const PlumeRuntimeSpriteRenderer& sprite,
                                                    const ParticleBuffer* buffer, bool localSpace,
                                                    const Vec3& lwcTile) noexcept {
    const PlumeSpriteDrawSettings& settings = sprite.settings;
    // 4. 첫 tick 전(읽은 값 없음).
    if (!state.hasValues) {
        return Result<void>::Success();
    }

    // 5. enabled binding 값이 거짓(UE IsRendererEnabled, NR:453).
    if (sprite.enabled.Count() == 1 && state.enabledValue.integer == 0) {
        return Result<void>::Success();
    }

    // 7. 입자 버퍼 없음, Particles 소스인데 입자 0(NRS:1254).
    const bool particles = settings.sourceMode == PlumeRendererSourceMode::Particles;
    if (buffer == nullptr || (particles && buffer->InstanceCount() <= 0)) {
        return Result<void>::Success();
    }

    // 8. 입자가 아닌 보이기 tag 값이 rendererVisibility와 다름(NRS:277–288).
    if (sprite.visibilityTag.Count() == 1 &&
        state.visibilityTagValue.integer != static_cast<int32>(settings.rendererVisibility)) {
        return Result<void>::Success();
    }

    // 9. 머티리얼 준비 중.
    Planned plan;
    auto planned = PlanMaterial(input, state, sprite.material, lwcTile, plan);
    if (!planned) {
        return Result<void>::Failure(planned.Error());
    }

    if (!planned.Value()) {
        return Result<void>::Success();
    }

    auto stored = StoreInput(input);
    if (!stored) {
        return Result<void>::Failure(stored.Error());
    }

    plan.input = stored.Value();
    plan.state = &state;
    plan.sprite = &sprite;
    plan.buffer = buffer;
    plan.localSpace = localSpace;
    plan.lwcTile = lwcTile;
    plan.count = particles ? static_cast<uint32>(buffer->InstanceCount()) : 1u;
    if (particles) {
        for (uint32 slot = 0; slot < PlumeSpriteLayoutSlotCount; ++slot) {
            if (!SpriteFrameCopies(sprite.layout, settings.sortMode, slot)) {
                continue;
            }

            const uint32 components = SpriteFrameComponents(slot);
            if (sprite.layout.Column(static_cast<PlumeSpriteLayoutSlot>(slot)).half) {
                plan.halves += components;
            } else {
                plan.floats += components;
            }
        }

        plan.ints = sprite.layout.VisibilityTagColumn() != PlumeNoColumn ? 1u : 0u;
    }

    return planned_.TryPushBack(plan);
}

Result<bool> PlumeParticleFrameBuilder::PlanMaterial(const PlumeSpriteBatchInput& input,
                                                     PlumeRendererState& state,
                                                     const PlumeRendererMaterialSettings& settings,
                                                     const Vec3& lwcTile, Planned& plan) noexcept {
    // 머티리얼 준비 중(PUD426 — 바꾸는 동안은 장면이 옛 머티리얼을 Ready로 낸다)이면 묶음을 내지
    // 않는다. Failed·null은 null 머티리얼(엔진 기본)로 그린다(Failed Warning은 장면이 칸마다 한 번
    // 남긴다).
    plan.firstOverride = static_cast<uint32>(overrides_.Size());
    if (input.scene != nullptr) {
        const ParticleMaterialState material =
            input.scene->ParticleMaterialOf(input.primitive, state.material.slot, 0);
        if (material.state == ParticleResourceState::Pending) {
            return Result<bool>::Success(false);
        }

        plan.material = material.id;
        MaterialRenderInfo info;
        if (material.state == ParticleResourceState::Ready && !material.id.IsNull() &&
            input.scene->FindParticleMaterial(input.primitive, state.material.slot, 0, info)) {
            plan.hasBlend = PlumeSpriteMaterialBlend(info, plan.blend);
            if (auto appended = PlumeAppendRendererMaterialOverrides(settings, state, info, lwcTile,
                                                                     *input.scene, input.primitive,
                                                                     input.system, overrides_);
                !appended) {
                return Result<bool>::Failure(appended.Error());
            }
        }
    }

    plan.overrideCount = static_cast<uint32>(overrides_.Size()) - plan.firstOverride;
    plan.overridesEnd = static_cast<uint32>(overrides_.Size());
    return Result<bool>::Success(true);
}

Result<void> PlumeParticleFrameBuilder::AddRibbon(const PlumeSpriteBatchInput& input,
                                                  PlumeRendererState& state,
                                                  const PlumeRuntimeRibbonRenderer& ribbon,
                                                  const ParticleBuffer* buffer, bool localSpace,
                                                  const Vec3& lwcTile) noexcept {
    // 4. 첫 tick 전(읽은 값 없음).
    if (!state.hasValues) {
        return Result<void>::Success();
    }

    // 5. enabled binding 값이 거짓(UE IsRendererEnabled, NR:453).
    if (ribbon.enabled.Count() == 1 && state.enabledValue.integer == 0) {
        return Result<void>::Success();
    }

    // 7. 입자 버퍼 없음·입자 0.
    if (buffer == nullptr || buffer->InstanceCount() <= 0) {
        return Result<void>::Success();
    }

    // 보관 정점 자료가 없거나(입력 조건 — NIR:1033·1067) 그 tick의 버퍼가 아니거나, 모든 입자가
    // 최소 길이 안이라 순 번호가 빔(평활 갱신은 했다).
    const PlumeRibbonRendererState& own = state.ribbon;
    if (!own.hasData || own.vertexData.sortedIndices.IsEmpty() ||
        (input.instance != nullptr && own.generatedTickSerial != input.instance->TickSerial())) {
        return Result<void>::Success();
    }

    // 9. 머티리얼 준비 중.
    Planned plan;
    auto planned = PlanMaterial(input, state, ribbon.material, lwcTile, plan);
    if (!planned) {
        return Result<void>::Failure(planned.Error());
    }

    if (!planned.Value()) {
        return Result<void>::Success();
    }

    auto stored = StoreInput(input);
    if (!stored) {
        return Result<void>::Failure(stored.Error());
    }

    plan.input = stored.Value();
    plan.kind = PlumeRendererKind::Ribbon;
    plan.state = &state;
    plan.ribbon = &ribbon;
    plan.buffer = buffer;
    plan.localSpace = localSpace;
    plan.lwcTile = lwcTile;
    plan.count = static_cast<uint32>(buffer->InstanceCount());
    for (uint32 slot = 0; slot < PlumeRibbonLayoutSlotCount; ++slot) {
        if (!RibbonFrameCopies(ribbon.layout, slot)) {
            continue;
        }

        const uint32 components = RibbonFrameComponents(slot);
        if (ribbon.layout.Column(static_cast<PlumeRibbonLayoutSlot>(slot)).half) {
            plan.halves += components;
        } else {
            plan.floats += components;
        }
    }

    return planned_.TryPushBack(plan);
}

Result<void> PlumeParticleFrameBuilder::Write(FrameArena& arena, render::RenderParticleFrame& out,
                                              bool& overflowReported, uint32 limit) noexcept {
    // 묶음이 없거나 실패해도 out이 옛 프레임의 Span을 들고 있지 않게 먼저 비운다.
    out.values = Span<const float>();
    out.halfValues = Span<const uint16>();
    out.intValues = Span<const int32>();
    out.materialOverrides = Span<const render::RenderParticleMaterialOverride>();
    out.batches = Span<const render::RenderParticleBatch>();
    // 프레임 상한: 묶음의 first*가 uint32라 원소 수가 limit를 넘으면 넘게 만드는 묶음부터 뺀다.
    uint64 floats = 0;
    uint64 halves = 0;
    uint64 ints = 0;
    usize kept = 0;
    for (; kept < planned_.Size(); ++kept) {
        const Planned& plan = planned_[kept];
        const uint64 nextFloats = floats + static_cast<uint64>(plan.floats) * plan.count;
        const uint64 nextHalves = halves + static_cast<uint64>(plan.halves) * plan.count;
        const uint64 nextInts = ints + static_cast<uint64>(plan.ints) * plan.count;
        if (nextFloats > limit || nextHalves > limit || nextInts > limit) {
            break;
        }

        floats = nextFloats;
        halves = nextHalves;
        ints = nextInts;
    }

    if (kept < planned_.Size() && !overflowReported) {
        overflowReported = true;
        Log::Error(LogPlumeRender,
                   "Plume particle frame values exceed the uint32 range; {Dropped} particle "
                   "batches were dropped",
                   planned_.Size() - kept);
    }

    if (kept == 0) {
        return Result<void>::Success();
    }

    auto batches = arena.TryNewArray<render::RenderParticleBatch>(kept);
    if (!batches) {
        return Result<void>::Failure(batches.Error());
    }

    Span<float> values;
    Span<uint16> halfValues;
    Span<int32> intValues;
    if (floats > 0) {
        auto made = arena.TryNewArray<float>(static_cast<usize>(floats));
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        values = made.Value();
    }

    if (halves > 0) {
        auto made = arena.TryNewArray<uint16>(static_cast<usize>(halves));
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        halfValues = made.Value();
    }

    if (ints > 0) {
        auto made = arena.TryNewArray<int32>(static_cast<usize>(ints));
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        intValues = made.Value();
    }

    // 남긴 묶음의 덮어쓰기는 계획 차례라 앞 구간이다(묶음 칸이 아니라 계획의 덮어쓰기 끝 번호로
    // 정한다 — Mesh 묶음은 덮어쓰기가 섹션 안에 있다, 10.21.2절).
    const Planned& lastKept = planned_[kept - 1];
    const usize overrideCount = lastKept.overridesEnd;
    Span<render::RenderParticleMaterialOverride> overrides;
    if (overrideCount > 0) {
        auto made = arena.TryNewArray<render::RenderParticleMaterialOverride>(overrideCount);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        overrides = made.Value();
        for (usize index = 0; index < overrideCount; ++index) {
            overrides[index] = overrides_[index];
        }
    }

    uint32 firstValue = 0;
    uint32 firstHalf = 0;
    uint32 firstInt = 0;
    for (usize index = 0; index < kept; ++index) {
        const Planned& plan = planned_[index];
        render::RenderParticleBatch& batch = batches.Value()[index];
        if (plan.kind == PlumeRendererKind::Ribbon) {
            if (auto filled =
                    FillRibbon(plan, batch, arena, values, halfValues, firstValue, firstHalf);
                !filled) {
                return filled;
            }

            firstValue += plan.floats * plan.count;
            firstHalf += plan.halves * plan.count;
            firstInt += plan.ints * plan.count;
            continue;
        }

        Fill(plan, batch, values, halfValues, intValues, firstValue, firstHalf, firstInt);
        // cutout 정점은 packet 수명 동안 남도록 arena로 옮긴다(실행 설정은 그 전에 놓일 수 있다).
        const Array<Vec2>& cutout = plan.sprite->settings.cutoutVertices;
        if (!cutout.IsEmpty()) {
            auto copied = arena.TryNewArray<Vec2>(cutout.Size());
            if (!copied) {
                return Result<void>::Failure(copied.Error());
            }

            platform::MemoryCopy(copied.Value().Data(), cutout.Data(),
                                 cutout.Size() * sizeof(Vec2));
            batch.sprite.cutoutVertices = Span<const Vec2>(copied.Value().Data(), cutout.Size());
        }

        firstValue += plan.floats * plan.count;
        firstHalf += plan.halves * plan.count;
        firstInt += plan.ints * plan.count;
    }

    out.values = Span<const float>(values.Data(), values.Size());
    out.halfValues = Span<const uint16>(halfValues.Data(), halfValues.Size());
    out.intValues = Span<const int32>(intValues.Data(), intValues.Size());
    out.materialOverrides =
        Span<const render::RenderParticleMaterialOverride>(overrides.Data(), overrides.Size());
    out.batches = Span<const render::RenderParticleBatch>(batches.Value().Data(), kept);
    return Result<void>::Success();
}

void PlumeParticleFrameBuilder::Fill(const Planned& plan, render::RenderParticleBatch& batch,
                                     Span<float> values, Span<uint16> halves, Span<int32> ints,
                                     uint32 firstValue, uint32 firstHalf,
                                     uint32 firstInt) const noexcept {
    const PlumeSpriteBatchInput& input = inputs_[plan.input];
    const PlumeRendererState& state = *plan.state;
    const PlumeRuntimeSpriteRenderer& sprite = *plan.sprite;
    const PlumeSpriteDrawSettings& settings = sprite.settings;
    const PlumeSpriteLayout& layout = sprite.layout;
    const bool particles = settings.sourceMode == PlumeRendererSourceMode::Particles;
    const uint32 count = plan.count;

    batch = render::RenderParticleBatch{};
    batch.object = input.object;
    batch.material = plan.material;
    batch.firstOverride = plan.firstOverride;
    batch.overrideCount = plan.overrideCount;
    batch.shape = render::RenderParticleShape::Sprite;
    batch.firstValue = firstValue;
    batch.floatStride = count;
    batch.firstHalf = firstHalf;
    batch.halfStride = count;
    batch.firstInt = firstInt;
    batch.intStride = count;
    batch.count = count;

    // 값 복사: layout 자리 차례로 쓰는 열만(결정적), 묶음 안 성분 번호가 offset이다.
    uint32 offsets[PlumeSpriteLayoutSlotCount];
    uint32 floatCursor = 0;
    uint32 halfCursor = 0;
    for (uint32 slot = 0; slot < PlumeSpriteLayoutSlotCount; ++slot) {
        offsets[slot] = render::RenderParticleNoAttribute;
        if (!particles || !SpriteFrameCopies(layout, settings.sortMode, slot)) {
            continue;
        }

        offsets[slot] =
            FrameCopyColumn(*plan.buffer, layout.Column(static_cast<PlumeSpriteLayoutSlot>(slot)),
                            SpriteFrameComponents(slot), count, values, halves, firstValue,
                            firstHalf, floatCursor, halfCursor);
    }

    // 속성 대응: 이전 자리는 정밀 motion vector일 때만 묶고 이전 열이 없으면 현재 열이다(UE
    // SelectVFComponent).
    render::RenderSpriteAttributes& attributes = batch.attributes;
    for (uint32 slot = 0; slot < PlumeSpriteLayoutSlotCount; ++slot) {
        const SpriteFrameSlot& map = SpriteFrameSlots[slot];
        if (map.attribute == SpriteFrameNoAttribute) {
            continue;
        }

        uint32 offset = offsets[slot];
        if (offset == render::RenderParticleNoAttribute && map.current != SpriteFrameNoCurrent &&
            particles && layout.PreciseMotionVectors()) {
            offset = offsets[map.current];
        }

        if (offset != render::RenderParticleNoAttribute) {
            attributes.offsets[map.attribute] = offset;
        }
    }

    batch.sort.mode = SpriteFrameSortMode(settings.sortMode);
    batch.sort.onlyWhenTranslucent = settings.sortOnlyWhenTranslucent;
    batch.sort.customAttribute = offsets[static_cast<uint32>(PlumeSpriteLayoutSlot::CustomSorting)];
    if (particles && layout.VisibilityTagColumn() != PlumeNoColumn) {
        SpriteFrameCopy(ints, firstInt, 0, count,
                        plan.buffer->Int32Component(layout.VisibilityTagColumn()));
        batch.cull.visibilityTagAttribute = 0;
        batch.cull.visibilityTag = static_cast<int32>(settings.rendererVisibility);
    }

    batch.cull.distanceCulling = settings.enableCameraDistanceCulling;
    batch.cull.minDistance = settings.minCameraDistance;
    batch.cull.maxDistance = settings.maxCameraDistance;

    // 기본값(NRS:553–590·700–822): 위치는 로컬이면 원점, 아니면 컴포넌트 원점 − worldOrigin.
    Vec3d worldOrigin{};
    if (!plan.localSpace) {
        const Vec3& tile = plan.lwcTile;
        worldOrigin = Vec3d(tile.x, tile.y, tile.z) * static_cast<double>(PlumeLwcTileSize);
        const Vec3d position = input.componentOrigin - worldOrigin;
        attributes.SetDefault(render::RenderSpriteAttribute::Position,
                              Vec4(static_cast<float>(position.x), static_cast<float>(position.y),
                                   static_cast<float>(position.z), 0.0f));
    }

    const Vec4 pivot(static_cast<float>(settings.pivotInUvSpace.x),
                     static_cast<float>(settings.pivotInUvSpace.y), 0.0f, 0.0f);
    attributes.SetDefault(render::RenderSpriteAttribute::Pivot, pivot);
    attributes.SetDefault(render::RenderSpriteAttribute::PreviousPivot, pivot);

    // 입자가 아닌 binding 값이 기본값이다(두 소스 모드 — dynamic parameter는 bit를 켠다,
    // CustomSorting은 무시 NRS:735–763).
    uint32 dynamicMask = layout.MaterialParamValidMask();
    bool boundPrevious[PlumeSpriteLayoutSlotCount] = {};
    const Span<const PlumeRendererParameterBinding> bindings = layout.ParameterBindings();
    for (usize index = 0; index < bindings.Size(); ++index) {
        const uint32 slot = bindings[index].slot;
        const uint8 attribute = SpriteFrameSlots[slot].attribute;
        if (attribute == SpriteFrameNoAttribute) {
            continue;
        }

        SpriteFrameApplyValue(attributes, static_cast<render::RenderSpriteAttribute>(attribute),
                              state.values[index]);
        boundPrevious[slot] = true;
        const uint32 first = static_cast<uint32>(PlumeSpriteLayoutSlot::MaterialParam0);
        if (slot >= first && slot < first + SpriteFrameParamComponents) {
            dynamicMask |= SpriteFrameParamMask << ((slot - first) * SpriteFrameParamComponents);
        }
    }

    // 이전 자리에 binding이 없으면 이전 기본값 = 현재 기본값(NRS:799–822).
    for (uint32 slot = PlumeSpriteLayoutDefaultSlotCount; slot < PlumeSpriteLayoutSlotCount;
         ++slot) {
        const SpriteFrameSlot& map = SpriteFrameSlots[slot];
        if (!boundPrevious[slot]) {
            attributes.defaults[map.attribute] =
                attributes.defaults[SpriteFrameSlots[map.current].attribute];
        }
    }

    batch.deltaSeconds = state.tickedBuild == input.buildSerial ? state.tickDeltaSeconds : 0.0f;
    batch.sortOrderHint = static_cast<int32>(sprite.drawOrder);
    batch.castShadow = settings.castShadows;
    batch.hitProxy = settings.includeInHitProxy;
    batch.velocity = settings.motionVectorSetting != PlumeRendererMotionVectorSetting::Disable;

    render::RenderSpriteSettings& out = batch.sprite;
    out.alignment = state.sprite.alignment;
    out.facing = state.sprite.facing;
    out.localSpace = plan.localSpace;
    out.accurateMotion = particles && layout.PreciseMotionVectors();
    out.subImageBlend = settings.subImageBlend;
    // Automatic은 머티리얼 실효 blend로 푼다(머티리얼 정보가 없으면 끈다 — NRS:614–633).
    PlumeResolveSpritePixelCoverage(state.sprite.pixelCoverage, state.sprite.pixelCoverageBlend,
                                    plan.hasBlend ? &plan.blend : nullptr, out.pixelCoverage,
                                    out.pixelCoverageColorBlend);
    out.removeHmdRoll = settings.removeHmdRollInVr;
    out.dynamicParameterMask = static_cast<uint16>(dynamicMask);
    out.worldOrigin = worldOrigin;
    out.subImageSize =
        Vec2(static_cast<float>(settings.subImagesX), static_cast<float>(settings.subImagesY));
    out.minFacingBlendDistance = settings.minFacingCameraBlendDistance;
    out.maxFacingBlendDistance = settings.maxFacingCameraBlendDistance;
    out.macroUvRadius = settings.macroUvRadius;
    out.cutoutVertexCount = settings.cutoutVertexCount;
}

Result<void> PlumeParticleFrameBuilder::FillRibbon(const Planned& plan,
                                                   render::RenderParticleBatch& batch,
                                                   FrameArena& arena, Span<float> values,
                                                   Span<uint16> halves, uint32 firstValue,
                                                   uint32 firstHalf) const noexcept {
    const PlumeSpriteBatchInput& input = inputs_[plan.input];
    const PlumeRendererState& state = *plan.state;
    const PlumeRuntimeRibbonRenderer& ribbon = *plan.ribbon;
    const PlumeRibbonLayout& layout = ribbon.layout;
    const PlumeRibbonVertexData& data = state.ribbon.vertexData;
    const uint32 count = plan.count;

    batch = render::RenderParticleBatch{};
    batch.object = input.object;
    batch.material = plan.material;
    batch.firstOverride = plan.firstOverride;
    batch.overrideCount = plan.overrideCount;
    batch.shape = render::RenderParticleShape::Ribbon;
    batch.firstValue = firstValue;
    batch.floatStride = count;
    batch.firstHalf = firstHalf;
    batch.halfStride = count;
    batch.intStride = count;
    batch.count = count;
    // 정렬·컬링은 기본값이다(UE 리본에 없는 기능 — FU13b가 받지 않는다).
    batch.deltaSeconds = state.tickedBuild == input.buildSerial ? state.tickDeltaSeconds : 0.0f;
    // 그리기 순서 번호다(Sprite drawOrder와 같음 — 상태 번호가 rendererDrawOrder 번호, 10.21.2절).
    batch.sortOrderHint = static_cast<int32>(state.material.slot);
    batch.castShadow = ribbon.draw.castShadows;
    batch.hitProxy = ribbon.draw.includeInHitProxy;
    batch.velocity = ribbon.draw.motionVectorSetting != PlumeRendererMotionVectorSetting::Disable;

    auto made = arena.TryNew<render::RenderRibbonBatch>();
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    render::RenderRibbonBatch& out = *made.Value();

    // 값 복사: layout 자리 차례로 쓰는 열만(결정적), 묶음 안 성분 번호가 offset이다.
    uint32 offsets[PlumeRibbonLayoutSlotCount];
    uint32 floatCursor = 0;
    uint32 halfCursor = 0;
    for (uint32 slot = 0; slot < PlumeRibbonLayoutSlotCount; ++slot) {
        offsets[slot] = render::RenderParticleNoAttribute;
        if (RibbonFrameCopies(layout, slot)) {
            offsets[slot] = FrameCopyColumn(*plan.buffer,
                                            layout.Column(static_cast<PlumeRibbonLayoutSlot>(slot)),
                                            RibbonFrameComponents(slot), count, values, halves,
                                            firstValue, firstHalf, floatCursor, halfCursor);
        }
    }

    // 속성 대응: 이전 자리는 정밀 motion vector일 때만 묶고 이전 열이 없으면 현재 열이다(UE
    // SelectVFComponent).
    const bool precise = layout.PreciseMotionVectors();
    render::RenderRibbonAttributes& attributes = out.attributes;
    for (uint32 slot = 0; slot < PlumeRibbonLayoutSlotCount; ++slot) {
        const SpriteFrameSlot& map = RibbonFrameSlots[slot];
        uint32 offset = offsets[slot];
        if (offset == render::RenderParticleNoAttribute && map.current != SpriteFrameNoCurrent &&
            precise) {
            offset = offsets[map.current];
        }

        if (offset != render::RenderParticleNoAttribute) {
            attributes.offsets[map.attribute] = offset;
        }
    }

    // 기본값은 RenderData 기본값이고, 위치는 Sprite와 같다(로컬이면 원점, 아니면 컴포넌트 원점 −
    // worldOrigin). 이전 기본값은 현재 기본값이다(리본은 입자가 아닌 binding을 읽지 않는다).
    Vec3d worldOrigin{};
    if (!plan.localSpace) {
        const Vec3& tile = plan.lwcTile;
        worldOrigin = Vec3d(tile.x, tile.y, tile.z) * static_cast<double>(PlumeLwcTileSize);
        const Vec3d position = input.componentOrigin - worldOrigin;
        attributes.SetDefault(render::RenderRibbonAttribute::Position,
                              Vec4(static_cast<float>(position.x), static_cast<float>(position.y),
                                   static_cast<float>(position.z), 0.0f));
    }

    for (uint32 slot = PlumeRibbonLayoutDefaultSlotCount; slot < PlumeRibbonLayoutSlotCount;
         ++slot) {
        const SpriteFrameSlot& map = RibbonFrameSlots[slot];
        attributes.defaults[map.attribute] =
            attributes.defaults[RibbonFrameSlots[map.current].attribute];
    }

    // 설정(10.15.9절 대응표).
    const PlumeRibbonShape& shape = ribbon.shape;
    render::RenderRibbonSettings& settings = out.settings;
    settings.facing = RibbonFrameFacing(ribbon.draw.facingMode);
    settings.drawDirection = ribbon.draw.drawDirection == PlumeRibbonDrawDirection::BackToFront
                                 ? render::RenderRibbonDrawDirection::BackToFront
                                 : render::RenderRibbonDrawDirection::FrontToBack;
    settings.localSpace = plan.localSpace;
    settings.accurateMotion = ribbon.generation.preciseMotionVectors;
    settings.geometryNormals =
        shape.shape != PlumeRibbonShapeMode::Plane || ribbon.draw.useGeometryNormals;
    settings.flipNormalToView = shape.flipNormalToView;
    settings.drawBackFaces = shape.disableBackfaceCulling;
    settings.dynamicParameterMask = static_cast<uint16>(ribbon.generation.materialParamValidMask);
    settings.worldOrigin = worldOrigin;
    settings.uvs[0] = RibbonFrameUv(ribbon.uv0);
    settings.uvs[1] = RibbonFrameUv(ribbon.uv1);
    RibbonFrameTessellation(ribbon.tessellation, state.ribbon.smoothing, out.tessellation);

    // 보관 정점 자료를 arena로 옮긴다.
    auto sorted = FrameArenaCopy(arena, data.sortedIndices);
    auto tangents = FrameArenaCopy(arena, data.tangentsAndDistances);
    auto ribbonIndices = FrameArenaCopy(arena, data.ribbonIndices);
    auto segments = FrameArenaCopy(arena, data.segments);
    if (!sorted || !tangents || !ribbonIndices || !segments) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    out.sortedIndices = sorted.Value();
    out.tangentsAndDistances = tangents.Value();
    out.ribbonIndices = ribbonIndices.Value();
    out.segments = segments.Value();

    // 리본마다: 시작·끝은 시뮬레이션 공간 값이라 로컬이면 컴포넌트 변환으로, 월드면 LWC tile 원점을
    // 더해 월드로 바꾼다(PUD225).
    auto infos = arena.TryNewArray<render::RenderRibbonInfo>(data.ribbons.Size());
    if (!infos) {
        return Result<void>::Failure(infos.Error());
    }

    for (usize index = 0; index < data.ribbons.Size(); ++index) {
        const PlumeRibbonInfo& from = data.ribbons[index];
        render::RenderRibbonInfo& to = infos.Value()[index];
        if (plan.localSpace) {
            to.start = input.componentToWorld.TransformPoint(from.startPosition);
            to.end = input.componentToWorld.TransformPoint(from.endPosition);
        } else {
            to.start = from.startPosition + worldOrigin;
            to.end = from.endPosition + worldOrigin;
        }

        to.firstSegment = from.firstSegment;
        to.segmentCount = from.segmentCount;
        to.firstIndex = from.firstSorted;
        to.lastIndex = from.lastSorted;
        to.uScale[0] = from.uv0.scale;
        to.uScale[1] = from.uv1.scale;
        to.uOffset[0] = from.uv0.offset;
        to.uOffset[1] = from.uv1.offset;
        to.uDistribution[0] = from.uv0.distributionScaler;
        to.uDistribution[1] = from.uv1.distributionScaler;
    }

    out.ribbons = Span<const render::RenderRibbonInfo>(infos.Value().Data(), data.ribbons.Size());

    // 단면은 실행 설정 shape에서 복사한다(쌍은 uint16 둘 — 정점은 512개 이하라 들어간다, PUD228).
    auto slice = arena.TryNewArray<render::RenderRibbonSliceVertex>(shape.sliceVertices.Size());
    auto pairs = arena.TryNewArray<render::RenderRibbonSlicePair>(shape.slicePairs.Size() / 2);
    if (!slice || !pairs) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (usize index = 0; index < shape.sliceVertices.Size(); ++index) {
        const PlumeRibbonShapeVertex& from = shape.sliceVertices[index];
        render::RenderRibbonSliceVertex& to = slice.Value()[index];
        to.position = from.position;
        to.normal = from.normal;
        to.textureV = from.textureV;
    }

    for (usize index = 0; index < pairs.Value().Size(); ++index) {
        pairs.Value()[index].first = static_cast<uint16>(shape.slicePairs[index * 2]);
        pairs.Value()[index].second = static_cast<uint16>(shape.slicePairs[index * 2 + 1]);
    }

    out.sliceVertices = Span<const render::RenderRibbonSliceVertex>(slice.Value().Data(),
                                                                    shape.sliceVertices.Size());
    out.slicePairs =
        Span<const render::RenderRibbonSlicePair>(pairs.Value().Data(), pairs.Value().Size());
    batch.ribbon = &out;
    return Result<void>::Success();
}

} // namespace rocks
