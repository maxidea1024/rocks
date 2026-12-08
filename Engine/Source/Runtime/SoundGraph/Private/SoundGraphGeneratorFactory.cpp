#include <SoundGraph/SoundGraphGeneratorFactory.h>

// SoundGraph 재생 원본이다(Docs/Design/AudioSystem 3.57.18절).
namespace rocks::soundgraph {

SoundGraphGeneratorFactory::SoundGraphGeneratorFactory(Allocator& allocator,
                                                       SharedPtr<const SoundGraphProgram> program,
                                                       uint32 sampleRate) noexcept
    : program_(Move(program)), sampleRate_(sampleRate), scopes_(allocator) {
    if (program_) {
        for (const SoundGraphNodeRecord& node : program_->Nodes()) {
            hasShared_ = hasShared_ || node.type->sharedBytes != nullptr;
        }
    }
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

Result<SharedPtr<SoundGraphSharedStates>>
SoundGraphGeneratorFactory::SharedStatesFor(Allocator& allocator, const void* scope) noexcept {
    using Made = Result<SharedPtr<SoundGraphSharedStates>>;
    if (scope == nullptr || !hasShared_ || !program_) {
        return Made::Success(SharedPtr<SoundGraphSharedStates>());
    }

    platform::LockGuard lock(scopesMutex_);
    for (const SharedScope& entry : scopes_) {
        if (entry.scope == scope) {
            return Made::Success(entry.states);
        }
    }

    auto made = SoundGraphSharedStates::TryCreate(*program_, allocator);
    if (!made) {
        return made;
    }

    if (auto added = scopes_.TryPushBack(SharedScope{scope, made.Value()}); !added) {
        return Made::Failure(added.Error());
    }

    return made;
}

Result<UniquePtr<SoundGraphInstance>> SoundGraphGeneratorFactory::CreateInstance(
    Allocator& allocator, const SoundNodeEnvironment& environment, const void* scope,
    SharedPtr<const SoundGeneratorWaveTableBanks> waveTableBanks) noexcept {
    using Made = Result<UniquePtr<SoundGraphInstance>>;
    auto shared = SharedStatesFor(allocator, scope);
    if (!shared) {
        return Made::Failure(shared.Error());
    }

    return SoundGraphInstance::TryCreate(program_, environment, allocator, Move(shared.Value()),
                                         Move(waveTableBanks));
}

Result<UniquePtr<SoundGraphGenerator>> SoundGraphGeneratorFactory::CreateGraph(
    Allocator& allocator, const SoundNodeEnvironment& environment, const void* scope,
    SharedPtr<const SoundGeneratorWaveTableBanks> waveTableBanks) noexcept {
    using Made = Result<UniquePtr<SoundGraphGenerator>>;
    auto instance = CreateInstance(allocator, environment, scope, Move(waveTableBanks));
    if (!instance) {
        return Made::Failure(instance.Error());
    }

    return UniquePtr<SoundGraphGenerator>::TryMake(allocator, Move(instance.Value()));
}

} // namespace rocks::soundgraph
