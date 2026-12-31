#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/IntVector.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/FrameArena.h>
#include <Graphics/Device.h>
#include <RenderBase/PipelineCache.h>
#include <RenderBase/RenderHandle.h>
#include <RenderBase/RenderLane.h>
#include <RenderGraph/GraphResourcePool.h>
#include <RenderGraph/RenderGraph.h>

// 후처리(DOF·motion blur) self-test들이 같이 쓰는 CPU 이미지와 그래프
// 실행·readback이다(Docs/Design/Renderer 51.5.7절 PP2b). 이미지는 float로 풀어 두어 참조 계산이
// 표본마다 half를 풀지 않는다.
//
// 사용 예:
//   post_test::Captures captures;
//   post_test::RunGraph(device, allocator, &AddPasses, &context, captures, &Check);
namespace sandbox::post_test {

// 텍스처 밉 하나의 값이다(texel마다 float 넷 — R32Float는 첫 값만 쓴다).
class Image {
public:
    explicit Image(rocks::Allocator& allocator) noexcept : values_(allocator) {
    }

    // color면 RGBA16Float, 아니면 R32Float 텍스처다.
    bool Resize(rocks::IntVec2 size, bool color) noexcept;

    rocks::IntVec2 Size() const noexcept {
        return size_;
    }

    bool IsColor() const noexcept {
        return color_;
    }

    bool Present() const noexcept {
        return values_.Size() != 0;
    }

    // texel의 float 넷이다.
    const float* Texel(rocks::int32 x, rocks::int32 y) const noexcept {
        return values_.Data() + Offset(x, y);
    }

    float At(rocks::int32 x, rocks::int32 y, rocks::uint32 channel) const noexcept {
        return Texel(x, y)[channel];
    }

    void Set(rocks::int32 x, rocks::int32 y, rocks::uint32 channel, float value) noexcept {
        values_[Offset(x, y) + channel] = value;
    }

private:
    rocks::usize Offset(rocks::int32 x, rocks::int32 y) const noexcept {
        return (static_cast<rocks::usize>(y) * static_cast<rocks::usize>(size_.x) +
                static_cast<rocks::usize>(x)) *
               4;
    }

    rocks::IntVec2 size_;
    bool color_ = true;
    rocks::Array<float> values_;
};

// 정사각 이미지의 첫 값을 wrap bilinear로 읽는다(u, v는 UV — 조리개 모양 LUT를 읽는 sampler와
// 같다).
double SampleWrapped(const Image& image, double u, double v) noexcept;

// 이미지를 담은 그래프 텍스처(밉 하나)를 만든다. 색은 half로 줄인다.
bool Upload(rocks::render::RenderGraph& graph, rocks::Allocator& allocator, const Image& image,
            const char* name, rocks::render::GraphTexture& out) noexcept;

// 그래프가 끝난 뒤 읽을 텍스처 밉들이다. 빈 텍스처는 넣지 않는다(그 이미지는 Present()가 거짓이다).
class Captures {
public:
    // color면 RGBA16Float, 아니면 R32Float로 읽는다. 자리가 없으면 거짓이다.
    bool Add(rocks::render::GraphTexture texture, Image& image, rocks::IntVec2 size, bool color,
             rocks::uint32 mip = 0) noexcept;

    // RGBA16Float 텍스처를 읽고, 놓지 않은 handle을 kept로 준다(다음 그래프가 이력으로 읽는다).
    // 실행하지 못하면 kept는 그대로다. 호출자가 GraphSession::Retire로 놓는다. kept는 Run이 끝날
    // 때까지 살아 있어야 한다.
    bool AddKept(rocks::render::GraphTexture texture, Image& image, rocks::IntVec2 size,
                 rocks::render::RenderHandle& kept) noexcept;

    // RGBA8Unorm 텍스처를 [0, 1] 색으로 읽는다.
    bool AddLdr(rocks::render::GraphTexture texture, Image& image, rocks::IntVec2 size) noexcept;

    // RGB10A2Unorm 텍스처를 [0, 1] 색으로 읽는다.
    bool AddRgb10(rocks::render::GraphTexture texture, Image& image, rocks::IntVec2 size) noexcept;

    // RGBA32Float 텍스처를 읽는다.
    bool AddFloat(rocks::render::GraphTexture texture, Image& image, rocks::IntVec2 size) noexcept;

    // RG16Sint 텍스처를 읽는다(앞 두 값에 정수 그대로).
    bool AddShortPair(rocks::render::GraphTexture texture, Image& image,
                      rocks::IntVec2 size) noexcept;

    // R32Uint 텍스처를 읽는다. float에 정확히 담기도록 앞 두 값에 아래 16 bit와 위 16 bit를 넣는다.
    bool AddUint(rocks::render::GraphTexture texture, Image& image, rocks::IntVec2 size) noexcept;

private:
    friend class GraphSession;

    // readback한 texel의 형식이다.
    enum class Encoding : rocks::uint8 {
        // RGBA16Float다.
        Half,
        // R32Float다.
        Single,
        // RGBA8Unorm이다.
        Ldr,
        // RGB10A2Unorm이다.
        Rgb10,
        // RGBA32Float다.
        Float,
        // RG16Sint다.
        ShortPair,
        // R32Uint다.
        Uint
    };

    bool Push(rocks::render::GraphTexture texture, Image& image, rocks::IntVec2 size,
              Encoding encoding, rocks::uint32 mip) noexcept;

    static rocks::usize EncodedTexelBytes(Encoding encoding) noexcept;

    struct Item {
        rocks::render::GraphTexture texture;
        Image* image = nullptr;
        rocks::IntVec2 size;
        Encoding encoding = Encoding::Half;
        rocks::uint32 mip = 0;
        rocks::render::RenderHandle handle;
        rocks::render::RenderHandle* kept = nullptr;
    };

    static constexpr rocks::uint32 Capacity = 32;
    Item items_[Capacity];
    rocks::uint32 count_ = 0;
};

// 그래프에 pass를 넣는 함수와 결과를 알리는 함수다.
using AddPassesFunction = bool (*)(void* user, rocks::render::RenderGraph& graph,
                                   rocks::render::PipelineCache& cache,
                                   Captures& captures) noexcept;
using CheckFunction = void (*)(bool condition, const char* what) noexcept;

// 그래프 여럿을 이어 돌린다. handle 표·텍스처 pool·파이프라인 캐시가 그래프 사이에 남아, 앞
// 그래프가 내보낸 텍스처를 뒤 그래프가 읽는다(이력을 잇는 temporal 시험).
//
// 사용 예:
//   post_test::GraphSession session(device, allocator, &Check);
//   session.Run(&AddFrame, &frame, captures);  // 프레임마다
//   session.Retire(oldHistory);
class GraphSession {
public:
    GraphSession(rocks::graphics::Device& device, rocks::Allocator& allocator,
                 CheckFunction check) noexcept;
    // 내보낸 handle이 남아 있으면 check로 알린다.
    ~GraphSession();

    GraphSession(const GraphSession&) = delete;
    GraphSession& operator=(const GraphSession&) = delete;

    // 그래프 하나를 만들어 addPasses로 pass를 넣고, 실행하고, 장치가 끝나기를 기다려 captures를
    // 읽는다. captures가 내보낸 텍스처는 놓는다. 모두 읽었으면 참이다.
    bool Run(AddPassesFunction addPasses, void* user, Captures& captures) noexcept;

    // addPasses로 pass를 넣은 그래프를 일부러 실패시킨다. 없는 자원을 하나 들이므로 장치에는
    // 아무것도 가지 않고, 이 그래프가 만들어 내보낸 handle은 모두 Failed다. 앞 프레임의 실패가 뒤
    // 프레임으로 번지지 않는지 볼 때 쓴다. pass를 넣었고 그래프가 실패했으면 참이다.
    bool RunFailing(AddPassesFunction addPasses, void* user) noexcept;

    // addPasses가 직접 내보낸 handle을 놓는다(null이면 아무것도 하지 않는다). Run 사이에 부른다.
    void Retire(rocks::render::RenderHandle handle) noexcept;

    rocks::render::PipelineCache& Cache() noexcept {
        return cache_;
    }

private:
    rocks::graphics::Device& device_;
    rocks::Allocator& allocator_;
    CheckFunction check_ = nullptr;
    rocks::render::RenderHandleTable handles_;
    rocks::render::GraphResourcePool pool_;
    rocks::FrameArena arena_;
    rocks::render::PipelineCache cache_;
    rocks::uint64 frame_ = 0;
};

// 그래프 하나를 만들어 addPasses(user, …)로 pass를 넣고, 실행하고, captures를 읽는다. 단계마다
// check로 결과를 알린다. 모두 읽었으면 참이다.
bool RunGraph(rocks::graphics::Device& device, rocks::Allocator& allocator,
              AddPassesFunction addPasses, void* user, Captures& captures,
              CheckFunction check) noexcept;

} // namespace sandbox::post_test
