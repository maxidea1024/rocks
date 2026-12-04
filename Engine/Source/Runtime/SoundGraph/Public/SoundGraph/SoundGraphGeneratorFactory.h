#pragma once

#include <AudioAssets/SoundSourceRef.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <SoundGraph/SoundGraphInstance.h>
#include <SoundGraph/SoundGraphProgram.h>

// SoundGraph 재생 원본이다(Docs/Design/AudioSystem 3.57.18절). 그래프는 f1 생성기 원본을 그대로
// 탄다: 에셋이 이 팩토리를 SoundPlayable.generator에 넣고, 엔진은 재생마다 인스턴스와
// SoundGraphGenerator를 만든다(원본 배타·칸 수명·끝 판정은 생성기 경로 그대로).
//
// 사용 예(엔진 — 그래프 재생의 파라미터 접점을 쥔다):
//   if (soundgraph::SoundGraphGeneratorFactory* graph = playable.generator->AsSoundGraph()) {
//       auto made = graph->CreateGraph(allocator, environment);   // 장치 mix rate·seed
//   }
//
// 스레드: 제어 쪽에서만 만든다(프로그램은 불변 스냅숏이라 여러 재생이 공유한다).
namespace rocks::soundgraph {

class ROCKS_SOUNDGRAPH_API SoundGraphGeneratorFactory final : public SoundGeneratorFactory {
public:
    // program은 실행 가능한 프로그램(PCM 없는 clip 칸 없음)이어야 한다. sampleRate는 Create가 쓰는
    // 환경의 mix rate다.
    SoundGraphGeneratorFactory(SharedPtr<const SoundGraphProgram> program,
                               uint32 sampleRate) noexcept;

    uint32 Channels() const noexcept override;
    uint32 SampleRate() const noexcept override;

    // 기본 환경(SampleRate mix rate·seed 0)의 생성기다. 오류는 CreateGraph와 같다.
    Result<UniquePtr<audio::AudioGenerator>> Create(Allocator& allocator) noexcept override;

    SoundGraphGeneratorFactory* AsSoundGraph() noexcept override {
        return this;
    }

    // environment(장치 mix rate·seed·재생 id)의 인스턴스를 쥔 생성기다. 오류: 인스턴스 생성 오류
    // (SoundGraphInstance::TryCreate), 할당 실패.
    Result<UniquePtr<SoundGraphGenerator>>
    CreateGraph(Allocator& allocator, const SoundNodeEnvironment& environment) noexcept;

    const SharedPtr<const SoundGraphProgram>& Program() const noexcept {
        return program_;
    }

private:
    SharedPtr<const SoundGraphProgram> program_;
    uint32 sampleRate_ = 0;
};

} // namespace rocks::soundgraph
