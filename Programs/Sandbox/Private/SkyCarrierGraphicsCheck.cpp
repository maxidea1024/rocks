#include "SkyCarrierGraphicsCheck.h"

#include "SkyCarrierGraphics.h"
#include "SkyCarrierGraphicsOptions.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Text/StringView.h>

namespace sandbox {

namespace {

using namespace rocks;

inline constexpr LogCategory LogSkyCarrierGraphicsCheck{"Sandbox.SkyCarrierGraphicsCheck"};

// 장면의 첫 준비가 끝날 프레임 수와, 고른 뒤 그려 보는 프레임 수다.
constexpr uint32 StartFrames = 90;
constexpr uint32 FramesPerChoice = 4;

// 창 크기는 모니터가 허락하는 만큼만 바뀐다.
bool DependsOnMonitor(const SkyCarrierGraphicsChoice& choice) noexcept {
    StringView rest(choice.assignments);
    StringView name;
    StringView value;
    while (NextSkyCarrierAssignment(rest, name, value)) {
        if (name == StringView("window.size")) {
            return true;
        }
    }

    return false;
}

} // namespace

SkyCarrierGraphicsCheck::SkyCarrierGraphicsCheck(SkyCarrierGraphics& graphics) noexcept
    : graphics_(graphics) {
}

bool SkyCarrierGraphicsCheck::Update() noexcept {
    if (finished_) {
        return true;
    }

    ++frames_;
    if (!started_) {
        if (frames_ < StartFrames) {
            return false;
        }

        started_ = true;
    } else if (frames_ < FramesPerChoice) {
        return false;
    } else if (restoring_) {
        Finish();
        return true;
    } else {
        Verify();
        ++choice_;
    }

    const auto options = SkyCarrierGraphicsOptions();
    // 줄마다 처음 값에서 시작한다: 업스케일러가 켜져 있으면 안티에일리어싱을 고를 수 없다. 조건이
    // 있는 값은 조건부터 고른다.
    while (option_ < options.Size()) {
        if (choice_ < options[option_].choices.Size()) {
            graphics_.StageNeeds(option_, choice_);
            if (graphics_.IsOffered(option_, choice_)) {
                break;
            }
        }

        choice_ = 0;
        ++option_;
        graphics_.StageReset();
    }

    frames_ = 0;
    if (option_ >= options.Size()) {
        restoring_ = true;
        graphics_.Reset();
        return false;
    }

    graphics_.Select(option_, choice_);
    return false;
}

void SkyCarrierGraphicsCheck::Verify() noexcept {
    const SkyCarrierGraphicsOption& option = SkyCarrierGraphicsOptions()[option_];
    const SkyCarrierGraphicsChoice& choice = option.choices[choice_];
    ++checked_;
    const char* const blocked = graphics_.Blocked(option_, choice_);
    if (blocked != nullptr) {
        Log::Info(LogSkyCarrierGraphicsCheck, "{Option} = {Choice}: {Reason}",
                  StringView(option.label), StringView(choice.label), StringView(blocked));
    }

    if (graphics_.Selected(option_) == static_cast<int32>(choice_)) {
        return;
    }

    if (DependsOnMonitor(choice)) {
        Log::Info(LogSkyCarrierGraphicsCheck, "The monitor did not allow {Option} = {Choice}",
                  StringView(option.label), StringView(choice.label));
        return;
    }

    ++failures_;
    Log::Error(LogSkyCarrierGraphicsCheck,
               "{Option} = {Choice} did not take effect (choice {Selected} is active)",
               StringView(option.label), StringView(choice.label), graphics_.Selected(option_));
}

void SkyCarrierGraphicsCheck::Finish() noexcept {
    finished_ = true;
    if (graphics_.HasChoices()) {
        ++failures_;
        Log::Error(LogSkyCarrierGraphicsCheck, "The reset left a chosen graphics option");
    }

    Log::Info(LogSkyCarrierGraphicsCheck,
              "Graphics options check finished: {Checked} choices, {Failures} failures", checked_,
              failures_);
}

} // namespace sandbox
