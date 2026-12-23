#pragma once

#include <EditorBackend/Transactions/StructuralStep.h>

namespace rocks::editor {

// 값 기록만 있는 Transaction에 내용이 바뀌었음을 알리는 단계다(Docs/Design/MeshEditor 11.4절 1).
// RecordObject는 관찰자를 부르지 않으므로, 이 단계를 더해 기록부가 고친 패키지를 싣고
// contentChanged를 한 번 발행하게 한다. 스스로 바꾸는 것은 없다.
//
// 사용 예:
//   auto step = UniquePtr<ContentNoticeStep>::TryMake(allocator);
//   ... 값을 고친 뒤 ...
//   UniquePtr<StructuralStep> owned = Move(step.Value());
//   (void)history.RecordStructural(owned);
class ContentNoticeStep final : public StructuralStep {
public:
    Result<void> CheckApply() const noexcept override {
        return Result<void>::Success();
    }

    Result<void> Apply(bool) noexcept override {
        return Result<void>::Success();
    }

    bool Covers(ObjectHandle) const noexcept override {
        return false;
    }

    bool TouchesObjects() const noexcept override {
        return false;
    }

    Result<bool> RemapObjects(const ObjectRemapTable&) noexcept override {
        return Result<bool>::Success(false);
    }

    usize BoxCount() const noexcept override {
        return 0;
    }
};

} // namespace rocks::editor
