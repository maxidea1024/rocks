#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector4.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <MaterialSchema/MaterialTraitEnums.h>
#include <Object/AssetId.h>
#include <RenderData/RenderIds.h>
#include <RenderData/ViewDesc.h>
#include <WorldIntegration/Materials/MaterialRenderInfo.h>

namespace rocks {

// view 하나의 가중 후처리 머티리얼을 섞는다(Docs/Design/Renderer 51.9.7절 PP6d, UE
// UMaterialInterface::OverrideBlendableSettings). 층 순서대로 Add하면 같은 기반 머티리얼(자리와
// priority도 같은 것)의 인스턴스들이 항목 하나로 섞인다.
//
// - 처음 나온 항목은 가중치 1이면 자기 값, 1 미만인 인스턴스면 기반 값에서 인스턴스 값으로
// 가중치만큼
//   옮긴 값이다. 기반 머티리얼 자신은 가중치와 상관없이 자기 값이다.
// - 뒤에 나온 인스턴스는 지금 값에서 자기 값으로 가중치만큼 옮긴다. 기반 머티리얼 자신은 무시한다.
// - 숫자 값(Scalar·Vector·DoubleVector)만 섞는다. 텍스처와 그 밖의 값은 처음 나온 머티리얼의
// 것이다.
// - blendable이 꺼졌거나 사용자 장면 텍스처에 쓰는 머티리얼은 섞지 않고 따로 둔다.
//
// 사용 예:
//   PostProcessMaterialBlender blender(allocator);
//   (void)blender.Add(rainId, rainInfo, 0.5f);
//   (void)blender.Add(stormId, stormInfo, 0.25f);
//   auto list = blender.Finish();
//   if (list) { view.postMaterials = list.Value(); }
//
// 수명: Add에 준 정보가 가리키는 값(desc·baseValues)은 Finish까지, Finish가 준 목록은 다음
// Reset이나 소멸까지 유효하다. 스레드: 한 스레드에서 쓴다.
class ROCKS_WORLDINTEGRATION_API PostProcessMaterialBlender {
public:
    explicit PostProcessMaterialBlender(Allocator& allocator) noexcept;

    PostProcessMaterialBlender(const PostProcessMaterialBlender&) = delete;
    PostProcessMaterialBlender& operator=(const PostProcessMaterialBlender&) = delete;

    void Reset() noexcept;

    // 이미 정해진 항목을 그대로 넣는다(호스트가 view에 먼저 건 머티리얼 — 섞지 않는다). 값 배열은
    // 빌린다. 오류: 할당 실패.
    Result<void> AddFixed(const render::ViewPostMaterial& material) noexcept;

    // 머티리얼을 weight(0, 1]만큼 더한다. info는 Ready이고 desc->postProcess가 있어야 한다. 0
    // 이하의 weight는 무동작, 1을 넘으면 1이다. 오류: InvalidArgument(후처리 머티리얼이 아님), 할당
    // 실패(목록은 그대로).
    Result<void> Add(render::RenderMaterialId material, const MaterialRenderInfo& info,
                     float weight) noexcept;

    // view에 걸 목록이다(더한 순서). 오류: 할당 실패.
    Result<Span<const render::ViewPostMaterial>> Finish() noexcept;

private:
    // 섞은 값이 없음을 뜻하는 자리다.
    static constexpr usize NoValues = MaxSize;

    struct Node {
        render::ViewPostMaterial entry;
        AssetId rootMaterial;
        material::BlendableLocation location =
            material::BlendableLocation::SceneColorAfterTonemapping;
        int32 priority = 0;
        // 뒤의 인스턴스를 받는가다.
        bool blendable = false;
        // 섞은 값의 values_ 자리다(NoValues면 entry를 그대로 쓴다).
        usize values = NoValues;
        Span<const material::MaterialParameterInfo> parameters;
        Span<const Vec4d> baseValues;
    };

    // node의 지금 값에서 info의 값으로 weight만큼 옮긴다.
    Result<void> Blend(Node& node, const MaterialRenderInfo& info, float weight) noexcept;
    // node의 값을 values_에 만든다. fromBase면 숫자 값은 기반 값이다.
    Result<void> MakeValues(Node& node, bool fromBase) noexcept;

    Array<Node> nodes_;
    Array<Vec4d> values_;
    Array<render::ViewPostMaterial> list_;
};

} // namespace rocks
