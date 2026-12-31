#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Graphics/Device.h>
#include <RenderBase/PipelineCache.h>
#include <RenderBase/ShaderSet.h>
#include <TextureGraphTools/TextureGraphProgram.h>
#include <TextureGraphTools/TextureImage.h>

// 텍스처 그래프의 계산 순서(TextureGraphProgram)를 장치에서 실행한다(Docs/Design/TextureGraph.ko.md
// 6.4절). 그림은 모두 RGBA32F라 CPU 계산과 정밀도가 같다.
//
// 사용 예(결과를 기다리지 않는다):
//   TextureGraphGpuRunner runner(allocator, device);
//   auto pending = runner.Submit(program, shaders, pipelines);
//   ... 다음 프레임 ...
//   auto done = runner.TryRead(pending.Value(), image);   // 아직이면 false
//
// 스레드: 장치의 소유 스레드에서만 부른다. 그리기를 기록하는 중에는 부르지 않는다(Busy).
// 수명: allocator와 device는 이 값보다 오래 산다. 소멸자가 텍스처를 모두 돌려준다.
namespace rocks::texturegraph {

class ROCKS_TEXTUREGRAPHGPU_API TextureGraphGpuRunner {
public:
    // 읽기를 기다리는 결과다.
    struct Pending {
        graphics::ReadbackHandle readback;
        uint32 width = 0;
        uint32 height = 0;
    };

    TextureGraphGpuRunner(Allocator& allocator, graphics::Device& device) noexcept;
    ~TextureGraphGpuRunner() noexcept;

    TextureGraphGpuRunner(const TextureGraphGpuRunner&) = delete;
    TextureGraphGpuRunner& operator=(const TextureGraphGpuRunner&) = delete;

    // 이 장치에 텍스처 그래프의 셰이더가 있는지다. 거짓이면 CPU로 계산한다.
    static bool CanRun(const graphics::Device& device) noexcept;

    // program을 제출하고 결과 읽기를 요청한다. shaders와 pipelines는 부르는 동안만 쓴다. 오류:
    // 실행할 것이 없으면(IsConstant) InvalidArgument, CanRun이 거짓이면 Unsupported, 셰이더를 아직
    // 준비하지 못했으면 NotReady, 장치의 오류.
    Result<Pending> Submit(const TextureGraphProgram& program, render::ShaderSet& shaders,
                           render::PipelineCache& pipelines) noexcept;

    // 끝났으면 결과를 out에 쓰고 참이다. 아직이면 거짓이다. 참이거나 실패하면 pending은 끝난다.
    Result<bool> TryRead(const Pending& pending, TextureImage& out) noexcept;

    // 읽지 않을 결과를 놓는다.
    void Cancel(const Pending& pending) noexcept;

    // 쓰지 않는 텍스처를 돌려준다. 큰 그림을 내보낸 뒤에 부른다.
    void ReleaseTextures() noexcept;

    // 장치가 이미 닫혔을 때 부른다. 텍스처는 장치가 스스로 놓는다.
    void Abandon() noexcept {
        textures_.Reset();
    }

private:
    // 계산 하나가 쓰는 묶음의 파이프라인이다.
    struct Family {
        graphics::PipelineHandle pipeline;
        // 셰이더가 읽지 않는 입력은 IndexNone이다.
        usize inputSlots[TexturePassInputs] = {IndexNone, IndexNone, IndexNone, IndexNone};
    };

    struct PooledTexture {
        graphics::TextureHandle texture;
        graphics::TextureHandle writeView;
        uint32 width = 0;
        uint32 height = 0;
        bool used = false;
    };

    static Result<Family> PrepareFamily(TextureShaderFamily family, render::ShaderSet& shaders,
                                        render::PipelineCache& pipelines) noexcept;
    // 비어 있는 텍스처를 고르거나 만든다. textures_의 색인이다.
    Result<usize> AcquireTexture(uint32 width, uint32 height) noexcept;
    // Upload 계산의 그림을 올린다. 올리기는 제출 앞에서 실행되므로 다른 계산보다 먼저 부른다.
    Result<void> UploadImages(const TextureGraphProgram& program, Array<usize>& targets) noexcept;
    Result<void> RecordPass(graphics::CommandContext& commands, const TextureGraphPass& pass,
                            const Family& family, Span<const usize> targets,
                            const PooledTexture& target) noexcept;
    Result<void> RecordPasses(const TextureGraphProgram& program,
                              const Family (&families)[TextureShaderFamilyCount],
                              Array<usize>& targets) noexcept;

    Allocator& allocator_;
    graphics::Device& device_;
    Array<PooledTexture> textures_;
};

} // namespace rocks::texturegraph
