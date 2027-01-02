#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <RenderData/RenderReflectionCaptureDesc.h>
#include <RenderData/SceneChangeList.h>
#include <Renderer/ReflectionCapture.h>

namespace rocks::render {

// 이번 프레임에 찍을 capture 하나다(행과 cube array slot).
struct ReflectionCaptureJob {
    uint32 row = 0;
    uint32 slot = ReflectionCaptureNoSlot;
};

// 프레임 capture 계획의 입력이다(30.3절 찍는 시점·예산, 53.9절).
struct ReflectionCapturePlanInputs {
    // 하늘을 sky light에 맡기는가(ReflectionCaptureExcludesSky)와 그 거리 문턱(cm)이다. 바뀌면 모두
    // 다시 찍는다(capture α가 달라진다).
    bool skyLightPresent = false;
    double skyDistanceThreshold = 0.0;
    // 셰이딩하는 capture 수 한도다. slot 수도 이 안이다.
    uint32 limit = DefaultMaxReflectionCaptures;
    // 첫 적재 뒤 프레임마다 찍는 수다(0이면 대기 전부).
    uint32 capturesPerFrame = DefaultReflectionCapturesPerFrame;
    // 거짓이면(장면이 아직 그릴 준비가 안 됐다 — RS7b4) 찍지 않고 셰이딩 목록만 만든다.
    bool allowCapture = true;
    // 참이면(텍스처의 큰 mip이 아직 올라오는 중이다) 장면을 찍는 capture 가운데 아직 보인 적이
    // 없는 것을 미룬다. 보이던 것은 그대로 다시 찍는다.
    bool texturesSettling = false;
    // 대기가 없으면 runtimeCapture를 켠 capture를 오래된 것부터 다시 찍는다.
    bool continuous = false;
    // 거리 순서의 기준이다(hasViewOrigin이 거짓이면 거리를 보지 않는다).
    bool hasViewOrigin = false;
    Vec3d viewOrigin;
    // 실시간으로 갱신하는 view가 있는가다. 거짓이면 진행 중인 fade와 섞기를 바로 끝내고 계속 찍지
    // 않는다.
    bool animate = false;
    // 이번 프레임의 실제 시간(초, ≥ 0)과 fade-in·섞기 길이(초, 0이면 바로)다.
    float deltaSeconds = 0.0f;
    float fadeInSeconds = DefaultReflectionCaptureFadeInTime;
    float smoothBlendSeconds = DefaultReflectionCaptureSmoothBlendTime;
};

// 프레임 capture 계획이다(30.3절 RS7b2 — ReflectionCaptureTable::PlanCaptures).
struct ReflectionCapturePlan {
    explicit ReflectionCapturePlan(Allocator& allocator) noexcept
        : shadingRows(allocator), captures(allocator) {
    }

    // 셰이딩 순서(정렬 — 먼저가 위) 행이다. 이번 프레임에 찍는 것과 이미 찍힌 것만(slot 있음 — 다시
    // 찍기 대기 중인 행은 옛 cube로 남는다).
    Array<uint32> shadingRows;
    // 이번 프레임에 찍을 capture(찍는 순서)다.
    Array<ReflectionCaptureJob> captures;
    // 필요한 cube 수(섞는 옛 slot까지 가장 큰 slot + 1, 없으면 0)다.
    uint32 slotCount = 0;
    // 한도 때문에 뺀 capture 수와 sky light 변화로 모두 다시 찍는가다(진단·시험).
    uint32 dropped = 0;
    bool recaptureAll = false;
    // allowCapture가 거짓이라 미룬 capture 수다. 찍을 것이 없으면 0이다.
    uint32 waitingForScene = 0;
    // texturesSettling 때문에 미룬 capture 수와, 이번 계획부터 미루기 시작했는지다.
    uint32 waitingForTextures = 0;
    bool textureWaitStarted = false;
};

// 장면 반사 capture 표다(Docs/Design/Renderer 30.3절 RS7b — UE FReflectionEnvironmentSceneData의
// 등록 목록 몫). 광원 표(RenderLightTable)와 같은 slot handle 규칙으로 SceneChangeList의 capture
// 제거 → 추가 → 값 교체 → 다시 찍기 요청을 적용한다. 계약 위반 명령(죽은 id·오래된 generation·
// 잘못된 값)은 Error 로그 뒤 무시하고 센다.
//
// 행마다 등록 순서(추가 때 늘어나는 번호 — UE RegisteredReflectionCaptures 순서)와 내용 판(추가,
// 찍은 그림이 달라지는 값 교체, 다시 찍기 요청마다 늘어남 — 다시 찍을지 판정)을 둔다. 셰이딩
// 순서는 BuildSortedRows가 정한다.
//
// 스레드: 렌더러 lane 전용이다.
//
// 예:
//   ReflectionCaptureTable table(allocator);
//   if (auto reserved = table.Reserve(changes); reserved) {
//       table.Apply(changes);
//   }
//   Array<uint32> rows(allocator);
//   (void)table.BuildSortedRows(DefaultMaxReflectionCaptures, rows);
class ROCKS_RENDERER_API ReflectionCaptureTable {
public:
    explicit ReflectionCaptureTable(Allocator& allocator) noexcept;

    ReflectionCaptureTable(const ReflectionCaptureTable&) = delete;
    ReflectionCaptureTable& operator=(const ReflectionCaptureTable&) = delete;

    // 추가 id의 행까지 열 용량을 확보한다(Apply 전에 부른다 — 실패는 OutOfMemory, 표는 그대로).
    Result<void> Reserve(const SceneChangeList& changes) noexcept;

    // 제거 → 추가 → 값 교체 → 다시 찍기 요청 순으로 적용한다(Reserve가 성공한 뒤에만 부른다).
    void Apply(const SceneChangeList& changes) noexcept;

    uint32 RowCount() const noexcept {
        return static_cast<uint32>(alive_.Size());
    }

    bool IsRowAlive(uint32 row) const noexcept {
        return row < alive_.Size() && alive_[row];
    }

    const RenderReflectionCaptureDesc& Desc(uint32 row) const noexcept {
        return descs_[row];
    }

    RenderReflectionCaptureId IdOf(uint32 row) const noexcept {
        return RenderReflectionCaptureId{SlotHandle{row, generations_[row]}};
    }

    // 행의 등록 순서(작을수록 먼저)와 내용 판이다(살아 있는 행만 의미 있다).
    uint64 RegistrationOrder(uint32 row) const noexcept {
        return orders_[row];
    }

    uint64 ContentVersion(uint32 row) const noexcept {
        return versions_[row];
    }

    const RenderReflectionCaptureDesc* Find(RenderReflectionCaptureId id) const noexcept;

    uint32 LiveCount() const noexcept {
        return liveCount_;
    }

    uint64 ContractViolations() const noexcept {
        return contractViolations_;
    }

    // 셰이딩 순서 행 목록이다(30.3절 정렬·한도 — UE UpdateReflectionSceneData): 등록 순서로
    // limit개까지 담은 뒤 영향 반경 오름차순(같으면 id 행 번호 오름차순)으로 정렬한다. 작은
    // capture가 먼저(위)다. 반환은 한도 때문에 뺀 수다. 실패는 out의 OutOfMemory뿐이다.
    Result<uint32> BuildSortedRows(uint32 limit, Array<uint32>& out) const noexcept;

    // 프레임 capture 계획을 세우고 찍을 capture를 찍은 것으로 표시한다(30.3절 찍는 시점·예산,
    // 53.9절). 순서는 fade 진행 → sky 변화 → 한도 밖 slot 놓기 → 찍을 capture 고르기다. 첫
    // 적재분(대기가 처음 빌 때까지)은 예산 없이 모두 찍는다(개정 628 — 찍히지 않은 capture가 있는
    // 첫 화면을 보이지 않는다). 그 뒤는 immediate 요청(예산에 넣지 않는다) → 다시 찍기 요청 →
    // 가까운 것 → 먼저 바뀐 것 순이다. 실패는 out의 OutOfMemory뿐이다(그때 표는 바뀌지 않는다).
    //
    // 예:
    //   ReflectionCapturePlanInputs inputs;
    //   inputs.capturesPerFrame = 1;
    //   (void)table.PlanCaptures(inputs, plan);
    //   for (const ReflectionCaptureJob& job : plan.captures) { ... job.slot에 찍는다 ... }
    Result<void> PlanCaptures(const ReflectionCapturePlanInputs& inputs,
                              ReflectionCapturePlan& out) noexcept;

    // 찍은 행을 아직 찍지 않은 것으로 되돌린다(capture view가 준비 안 된 메시를 건너뛰었다 — 다음
    // 계획이 다시 찍고, 그동안 셰이딩에서 빠진다). 이번 계획에서 부드러운 다시 찍기를 시작한 행은
    // 옛 slot으로 돌아가 계속 셰이딩한다. 죽은 행이면 아무것도 하지 않는다.
    void MarkNotCaptured(uint32 row) noexcept;

    // 행의 cube array slot(없으면 ReflectionCaptureNoSlot)이다.
    uint32 Slot(uint32 row) const noexcept {
        return slots_[row];
    }

    // 행의 slot과 fade·섞기(셰이딩 데이터 — 마지막 PlanCaptures 기준)다.
    ReflectionCaptureSlotUse SlotUse(uint32 row) const noexcept;

    // 마지막 계획이 프레임 예산(capturesPerFrame) 때문에 다음으로 미룬 capture 수다. 바뀔 때만
    // 그리는 화면은 이 수가 0이 될 때까지 더 그려야 다 찍는다(53.9절). 찍기 자체를 미룬
    // 계획(allowCapture가 거짓, 텍스처 기다림)은 0이다.
    uint32 CapturesLeft() const noexcept {
        return capturesLeft_;
    }

    // desc가 렌더러 계약에 맞는지 본다(맞으면 null, 아니면 이유 문자열 — 영어 상수).
    static const char* ValidateDesc(const RenderReflectionCaptureDesc& desc) noexcept;

private:
    bool IsLive(RenderReflectionCaptureId id) const noexcept;
    void Violation(const char* command, RenderReflectionCaptureId id, const char* reason) noexcept;
    void ReleaseSlot(uint32 row) noexcept;
    Result<uint32> AcquireSlot() noexcept;
    uint32 UsedSlots() const noexcept;
    // 제거 → 추가·값 교체 뒤의 다시 찍기 요청이다.
    void ApplyRefreshes(const SceneChangeList& changes) noexcept;
    // PlanCaptures의 단계다.
    void AdvanceFades(const ReflectionCapturePlanInputs& inputs) noexcept;
    void ApplySkyChange(const ReflectionCapturePlanInputs& inputs,
                        ReflectionCapturePlan& out) noexcept;
    void ReleaseUnshadedSlots(const ReflectionCapturePlan& out) noexcept;
    void SelectCaptures(const ReflectionCapturePlanInputs& inputs,
                        ReflectionCapturePlan& out) noexcept;
    void StartCapture(const ReflectionCapturePlanInputs& inputs,
                      ReflectionCaptureJob& job) noexcept;
    // 대기 순서다(참이면 left가 먼저).
    bool CapturesBefore(const ReflectionCapturePlanInputs& inputs, uint32 left,
                        uint32 right) const noexcept;

    // 행마다의 fade·섞기·요청 상태다(53.9절).
    struct Refresh {
        // 기여 비율과 새 내용의 비율이다(1이면 끝).
        float fade = 1.0f;
        float blend = 1.0f;
        // 섞는 옛 내용의 slot이다.
        uint32 blendSlot = ReflectionCaptureNoSlot;
        // 마지막으로 찍은 순서다(계속 찍기가 가장 작은 것을 고른다).
        uint64 captureOrder = 0;
        // 처리하지 않은 요청이다.
        bool requested = false;
        bool immediate = false;
        bool smooth = false;
        // 이번 계획에서 섞기를 시작했다(MarkNotCaptured가 되돌린다).
        bool blendStarted = false;
        // 셰이딩이 이 capture의 그림을 쓴 적이 있다. 그림이 모자라 다시 찍는 동안에도
        // 참이다(찍은 판은 0이다). slot을 놓으면 보여 줄 그림이 없으므로 처음부터 다시 센다.
        bool shown = false;
    };

    Array<uint32> generations_;
    Array<bool> alive_;
    Array<RenderReflectionCaptureDesc> descs_;
    Array<uint64> orders_;
    Array<uint64> versions_;
    // 찍은 내용 판(0이면 아직 — 셰이딩에서 빠진다)과 cube array slot이다.
    Array<uint64> capturedVersions_;
    Array<uint32> slots_;
    Array<Refresh> refreshes_;
    // slot 사용 표지(index = slot)다.
    Array<bool> slotUsed_;
    // 첫 적재분을 다 찍었는가다(그 뒤부터 capturesPerFrame을 지킨다).
    bool firstCapturesDone_ = false;
    // 마지막 계획이 예산 때문에 미룬 capture 수다.
    uint32 capturesLeft_ = 0;
    // 마지막으로 고를 때 텍스처를 기다린 capture가 있었다.
    bool waitedForTextures_ = false;
    bool skyKnown_ = false;
    bool skyPresent_ = false;
    double skyThreshold_ = 0.0;
    uint64 nextOrder_ = 0;
    uint64 nextVersion_ = 0;
    uint64 nextCapture_ = 0;
    uint32 liveCount_ = 0;
    uint64 contractViolations_ = 0;
};

} // namespace rocks::render
