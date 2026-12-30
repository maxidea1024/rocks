#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector4.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <RenderData/RenderParticles.h>
#include <Renderer/RenderMaterialTable.h>

// 입자 묶음의 머티리얼 매개변수 덮어쓰기다(Docs/Design/Renderer 53.13절 FU13 2.2). 머티리얼 행을
// 바꾸지 않고 묶음마다 상수를 한 번 더 평가하고 바꿀 텍스처를 모은다. 결과는 같은 값을 준 동적
// 머티리얼 인스턴스와 같다. 렌더 lane 전용이다.
//
// 사용 순서(프레임마다):
//   overrides.Clear();
//   auto set = overrides.Add(material, entries, materials);   // 묶음마다
//   overrides.ReleaseEntries();                               // packet을 더 읽지 않는다
//   Constants(set)·Textures(set)을 그리기에 묶는다.
namespace rocks::render {

// 덮어쓰기가 없는 묶음이다(머티리얼 자신의 상수·텍스처로 그린다).
inline constexpr uint32 NoParticleMaterialSet = 0xFFFF'FFFFu;

// 덮어쓴 값 한 벌이다.
struct ParticleMaterialSet {
    RenderMaterialId material;
    uint32 firstConstant = 0;
    uint32 constantCount = 0;
    uint32 firstTexture = 0;
    uint32 textureCount = 0;
};

class ParticleMaterialOverrides {
public:
    ROCKS_RENDERER_API explicit ParticleMaterialOverrides(Allocator& allocator) noexcept;
    ParticleMaterialOverrides(const ParticleMaterialOverrides&) = delete;
    ParticleMaterialOverrides& operator=(const ParticleMaterialOverrides&) = delete;

    ROCKS_RENDERER_API void Clear() noexcept;

    // 덮어쓴 값 한 벌의 번호다. 앞 묶음과 머티리얼·목록이 같으면 그 벌을 다시 쓴다. 번호나 종류가
    // 틀린 항목은 무시하고(Error 한 번) 쓸 항목이 없으면 NoParticleMaterialSet이다. 같은 매개변수가
    // 둘이면 뒤가 이긴다. material은 판정이 Draw여야 한다. entries는 ReleaseEntries까지 살아 있어야
    // 한다. 오류: 상수 평가 실패, 할당 실패(표는 그대로).
    ROCKS_RENDERER_API Result<uint32> Add(RenderMaterialId material,
                                          Span<const RenderParticleMaterialOverride> entries,
                                          RenderMaterialTable& materials) noexcept;

    void ReleaseEntries() noexcept {
        lastEntries_ = {};
    }

    Span<const ParticleMaterialSet> Sets() const noexcept {
        return sets_.View();
    }

    // 상수 블록 float들이다(RenderMaterial::constants와 같은 배치 — 상수가 없는 머티리얼이면
    // 비었다).
    Span<const float> Constants(const ParticleMaterialSet& set) const noexcept {
        return constants_.View().Slice(set.firstConstant, set.constantCount);
    }

    Span<const RenderMaterialTextureOverride>
    Textures(const ParticleMaterialSet& set) const noexcept {
        return textures_.View().Slice(set.firstTexture, set.textureCount);
    }

    // 무시한 항목의 누적 수다(통계·시험).
    uint64 IgnoredEntries() const noexcept {
        return ignoredEntries_;
    }

private:
    // 항목을 쓸 수 없는 이유다(쓸 수 있으면 nullptr).
    static const char* EntryViolation(const RenderParticleMaterialOverride& entry,
                                      const RenderMaterial& material) noexcept;

    Array<ParticleMaterialSet> sets_;
    Array<float> constants_;
    Array<RenderMaterialTextureOverride> textures_;
    // 매개변수마다 숫자 값(작업 공간)이다.
    Array<Vec4d> values_;
    // 마지막 벌을 만든 목록이다(이웃 묶음 비교).
    Span<const RenderParticleMaterialOverride> lastEntries_;
    RenderMaterialId lastMaterial_;
    uint32 lastSet_ = NoParticleMaterialSet;
    uint64 ignoredEntries_ = 0;
};

} // namespace rocks::render
