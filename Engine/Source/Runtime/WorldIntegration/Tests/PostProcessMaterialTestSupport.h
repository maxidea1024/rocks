#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Vector4.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <MaterialSchema/MaterialParameterInfo.h>
#include <MaterialSchema/MaterialPostProcessTraits.h>
#include <Object/AssetId.h>
#include <RenderData/RenderMaterialDesc.h>
#include <WorldIntegration/Materials/MaterialRenderInfo.h>

// 후처리 머티리얼 섞기 시험이 쓰는 손으로 만든 머티리얼 정보다(Docs/Design/Renderer 51.9.7절).
//
// 사용 예:
//   PostMaterialFixture rain(allocator, RainRoot, true);
//   rain.Add(1, material::MaterialParameterType::Scalar, 0.0, 4.0);   // 기반 0, 인스턴스 4
//   (void)blender.Add(id, rain.Info(), 0.5f);
namespace rocks::test::post_process_material_support {

struct PostMaterialFixture {
    PostMaterialFixture(Allocator& allocator, AssetId rootMaterial, bool instance) noexcept
        : allocator(allocator), parameters(allocator), baseValues(allocator) {
        info.rootMaterial = rootMaterial;
        info.isInstance = instance;
    }

    PostMaterialFixture(const PostMaterialFixture&) = delete;
    PostMaterialFixture& operator=(const PostMaterialFixture&) = delete;

    // key 순으로 부른다. 네 성분에 같은 값을 넣는다.
    void Add(uint64 key, material::MaterialParameterType type, double base, double own) noexcept {
        material::MaterialParameterInfo parameter(allocator);
        parameter.key.parameterId = Guid{0x5050424c454e4400ull, key};
        parameter.type = type;
        for (double& component : parameter.defaults) {
            component = own;
        }

        ready = parameters.TryPushBack(Move(parameter)).IsOk() &&
                baseValues.TryPushBack(Vec4d::Splat(base)).IsOk() && ready;
    }

    const MaterialRenderInfo& Info() noexcept {
        desc.parameters = parameters.View();
        desc.postProcess = &traits;
        info.state = MaterialRenderState::Ready;
        info.desc = &desc;
        info.baseValues = baseValues.View();
        return info;
    }

    Allocator& allocator;
    Array<material::MaterialParameterInfo> parameters;
    Array<Vec4d> baseValues;
    material::MaterialPostProcessTraits traits;
    render::RenderMaterialDesc desc;
    MaterialRenderInfo info;
    bool ready = true;
};

} // namespace rocks::test::post_process_material_support
