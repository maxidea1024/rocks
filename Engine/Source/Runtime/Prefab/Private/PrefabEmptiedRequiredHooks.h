#pragma once

#include <Object/FieldCodecHooks.h>

namespace rocks {

// 빈 필수 필드가 있었는지 본다(Docs/Design/Prefab/39-VanishedSubobjects.ko.md 16.46.6절). 저장은 빈
// 필수 필드를 거부하므로 사라진 부분을 가리키던 것이다.
class PrefabEmptiedRequiredHooks final : public FieldCodecHooks {
public:
    Result<void> Report(const FieldDiagnostic& diagnostic) noexcept override {
        emptied = emptied || diagnostic.kind == FieldDiagnosticKind::RequiredMissing;
        return Result<void>::Success();
    }

    bool emptied = false;
};

} // namespace rocks
