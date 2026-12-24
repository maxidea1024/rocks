#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Matrix4.h>
#include <RenderData/RenderCustomDepth.h>
#include <RenderData/ViewDesc.h>

#include "MaterialSceneDecals.h"

// 장면 DS(decal의 장면 텍스처와 굴절 pass의 장면 값 — Docs/Design/Renderer 53.7절 FU7)다. 원점
// 카메라가 +X의 기운 판 하나를 본다. 판의 재질은 면과 다른 world 법선 (0, 0, 1)을 써서, GBuffer
// 법선을 읽은 값과 깊이로 되살린 면 법선이 다르다. 판 뒤에 custom depth만 보이는 상자가 있다.
// - 첫 프레임: 왼쪽 decal(Probe)과 오른쪽 decal(NormalWriter)이 읽은 값을 base color와 emissive로
//   낸다.
// - 둘째 프레임: 화면 AO와 AO decal을 켜고, 보이지 않는 굴절 판이 깊이·AO·법선으로 만든 offset을
//   누적한다.
namespace sandbox {

inline constexpr rocks::uint32 DecalSupplyFrames = 2;

enum class DecalSupplyObject : rocks::uint8 {
    // 기운 판(M_DecalSupplyReceiver)이다.
    Receiver,
    // 판 뒤에 가려진 상자다. custom depth와 stencil만 쓴다.
    Hidden,
    // 굴절 판(M_RefractionSupply)이다. 둘째 프레임에 더한다.
    Refraction,
    Count
};

inline constexpr rocks::uint32 DecalSupplyObjectCount =
    static_cast<rocks::uint32>(DecalSupplyObject::Count);

enum class DecalSupplyDecal : rocks::uint8 {
    Probe,
    NormalWriter,
    // M_DecalOcclusion이다. 둘째 프레임에 더한다.
    Occlusion,
    Count
};

inline constexpr rocks::uint32 DecalSupplyDecalCount =
    static_cast<rocks::uint32>(DecalSupplyDecal::Count);

rocks::render::ViewDesc MakeDecalSupplyView(rocks::render::RenderPath path,
                                            rocks::uint32 frame) noexcept;

rocks::Mat4d DecalSupplyObjectTransform(DecalSupplyObject object) noexcept;
rocks::render::RenderCustomDepthDesc DecalSupplyCustomDepth(DecalSupplyObject object) noexcept;
rocks::Mat4d DecalSupplyDecalBox(DecalSupplyDecal decal) noexcept;

// frames는 두 프레임의 readback(둘째는 화면 AO 포함)이고, distortion은 둘째 프레임의 굴절
// 누적(RGBA16F, view bufferSize)이다.
void CheckDecalSupplyScene(const DecalFrameReadback& decals, const DecalFrameReadback& refraction,
                           const rocks::Array<rocks::uint8>& distortion, DecalCheck check) noexcept;

} // namespace sandbox
