#pragma once

#include <Base/Types.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Vector3.h>
#include <RenderData/RenderCustomPrimitiveDataUpdate.h>
#include <RenderData/RenderIds.h>

namespace rocks::render {

// 이종 볼륨 하나의 렌더 값이다(Docs/Design/Renderer 47.5a절 HV1 — UE IHeterogeneousVolumeInterface,
// HeterogeneousVolumeInterface.h:14–42). 게임 lane이 HeterogeneousVolumeComponent에서 읽어 보낸다.
// 렌더러 표(RenderHeterogeneousVolumeTable)가 값을 검사한다(어기면 그 명령을 무시 — Error 로그).
//
// 예(시험 장면 — 원점의 64 voxel 상자, 머티리얼은 Volume 영역):
//   RenderHeterogeneousVolumeDesc desc;
//   desc.voxelResolution = IntVec3(64, 64, 64);
//   desc.localBoundsExtent = Vec3(32.0f, 32.0f, 32.0f);
//   desc.minimumVoxelSize = 1.0f;
//   desc.material = volumeMaterial;
struct RenderHeterogeneousVolumeDesc {
    // 컴포넌트 local → world 변환(cm)이다(UE GetLocalToWorld). 유한해야 한다.
    Mat4d localToWorld = Mat4d::Identity();
    // instance(voxel 격자) → local 변환이다(UE InstanceToLocal = FrameTransform). 유한해야 한다.
    Mat4d instanceToLocal = Mat4d::Identity();
    // local bounds 중심과 반 크기다(UE GetLocalBounds — 해상도 ÷ 2, pivot이면 중심 0). 반 크기는
    // 성분마다 0보다 커야 한다.
    Vec3 localBoundsOrigin{0.0f, 0.0f, 0.0f};
    Vec3 localBoundsExtent{64.0f, 64.0f, 64.0f};
    // voxel 해상도다(각 축 ≥ 1 — UE GetVoxelResolution).
    IntVec3 voxelResolution{128, 128, 128};
    // 최소 voxel 크기(cm, > 0 — UE GetMinimumVoxelSize)다.
    float minimumVoxelSize = 1.0f;
    // ray march step 계수·그림자 step 계수·그림자 bias 계수·조명 다운샘플 계수다(> 0 — UE 같은
    // 이름).
    float stepFactor = 1.0f;
    float shadowStepFactor = 2.0f;
    float shadowBiasFactor = 0.5f;
    float lightingDownsampleFactor = 2.0f;
    // SVT streaming mip bias다(UE GetMipBias — HV8b가 쓴다, 유한).
    float mipBias = 0.0f;
    // 머티리얼 SVT가 표본할 프레임이다(Renderer 47.5g절 1 — UE
    // GetFrame(static_cast<int32>(Frame))). 음수·프레임 수 이상이면 binding 없음(0 표본)이다. 모든
    // 값이 뜻이 있어 표가 검사하지 않는다.
    int32 sparseVolumeTextureFrame = 0;
    // local bounds 중심이 원점인가다(UE IsPivotAtCentroid).
    bool pivotAtCentroid = false;
    // holdout으로 그리는가다(UE IsHoldout — Renderer 46장).
    bool holdout = false;
    // 동적 그림자를 드리우는가다(UE bCastDynamicShadow — HV6이 쓴다).
    bool castShadow = false;
    // 광원 채널 비트다(bit i = channel i — 광원 desc와 같다).
    uint32 lightingChannels = 1;
    // Volume 영역 머티리얼이다(null이면 그리지 않는다).
    RenderMaterialId material;
    // 그리는가다(거짓이면 장면에 남고 그리지 않는다).
    bool visible = true;
    // 컴포넌트의 custom primitive data다(Docs/Design/Renderer 58.2절). 쓰지 않은 값은 0이고, 비유한
    // 값은 그릴 때 0이 된다. 테이블이 이 struct를 그대로 복사해 가지므로 가리키지 않고 담는다.
    float customPrimitiveData[RenderMaxCustomPrimitiveData] = {};
};

struct RenderHeterogeneousVolumeAdd {
    RenderHeterogeneousVolumeId id;
    RenderHeterogeneousVolumeDesc desc;
};

// 값 교체다(변환도 이것으로 보낸다 — 47.5a절).
struct RenderHeterogeneousVolumeUpdate {
    RenderHeterogeneousVolumeId id;
    RenderHeterogeneousVolumeDesc desc;
};

} // namespace rocks::render
