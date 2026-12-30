#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/Color.h>
#include <Core/Math/Vector2.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Object/AssetId.h>
#include <RenderBase/EngineShaderTypes.h>
#include <UiCore/Rendering/UiTexture.h>

namespace rocks {

struct TextureRenderInfo;

} // namespace rocks

namespace rocks::editor {

class ShellSceneRendering;
class TexturePreviewLaneRenderer;

// 텍스처 뒤의 배경이다(TextureEditor 7.1절). 색은 선형이고 불투명하게 채운다.
struct TexturePreviewBackground {
    LinearColor color{0.0f, 0.0f, 0.0f, 1.0f};
    LinearColor checkerLight{0.0f, 0.0f, 0.0f, 1.0f};
    LinearColor checkerDark{0.0f, 0.0f, 0.0f, 1.0f};
    // 바둑판 칸 한 변(대상 픽셀)이다. 1보다 작으면 1로 본다.
    float checkerSize = 1.0f;
    // 텍스처 뒤와 텍스처 밖을 바둑판으로 채우는가다(끄면 color 단색).
    bool isCheckeredBehind = false;
    bool isCheckeredOutside = false;
};

// 텍스처 하나를 렌더 타깃에 보이는 값이다(Docs/Design/TextureEditor.ko.md 4장·7.1절).
struct TexturePreviewView {
    AssetId texture;
    // 논리 mip이다(0 = 쿠킹 mip 0). 정수가 아니면 두 mip을 섞는다. 올라간 mip 범위로 자른다.
    float lod = 0.0f;
    // 배열 층·cube 배열 원소·volume 깊이(고른 mip의 texel)다. 범위로 자른다.
    uint32 layer = 0;
    // cube 면이다(0이면 십자로 펼친다, 1–6은 graphics::CubeFace + 1).
    uint32 cubeFace = 0;
    // 켠 채널이다(render::TextureInspectorChannel 비트).
    uint32 channels = render::TextureInspectorColorChannels;
    // 노출(stop)이다. HDR 텍스처에만 쓴다.
    float exposure = 0.0f;
    // 가장 가까운 texel을 읽는다(확대했을 때 texel이 네모로 보인다).
    bool nearest = false;
    // 회색으로 보인다.
    bool desaturate = false;
    // 대상 uv → 텍스처 uv의 배율과 더하는 값이다. 텍스처 uv가 [0, 1] 밖인 픽셀은 배경이다.
    Vec2d uvScale{1.0, 1.0};
    Vec2d uvOffset{0.0, 0.0};
    TexturePreviewBackground background;
};

// info를 HDR로 보이는가다(부동소수점 형식이고 노멀 맵이 아니다). 그때만 TexturePreviewView::
// exposure가 듣는다.
ROCKS_EDITORFRAMEWORK_API bool TexturePreviewUsesExposure(const TextureRenderInfo& info) noexcept;

// 텍스처 편집기의 그리기 서비스다(Docs/Design/RocksStrata 48.6절, TextureEditor 7.2절). 셸 장면
// 연결의 텍스처 캐시로 GPU 텍스처를 얻고(레벨이 쓰는 텍스처와 나눠 쓴다), 셸 렌더 lane에서 텍스처
// 표시 셰이더로 렌더 타깃을 채운다. 에셋 편집기는 AssetEditorArgs::preview.textures로 받는다.
//
// 사용 예(텍스처 편집기 — 셸 스레드):
//   (void)textures.Acquire(id);                       // 창을 열 때
//   TextureRenderInfo info;
//   if (textures.Find(id, info) && info.state == TextureRenderState::Ready) {
//       (void)textures.Draw(target, view);            // 값이 바뀔 때마다
//   }
//   textures.Cancel(target);                          // 렌더 타깃을 놓기 전에
//   textures.Release(id);                             // 창을 닫을 때
//
// 수명: scenes·laneRenderer는 이 객체보다 오래 산다. 스레드: 셸 스레드 전용이다.
class ROCKS_EDITORFRAMEWORK_API ShellTexturePreview {
public:
    ShellTexturePreview(Allocator& allocator, ShellSceneRendering& scenes,
                        TexturePreviewLaneRenderer& laneRenderer) noexcept;

    ShellTexturePreview(const ShellTexturePreview&) = delete;
    ShellTexturePreview& operator=(const ShellTexturePreview&) = delete;

    // 텍스처 캐시(셸 장면 연결)가 있는가다. 없으면 텍스처를 보일 수 없다.
    bool IsReady() const noexcept;

    // texture 사용을 알린다(TextureRenderCache::Acquire). 오류: 연결이 없음 NotReady, 캐시의 오류.
    Result<void> Acquire(AssetId texture) noexcept;
    // 사용을 그친다. 연결이 이미 없으면(셸 종료) 무동작이다.
    void Release(AssetId texture) noexcept;
    // 텍스처 상태를 out에 쓴다. 연결이나 항목이 없으면 false다.
    bool Find(AssetId texture, TextureRenderInfo& out) const noexcept;

    // Acquire한 texture를 UI 브러시나 UI 머티리얼이 읽을 UI 텍스처로 잇는다(화소를 복사하지
    // 않는다). 텍스처가 새 판으로 바뀌면 TextureRenderInfo::handle이 달라지고, 읽지 못했던 큰 mip이
    // 뒤에 올라오면 baseMip만 달라진다. 어느 쪽이든 앞 id를 놓고 다시 잇는다. 그러지 않으면 이미
    // 그린 그림이 흐린 채로 남는다. Release(texture)보다 먼저 UnshareTexture로 놓는다. 오류:
    // 텍스처가 Ready가 아님 NotReady, 2D가 아님 Unsupported, UI 렌더러의 오류.
    //
    // 사용 예:
    //   auto shared = textures.ShareTexture(id);
    //   ... brush.resource = shared.Value() ...
    //   textures.UnshareTexture(shared.Value());
    Result<ui::UiTextureId> ShareTexture(AssetId texture) noexcept;
    void UnshareTexture(ui::UiTextureId texture) noexcept;

    // 다음 Frame에 target을 view로 그린다. 같은 target에 다시 걸면 마지막 것만 그린다. 오류: 이
    // 셸의 렌더 타깃이 아님·비유한 값 InvalidArgument, 텍스처가 Ready가 아님 NotReady, 표시
    // 셰이더가 없는 차원·형식 조합 Unsupported(다시 걸어도 같다), 할당 실패.
    Result<void> Draw(ui::UiTextureId target, const TexturePreviewView& view) noexcept;
    // target에 건 그리기를 버린다(모르는 id는 무동작).
    void Cancel(ui::UiTextureId target) noexcept;
    // target에 건 그리기가 아직 나가지 않았는가다.
    bool IsPending(ui::UiTextureId target) const noexcept;

    // 건 그리기를 한 프레임으로 보낸다(셸 그리기 앞 갱신이 장면 프레임 다음에 부른다). 건 것이
    // 없으면 프레임 slot을 잡지 않는다. 그 사이 놓인 타깃·텍스처와 그릴 수 없게 된 텍스처의 것은
    // 버리고, 텍스처가 다시 올라오는 중이면 Ready가 될 때까지 남긴다. 보내기에 실패하면
    // 건 것을 남겨 다음 프레임에 다시 보내고, 같은 오류가 이어지면 처음 한 번만 Error로 남긴다.
    void Frame() noexcept;

    // 보낸 프레임 수다(시험·진단).
    uint64 FramesSubmitted() const noexcept {
        return framesSubmitted_;
    }

private:
    struct Request {
        ui::UiTextureId target;
        TexturePreviewView view;
    };

    // 건 그리기를 이번 프레임에 어떻게 할지다: 보냄, 텍스처를 기다림, 버림.
    enum class RequestState : uint8 {
        Ready,
        Waiting,
        Dropped
    };

    RequestState StateOf(const Request& request) const noexcept;
    // Ready인 그리기 ready개를 한 프레임으로 보낸다.
    Result<void> Submit(uint32 ready) noexcept;

    ShellSceneRendering& scenes_;
    TexturePreviewLaneRenderer& laneRenderer_;
    Array<Request> requests_;
    ErrorCode reportedError_ = ErrorCode::None;
    uint64 framesSubmitted_ = 0;
};

} // namespace rocks::editor
