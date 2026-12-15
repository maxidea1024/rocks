#pragma once

#include <Ai/Eqs/EnvQueryBuildContext.h>
#include <Ai/Eqs/EnvQueryGenerator.h>
#include <AiTestFixtures/TestEqsGeneratorRuntime.h>
#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Vector3.h>
#include <Core/Move.h>
#include <Meta/Annotations.h>

namespace rocks::ai_fixture {

// 시험 점 생성기다(Docs/Design/AiRuntime 11.17절): 정한 점(around context가 있으면 그 위치 기준),
// 무효 item 형식, 만들기 실패, 생성 시간을 정한다.
ROCKS_CLASS()
class TestEqsGenerator final : public EnvQueryGenerator {
    ROCKS_GENERATED_BODY()

public:
    explicit TestEqsGenerator(Allocator& allocator) noexcept
        : EnvQueryGenerator(allocator), points(allocator) {
    }

    Result<UniquePtr<EnvQueryRuntimeGenerator>>
    CreateRuntimeGenerator(EnvQueryBuildContext& context) const noexcept override {
        using Created = Result<UniquePtr<EnvQueryRuntimeGenerator>>;
        if (failCreate) {
            return Created::Failure(ErrorCode::InvalidArgument);
        }

        if (auto checked = context.CheckContextType(around, "around"); !checked) {
            return Created::Failure(checked.Error());
        }

        auto made = UniquePtr<TestEqsGeneratorRuntime>::TryMake(
            context.NodeAllocator(), context.NodeAllocator(), invalid, directions, around,
            generationSeconds, clock);
        if (!made) {
            return Created::Failure(made.Error());
        }

        if (auto copied = made.Value()->points.TryAppend(points.View()); !copied) {
            return Created::Failure(copied.Error());
        }

        return Created::Success(UniquePtr<EnvQueryRuntimeGenerator>(Move(made.Value())));
    }

    ROCKS_PROPERTY(Edit, Category = "Test") Array<Vec3d> points;
    ROCKS_PROPERTY(Edit, Category = "Test") Guid around;
    ROCKS_PROPERTY(Edit, Category = "Test") float generationSeconds = 0.0f;
    ROCKS_PROPERTY(Edit, Category = "Test") bool invalid = false;
    // 점을 방향 item(Direction)으로 낸다.
    ROCKS_PROPERTY(Edit, Category = "Test") bool directions = false;
    ROCKS_PROPERTY(Edit, Category = "Test") bool failCreate = false;
    // 생성할 때 미는 시험 시계다(시험이 정한다 — 저장하지 않는다).
    ROCKS_NATIVE() double* clock = nullptr;
};

} // namespace rocks::ai_fixture
