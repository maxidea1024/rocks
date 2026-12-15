#pragma once

#include <Ai/Eqs/EnvQueryInstance.h>
#include <Ai/Eqs/EnvQueryRuntimeGenerator.h>
#include <Ai/Eqs/Items/EnvQueryItemTypeDirection.h>
#include <Ai/Eqs/Items/EnvQueryItemTypePoint.h>
#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Vector3.h>

namespace rocks::ai_fixture {

// 시험 점 생성기의 실행 생성기다(Docs/Design/AiRuntime 11.17절): 정한 점을 더하고, context가
// 있으면 그 위치마다 점을 옮겨 더한다. directions면 점을 방향 item(Direction)으로 낸다. 생성할 때
// 시험 시계를 앞으로 민다(생성 시간 경고 시험).
class TestEqsGeneratorRuntime final : public EnvQueryRuntimeGenerator {
public:
    TestEqsGeneratorRuntime(Allocator& allocator, bool invalid, bool directions, const Guid& around,
                            float generationSeconds, double* clock) noexcept
        : EnvQueryRuntimeGenerator(allocator, invalid      ? nullptr
                                              : directions ? static_cast<const EnvQueryItemType*>(
                                                                 &EnvQueryItemTypeDirection::Get())
                                                           : &EnvQueryItemTypePoint::Get()),
          points(allocator), directions_(directions), around_(around),
          generationSeconds_(generationSeconds), clock_(clock) {
    }

    void GenerateItems(EnvQueryInstance& query) const noexcept override {
        if (clock_ != nullptr) {
            *clock_ += generationSeconds_;
        }

        if (around_ == Guid{}) {
            for (const Vec3d& point : points) {
                Add(query, point);
            }

            return;
        }

        Array<Vec3d> centers(query.ScratchAllocator());
        if (!query.PrepareContext(around_, centers)) {
            return;
        }

        for (const Vec3d& center : centers) {
            for (const Vec3d& point : points) {
                Add(query, center + point);
            }
        }
    }

    Array<Vec3d> points;

private:
    void Add(EnvQueryInstance& query, const Vec3d& value) const noexcept {
        if (directions_) {
            query.AddItemData<EnvQueryItemTypeDirection>(value);
        } else {
            query.AddItemData<EnvQueryItemTypePoint>(NavLocation{value, InvalidNavPolyRef});
        }
    }

    bool directions_ = false;
    Guid around_;
    float generationSeconds_ = 0.0f;
    double* clock_ = nullptr;
};

} // namespace rocks::ai_fixture
