#pragma once

#include <Base/Types.h>
#include <Core/Containers/SlotArray.h>
#include <Object/AssetId.h>

// 렌더러 장면 데이터의 id다(Docs/Design/Renderer 22.2절, 4.2절). 게임 lane이 RenderIdAllocator로
// 예약하고 프레임 packet으로 넘긴다. 장면 id 안에서만 뜻을 가진다(장면을 넘는 id 비교는 없다).
//
// 사용 예:
//   render::RenderIdAllocator instances(allocator);
//   const render::RenderInstanceId id{instances.Allocate().Value()};
namespace rocks::render {

// id index 상한이다(22.2절 개정 23). 할당기는 이 수만큼만 index를 만들고(넘으면 CapacityExceeded),
// 렌더러는 넘는 index의 명령을 계약 위반으로 무시한다(장면·메시 테이블이 잘못된 index로 커지지
// 않는다).
inline constexpr uint32 RenderIdIndexLimit = 1u << 24;

// 장면 id다(계획 11.4절 id domain — SessionId·WorldEpoch와 세션 안 장면 번호). 렌더러는 장면
// id마다 RenderScene·ViewHistory를 둔다(Editor World와 Tryout World를 섞지 않는다).
struct RenderSceneId {
    uint64 session = 0;
    uint32 worldEpoch = 0;
    uint32 index = 0;

    bool operator==(const RenderSceneId&) const noexcept = default;
};

// 장면 인스턴스 id다(slot + generation).
struct RenderInstanceId {
    SlotHandle slot;

    bool IsNull() const noexcept {
        return slot.IsNull();
    }

    bool operator==(const RenderInstanceId&) const noexcept = default;
};

// 렌더 메시 id다(렌더러의 메시 테이블 — 장면들이 같이 쓴다).
struct RenderMeshId {
    SlotHandle slot;

    bool IsNull() const noexcept {
        return slot.IsNull();
    }

    bool operator==(const RenderMeshId&) const noexcept = default;
};

// 장면 광원 id다(slot + generation — Docs/Design/Renderer 24.2절).
struct RenderLightId {
    SlotHandle slot;

    bool IsNull() const noexcept {
        return slot.IsNull();
    }

    bool operator==(const RenderLightId&) const noexcept = default;
};

// 장면 반사 capture id다(slot + generation — Docs/Design/Renderer 30.3절 RS7b, 광원과 같은 규칙).
struct RenderReflectionCaptureId {
    SlotHandle slot;

    bool IsNull() const noexcept {
        return slot.IsNull();
    }

    bool operator==(const RenderReflectionCaptureId&) const noexcept = default;
};

// 장면 decal id다(slot + generation — Docs/Design/Renderer 30.5절 RS7d, 광원과 같은 규칙).
struct RenderDecalId {
    SlotHandle slot;

    bool IsNull() const noexcept {
        return slot.IsNull();
    }

    bool operator==(const RenderDecalId&) const noexcept = default;
};

// 장면 지역 안개 볼륨 id다(slot + generation — Docs/Design/Renderer 40.5e절 LFV1, 광원과 같은
// 규칙).
struct RenderLocalFogVolumeId {
    SlotHandle slot;

    bool IsNull() const noexcept {
        return slot.IsNull();
    }

    bool operator==(const RenderLocalFogVolumeId&) const noexcept = default;
};

// 장면 이종 볼륨 id다(slot + generation — Docs/Design/Renderer 47.5a절 HV1, 지역 안개 볼륨과 같은
// 규칙).
struct RenderHeterogeneousVolumeId {
    SlotHandle slot;

    bool IsNull() const noexcept {
        return slot.IsNull();
    }

    bool operator==(const RenderHeterogeneousVolumeId&) const noexcept = default;
};

// 장면 지형 component id다(slot + generation — Docs/Design/Renderer 45.2.2절 TNR1, 광원과 같은
// 규칙).
struct RenderTerrainId {
    SlotHandle slot;

    bool IsNull() const noexcept {
        return slot.IsNull();
    }

    bool operator==(const RenderTerrainId&) const noexcept = default;
};

// 장면 가상 텍스처 볼륨 id다(slot + generation — Docs/Design/VirtualTexture 5.3절, 광원과 같은
// 규칙).
struct RenderVirtualTextureVolumeId {
    SlotHandle slot;

    bool IsNull() const noexcept {
        return slot.IsNull();
    }

    bool operator==(const RenderVirtualTextureVolumeId&) const noexcept = default;
};

// 런타임 가상 텍스처를 가리키는 id다(Docs/Design/VirtualTexture 결정 VTD18). 에셋의 id를 그대로
// 쓰므로 예약하지 않는다. 머티리얼과 물체와 볼륨이 서로를 모른 채 이 값으로 만나고, 어느 장면에서나
// 같은 에셋을 뜻한다. 그 장면에 볼륨이 없으면 비어 있는 가상 텍스처다.
struct RenderVirtualTextureId {
    AssetId asset;

    constexpr bool IsNull() const noexcept {
        return asset.IsNull();
    }

    bool operator==(const RenderVirtualTextureId&) const noexcept = default;
};

// 렌더 머티리얼 id다(렌더러의 머티리얼 테이블 — 장면들이 같이 쓴다, 23.4절).
struct RenderMaterialId {
    SlotHandle slot;

    bool IsNull() const noexcept {
        return slot.IsNull();
    }

    bool operator==(const RenderMaterialId&) const noexcept = default;
};

// subsurface profile id다(렌더러의 profile 테이블 — 머티리얼처럼 장면들이 같이 쓴다, 32.6.5절).
struct RenderSubsurfaceProfileId {
    SlotHandle slot;

    bool IsNull() const noexcept {
        return slot.IsNull();
    }

    bool operator==(const RenderSubsurfaceProfileId&) const noexcept = default;
};

// toon profile id다(렌더러의 toon profile 표 — 머티리얼처럼 장면들이 같이 쓴다, ToonShading 5절).
struct RenderToonProfileId {
    SlotHandle slot;

    bool IsNull() const noexcept {
        return slot.IsNull();
    }

    bool operator==(const RenderToonProfileId&) const noexcept = default;
};

// specular profile id다(렌더러의 specular profile 표 — 머티리얼처럼 장면들이 같이 쓴다,
// LayeredSurface 12.3절).
struct RenderSpecularProfileId {
    SlotHandle slot;

    bool IsNull() const noexcept {
        return slot.IsNull();
    }

    bool operator==(const RenderSpecularProfileId&) const noexcept = default;
};

// sparse volume texture id다(렌더러의 SVT 표 — 머티리얼처럼 장면들이 같이 쓴다, 48.8절 2).
struct RenderSparseVolumeTextureId {
    SlotHandle slot;

    bool IsNull() const noexcept {
        return slot.IsNull();
    }

    bool operator==(const RenderSparseVolumeTextureId&) const noexcept = default;
};

// 라이트맵 atlas id다(렌더러의 atlas 테이블 — 메시처럼 장면들이 같이 쓴다, 30.6.3절 RS7e1).
struct RenderLightmapAtlasId {
    SlotHandle slot;

    bool IsNull() const noexcept {
        return slot.IsNull();
    }

    bool operator==(const RenderLightmapAtlasId&) const noexcept = default;
};

// 볼륨 라이트맵 id다(장면의 볼륨 라이트맵 테이블 — 30.6.10절 RS7e4).
struct RenderVolumeLightmapId {
    SlotHandle slot;

    bool IsNull() const noexcept {
        return slot.IsNull();
    }

    bool operator==(const RenderVolumeLightmapId&) const noexcept = default;
};

// view id다(ViewHistory 키 — 장면 id와 함께).
struct ViewId {
    SlotHandle slot;

    bool IsNull() const noexcept {
        return slot.IsNull();
    }

    bool operator==(const ViewId&) const noexcept = default;
};

// 렌더 lane 버퍼 참조다. RenderBase RenderHandle의 slot 값과 같다(RenderData는 장치 모듈에
// 의존하지 않는다 — 22.2절 개정 23). 게임 lane은 RenderLane::ReserveHandle이 준 handle의 slot을
// 담고, 렌더러가 RenderHandle{ref.slot}으로 바꾼다.
struct RenderBufferRef {
    SlotHandle slot;

    bool IsNull() const noexcept {
        return slot.IsNull();
    }

    bool operator==(const RenderBufferRef&) const noexcept = default;
};

// 렌더 lane 텍스처 참조다(RenderBufferRef와 같은 규칙 — RenderHandle의 slot 값, 23.4절).
struct RenderTextureRef {
    SlotHandle slot;

    bool IsNull() const noexcept {
        return slot.IsNull();
    }

    bool operator==(const RenderTextureRef&) const noexcept = default;
};

} // namespace rocks::render
