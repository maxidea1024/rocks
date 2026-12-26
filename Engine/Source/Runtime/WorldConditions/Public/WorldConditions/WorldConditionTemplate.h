#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <WorldConditions/WorldConditionContextLayout.h>
#include <WorldConditions/WorldConditionOperator.h>
#include <WorldConditions/WorldRuntimeCondition.h>

namespace rocks {

struct ObjectAccessContext;
class ObjectRegistry;
struct WorldConditionQuery;
class WorldConditionSchema;

// 조건 식의 불변 실행 사본이다(UE FWorldConditionQuerySharedDefinition — Docs/Design/SmartObject
// 2.3절). 여러 WorldConditionState가 같이 쓴다. BuildWorldConditionTemplate이 만든다.
//
// 스레드: 불변이라 어느 스레드에서도 읽는다. 조건은 식을 평가하는 스레드에서 부른다.
class ROCKS_WORLDCONDITIONS_API WorldConditionTemplate {
public:
    // 조건 하나다.
    struct Item {
        UniquePtr<WorldRuntimeCondition> condition;
        // 상태 블록 안 byte offset이다.
        uint32 stateOffset = 0;
        // 앞 조건까지의 답과 묶는 연산이다. 첫 조건이면 뜻이 없다.
        WorldConditionOperator conditionOperator = WorldConditionOperator::And;
        // 다음 조건의 깊이다(UE NextExpressionDepth). 마지막 조건이면 0이다.
        uint8 nextDepth = 0;
        bool invert = false;
    };

    explicit WorldConditionTemplate(Allocator& allocator) noexcept : items_(allocator) {
    }

    WorldConditionTemplate(const WorldConditionTemplate&) = delete;
    WorldConditionTemplate& operator=(const WorldConditionTemplate&) = delete;

    // 조건이 없는 식이다. 늘 참이고 상태 memory를 쓰지 않는다.
    bool IsEmpty() const noexcept {
        return items_.IsEmpty();
    }

    Span<const Item> Items() const noexcept {
        return items_.View();
    }

    // 문맥이 같은 layout으로 만들어져야 평가한다.
    const WorldConditionContextLayout& Layout() const noexcept {
        return *layout_;
    }

    // 모든 조건의 상태를 담는 블록의 크기와 정렬이다.
    usize StateBlockSize() const noexcept {
        return stateBlockSize_;
    }

    usize StateBlockAlignment() const noexcept {
        return stateBlockAlignment_;
    }

private:
    friend class WorldConditionBuilder;

    Array<Item> items_;
    SharedPtr<const WorldConditionContextLayout> layout_;
    usize stateBlockSize_ = 0;
    usize stateBlockAlignment_ = 1;
};

// query의 실행 사본을 만든다(UE FWorldConditionQueryDefinition::Initialize). 조건 객체는 assets에서
// access로 빌려 읽는다. layout은 schema로 만든 것이어야 한다. owner는 로그에 쓰는 이름이다(예: 에셋
// 이름).
//
// 빈 참조, 스키마가 받지 않는 조건, WorldConditionMaxDepth를 넘는 깊이, 실행 조건을 만들지 못한
// 조건은 조건마다 Error로 알리고, 모두 본 뒤 첫 오류를 돌려준다. 조건 수가
// WorldConditionMaxConditions를 넘으면 Error 뒤 CapacityExceeded다. 할당 실패는 바로 돌려준다.
//
// 사용 예:
//   auto made = BuildWorldConditionTemplate(assets, access, definition.preconditions, schema,
//                                           layout, "Bench", allocator);
//   if (!made) { return made.Error(); }
ROCKS_WORLDCONDITIONS_API Result<SharedPtr<const WorldConditionTemplate>>
BuildWorldConditionTemplate(ObjectRegistry& assets, const ObjectAccessContext& access,
                            const WorldConditionQuery& query, const WorldConditionSchema& schema,
                            const SharedPtr<const WorldConditionContextLayout>& layout,
                            StringView owner, Allocator& allocator) noexcept;

} // namespace rocks
