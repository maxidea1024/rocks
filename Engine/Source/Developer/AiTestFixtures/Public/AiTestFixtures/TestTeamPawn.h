#pragma once

#include <Gameplay/Ai/GenericTeamId.h>
#include <Gameplay/Ai/IGenericTeamAgent.h>
#include <Gameplay/Pawn.h>
#include <Meta/Annotations.h>

namespace rocks::ai_fixture {

// team을 가진 시험 Pawn이다(Docs/Design/AiRuntime 9.16절 — sight 소속 시험). UE Pawn은 team
// interface를 구현하지 않아 Neutral이므로 적·아군 대상은 이 Pawn으로 만든다.
ROCKS_CLASS(WorldOnly)
class TestTeamPawn final : public Pawn, public IGenericTeamAgent {
    ROCKS_GENERATED_BODY()

public:
    explicit TestTeamPawn(Allocator& allocator) noexcept : Pawn(allocator) {
    }

    GenericTeamId TeamId() const noexcept override {
        return team_;
    }

    void SetTeamId(GenericTeamId team) noexcept override {
        team_ = team;
    }

private:
    ROCKS_NATIVE() GenericTeamId team_;
};

} // namespace rocks::ai_fixture
