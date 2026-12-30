#pragma once

#include <Ai/Perception/AiSenseConfig.h>
#include <Ai/Perception/AiSenseId.h>
#include <Base/TypeTraits.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Object/InstancedStruct.h>

namespace rocks {

class AiPerceptionComponent;
class AiPerceptionSystem;
class AiSense;
class GameplayDebuggerReport;

// perception 감각 종류 하나다(UE 감각 클래스와 그 설정 클래스의 짝 — Docs/Design/AiRuntime 9.9절).
// AiPerceptionSystem::RegisterSenseType이 받는다. name은 UE 감각 클래스 이름의 `AISense_` 뒤
// (Sight·Hearing·…)이고 오래 사는 글자다(보통 문자열 상수).
//
// 사용 예:
//   auto id = system.RegisterSenseType(AiSenseTypeInfo::Of<MySense, MySenseConfig>("Smell"));
struct AiSenseTypeInfo {
    using MatchConfig = const AiSenseConfig* (*)(const InstancedStruct<AiSenseConfig>&) noexcept;
    using Create = Result<UniquePtr<AiSense>> (*)(Allocator&, AiPerceptionSystem&,
                                                  AiSenseId) noexcept;

    using DescribeConfig = void (*)(const InstancedStruct<AiSenseConfig>& config, StringView sense,
                                    const AiPerceptionComponent& perception,
                                    GameplayDebuggerReport& out) noexcept;

    // Sense(AiSense 파생, (AiPerceptionSystem&, AiSenseId) 생성자)와 Config(AiSenseConfig 파생
    // 리플렉션 struct)의 짝이다.
    template <class Sense, class Config>
    static AiSenseTypeInfo Of(StringView name) noexcept {
        static_assert(IsBaseOfV<AiSenseConfig, Config>, "Config must derive from AiSenseConfig");
        AiSenseTypeInfo info;
        info.name = name;
        info.matchConfig =
            [](const InstancedStruct<AiSenseConfig>& config) noexcept -> const AiSenseConfig* {
            return config.Get<Config>();
        };
        info.create = [](Allocator& allocator, AiPerceptionSystem& system,
                         AiSenseId id) noexcept -> Result<UniquePtr<AiSense>> {
            auto made = UniquePtr<Sense>::TryMake(allocator, system, id);
            if (!made) {
                return Result<UniquePtr<AiSense>>::Failure(made.Error());
            }

            return Result<UniquePtr<AiSense>>::Success(UniquePtr<AiSense>(Move(made.Value())));
        };
        info.describeConfig = [](const InstancedStruct<AiSenseConfig>& config, StringView sense,
                                 const AiPerceptionComponent& perception,
                                 GameplayDebuggerReport& out) noexcept {
            if (const Config* const found = config.Get<Config>()) {
                found->DescribeTo(sense, perception, out);
            }
        };
        return info;
    }

    // 감각 이름이다(대소문자 그대로 비교한다).
    StringView name;
    // config가 이 종류의 설정이면 그 기반 포인터, 아니면 null이다.
    MatchConfig matchConfig = nullptr;
    // 감각 instance를 만든다.
    Create create = nullptr;
    // config가 이 종류의 설정이면 보고서에 쓴다. 비었으면 디버거에 나오지 않는다.
    DescribeConfig describeConfig = nullptr;
};

} // namespace rocks
