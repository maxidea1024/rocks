#pragma once

#include <Base/Types.h>
#include <Core/Containers/SlotArray.h>
#include <Core/Math/Color.h>
#include <Core/Math/Vector4.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Object/AssetId.h>
#include <World/Materials/SceneMaterialRef.h>
#include <World/Textures/RenderTargetRef.h>

namespace rocks {

// 런타임 머티리얼 값의 종류다.
enum class RuntimeMaterialValueKind : uint8 {
    Scalar,
    Vector,
    DoubleVector,
    Bool,
    Texture,
    VirtualTexture
};

// 머티리얼에 그 파라미터가 있는지다. Unknown은 머티리얼이 아직 준비되지 않았거나 장면이 쓰지 않아
// 모르는 것이다.
enum class RuntimeMaterialParameterState : uint8 {
    Unknown,
    Missing,
    Found
};

// 바꾸려는 파라미터가 머티리얼에 없을 때(종류가 다를 때 포함)의 처리다. Report는 오류나 Warning,
// Ignore는 조용히 뺀다(값 하나를 여러 머티리얼에 뿌릴 때 쓴다).
enum class RuntimeMaterialMissing : uint8 {
    Report,
    Ignore
};

// World의 런타임 머티리얼 접점이다(Docs/Design/Terrain 14.4.2절 TNR1c2 — UE
// UMaterialInstanceDynamic). World 모듈은 렌더 장면을 모르므로 메시·지형 component가 이 접점으로
// 런타임 머티리얼을 만들고 값을 바꾼다. 구현은 WorldIntegration RuntimeMaterialScene이고
// World::SetRenderMaterialScene으로 꽂는다.
//
// - 값은 World가 갖는다. 렌더 연결이 없거나(전용 서버) 늦게 붙어도 만들고 바꿀 수 있다.
// - 값만 바꾸면 컴포넌트를 다시 보내지 않고 셰이더를 컴파일하지 않는다.
// - 이름은 전역 scope 파라미터를 찾는다. 함수 호출·레이어 scope는 WorldIntegration의
//   RuntimeMaterialStore를 키로 쓴다.
// - 이름은 World 객체 Registry의 이름 pool에서 발급한 것이다(엔진 World는 Engine::Names()).
//
// 사용 예(메시는 MeshComponent::CreateRuntimeMaterial이 이 일을 대신한다):
//   RenderMaterialScene* materials = world.GetRenderMaterialScene();
//   auto wet = materials->CreateRuntimeMaterial(rockMaterial);           // 사용자 하나
//   (void)materials->SetScalar(wet.Value(), wetness, 0.5f);
//   (void)world.With<StaticMeshComponent>(rock, [&](StaticMeshComponent& mesh) noexcept {
//       return mesh.SetRuntimeMaterial(0, wet.Value());                   // 사용자 하나 더
//   });
//   materials->ReleaseRuntimeMaterial(wet.Value());                      // 만든 쪽의 몫
//
// 스레드: World의 게임 스레드 전용이다.
class RenderMaterialScene {
public:
    virtual ~RenderMaterialScene() = default;

    // parent(Material·MaterialInstance 에셋)의 런타임 머티리얼을 만든다. 만든 쪽이 사용자 하나이고
    // ReleaseRuntimeMaterial로 놓는다. 부모는 바꿀 수 없다(UE와 같다). 오류: null parent
    // InvalidArgument, 할당 실패.
    virtual Result<RuntimeMaterialId> CreateRuntimeMaterial(AssetId parent) noexcept = 0;
    // 사용자를 하나 더한다. 오류: 모르는 번호 NotFound.
    virtual Result<void> AddRuntimeMaterialUser(RuntimeMaterialId id) noexcept = 0;
    // 사용자를 하나 뺀다(0이면 값을 지운다). 모르는 번호는 무동작이다.
    virtual void ReleaseRuntimeMaterial(RuntimeMaterialId id) noexcept = 0;
    // 부모 에셋이다(모르는 번호면 null).
    virtual AssetId RuntimeMaterialParent(RuntimeMaterialId id) const noexcept = 0;

    // 값을 바꾼다(다음 프레임에 그려진다). 부모가 준비되기 전에는 적어 두고, 준비될 때 없는
    // 이름이나 다른 종류면 Warning 한 번 뒤 뺀다. 오류(값 그대로): 모르는 번호 NotFound, 빈 이름
    // InvalidArgument, 할당 실패. 부모가 준비된 뒤에는 missing이 Report면 없는 이름 NotFound, 다른
    // 종류 TypeMismatch, 같은 이름이 둘 이상 InvalidArgument, 다른 pool의 이름 WrongContext다.
    // missing이 Ignore면 이 넷은 값을 적지 않고 성공이며 Warning도 없다.
    virtual Result<void>
    SetScalar(RuntimeMaterialId id, Name parameter, float value,
              RuntimeMaterialMissing missing = RuntimeMaterialMissing::Report) noexcept = 0;
    virtual Result<void>
    SetVector(RuntimeMaterialId id, Name parameter, const LinearColor& value,
              RuntimeMaterialMissing missing = RuntimeMaterialMissing::Report) noexcept = 0;
    virtual Result<void>
    SetDoubleVector(RuntimeMaterialId id, Name parameter, const Vec4d& value,
                    RuntimeMaterialMissing missing = RuntimeMaterialMissing::Report) noexcept = 0;
    virtual Result<void>
    SetBool(RuntimeMaterialId id, Name parameter, bool value,
            RuntimeMaterialMissing missing = RuntimeMaterialMissing::Report) noexcept = 0;
    // 텍스처 에셋이다(null이면 텍스처 없음 — 렌더러의 기본 텍스처). 새 텍스처를 읽는 동안은 앞
    // 텍스처로 그린다.
    virtual Result<void>
    SetTexture(RuntimeMaterialId id, Name parameter, AssetId texture,
               RuntimeMaterialMissing missing = RuntimeMaterialMissing::Report) noexcept = 0;
    // 지형 접점(RenderTerrainScene::AddTexture)이 만든 삽입 텍스처다. 텍스처는 값과 렌더러에 간
    // 사본이 모두 놓을 때까지 회수되지 않는다. 렌더 연결이 떨어지면 이 값은 지워진다(다시 만든
    // 쪽이 다시 정한다). 오류: 위와 같고, 모르는 handle StaleHandle.
    virtual Result<void> SetInsertedTexture(
        RuntimeMaterialId id, Name parameter, SlotHandle texture,
        RuntimeMaterialMissing missing = RuntimeMaterialMissing::Report) noexcept = 0;

    // 실행 중에 만든 render target이다(Docs/Design/RenderTargetTexture 6장 — UE
    // SetTextureParameterValue에 UTextureRenderTarget2D를 주는 것). 값이 사용자 하나를 더하므로
    // 만든 쪽은 자기 몫을 놓아도 된다. 모양을 바꿔도 다시 넣지 않는다. 오류: 위와 같고, 이 World의
    // 번호가 아니거나 지워졌으면 NotFound, null이면 InvalidArgument.
    virtual Result<void>
    SetRenderTarget(RuntimeMaterialId id, Name parameter, RuntimeRenderTargetId target,
                    RuntimeMaterialMissing missing = RuntimeMaterialMissing::Report) noexcept = 0;
    // 런타임 가상 텍스처 에셋이다(null이면 비어 있는 것으로 읽는다 — UE
    // SetRuntimeVirtualTextureParameterValue). 에셋을 읽지 않는다. 장면의 볼륨이 그 에셋을 써야
    // 내용이 보이고, 내용의 종류가 부모의 것과 다르면 비어 있는 것으로 읽고 Warning을 남긴다. 오류:
    // 위와 같다.
    virtual Result<void>
    SetVirtualTexture(RuntimeMaterialId id, Name parameter, AssetId texture,
                      RuntimeMaterialMissing missing = RuntimeMaterialMissing::Report) noexcept = 0;

    // 바꾼 값을 지워 부모 값으로 되돌린다(바꾼 적이 없으면 무동작). 오류: 모르는 번호 NotFound.
    virtual Result<void> ClearValue(RuntimeMaterialId id, Name parameter) noexcept = 0;
    virtual Result<void> ClearValues(RuntimeMaterialId id) noexcept = 0;
    // to의 값을 from의 값으로 바꾼다(UE CopyParameterOverrides). 오류: 모르는 번호 NotFound, 할당
    // 실패(to는 그대로다).
    virtual Result<void> CopyValues(RuntimeMaterialId from, RuntimeMaterialId to) noexcept = 0;

    // 지금 값이다: 바꾼 값, 없으면 부모 값(UE K2_GetScalarParameterValue). 오류: 모르는 번호
    // NotFound, 바꾼 값이 없고 부모 값을 아직 모름(준비 전이거나 장면이 쓰지 않음) NotReady, 없는
    // 이름 NotFound, 다른 종류 TypeMismatch.
    virtual Result<float> GetScalar(RuntimeMaterialId id, Name parameter) const noexcept = 0;
    virtual Result<LinearColor> GetVector(RuntimeMaterialId id, Name parameter) const noexcept = 0;
    // 텍스처 에셋이다(텍스처 없음이면 null). 오류: 위와 같고, 삽입 텍스처나 실행 중 render
    // target이면 Unsupported.
    virtual Result<AssetId> GetTexture(RuntimeMaterialId id, Name parameter) const noexcept = 0;
    // SetRenderTarget으로 넣은 render target이다. 오류: 위와 같고, 지금 값이 다른 텍스처면
    // Unsupported.
    virtual Result<RuntimeRenderTargetId> GetRenderTarget(RuntimeMaterialId id,
                                                          Name parameter) const noexcept = 0;
    // 런타임 가상 텍스처 에셋이다(없으면 null). 오류: 위와 같다.
    virtual Result<AssetId> GetVirtualTexture(RuntimeMaterialId id,
                                              Name parameter) const noexcept = 0;

    // material에 kind 종류의 parameter가 있는지다(에셋이면 그 에셋, 런타임 머티리얼이면 부모).
    virtual RuntimeMaterialParameterState
    FindParameter(const SceneMaterialRef& material, Name parameter,
                  RuntimeMaterialValueKind kind) const noexcept = 0;

    // kind 종류(Scalar나 Vector)의 parameter가 읽는 custom primitive data의 첫 번호다(에셋이면 그
    // 에셋, 런타임 머티리얼이면 부모). 오류: 머티리얼을 아직 읽지 못함 NotReady, 그런 파라미터가
    // 없거나 custom primitive data를 읽지 않음 NotFound(읽기에 실패한 머티리얼도 같다).
    virtual Result<uint32> FindPrimitiveDataIndex(const SceneMaterialRef& material, Name parameter,
                                                  RuntimeMaterialValueKind kind) const noexcept = 0;
};

} // namespace rocks
