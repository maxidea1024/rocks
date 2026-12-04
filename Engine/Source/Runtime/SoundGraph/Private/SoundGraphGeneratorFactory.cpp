#include <SoundGraph/SoundGraphGeneratorFactory.h>

// SoundGraph 재생 원본이다(Docs/Design/AudioSystem 3.57.18절).
namespace rocks::soundgraph {

SoundGraphGeneratorFactory::SoundGraphGeneratorFactory(SharedPtr<const SoundGraphProgram> program,
                                                       uint32 sampleRate) noexcept
    : program_(Move(program)), sampleRate_(sampleRate) {
}

uint32 SoundGraphGeneratorFactory::Channels() const noexcept {
    return program_ ? program_->OutputChannels() : 0;
}

uint32 SoundGraphGeneratorFactory::SampleRate() const noexcept {
    return sampleRate_;
}

Result<UniquePtr<audio::AudioGenerator>>
SoundGraphGeneratorFactory::Create(Allocator& allocator) noexcept {
    using Made = Result<UniquePtr<audio::AudioGenerator>>;
    SoundNodeEnvironment environment;
    environment.mixRate = sampleRate_;
    auto made = CreateGraph(allocator, environment);
    if (!made) {
        return Made::Failure(made.Error());
    }

    return Made::Success(UniquePtr<audio::AudioGenerator>(Move(made.Value())));
}

Result<UniquePtr<SoundGraphGenerator>>
SoundGraphGeneratorFactory::CreateGraph(Allocator& allocator,
                                        const SoundNodeEnvironment& environment) noexcept {
    using Made = Result<UniquePtr<SoundGraphGenerator>>;
    auto instance = SoundGraphInstance::TryCreate(program_, environment, allocator);
    if (!instance) {
        return Made::Failure(instance.Error());
    }

    return UniquePtr<SoundGraphGenerator>::TryMake(allocator, Move(instance.Value()));
}

} // namespace rocks::soundgraph
