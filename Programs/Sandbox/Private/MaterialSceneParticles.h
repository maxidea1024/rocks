#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Matrix4.h>
#include <Core/Memory/Allocator.h>
#include <RenderData/RenderParticles.h>
#include <RenderData/SceneChangeList.h>
#include <RenderData/ViewDesc.h>

// 장면 PT(sprite 입자 — Docs/Design/Renderer 53.13절 FU13a)다. 원점 카메라가 +X를 보고, 화면을
// 32화소 칸 8 × 4로 나눠 칸마다 한 가지를 CPU 식과 대조한다.
//   0줄: facing·alignment·회전·pivot·camera offset마다의 모서리.
//   1줄: 머티리얼이 읽는 입자 값, 묶음마다 다른 머티리얼 매개변수, local 공간, tag 컬링.
//   2줄: 겹친 반투명 셋의 정렬 방식과, 메시와 섞인 투명의 물체 우선순위.
//   3줄: 마스크 입자와 뒤쪽 벽에 드리운 그림자.
// 첫 프레임은 마스크 입자가 그림자를 드리우지 않고, 둘째 프레임은 드리운다. velocity는 둘째
// 프레임을 본다.
namespace sandbox {

inline constexpr rocks::IntVec2 ParticleSceneSize(256, 128);
inline constexpr rocks::uint32 ParticleSceneFrames = 2;

// 장면 행이다. 앞의 Particle*은 입자 물체, 뒤 셋은 cube 메시다.
enum class ParticleSceneObject : rocks::uint8 {
    ParticleWorld,
    ParticleLocal,
    // 투명 정렬 우선순위가 메시보다 높은 물체와 같은 물체다.
    ParticleFirst,
    ParticleEqual,
    MeshFirst,
    MeshEqual,
    Wall,
    Count
};

inline constexpr rocks::uint32 ParticleSceneObjectCount =
    static_cast<rocks::uint32>(ParticleSceneObject::Count);

struct ParticleSceneMaterials {
    rocks::render::RenderMaterialId values;
    rocks::render::RenderMaterialId translucent;
    rocks::render::RenderMaterialId masked;
    // values의 Tint 매개변수 번호다.
    rocks::uint32 tintParameter = 0;
};

// 한 프레임의 입자 값과 묶음이다.
struct ParticleSceneFrame {
    explicit ParticleSceneFrame(rocks::Allocator& allocator) noexcept
        : values(allocator), halfValues(allocator), intValues(allocator), overrides(allocator),
          batches(allocator) {
    }

    rocks::render::RenderParticleFrame Packet() const noexcept;

    rocks::Array<float> values;
    rocks::Array<rocks::uint16> halfValues;
    rocks::Array<rocks::int32> intValues;
    rocks::Array<rocks::render::RenderParticleMaterialOverride> overrides;
    rocks::Array<rocks::render::RenderParticleBatch> batches;
};

rocks::render::ViewDesc MakeParticleSceneView(rocks::render::RenderPath path) noexcept;
rocks::render::RenderLightDesc ParticleSceneSun() noexcept;

// 물체의 설명이다. 메시 물체는 mesh와 sectionMaterials를 호출자가 채운다.
rocks::render::RenderInstanceDesc ParticleSceneObjectDesc(ParticleSceneObject object) noexcept;

// step번째 프레임의 입자를 만든다. 할당하지 못하면 거짓이다.
bool BuildParticleSceneFrame(rocks::uint32 step, const ParticleSceneMaterials& materials,
                             ParticleSceneFrame& frame) noexcept;

using ParticleSceneCheck = void (*)(bool, const char*) noexcept;

// colors는 프레임마다의 scene color(RGBA16F), velocity는 둘째 프레임의 SceneVelocity(RG16F)다.
void CheckParticleScene(const rocks::Array<rocks::uint8> (&colors)[ParticleSceneFrames],
                        const rocks::Array<rocks::uint8>& velocity,
                        ParticleSceneCheck check) noexcept;

} // namespace sandbox
