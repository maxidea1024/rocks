#pragma once

#include <Core/Error.h>
#include <GraphicsTypes/ChannelSwizzle.h>
#include <GraphicsTypes/PixelFormat.h>
#include <GraphicsTypes/TextureDimension.h>
#include <RenderBase/CookedTexture.h>
#include <RenderBase/RenderHandle.h>
#include <Texture/TextureEnums.h>
#include <Texture/TextureSource.h>

// 텍스처 렌더 캐시(TextureRenderCache)가 쓰는 쪽에 주는 값이다(Docs/Design/RenderBase 18.5절 8항).
namespace rocks {

// 텍스처를 쓰는 쪽의 종류다(Docs/Design/TextureStreaming 5.7.3절). 텍스처의 사용자를 더하고 빼고
// 찾는 함수가 받는다.
enum class TextureUserKind : uint8 {
    // 모든 mip이 있어야 쓴다. 크기나 mip 수를 값으로 적어 두는 쪽(광원, 후처리, UI, 도구)이다. 모든
    // mip이 상주할 때까지 Uploading이고, 이 사용자가 있는 동안 내리지 않는다.
    Full,
    // 지금 있는 mip으로 표본하면 된다. 머티리얼의 텍스처 테이블이다. 상주 mip이 프레임 사이에 바뀔
    // 수 있다. 스트리밍이 꺼져 있으면 필수 mip을 모두 기다린다. 선택 mip은 기다리지 않는다.
    Streamed
};

// 텍스처 렌더 캐시 항목의 상태다(Docs/Design/RenderBase 18.5절 8항).
enum class TextureRenderState : uint8 {
    // 에셋을 요청했고 lease를 기다린다(handle 없음).
    Loading,
    // handle은 있지만 아직 쓸 만큼 올라오지 않았다. 장치 텍스처를 만들기 전에 그리면 typed 대체이고
    // (RenderBase 6.2절), 스트리밍하는 텍스처는 그 뒤로 지금 있는 작은 mip이 보인다.
    Uploading,
    // 쓸 수 있다. 스트리밍하는 텍스처에서는 사용자의 종류(TextureUserKind)마다 때가 다르다.
    Ready,
    // 실패했다. 로드·변환·검사·게시 실패면 handle이 없다. 장치 텍스처를 만들지 못했거나(그리면
    // typed 대체) 남은 mip을 읽지 못했으면(지금 있는 mip이 보인다) handle이 있고 Release가
    // Retire한다.
    Failed,
    // CPU Availability 텍스처다(올리지 않는다 — handle 없음, 그리는 쪽이 Black2D로 대체).
    CpuPlaceholder
};

// 상태 이름이다(열거자 이름, 정적 수명, 범위 밖 "Unknown").
ROCKS_WORLDINTEGRATION_API const char* TextureRenderStateName(TextureRenderState state) noexcept;

// 캐시 항목의 표시 값 사본이다(프레임 packet에 담는 값 — 캐시 포인터는 렌더 lane에 넘기지 않는다).
// 차원·형식·크기는 Uploading·Ready·Failed(handle 있음)에서 채워지고, 그 밖에서는 기본값이다.
struct TextureRenderInfo {
    render::RenderHandle handle;
    TextureRenderState state = TextureRenderState::Loading;
    // Failed면 그 오류다(로드·변환·검사·게시 오류, ResourceFailed의 장치 오류).
    ErrorCode error = ErrorCode::None;
    // 검사(CheckCookedTexture)가 거부했으면 그 원인이다.
    render::CookedTextureIssue issue = render::CookedTextureIssue::None;
    graphics::TextureDimension dimension = graphics::TextureDimension::Texture2D;
    graphics::PixelFormat format = graphics::PixelFormat::Unknown;
    // 에셋의 텍스처 묶음이다(UE LODGroup). 도구 화면이 알파를 투명도로 보일지 정하는 데 쓴다.
    TextureGroup group = TextureGroup::World;
    // 에셋의 압축 설정이다(UE CompressionSettings). 한 채널 텍스처가 회색 그림인지 덮임률인지는
    // swizzle만으로 알 수 없어 UI가 이 값으로 정한다. render target은 Default다.
    TextureCompressionSettings compression = TextureCompressionSettings::Default;
    // 쿠킹 swizzle(sampler type 계약 — 셰이더가 적용한다, RenderBase 6.5절)이다.
    graphics::ChannelSwizzle swizzle;
    // 논리 크기(쿠킹 mip 0)와 쿠킹 mip 수다(선택 mip 유무와 상관없다 — TextureStreaming 4.3절).
    // depth는 volume만(아니면 1), slices는 배열 층 수·cube 면 수(6 × cube 수)다(2D·volume은 1).
    uint32 width = 0;
    uint32 height = 0;
    uint32 depth = 1;
    uint32 slices = 1;
    uint32 mips = 0;
    // 지금 GPU 텍스처의 맨 위 mip이다. GPU mip i는 논리 mip baseMip + i다. 스트리밍하는
    // 텍스처에서는 Streamed 사용자에게 프레임마다 다를 수 있으므로 값으로 적어 두지 않는다.
    uint32 baseMip = 0;
    // 큰 mip이 마지막으로 다 올라온 때의 번호다(TextureStreamer::SettledRevisionOf). 스트리밍하지
    // 않는 텍스처는 0이다.
    uint64 settledRevision = 0;
    // 거리장 메타다(AssetSystem 12.18 TP8 — 거리장이 아니면 모두 0). 거리장이면 width·height는
    // 여백을 더한 크기(contentSize + 2·spread)다. UI 유리 모양이 안쪽 uv를 잇는다(UiToolkit 43.8절
    // 16).
    TextureDistanceFieldMeta distanceField;
    // IES light profile 메타다(Renderer 32.14.6절 RS9e3 — 에셋이 TextureLightProfile일 때만
    // lightProfile이 참이고 밝기·배율은 그 에셋 값, UE Brightness·TextureMultiplier).
    bool lightProfile = false;
    float lightProfileBrightness = 0.0f;
    float lightProfileTextureMultiplier = 0.0f;
    // GPU가 쓰는 텍스처다(에셋이 RenderTargetTexture — 원본과 쿠킹 mip이 없다).
    bool isRenderTarget = false;
    // render target이고 compute가 쓸 수 있다(에셋의 supportsStorage).
    bool supportsStorage = false;
    // render target의 내용이 바뀐 번호다(TextureRenderCache::FinishRenderTargetWrite — 쓴 적이
    // 없으면 0). 캐시 하나에서 하나씩 오르는 번호라 큰 쪽이 나중에 쓴 것이다.
    uint64 contentRevision = 0;
    // 에셋이 다시 저장되어 새 판을 준비하고 있다(이 값은 아직 옛 판이다 — Docs/Design/RocksStrata
    // 49.3절). 도구 창이 "준비 중"을 보이는 데 쓰고, 머티리얼은 텍스처가 바뀔 때까지 기다린다.
    // 실행 중에 render target의 모양만 바꾸는 동안은 거짓이다(옛 텍스처로 그려도 옳다).
    bool refreshing = false;
    // 다시 저장한 에셋의 새 판을 읽거나 올리지 못했다(이 값은 마지막으로 성공한 판이다 —
    // MaterialRenderInfo::refreshFailed와 같은 뜻). 실행 중에 render target의 모양만 바꾸다 실패한
    // 것은 거짓이다(refreshing과 같이, 옛 텍스처로 그려도 옳다).
    bool refreshFailed = false;
};

// 셰이더의 float 텍스처 자리(머티리얼, UI, 후처리, 조명)에 묶을 수 있는 형식인가다. 정수 형식의
// render target만 거짓이다. 형식을 아직 모르면(Loading) 참이다.
ROCKS_WORLDINTEGRATION_API bool ReadsAsFloat(const TextureRenderInfo& info) noexcept;

} // namespace rocks
