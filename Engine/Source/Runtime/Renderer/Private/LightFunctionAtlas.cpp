#include <Renderer/LightFunctionAtlas.h>

#include <Core/Algorithms.h>
#include <Core/Math/MathUtility.h>
#include <Shared/LightFunctionAtlasDefinitions.h>

// 광원 함수 atlas 배정·광원 정보다(Docs/Design/Renderer 32.14.7절 RS9e4).
namespace rocks::render {

static_assert(LightFunctionAtlasSlotResolution == LIGHT_FUNCTION_ATLAS_SLOT_RESOLUTION);
static_assert(LightFunctionInfoFloat4Count == LIGHT_FUNCTION_INFO_FLOAT4_COUNT);

Result<uint32> AssignLightFunctionSlots(Span<LightFunctionCandidate> candidates, uint32 maxSlots,
                                        Array<RenderMaterialId>& slots, Span<uint32> slotOfRow,
                                        uint32 maxLights) noexcept {
    slots.Clear();
    for (const LightFunctionCandidate& candidate : candidates) {
        if (candidate.row >= slotOfRow.Size() || candidate.material.IsNull()) {
            return Result<uint32>::Failure(ErrorCode::InvalidArgument);
        }
    }

    // UE는 거리만 본다(TArray::Sort) — 같은 거리는 행 순으로 결정적이게 한다.
    algo::Sort(candidates, [](const LightFunctionCandidate& left,
                              const LightFunctionCandidate& right) noexcept {
        if (left.distanceSquared != right.distanceSquared) {
            return left.distanceSquared < right.distanceSquared;
        }

        return left.row < right.row;
    });
    if (auto reserved = slots.TryEnsureCapacity(maxSlots); !reserved) {
        return Result<uint32>::Failure(reserved.Error());
    }

    uint32 overflow = 0;
    uint32 lights = 0;
    for (const LightFunctionCandidate& candidate : candidates) {
        if (lights++ >= maxLights) {
            break;
        }

        uint32 slot = LightFunctionNoSlot;
        for (usize index = 0; index < slots.Size(); ++index) {
            if (slots[index] == candidate.material) {
                slot = static_cast<uint32>(index);
                break;
            }
        }

        if (slot == LightFunctionNoSlot && slots.Size() < maxSlots) {
            slot = static_cast<uint32>(slots.Size());
            (void)slots.TryPushBack(candidate.material);
        }

        overflow += slot == LightFunctionNoSlot ? 1u : 0u;
        slotOfRow[candidate.row] = slot;
    }

    return Result<uint32>::Success(overflow);
}

float LightFunctionConeTan(const RenderLightDesc& desc) noexcept {
    if (desc.kind == RenderLightKind::Spot) {
        // UE FMath::Tan(GetOuterConeAngle()) — desc는 cos(바깥 원뿔)을 싣는다.
        const double cosine = static_cast<double>(desc.cosOuterCone);
        return static_cast<float>(math::Tan(math::Acos(cosine)));
    }

    if (desc.kind == RenderLightKind::Rect && desc.lightFunctionConeTan > 0.0f) {
        return desc.lightFunctionConeTan;
    }

    return LightFunctionNoConeTan;
}

void PackLightFunctionInfo(const RenderLightDesc& desc, const Vec3d& cameraLocation, uint32 slice,
                           uint32 atlasResolution, shader::ShaderFloat4* out) noexcept {
    // UE 광원 틀(LightToWorld = 컴포넌트 회전·위치 — 비추는 방향 X, 위 Z, Y = Z × X)이다.
    // desc.direction은 비추는 방향의 반대, desc.tangent는 위 축이다(장면 연결이 정규 직교로
    // 만든다).
    const Vec3d axisX = -desc.direction;
    const Vec3d axisZ = desc.tangent;
    const Vec3d axisY = Cross(axisZ, axisX);
    // 축척은 축을 바꿔 곱한다(UE InverseScale = (1/Scale.Z, 1/Scale.Y, 1/Scale.X) — Z가 광원 방향
    // 거리).
    const double scale[3] = {1.0 / desc.lightFunctionScale.z, 1.0 / desc.lightFunctionScale.y,
                             1.0 / desc.lightFunctionScale.x};
    const Vec3d axes[3] = {axisX, axisY, axisZ};
    const Vec3d origin = desc.position - cameraLocation;
    out[0] =
        shader::ShaderFloat4{desc.lightFunctionFadeDistance, desc.lightFunctionDisabledBrightness,
                             static_cast<float>(desc.kind), LightFunctionConeTan(desc)};
    for (uint32 column = 0; column < 3; ++column) {
        const Vec3d axis = axes[column] * scale[column];
        out[1 + column] = shader::ShaderFloat4{
            static_cast<float>(axis.x), static_cast<float>(axis.y), static_cast<float>(axis.z),
            static_cast<float>(-Dot(origin, axis))};
    }

    const float resolution = static_cast<float>(atlasResolution);
    const float minUv = 0.5f / resolution;
    out[4] = shader::ShaderFloat4{static_cast<float>(slice), minUv, minUv,
                                  (static_cast<float>(LightFunctionAtlasSlotResolution) - 1.0f) /
                                      resolution};
}

} // namespace rocks::render
