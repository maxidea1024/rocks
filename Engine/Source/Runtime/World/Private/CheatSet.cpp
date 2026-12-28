#include <World/CheatSet.h>

#include <Config/CVarCommand.h>
#include <World/CheatSet.generated.h>

// 치트 집합 기반의 출력이다(Docs/Design/CVarSystem/24-CheatSetDesign.ko.md 24.4절).
namespace rocks {

ObjectHandle CheatSet::Caller() const noexcept {
    return console_ != nullptr ? console_->Caller() : ObjectHandle{};
}

Result<void> CheatSet::Print(StringView text) const noexcept {
    if (console_ == nullptr) {
        return Result<void>::Success();
    }

    if (auto written = console_->Write(text); !written) {
        return written;
    }

    return console_->Write("\n");
}

} // namespace rocks
