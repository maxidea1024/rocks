#include <Meta/GeneratedType.h>
#include <Platform/Fatal.h>
#include <ScriptWorld/ScriptWorldSubsystem.h>
#include <ScriptWorldTestFixtures/ScriptSystemAsker.generated.h>
#include <ScriptWorldTestFixtures/ScriptSystemFirst.generated.h>
#include <ScriptWorldTestFixtures/ScriptSystemRecorder.h>
#include <ScriptWorldTestFixtures/ScriptSystemSecond.generated.h>
#include <World/World.h>

namespace rocks::script_world_fixture {

namespace {

ScriptSystemRecorder* currentRecorder = nullptr;

} // namespace

ScriptSystemRecorder::ScriptSystemRecorder() noexcept {
    if (currentRecorder != nullptr) {
        platform::Fatal("Only one ScriptSystemRecorder can exist at a time");
    }

    currentRecorder = this;
}

ScriptSystemRecorder::~ScriptSystemRecorder() noexcept {
    currentRecorder = nullptr;
}

ScriptSystemRecorder* ScriptSystemRecorder::Current() noexcept {
    return currentRecorder;
}

void ScriptSystemRecorder::Record(ScriptSystemCall call) noexcept {
    if (currentRecorder != nullptr && currentRecorder->count < MaxCalls) {
        currentRecorder->calls[currentRecorder->count++] = call;
    }
}

uint32 ScriptSystemRecorder::CountOf(ScriptSystemCall call) const noexcept {
    uint32 found = 0;
    for (uint32 index = 0; index < count; ++index) {
        found += calls[index] == call ? 1 : 0;
    }

    return found;
}

ScriptSystemFirst::ScriptSystemFirst(Allocator& allocator) noexcept
    : ScriptWorldSystem(allocator), framed(allocator) {
}

int32 ScriptSystemFirst::Bump() const noexcept {
    return ++bumps_;
}

int32 ScriptSystemFirst::Ask(WeakObjectRef<ScriptSystemAsker> asker) const noexcept {
    constexpr int32 NoAnswer = -1;
    if (BoundWorld() == nullptr) {
        return NoAnswer;
    }

    auto answer = BoundWorld()->With<ScriptSystemAsker>(
        asker.Handle(), [](ScriptSystemAsker& actor) noexcept { return actor.ReceiveAsk(); });
    return answer ? answer.Value() + bumps_ : NoAnswer;
}

void ScriptSystemFirst::RequestFrame() const noexcept {
    frameRequested_ = true;
}

Result<void> ScriptSystemFirst::OnBound() noexcept {
    ScriptSystemRecorder::Record(ScriptSystemCall::FirstBound);
    ScriptSystemRecorder* const recorder = ScriptSystemRecorder::Current();
    if (recorder != nullptr && recorder->failFirstBinding) {
        recorder->failFirstBinding = false;
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    return Result<void>::Success();
}

void ScriptSystemFirst::OnReleased() noexcept {
    if (BoundWorld() != nullptr) {
        ScriptSystemRecorder::Record(ScriptSystemCall::FirstReleased);
        if (ScriptSystemRecorder* const recorder = ScriptSystemRecorder::Current()) {
            recorder->releasedFirst = Handle();
        }
    }
}

void ScriptSystemFirst::OnFrame() const noexcept {
    ScriptSystemRecorder::Record(ScriptSystemCall::FirstFrame);
    if (!frameRequested_) {
        return;
    }

    frameRequested_ = false;
    World& world = *BoundWorld();
    static_cast<void>(
        world.With<ScriptSystemFirst>(Handle(), [&](ScriptSystemFirst& self) noexcept {
            self.framed.Broadcast(EventContext{world.Objects(), world.Access(), self.Handle()});
        }));
}

ScriptSystemSecond::ScriptSystemSecond(Allocator& allocator) noexcept
    : ScriptWorldSystem(allocator) {
}

bool ScriptSystemSecond::IsBound() const noexcept {
    return BoundWorld() != nullptr;
}

Result<void> ScriptSystemSecond::OnBound() noexcept {
    host_ = BoundWorld()->GetSubsystem<ScriptWorldSubsystem>();
    ScriptSystemRecorder::Record(ScriptSystemCall::SecondBound);
    return Result<void>::Success();
}

void ScriptSystemSecond::OnReleased() noexcept {
    World* const world = BoundWorld();
    if (world == nullptr) {
        return;
    }

    ScriptSystemRecorder::Record(ScriptSystemCall::SecondReleased);
    static_cast<void>(host_->FindOrCreateSystem(TypeIdOf<ScriptSystemFirst>()));
    const ScriptSystemRecorder* const recorder = ScriptSystemRecorder::Current();
    if (recorder == nullptr || recorder->releasedFirst.IsNull()) {
        return;
    }

    const auto unbound = world->With<ScriptSystemFirst>(
        recorder->releasedFirst,
        [](const ScriptSystemFirst& first) noexcept { return first.BoundWorld() == nullptr; });
    if (unbound && unbound.Value()) {
        ScriptSystemRecorder::Record(ScriptSystemCall::FirstUnbound);
    }
}

void ScriptSystemSecond::OnFrame() const noexcept {
    ScriptSystemRecorder::Record(ScriptSystemCall::SecondFrame);
    ScriptSystemRecorder* const recorder = ScriptSystemRecorder::Current();
    if (recorder != nullptr && recorder->createFirstInFrame) {
        recorder->createFirstInFrame = false;
        static_cast<void>(host_->FindOrCreateSystem(TypeIdOf<ScriptSystemFirst>()));
    }
}

} // namespace rocks::script_world_fixture
