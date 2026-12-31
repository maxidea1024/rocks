#pragma once

#include <Core/Result.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class AssetLease;
class PlumeMeshRenderInfoLookup;

// 장면 표현이 렌더러의 머티리얼·텍스처 객체 handle을 렌더 장면이 받는 에셋 id로 바꾸는 길이다
// (Docs/Design/Plume/10-Renderers/10.18-Pu6cRenderData.ko.md 10.18.6절 "PU6c4 구현 모양"). 기본
// 구현은 World 에셋 매니저의 Registry에서 객체의 outermost Package id를
// 읽는다(StaticMeshPortResolve와 같은 길). 시험은 PlumeSceneSubsystem::SetRenderAssetLookup으로
// 다른 구현을 건다.
//
// 사용 예:
//   const AssetId material = lookup.MaterialAsset(sprite.material.material);
//   if (material.IsNull()) { ... 머티리얼 객체가 아니거나 에셋에 속하지 않음 ... }
//
// 수명: 거는 쪽이 장면 표현보다 오래 살게 한다. 스레드: World 게임 스레드 전용이다.
class PlumeRenderAssetLookup {
public:
    virtual ~PlumeRenderAssetLookup() noexcept = default;

    // object가 머티리얼(MaterialBase 파생) 객체면 그 에셋 id다. 빈 handle·다른 Registry의 handle·
    // 머티리얼이 아닌 객체·에셋에 속하지 않은 객체는 null id다.
    virtual AssetId MaterialAsset(ObjectHandle object) const noexcept = 0;

    // object가 텍스처(Texture 파생 — render target 포함) 객체면 그 에셋 id다. 그 밖은 null id다.
    virtual AssetId TextureAsset(ObjectHandle object) const noexcept = 0;
    // object가 정적 메시(StaticMesh 파생) 객체면 그 에셋 id다. 그 밖은 null id다(10.21-
    // Pu7eRenderConnection.ko.md 10.21.5절 — 입자 행 메시 칸 키).
    virtual AssetId MeshAsset(ObjectHandle object) const noexcept = 0;
    // 상주한 메시 에셋 asset의 lease다(AssetManager::AcquireResidentLease — 시스템이 Hard로 참조해
    // 상주). 에셋 매니저가 없는 World면 빈 lease(IsValid 거짓 — 렌더 캐시가 에셋 id로 스스로
    // 요청한다)로 성공한다. 오류: 매니저의 오류 그대로(NotReady·NotFound·OutOfMemory 등 — 부르는
    // 쪽이 OutOfMemory 밖은 메시마다 Warning 한 번 뒤 빈 lease로 쓴다).
    //
    // 사용 예:
    //   auto lease = lookup.AcquireMeshLease(lookup.MeshAsset(entry.mesh));
    virtual Result<AssetLease> AcquireMeshLease(AssetId asset) const noexcept = 0;
    // 메시 목록 풀이(PlumeResolveMeshEntries)가 쓰는 메시 정보 찾기다(같은 주입 자리 — 10.21.5절).
    // 돌려준 참조는 이 객체만큼 산다.
    virtual const PlumeMeshRenderInfoLookup& MeshInfo() const noexcept = 0;
};

} // namespace rocks
