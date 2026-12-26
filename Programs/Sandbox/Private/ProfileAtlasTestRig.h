#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/FrameArena.h>
#include <Graphics/Device.h>
#include <RenderBase/PipelineCache.h>
#include <RenderBase/RenderHandle.h>
#include <RenderGraph/GraphResourcePool.h>
#include <RenderGraph/RenderGraph.h>

namespace sandbox {

// profile atlas GPU 시험(ToonProfileAtlasSelfTest, SpecularProfileAtlasSelfTest)이 함께 쓰는 그래프
// 환경이다. 실패를 세고 "<backend> <name>: <까닭>"으로 찍는다.
//
// 사용 예:
//   ProfileAtlasTestRig rig(device, allocator, backend, "toon profile atlas");
//   const auto pattern = rig.MakePattern(1, 62, 1);
//   …
//   rig.Retire(pattern);
//   return rig.Finish();
class ProfileAtlasTestRig {
public:
    ProfileAtlasTestRig(rocks::graphics::Device& device, rocks::Allocator& allocator,
                        const char* backend, const char* name) noexcept;

    // 이웃 texel끼리 이어지지 않는 [0, 255] 값이다.
    static rocks::uint8 PatternByte(rocks::uint32 seed, rocks::uint32 x, rocks::uint32 y,
                                    rocks::uint32 channel) noexcept;

    void Check(bool condition, const char* what) noexcept;
    rocks::render::RenderGraphDesc Desc() noexcept;
    bool Execute(rocks::render::RenderGraph& graph, bool built, const char* what) noexcept;
    void Retire(rocks::render::RenderHandle handle) noexcept;
    // 마지막 밉이 size × size인 패턴 texture를 만들어 내보낸다. 그 앞 밉은 0이라 다른 밉을 읽으면
    // 드러난다. 실패하면 null이다.
    rocks::render::RenderHandle MakePattern(rocks::uint32 seed, rocks::uint32 size,
                                            rocks::uint32 mips) noexcept;
    // 그래프가 내보낸 RGBA16Float 2D 배열의 모든 slice를 이어 읽고 texture를 지운다.
    bool ReadAtlas(rocks::render::RenderHandle exported, rocks::usize values,
                   rocks::Array<rocks::uint16>& out) noexcept;
    // 남은 handle과 검증 오류를 보고 결과를 찍는다. 실패 수다.
    rocks::uint32 Finish() noexcept;

    rocks::graphics::Device& device;
    rocks::Allocator& allocator;
    rocks::render::RenderHandleTable handles;
    rocks::render::GraphResourcePool pool;
    rocks::FrameArena arena;
    rocks::render::PipelineCache cache;

private:
    const char* backend_;
    const char* name_;
    rocks::uint64 validationBefore_;
    rocks::uint64 frame_ = 1;
    rocks::uint32 failures_ = 0;
};

} // namespace sandbox
