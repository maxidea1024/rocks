#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/Vector3.h>
#include <Core/TypeKey.h>
#include <Object/ObjectHandle.h>
#include <World/Navigation/AvoidanceSettings.h>
#include <World/Navigation/NavAvoidanceData.h>
#include <World/Navigation/NavEdgeSegment.h>
#include <World/World.h>

namespace rocks {

// RVO 회피 관리자다(Docs/Design/AiRuntime 10.7절 — UE UAvoidanceManager). World Subsystem이고 World
// 모듈이 Subsystem catalog에 올린다(Game World는 기본으로 갖는다). 회피 대상(IRvoAvoidance —
// 캐릭터 이동)이 등록해 id를 받고, 매 frame 자료를 갱신하고, 회피 속도를 묻는다. 묵은 자료는 수명
// 절반 주기로 줄여 만료시키고 id를 재사용한다(autoPurge).
//
// 켜짐은 CVar `ai.avoidance.enabled`(전역, 기본 참)와 SetSystemActive 값(기본 참)의 논리곱이다(UE
// 정적 bSystemActive 하나 — 10.11절 차이 6). 꺼지면 회피 속도는 원래 속도다.
//
// 사용 예(이동 쪽):
//   if (AvoidanceManager* avoidance = world.GetSubsystem<AvoidanceManager>()) {
//       (void)avoidance->RegisterMovementComponent(Handle(), 0.5f);
//       const Vec3d avoided = avoidance->AvoidanceVelocityForComponent(Handle());
//   }
//
// 스레드: World의 게임 스레드 전용이다.
class ROCKS_WORLD_API AvoidanceManager final : public WorldSubsystem {
public:
    // 회피 원뿔 판정의 각도 후보다(UE 23°·40°·55°·85°, 좌우).
    static constexpr usize AngleCount = 4;
    // 이보다 느리면 피하지 않는다(cm — dt를 곱한 2D 이동 거리, UE 0.01).
    static constexpr double MinimumAvoidSpeed = 0.01;
    // 경계 선분 교차 판정의 평행 허용치다(UE KINDA_SMALL_NUMBER).
    static constexpr double EdgeParallelTolerance = 1.0e-4;

    explicit AvoidanceManager(Allocator& allocator) noexcept;
    ~AvoidanceManager() noexcept override;

    // World Subsystem 목록에 넣을 생성 정보다(이름 "Avoidance", 의존 없음).
    static WorldSubsystemType Type() noexcept;

    // 설정(AvoidanceSettings — 없으면 기본값)을 읽는다.
    Result<void> Initialize(World& world) noexcept override;
    void Deinitialize(World& world) noexcept override;

    bool IsTickable() const noexcept override {
        return true;
    }

    // 묵은 자료 정리 시각이면 정리한다(UE timer — World 게임 시각).
    void OnTick(World& world, const TickContext& context) noexcept override;

    // --- 설정 ---

    const AvoidanceSettings& Settings() const noexcept {
        return settings_;
    }

    // 실행 중 설정을 바꾼다(UE UPROPERTY 직접 대입 자리). 오류: AvoidanceSettings::Validate.
    Result<void> SetSettings(const AvoidanceSettings& settings) noexcept;

    // 묵은 자료 자동 정리다(UE bAutoPurgeOutdatedObjects — 기본 참). 거짓이면 해제는
    // RemoveAvoidanceObject로만 한다.
    void SetAutoPurgeOutdatedObjects(bool purge) noexcept {
        autoPurge_ = purge;
    }

    bool IsAutoPurgeEnabled() const noexcept {
        return autoPurge_;
    }

    // manager 켬·끔이다(UE AvoidanceSystemToggle — CVar와 논리곱).
    void SetSystemActive(bool active) noexcept {
        systemActive_ = active;
    }

    // 실효 켬이다(CVar ai.avoidance.enabled && SetSystemActive).
    bool IsSystemActive() const noexcept;

    // --- 대상 ---

    // 새 id다(UE GetNewAvoidanceUID — 재사용 풀 끝, 없으면 자료 수).
    int32 NewAvoidanceUid() noexcept;
    // component(IRvoAvoidance)를 등록한다(UE RegisterMovementComponent): 새 id·weight를 대상에
    // 넣고 정리 예약 뒤 첫 자료를 넣는다. IRvoAvoidance가 아니면 거짓이다.
    bool RegisterMovementComponent(ObjectHandle component, float weight) noexcept;
    // id 자료를 만료시키고 재사용 풀에 넣는다(UE RemoveAvoidanceObject — 음수는 무동작).
    void RemoveAvoidanceObject(int32 uid) noexcept;
    // component의 지금 값으로 자료를 갱신한다(UE UpdateRVO). IRvoAvoidance가 아니면 무동작이다.
    void UpdateRvo(ObjectHandle component) noexcept;
    // uid 자료를 data로 바꾼다(overrideWeightTime은 지킨다 — 없으면 넣는다, UE UpdateRVO_Internal).
    void UpdateRvo(int32 uid, const NavAvoidanceData& data) noexcept;
    // uid를 duration(초) 동안 max weight(상대가 VO로 본다)로 둔다(UE OverrideToMaxWeight).
    void OverrideToMaxWeight(int32 uid, double duration) noexcept;
    // uid 자료다(없으면 null — UE GetAvoidanceObjectForUID).
    const NavAvoidanceData* AvoidanceObject(int32 uid) const noexcept;
    // 자료 수(만료 포함)다(UE GetObjectCount).
    usize ObjectCount() const noexcept {
        return entries_.Size();
    }

    // 자료를 만든다(UE FNavAvoidanceData::Init — 반경 × 확장, weight 0–1로 자름, 수명 =
    // defaultTimeToLive, 속도 z = 0).
    NavAvoidanceData MakeAvoidanceData(const Vec3d& center, float radius, float halfHeight,
                                       const Vec3d& velocity, float weight, uint32 groupMask,
                                       uint32 groupsToAvoid, uint32 groupsToIgnore,
                                       float testRadius2D) const noexcept;

    // --- 회피 속도 ---

    // component의 회피 속도다(UE GetAvoidanceVelocityForComponent — 시간 인자는
    // deltaTimeToPredict, 자기 id는 뺀다). IRvoAvoidance가 아니면 0이다.
    Vec3d AvoidanceVelocityForComponent(ObjectHandle component) noexcept;
    // data의 회피 속도다(UE GetAvoidanceVelocity — 모든 자료와 견준다).
    Vec3d AvoidanceVelocity(const NavAvoidanceData& data, double deltaTime) noexcept;
    // ignoreUid 자료를 빼고 견준다(UE GetAvoidanceVelocityIgnoringUID).
    Vec3d AvoidanceVelocityIgnoringUid(const NavAvoidanceData& data, double deltaTime,
                                       int32 ignoreUid) noexcept;

    // 경계 선분 제공자(INavEdgeProvider 객체 — null이면 없음)다(UE SetNavEdgeProvider).
    void SetNavEdgeProvider(ObjectHandle provider) noexcept {
        edgeProvider_ = provider;
    }

private:
    // id 자료다(UE TMap 원소 — 넣은 차례 = 계산 차례).
    struct Entry {
        int32 uid = 0;
        NavAvoidanceData data;
    };

    // 회피 원뿔(평면 둘 — 법선·거리)이다(UE FVelocityAvoidanceCone).
    struct Cone {
        Vec3d normal[2];
        double distance[2] = {0.0, 0.0};
    };

    Entry* FindEntry(int32 uid) noexcept;
    const Entry* FindEntry(int32 uid) const noexcept;
    // 정리를 예약한다(UE RequestUpdateTimer — 수명 절반 뒤).
    void RequestPurge() noexcept;
    // 묵은 자료를 줄이고 만료시킨다(UE RemoveOutdatedObjects).
    void RemoveOutdatedObjects() noexcept;
    // id를 풀에 넣는다(중복 없이 — UE AddUnique).
    void PoolUid(int32 uid) noexcept;
    // component의 자료다(IRvoAvoidance가 아니면 거짓).
    bool DataOf(ObjectHandle component, NavAvoidanceData& out, int32* uid) noexcept;
    Vec3d AvoidanceVelocityInternal(const NavAvoidanceData& data, double deltaTime,
                                    const int32* ignoreUid) noexcept;

    World* world_ = nullptr;
    AvoidanceSettings settings_;
    Array<Entry> entries_;
    Array<int32> keyPool_;
    // 계산 중 원뿔·선분 작업 칸이다(UE AllCones — 다시 쓴다).
    Array<Cone> cones_;
    Array<NavEdgeSegment> edges_;
    ObjectHandle edgeProvider_;
    bool autoPurge_ = true;
    bool systemActive_ = true;
    bool purgeRequested_ = false;
    double purgeAt_ = 0.0;
};

} // namespace rocks

// Gameplay의 캐릭터 이동이 GetSubsystem<AvoidanceManager>()로 찾으므로 모듈 사이에 같은 키를
// export한다(World/Subsystem.h SubsystemKeyOf).
ROCKS_DECLARE_NATIVE_TYPE_KEY(rocks::AvoidanceManager, ROCKS_WORLD_API)
