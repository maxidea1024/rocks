#pragma once

#include "../Private/PlumeParticleFrameBuilder.h"
#include "../Private/PlumeRendererStates.h"
#include "PlumeSceneRig.h"

#include <EnginePlume/PlumeSystemRuntimeData.h>
#include <Plume/ParticleBuffer.h>
#include <Plume/ParticleSet.h>
#include <Plume/PlumeBindingNames.h>
#include <Plume/PlumeDataSetLayout.h>
#include <Plume/PlumeSpriteRendererProperties.h>

// PU6c3 Sprite 묶음 시험의 도구다(Docs/Design/Plume/10-Renderers/10.18-Pu6cRenderData.ko.md
// 10.18.9절): 손으로 채운 입자 열, Sprite 렌더러 하나를 가진 실행 설정, 렌더러 상태와 묶음 쓰기.
namespace rocks::plume_sprite_batch_test {

using namespace rocks::plume_render_test;

inline constexpr StringView SpriteBatchEmitter = "A";
inline constexpr uint64 SpriteBatchBuild = 40;
inline constexpr float SpriteBatchTickSeconds = 0.02f;

// float 열 c의 r행 값이다.
inline float SpriteBatchFloat(usize column, int32 row) noexcept {
    return 100.0f * static_cast<float>(column) + static_cast<float>(row) + 0.25f;
}

// half 열 c의 r행 bit다(1.0 근처 — 비교는 bit 그대로).
inline uint16 SpriteBatchHalf(usize column, int32 row) noexcept {
    return static_cast<uint16>(0x3C00u + 8u * column + static_cast<uint32>(row));
}

inline int32 SpriteBatchInt(usize column, int32 row) noexcept {
    return static_cast<int32>(10 * column) + row + 1;
}

// layout의 모든 열을 SpriteBatchFloat·Half·Int로 채운 입자 셋이다. layout에 변수를 더한 뒤 Fill.
struct SpriteBatchColumns {
    bool Fill(int32 rows) noexcept {
        if (!set.Init(layout)) {
            return false;
        }

        auto destination = set.BeginSimulate();
        if (!destination || !set.Allocate(rows)) {
            return false;
        }

        ParticleBuffer& buffer = *destination.Value();
        for (int32 row = 0; row < rows; ++row) {
            for (usize column = 0; column < buffer.FloatColumns().Size(); ++column) {
                buffer.FloatComponent(static_cast<uint32>(column))[row] =
                    SpriteBatchFloat(column, row);
            }

            for (usize column = 0; column < buffer.HalfColumns().Size(); ++column) {
                buffer.HalfComponent(static_cast<uint32>(column))[row] =
                    SpriteBatchHalf(column, row);
            }

            for (usize column = 0; column < buffer.Int32Columns().Size(); ++column) {
                buffer.Int32Component(static_cast<uint32>(column))[row] =
                    SpriteBatchInt(column, row);
            }
        }

        set.SetDestinationCount(rows);
        set.EndSimulate();
        return set.CurrentData() != nullptr && set.CurrentData()->InstanceCount() == rows;
    }

    const ParticleBuffer* Buffer() const noexcept {
        return set.CurrentData();
    }

    PlumeDataSetLayout layout;
    ParticleSet set;
};

// Sprite 렌더러만 가진 실행 설정이다(이미터 없음 — 렌더러 상태 만들기와 AddRenderer만 쓴다).
// Add로 렌더러를 더하고 그 layout을 props·particles로 푼다(그리기 설정은 시험이 직접 바꾼다).
struct SpriteBatchData {
    SpriteBatchData() noexcept : data(TestAllocator()) {
    }

    // 실패면 null이다.
    PlumeRuntimeSpriteRenderer* Add(const PlumeSpriteRendererProperties& props,
                                    const PlumeDataSetLayout& particles, bool precise) noexcept {
        auto added = data.spriteRenderers.TryEmplaceBack(TestAllocator());
        if (!added) {
            return nullptr;
        }

        PlumeRendererBindingContext context;
        context.sourceEmitterName = SpriteBatchEmitter;
        context.renderDefaults.preciseMotionVectors = precise;
        PlumeRuntimeSpriteRenderer& sprite = *added.Value();
        sprite.renderer = static_cast<uint32>(data.spriteRenderers.Size() - 1);
        // 렌더러 상태는 그리기 순서 차례로 만든다(10.21.2절 — 더한 차례가 그리기 순서).
        PlumeRendererDrawSlot slot;
        slot.renderer = sprite.renderer;
        slot.kind = PlumeRendererKind::Sprite;
        slot.index = sprite.renderer;
        sprite.drawOrder = static_cast<uint32>(data.rendererDrawOrder.Size());
        if (!data.rendererDrawOrder.TryPushBack(slot)) {
            return nullptr;
        }

        sprite.settings.sourceMode = props.sourceMode;
        if (!sprite.layout.Build(props, particles, context, "Batch.Sprite")) {
            return nullptr;
        }

        return &sprite;
    }

    PlumeSystemRuntimeData data;
};

// tick한 것처럼 값을 읽은 렌더러 상태다(매개변수 값 수는 layout binding 수, 모두 Default).
inline bool SpriteBatchState(const PlumeRuntimeSpriteRenderer& sprite, uint32 index,
                             PlumeRendererState& state) noexcept {
    state.index = index;
    state.hasValues = true;
    state.tickDeltaSeconds = SpriteBatchTickSeconds;
    state.tickedBuild = SpriteBatchBuild;
    return state.values.TryResize(sprite.layout.ParameterBindings().Size()).IsOk();
}

// layout binding 가운데 slot 자리 값을 바꾼다(없으면 거짓).
inline bool SpriteBatchSetValue(const PlumeRuntimeSpriteRenderer& sprite, PlumeRendererState& state,
                                PlumeSpriteLayoutSlot slot, PlumeRendererParameterState kind,
                                const Vec4& value = Vec4()) noexcept {
    const Span<const PlumeRendererParameterBinding> bindings = sprite.layout.ParameterBindings();
    for (usize index = 0; index < bindings.Size(); ++index) {
        if (bindings[index].slot == static_cast<uint32>(slot)) {
            PlumeRendererParameterValue& out = state.values[index];
            out.state = kind;
            out.floats[0] = value.x;
            out.floats[1] = value.y;
            out.floats[2] = value.z;
            out.floats[3] = value.w;
            return true;
        }
    }

    return false;
}

// 시험의 묶음 입력이다(물체 slot 1, build 번호 SpriteBatchBuild).
inline PlumeSpriteBatchInput SpriteBatchInput(Span<PlumeRendererState> renderers,
                                              const Vec3d& origin = Vec3d()) noexcept {
    PlumeSpriteBatchInput input;
    input.object = render::RenderInstanceId{SlotHandle{1, 1}};
    input.renderers = renderers;
    input.componentOrigin = origin;
    input.buildSerial = SpriteBatchBuild;
    return input;
}

// 묶음의 offset 성분 component가 r행에서 가진 float 값이다(half면 bit를 float로 담지 않는다 —
// HalfAt을 쓴다).
inline float SpriteBatchFloatAt(const render::RenderParticleFrame& frame,
                                const render::RenderParticleBatch& batch, uint32 offset,
                                uint32 component, int32 row) noexcept {
    return frame.values[batch.firstValue + (offset + component) * batch.floatStride +
                        static_cast<uint32>(row)];
}

inline uint16 SpriteBatchHalfAt(const render::RenderParticleFrame& frame,
                                const render::RenderParticleBatch& batch, uint32 offset,
                                uint32 component, int32 row) noexcept {
    const uint32 index = offset & ~render::RenderParticleHalfAttribute;
    return frame.halfValues[batch.firstHalf + (index + component) * batch.halfStride +
                            static_cast<uint32>(row)];
}

} // namespace rocks::plume_sprite_batch_test
