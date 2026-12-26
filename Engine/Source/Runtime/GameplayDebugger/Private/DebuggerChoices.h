#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>

namespace rocks {

struct GameplayDebuggerCategoryType;
struct GameplayDebuggerSettings;

namespace config {
class ConfigContext;
} // namespace config

namespace detail {

// 사용자가 기본과 다르게 켜고 끈 항목이다(Docs/Design/GameplayDebugger 3.7절). 화면을 나눠 쓰는
// 플레이어는 함께 쓴다. 적재되지 않은 모듈의 항목도 이름을 그대로 남긴다.
//
// 저장은 두 프레임에 걸친다. 설정 문맥은 프레임의 시작에 값을 맞추고, 파일에는 맞춘 값만 쓰기
// 때문이다.
class DebuggerChoices {
public:
    explicit DebuggerChoices(Allocator& allocator) noexcept;

    // 설정의 값으로 시작한다. settings가 null이면 비었다. 오류: 할당 실패(OutOfMemory).
    Result<void> Load(const GameplayDebuggerSettings* settings) noexcept;

    bool IsEnabled(const GameplayDebuggerCategoryType& type) const noexcept;
    // 오류: 할당 실패(OutOfMemory — 목록은 그대로다).
    Result<void> Set(const GameplayDebuggerCategoryType& type, bool isEnabled) noexcept;

    // 바뀐 것이 있으면 저장을 한 걸음 진행한다. 매 프레임 부른다. 실패는 한 번만 Warning이다.
    void Save(config::ConfigContext* context) noexcept;
    // 남은 저장을 지금 끝낸다. World가 끝날 때 부른다.
    void Flush(config::ConfigContext* context) noexcept;

private:
    enum class SaveStep : uint8 {
        Clean,
        Changed,
        Written
    };

    static usize FindName(const Array<String>& names, StringView name) noexcept;
    Result<void> WriteValues(config::ConfigContext& context) noexcept;
    static Result<void> WriteFile(config::ConfigContext& context) noexcept;
    void ReportFailure(ErrorCode error) noexcept;

    Allocator& allocator_;
    Array<String> enabled_;
    Array<String> disabled_;
    SaveStep step_ = SaveStep::Clean;
    bool warned_ = false;
};

} // namespace detail
} // namespace rocks
