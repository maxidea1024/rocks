#pragma once

#include <Core/Result.h>
#include <MaterialSchema/MaterialParameterType.h>
#include <World/Materials/RenderMaterialScene.h>
#include <WorldIntegration/Materials/RuntimeMaterialValue.h>

namespace rocks {

class RenderSceneSubsystem;

// World 런타임 머티리얼 접점의 구현이다(Docs/Design/Terrain 14.4.2절 TNR1c2). 값은
// RenderSceneSubsystem의 RuntimeMaterialStore에 적고, 이름·종류 확인과 부모 값은 연결의
// RuntimeMaterialRenderCache에 묻는다(연결이 없으면 모르는 것으로 본다). 삽입 텍스처 handle은 그
// 서브시스템의 지형 텍스처 등록부에서 푼다.
//
// 사용 예: RenderMaterialScene.h를 본다(World::GetRenderMaterialScene으로 얻는다).
//
// 스레드: 게임 lane 전용이다. 수명: scene이 갖는다.
class RuntimeMaterialScene final : public RenderMaterialScene {
public:
    explicit RuntimeMaterialScene(RenderSceneSubsystem& scene) noexcept : scene_(scene) {
    }

    RuntimeMaterialScene(const RuntimeMaterialScene&) = delete;
    RuntimeMaterialScene& operator=(const RuntimeMaterialScene&) = delete;

    Result<RuntimeMaterialId> CreateRuntimeMaterial(AssetId parent) noexcept override;
    Result<void> AddRuntimeMaterialUser(RuntimeMaterialId id) noexcept override;
    void ReleaseRuntimeMaterial(RuntimeMaterialId id) noexcept override;
    AssetId RuntimeMaterialParent(RuntimeMaterialId id) const noexcept override;

    Result<void> SetScalar(RuntimeMaterialId id, Name parameter, float value,
                           RuntimeMaterialMissing missing) noexcept override;
    Result<void> SetVector(RuntimeMaterialId id, Name parameter, const LinearColor& value,
                           RuntimeMaterialMissing missing) noexcept override;
    Result<void> SetDoubleVector(RuntimeMaterialId id, Name parameter, const Vec4d& value,
                                 RuntimeMaterialMissing missing) noexcept override;
    Result<void> SetBool(RuntimeMaterialId id, Name parameter, bool value,
                         RuntimeMaterialMissing missing) noexcept override;
    Result<void> SetTexture(RuntimeMaterialId id, Name parameter, AssetId texture,
                            RuntimeMaterialMissing missing) noexcept override;
    Result<void> SetInsertedTexture(RuntimeMaterialId id, Name parameter, SlotHandle texture,
                                    RuntimeMaterialMissing missing) noexcept override;

    Result<void> SetRenderTarget(RuntimeMaterialId id, Name parameter, RuntimeRenderTargetId target,
                                 RuntimeMaterialMissing missing) noexcept override;
    Result<void> SetVirtualTexture(RuntimeMaterialId id, Name parameter, AssetId texture,
                                   RuntimeMaterialMissing missing) noexcept override;

    Result<void> ClearValue(RuntimeMaterialId id, Name parameter) noexcept override;
    Result<void> ClearValues(RuntimeMaterialId id) noexcept override;
    Result<void> CopyValues(RuntimeMaterialId from, RuntimeMaterialId to) noexcept override;

    Result<float> GetScalar(RuntimeMaterialId id, Name parameter) const noexcept override;
    Result<LinearColor> GetVector(RuntimeMaterialId id, Name parameter) const noexcept override;
    Result<AssetId> GetTexture(RuntimeMaterialId id, Name parameter) const noexcept override;
    Result<RuntimeRenderTargetId> GetRenderTarget(RuntimeMaterialId id,
                                                  Name parameter) const noexcept override;
    Result<AssetId> GetVirtualTexture(RuntimeMaterialId id, Name parameter) const noexcept override;

    RuntimeMaterialParameterState
    FindParameter(const SceneMaterialRef& material, Name parameter,
                  RuntimeMaterialValueKind kind) const noexcept override;
    Result<uint32> FindPrimitiveDataIndex(const SceneMaterialRef& material, Name parameter,
                                          RuntimeMaterialValueKind kind) const noexcept override;

private:
    // 값을 적기 전에 볼 결과다. 적을지와 그대로 돌려줄 결과를 정한다.
    struct Admission {
        bool store = false;
        ErrorCode error = ErrorCode::None;
    };

    Admission Admit(RuntimeMaterialId id, Name parameter, material::MaterialParameterType type,
                    RuntimeMaterialMissing missing) const noexcept;
    Result<void> StoreTexture(RuntimeMaterialId id, Name parameter,
                              const RuntimeMaterialTexture& texture,
                              RuntimeMaterialMissing missing) noexcept;
    // 읽을 바꾼 값이다. 부모를 아는데 바꾼 값이 없으면 null(부모 값을 읽는다)이고, 부모를 모르고
    // 바꾼 값도 없으면 NotReady다.
    Result<const RuntimeMaterialValue*>
    ReadValue(RuntimeMaterialId id, Name parameter,
              material::MaterialParameterType type) const noexcept;
    // 바꾼 값(없으면 부모 값)의 수를 out에 채운다.
    Result<void> ReadNumbers(RuntimeMaterialId id, Name parameter,
                             material::MaterialParameterType type,
                             double (&out)[material::MaterialParameterComponents]) const noexcept;

    RenderSceneSubsystem& scene_;
};

} // namespace rocks
