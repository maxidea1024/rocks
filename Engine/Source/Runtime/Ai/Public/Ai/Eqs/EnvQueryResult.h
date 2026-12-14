#pragma once

#include <Ai/Eqs/EnvQueryItem.h>
#include <Ai/Eqs/EnvQueryTypes.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class EnvQueryItemType;
class World;

// 질의 결과다(UE FEnvQueryResult — Docs/Design/AiRuntime 11.2절). 질의 instance(EnvQueryInstance)가
// 이것을 잇고 완료 delegate가 받는다. 성공한 결과의 items는 점수 큰 것부터다(run mode가 하나를
// 고르면 하나).
//
// 사용 예:
//   void OnFinished(const SharedPtr<EnvQueryResult>& result) noexcept {
//       if (result->IsSuccessful() && !result->items.IsEmpty()) {
//           const Vec3d best = result->ItemAsLocation(world, 0);
//       }
//   }
//
// 스레드: World의 게임 스레드 전용이다.
class ROCKS_AI_API EnvQueryResult {
public:
    explicit EnvQueryResult(Allocator& allocator) noexcept : items(allocator), rawData(allocator) {
    }

    EnvQueryResult(const EnvQueryResult&) = delete;
    EnvQueryResult& operator=(const EnvQueryResult&) = delete;

    virtual ~EnvQueryResult() = default;

    EnvQueryStatus Status() const noexcept {
        return status_;
    }

    bool IsFinished() const noexcept {
        return status_ != EnvQueryStatus::Processing;
    }

    bool IsAborted() const noexcept {
        return status_ == EnvQueryStatus::Aborted;
    }

    bool IsSuccessful() const noexcept {
        return status_ == EnvQueryStatus::Success;
    }

    void MarkAsMissingParam() noexcept {
        status_ = EnvQueryStatus::MissingParam;
    }

    void MarkAsAborted() noexcept {
        status_ = EnvQueryStatus::Aborted;
    }

    void MarkAsFailed() noexcept {
        status_ = EnvQueryStatus::Failed;
    }

    void MarkAsFinishedWithoutIssues() noexcept {
        status_ = EnvQueryStatus::Success;
    }

    void MarkAsOwnerLost() noexcept {
        status_ = EnvQueryStatus::OwnerLost;
    }

    // index item의 점수다(범위 밖 0 — UE GetItemScore).
    float ItemScore(usize index) const noexcept;

    // index item의 Actor다(item 형식이 ActorBase가 아니거나 범위 밖이면 null — UE GetItemAsActor).
    ObjectHandle ItemAsActor(usize index) const noexcept;

    // index item의 위치다(item 형식이 VectorBase가 아니거나 범위 밖이면 0 — UE GetItemAsLocation).
    Vec3d ItemAsLocation(World& world, usize index) const noexcept;

    // 모든 item의 Actor를 out 끝에 붙인다(null Actor도 자리를 지킨다 — 점수 번호와 맞다, UE
    // GetAllAsActors). 형식이 ActorBase가 아니면 무동작. 오류: 할당 실패.
    Result<void> AllAsActors(Array<ObjectHandle>& out) const noexcept;

    // 모든 item의 위치를 out 끝에 붙인다(UE GetAllAsLocations). 오류: 할당 실패.
    Result<void> AllAsLocations(World& world, Array<Vec3d>& out) const noexcept;

    // index item의 raw 값이다. 범위 밖은 계약 위반 Fatal이다(UE check).
    const uint8* ItemRawMemory(usize index) const noexcept;

    // item 목록이다(성공이면 점수 큰 것부터).
    Array<EnvQueryItem> items;
    // item 형식이다(생성기가 정한다 — 생성 전이면 null).
    const EnvQueryItemType* itemType = nullptr;
    // item 값 자료다.
    Array<uint8> rawData;
    // item을 만든 option 번호다(template 안 번호).
    int32 optionIndex = 0;
    // 질의 id다.
    int32 queryId = 0;
    // 질의 주인이다(querier와 같지 않을 수 있다 — UE Owner).
    ObjectHandle owner;

private:
    EnvQueryStatus status_ = EnvQueryStatus::Processing;
};

} // namespace rocks
