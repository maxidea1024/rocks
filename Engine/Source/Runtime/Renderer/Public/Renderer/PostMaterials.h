#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/IntVector.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Graphics/PipelineState.h>
#include <MaterialSchema/MaterialTraitEnums.h>
#include <RenderData/MaterialEnums.h>
#include <RenderData/RenderIds.h>
#include <RenderData/RenderMaterialDesc.h>
#include <RenderData/ViewPostMaterialSettings.h>
#include <ShaderCore/ShaderParameterTypes.h>

// 후처리 머티리얼의 장치 없는 규칙이다(Docs/Design/Renderer 51.9.6절 PP6c — UE
// PostProcessMaterial.cpp GetPostProcessMaterialChain·AddPostProcessMaterialPass·
// GetMaterialBlendState): 자리와 순서, 섞기 상태, 스텐실 관계, 사용자 장면 텍스처의 이름과 크기,
// 셰이더 상수다. pass는 RendererPostMaterials.cpp가 그린다.
//
// 사용 예:
//   render::SortPostMaterials(items.View());
//   for (const render::PostMaterialItem& item :
//        render::PostMaterialsAt(items.View(), BlendableLocation::SceneColorBeforeBloom)) { ... }
namespace rocks::render {

// 후처리 입력 칸 수(PostProcessInput0–4)와 사용자 장면 텍스처 칸 수다. 셰이더 상수의 칸 열은 입력
// 다섯 뒤에 사용자 다섯이다.
inline constexpr uint32 PostMaterialInputCount = 5;
inline constexpr uint32 PostMaterialUserInputCount = 5;
inline constexpr uint32 PostMaterialSlotCount = PostMaterialInputCount + PostMaterialUserInputCount;

// view가 그릴 후처리 머티리얼 하나다.
struct PostMaterialItem {
    RenderMaterialId material;
    material::BlendableLocation location = material::BlendableLocation::SceneColorAfterTonemapping;
    int32 priority = 0;
    // view 목록의 번호다(priority가 같으면 이 순서).
    uint32 order = 0;
    // 이 view만의 상수(RenderViewResult::postMaterialConstants의 자리와 float 수)다. 수가 0이면
    // 머티리얼 자신의 상수를 쓴다(51.9.7절 PP6d).
    uint32 constantOffset = 0;
    uint32 constantCount = 0;
};

// (자리, priority, 목록 번호) 순으로 정렬한다.
ROCKS_RENDERER_API void SortPostMaterials(Span<PostMaterialItem> items) noexcept;

// 정렬한 목록에서 한 자리의 머티리얼이다(그리는 순서). ReplacingTonemapper는 첫째 하나만이다.
ROCKS_RENDERER_API Span<const PostMaterialItem>
PostMaterialsAt(Span<const PostMaterialItem> sorted, material::BlendableLocation location) noexcept;

// 섞는가다: outputAlpha이고, 설정이 켜졌고, Opaque·Masked가 아니다.
ROCKS_RENDERER_API bool PostMaterialBlends(BlendMode mode, bool outputAlpha,
                                           const ViewPostMaterialSettings& settings) noexcept;

// 섞는 머티리얼의 대상 상태다(PostMaterialBlends가 거짓이면 graphics::ColorTargetBlend 기본값을
// 쓴다). Opaque·Masked도 기본값이다.
ROCKS_RENDERER_API graphics::ColorTargetBlend PostMaterialBlend(BlendMode mode) noexcept;

// 스텐실 관계 mask다: 1 기준 == 저장, 2 기준 < 저장, 4 기준 > 저장이면 통과다(UE
// ManualStencilTest의 COMPARE_*).
inline constexpr uint32 PostMaterialStencilEqual = 1;
inline constexpr uint32 PostMaterialStencilLess = 2;
inline constexpr uint32 PostMaterialStencilGreater = 4;
ROCKS_RENDERER_API uint32 PostMaterialStencilMask(material::StencilCompare compare) noexcept;
// 셰이더 PostMaterialStencilPasses와 같은 식이다.
ROCKS_RENDERER_API bool PostMaterialStencilPasses(material::StencilCompare compare, uint8 reference,
                                                  uint8 stored) noexcept;

// 이름에 인스턴스의 바꾸기를 적용한다(없으면 그대로).
ROCKS_RENDERER_API Name ResolveUserSceneTextureName(
    Name name, Span<const RenderUserSceneTextureOverride> overrides) noexcept;

// 사용자 장면 텍스처의 나눗수다. relativeTo가 이미 쓴 텍스처의 나눗수면(null이 아니면) value는 그
// 것에 상대적이다: 양수는 곱하고 음수는 나누고 0은 같다. null이면 max(value, 1)이다. 결과는 1
// 이상이다.
ROCKS_RENDERER_API IntVec2 UserSceneTextureDivisor(IntVec2 value,
                                                   const IntVec2* relativeTo) noexcept;
// 크기다: render 크기를 나눗수로 나눠 올린다.
ROCKS_RENDERER_API IntVec2 UserSceneTextureSize(IntVec2 renderSize, IntVec2 divisor) noexcept;

// 그 view에서 지금까지 쓴 사용자 장면 텍스처 목록이다. T는 텍스처 handle이다. 같은 이름과 같은
// 나눗수는 한 텍스처이고, 읽을 때는 같은 이름 가운데 가장 나중에 쓴 것이다(UE
// FUserSceneTextureTransientInput).
template <typename T>
class UserSceneTextureStore {
public:
    struct Entry {
        Name name;
        IntVec2 divisor;
        IntVec2 size;
        T texture{};
        // 마지막으로 쓴 순서다.
        uint32 written = 0;
    };

    explicit UserSceneTextureStore(Allocator& allocator) noexcept : entries_(allocator) {
    }

    // 가장 나중에 쓴 것이다(없으면 nullptr).
    const Entry* Latest(Name name) const noexcept {
        const Entry* latest = nullptr;
        for (const Entry& entry : entries_) {
            if (entry.name == name && (latest == nullptr || entry.written > latest->written)) {
                latest = &entry;
            }
        }

        return latest;
    }

    // 이름과 나눗수가 같은 것이다(없으면 nullptr — 처음 쓰는 이름이다).
    const Entry* Find(Name name, IntVec2 divisor) const noexcept {
        for (const Entry& entry : entries_) {
            if (entry.name == name && entry.divisor == divisor) {
                return &entry;
            }
        }

        return nullptr;
    }

    // 쓴 결과를 넣는다(같은 이름과 나눗수가 있으면 바꾼다). 오류: 할당 실패(그대로).
    Result<void> Write(Name name, IntVec2 divisor, IntVec2 size, T texture) noexcept {
        for (Entry& entry : entries_) {
            if (entry.name == name && entry.divisor == divisor) {
                entry.size = size;
                entry.texture = texture;
                entry.written = ++writes_;
                return Result<void>::Success();
            }
        }

        return entries_.TryPushBack(Entry{name, divisor, size, texture, ++writes_});
    }

private:
    Array<Entry> entries_;
    uint32 writes_ = 0;
};

// 텍스처 안 사각형이다: 왼쪽 위, 크기, 텍스처 크기.
struct PostMaterialRect {
    IntVec2 min;
    IntVec2 size;
    IntVec2 extent;

    bool operator==(const PostMaterialRect&) const noexcept = default;
};

// 상수 PostMaterial의 칸 하나(postMaterialRegions·postMaterialExtents)를 만든다. 크기가 0 이하인
// 칸(없는 입력)은 1×1 텍스처의 값이다.
ROCKS_RENDERER_API void PostMaterialSlotConstants(const PostMaterialRect& rect,
                                                  shader::ShaderFloat4& region,
                                                  shader::ShaderFloat4& extent) noexcept;

} // namespace rocks::render
