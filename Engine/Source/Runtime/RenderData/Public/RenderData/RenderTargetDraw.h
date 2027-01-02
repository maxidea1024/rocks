#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Error.h>
#include <Core/Math/Color.h>
#include <GraphicsTypes/PixelFormat.h>
#include <GraphicsTypes/TextureDimension.h>
#include <RenderData/RenderIds.h>

// 머티리얼을 render target에 그리거나, render target을 지우거나 복사해 달라는 요청과 그 결과다
// (Docs/Design/RenderTargetTexture 7.4절 — UE DrawMaterialToRenderTarget). 호스트가 프레임
// packet(RendererFramePacket::targetDraws)에 싣고, 렌더러가 장면의 그래프에서 view보다 먼저 번호
// 순서로 그린다. 요청 하나에 ReadbackReady 통지가 꼭 하나 오고, 통지의 value(tag)가 번호와 오류를
// 담는다. 가져갈 blob은 비어 있다.
//
// 사용 예(게임 lane — 실제 줄은 WorldIntegration의 RenderTargetDrawQueue다):
//   packet.targetDraws.requests = Span<const RenderTargetDrawRequest>(requests, count);
//   packet.targetDraws.oldestLive = oldest;
//   ...
//   RenderTargetDrawTag tag;
//   if (notice.kind == RenderNoticeKind::ReadbackReady &&
//       DecodeRenderTargetDrawTag(notice.value, tag)) {
//       (void)lane.TakeReadback(notice.frame);   // 자리를 비운다
//       // tag.error가 None이면 tag.number를 그렸다. 오류여도 tag.isWritten이면 대상이 바뀌었을 수
//       // 있다.
//   }
namespace rocks::render {

class RenderTargetPasses;

// 번호의 bit 수다. tag에서 번호가 갖는 자리다.
inline constexpr uint32 RenderTargetDrawNumberBits = 40;
inline constexpr uint64 RenderTargetDrawNumberLimit = 1ull << RenderTargetDrawNumberBits;

enum class RenderTargetDrawKind : uint8 {
    // material을 대상 전체의 사각형에 그린다(있는 내용 위에).
    Material,
    // 모든 mip과 층을 color로 지운다.
    Clear,
    // source의 mip 0을 대상의 mip 0에 옮긴다. 둘 다 2D이고 크기와 형식이 같다.
    Copy,
    // passes가 대상에 그리는 pass를 더한다(있는 내용 위에 — Docs/Design/ScreenCanvas 7장).
    Passes
};

// 그릴 텍스처와 그 모양이다. 렌더 lane은 handle만으로 장치 텍스처의 설정을 알 수 없다.
struct RenderTargetDrawTarget {
    RenderTextureRef texture;
    graphics::TextureDimension dimension = graphics::TextureDimension::Texture2D;
    graphics::PixelFormat format = graphics::PixelFormat::Unknown;
    uint32 width = 0;
    uint32 height = 0;
    // volume의 깊이다(그 밖은 1).
    uint32 depth = 1;
    // 배열의 층 수, cube의 면 수(6)다(그 밖은 1).
    uint32 slices = 1;
    uint32 mips = 1;
    // 장치 텍스처에 compute로 쓸 수 있다(TextureUsage::Storage로 만들었다).
    bool hasStorageUsage = false;
};

struct RenderTargetDrawRequest {
    // 프로세스에서 겹치지 않고 부른 순서대로 커지는 번호다(1부터 RenderTargetDrawNumberLimit 전).
    uint64 number = 0;
    RenderTargetDrawKind kind = RenderTargetDrawKind::Material;
    // 쓴 뒤 mip 0에서 나머지 mip을 만든다. 같은 대상에 이어지는 요청 묶음마다 한 번이다.
    bool generatesMips = false;
    // mip을 평균 대신 가장 가까운 점으로 만든다(render target의 필터가 Nearest다).
    bool nearestMips = false;
    // Material, Copy, Passes는 2D만 받는다.
    RenderTargetDrawTarget target;
    // Copy가 읽는 텍스처다.
    RenderTargetDrawTarget source;
    RenderMaterialId material;
    // Passes가 부를 것이다(RenderGraph/RenderTargetPasses.h). packet의 arena에 산다.
    const RenderTargetPasses* passes = nullptr;
    LinearColor color;
    // 부른 때의 장면 시간이다(초 — ViewDesc의 time, realTime, deltaTime, realDeltaTime과 같다).
    float time = 0.0f;
    float realTime = 0.0f;
    float deltaTime = 0.0f;
    float realDeltaTime = 0.0f;
};

struct RenderTargetDrawList {
    // 번호가 커지는 순서다.
    Span<const RenderTargetDrawRequest> requests;
    // 보냈든 기다리든 아직 결과가 없는 요청 가운데 가장 작은 번호다. 렌더러가 다시 올 때까지
    // 기다리던 번호가 이보다 작으면 그 요청은 취소됐다.
    uint64 oldestLive = 0;
};

// 통지 tag의 내용이다.
struct RenderTargetDrawTag {
    uint64 number = 0;
    // None이면 그렸다. NotReady는 그리지 않았으니 다시 보내야 한다. 나머지는 끝까지 하지 못한
    // 까닭이고 다시 보내지 않는다.
    ErrorCode error = ErrorCode::None;
    // 대상에 그렸거나 그렸을 수 있다. None이면 늘 참으로 싣고 NotReady면 늘 거짓으로 싣는다. 그
    // 밖의 오류에서 참이면 그린 뒤에 실패한 것이다(mip을 만들지 못함, 그래프가 도중에 멈춤).
    bool isWritten = false;
};

ROCKS_RENDERDATA_API uint64 EncodeRenderTargetDrawTag(const RenderTargetDrawTag& tag) noexcept;

// 이 요청의 tag가 아니면 거짓이고 out은 그대로다.
ROCKS_RENDERDATA_API bool DecodeRenderTargetDrawTag(uint64 value,
                                                    RenderTargetDrawTag& out) noexcept;

} // namespace rocks::render
