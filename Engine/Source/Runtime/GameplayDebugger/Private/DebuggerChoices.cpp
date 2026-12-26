#include "DebuggerChoices.h"

#include "GameplayDebuggerLog.h"

#include <Config/ConfigContext.h>
#include <Config/UserConfig.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <GameplayDebugger/GameplayDebuggerCategoryType.h>
#include <GameplayDebugger/GameplayDebuggerSettings.h>
#include <Platform/File.h>

namespace rocks::detail {

namespace {

constexpr StringView EnabledTarget = "Engine.GameplayDebugger.enabledCategories";
constexpr StringView DisabledTarget = "Engine.GameplayDebugger.disabledCategories";

Result<void> CopyNames(const Array<String>& from, Array<String>& to) noexcept {
    for (const String& name : from) {
        auto copied = name.TryClone(to.GetAllocator());
        if (!copied) {
            return Result<void>::Failure(copied.Error());
        }

        if (auto added = to.TryPushBack(Move(copied.Value())); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

// 이름을 쉼표로 잇는다. 이름은 글자, 숫자, 밑줄뿐이라 감쌀 것이 없다(GameplayDebuggerCatalog).
Result<void> WriteNames(config::ConfigContext& context, StringView target,
                        const Array<String>& names) noexcept {
    StringBuilder<> text(names.GetAllocator());
    for (const String& name : names) {
        text.Append(text.View().IsEmpty() ? StringView() : StringView(","));
        text.Append(name.View());
    }

    if (auto built = text.Status(); !built) {
        return built;
    }

    return config::SetUserValue(context, target, text.View());
}

} // namespace

DebuggerChoices::DebuggerChoices(Allocator& allocator) noexcept
    : allocator_(allocator), enabled_(allocator), disabled_(allocator) {
}

Result<void> DebuggerChoices::Load(const GameplayDebuggerSettings* settings) noexcept {
    Array<String> enabled(allocator_);
    Array<String> disabled(allocator_);
    if (settings != nullptr) {
        if (auto copied = CopyNames(settings->enabledCategories, enabled); !copied) {
            return copied;
        }

        if (auto copied = CopyNames(settings->disabledCategories, disabled); !copied) {
            return copied;
        }
    }

    enabled_ = Move(enabled);
    disabled_ = Move(disabled);
    step_ = SaveStep::Clean;
    return Result<void>::Success();
}

bool DebuggerChoices::IsEnabled(const GameplayDebuggerCategoryType& type) const noexcept {
    const Array<String>& changed = type.enabledByDefault ? disabled_ : enabled_;
    const bool isChanged = FindName(changed, type.name) < changed.Size();
    return type.enabledByDefault != isChanged;
}

Result<void> DebuggerChoices::Set(const GameplayDebuggerCategoryType& type,
                                  bool isEnabled) noexcept {
    if (IsEnabled(type) == isEnabled) {
        return Result<void>::Success();
    }

    // 기본과 다른 상태만 적는다.
    Array<String>& changed = type.enabledByDefault ? disabled_ : enabled_;
    if (isEnabled == type.enabledByDefault) {
        for (usize at = FindName(changed, type.name); at < changed.Size();
             at = FindName(changed, type.name)) {
            (void)changed.TryRemoveAt(at);
        }
    } else {
        String name(allocator_);
        if (auto copied = name.TryAssign(type.name); !copied) {
            return copied;
        }

        if (auto added = changed.TryPushBack(Move(name)); !added) {
            return added;
        }
    }

    step_ = SaveStep::Changed;
    return Result<void>::Success();
}

void DebuggerChoices::Save(config::ConfigContext* context) noexcept {
    if (context == nullptr || step_ == SaveStep::Clean) {
        return;
    }

    if (step_ == SaveStep::Changed) {
        auto written = WriteValues(*context);
        step_ = written ? SaveStep::Written : SaveStep::Clean;
        if (!written) {
            ReportFailure(written.Error());
        }

        return;
    }

    step_ = SaveStep::Clean;
    if (auto saved = WriteFile(*context); !saved) {
        ReportFailure(saved.Error());
    }
}

void DebuggerChoices::Flush(config::ConfigContext* context) noexcept {
    if (context == nullptr || step_ == SaveStep::Clean) {
        return;
    }

    const SaveStep step = step_;
    step_ = SaveStep::Clean;
    auto done = step == SaveStep::Changed ? WriteValues(*context) : Result<void>::Success();
    if (done) {
        // 다음 World의 디버거가 이을 때 설정을 읽으므로 다음 프레임을 기다리지 않고 맞춘다.
        done = context->Sync();
    }

    if (done) {
        done = WriteFile(*context);
    }

    if (!done) {
        ReportFailure(done.Error());
    }
}

usize DebuggerChoices::FindName(const Array<String>& names, StringView name) noexcept {
    usize index = 0;
    while (index < names.Size() && !EqualsIgnoringAsciiCase(names[index].View(), name)) {
        ++index;
    }

    return index;
}

Result<void> DebuggerChoices::WriteValues(config::ConfigContext& context) noexcept {
    auto written = WriteNames(context, EnabledTarget, enabled_);
    return written ? WriteNames(context, DisabledTarget, disabled_) : Move(written);
}

Result<void> DebuggerChoices::WriteFile(config::ConfigContext& context) noexcept {
    auto saved = config::SaveUserConfig(context, platform::PhysicalFileSystem());
    // 사용자 폴더가 없는 실행이다(시험, 봉인 모드). 저장할 곳이 없는 것은 실패가 아니다.
    return saved || saved.Error() == ErrorCode::Unsupported ? Result<void>::Success()
                                                            : Result<void>::Failure(saved.Error());
}

void DebuggerChoices::ReportFailure(ErrorCode error) noexcept {
    if (!warned_) {
        warned_ = true;
        Log::Warning(LogGameplayDebugger,
                     "The enabled categories of the gameplay debugger were not saved: {Error}",
                     ErrorCodeName(error));
    }
}

} // namespace rocks::detail
