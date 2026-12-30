#pragma once

#include <Core/Result.h>
#include <Meta/Annotations.h>

namespace rocks {

class World;

// RVO 회피 설정이다(branch Engine, 섹션 Avoidance — Docs/Design/AiRuntime 10.7절, UE
// UAvoidanceManager config=Engine). 기본값은 UE 생성자다. World 모듈 진입점이 등록하고
// AvoidanceManager가 World 초기화 때 읽는다.
//
// 사용 예(Engine.json5):
//   { "Avoidance": { "deltaTimeToPredict": 0.5 } }
ROCKS_STRUCT(Settings(Branch = "Engine", Section = "Avoidance"), DisplayName = "Avoidance")
struct AvoidanceSettings {
    ROCKS_GENERATED_BODY()

    static constexpr float DefaultTimeToLive = 1.5f;
    static constexpr float DefaultLockTimeAfterAvoid = 0.2f;
    static constexpr float DefaultLockTimeAfterClean = 0.001f;
    static constexpr float DefaultDeltaTimeToPredict = 0.5f;
    static constexpr float DefaultArtificialRadiusExpansion = 1.5f;
    static constexpr float DefaultHeightCheckMargin = 10.0f;

    // 리플렉션 검증 hook이다: 값이 비유한이거나 음수면 Warning 뒤 InvalidArgument(그 층을 얹지
    // 않는다).
    ROCKS_WORLD_API static Result<void> Validate(const AvoidanceSettings& settings) noexcept;

    // world 설정 문맥에 등록된 값이다(없으면 null — 시험·도구 World는 기본값을 쓴다).
    ROCKS_WORLD_API static const AvoidanceSettings* Find(const World& world) noexcept;

    ROCKS_PROPERTY(Edit, Category = "Avoidance", Units = "Seconds",
                   Help = "How long an avoidance object stays without updates.")
    float defaultTimeToLive = DefaultTimeToLive;
    ROCKS_PROPERTY(Edit, Category = "Avoidance", Units = "Seconds",
                   Help = "How long a diverted velocity is kept.")
    float lockTimeAfterAvoid = DefaultLockTimeAfterAvoid;
    ROCKS_PROPERTY(Edit, Category = "Avoidance", Units = "Seconds",
                   Help = "How long an undiverted velocity is kept.")
    float lockTimeAfterClean = DefaultLockTimeAfterClean;
    ROCKS_PROPERTY(Edit, Category = "Avoidance", Units = "Seconds",
                   Help = "How far ahead in time the avoidance looks.")
    float deltaTimeToPredict = DefaultDeltaTimeToPredict;
    ROCKS_PROPERTY(Edit, Category = "Avoidance",
                   Help = "Radius multiplier applied to every avoidance object.")
    float artificialRadiusExpansion = DefaultArtificialRadiusExpansion;
    ROCKS_PROPERTY(Edit, Category = "Avoidance", Units = "Centimeters",
                   Help = "Extra vertical distance allowed between avoidance objects.")
    float heightCheckMargin = DefaultHeightCheckMargin;
};

} // namespace rocks
