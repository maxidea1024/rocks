#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <ScriptRuntime/ScriptRegeneration.h>

// 재생성 처리기를 감싸 FinishesLast 판정과 Finish 순서를 기록하는 시험 처리기다(Docs/Design/
// ScriptRuntime/42-LS3.ko.md ls3-D4). 모든 호출을 안쪽 처리기에 넘긴다. forceFirstLast면 처음
// 판정을 묻는 객체(묶음의 첫 항목)에 참을 돌려줘 그 객체가 마지막에 끝나는지 순서와 관계없이 본다.
//
// 사용 예:
//   RecordingRegeneration recording(allocator, *runtime.RegenerationHandler());
//   runtime.SetRegenerationHandler(&recording);
//   ... reload ...
//   runtime.SetRegenerationHandler(&recording.Inner()); // recording보다 먼저 되돌린다
namespace rocks::test::script_world {

class RecordingRegeneration final : public ScriptRegenerationHandler {
public:
    RecordingRegeneration(Allocator& allocator, ScriptRegenerationHandler& inner,
                          bool forceFirstLast = false) noexcept
        : inner_(inner), forceFirstLast_(forceFirstLast), asked_(allocator), answers_(allocator),
          finished_(allocator) {
    }

    Result<void> Capture(Span<const ObjectHandle> objects) noexcept override {
        return inner_.Capture(objects);
    }

    Result<void> End(Span<const ObjectHandle> objects) noexcept override {
        return inner_.End(objects);
    }

    Result<ObjectHandle> Spawn(ObjectHandle old) noexcept override {
        return inner_.Spawn(old);
    }

    Result<void> Restore(ObjectHandle old, ObjectHandle fresh,
                         Span<const ScriptRegenerationPair> pairs,
                         ScriptRegenerationRestoreReport& report) noexcept override {
        return inner_.Restore(old, fresh, pairs, report);
    }

    Result<void> Finish(ObjectHandle fresh) noexcept override {
        static_cast<void>(finished_.TryPushBack(fresh));
        return inner_.Finish(fresh);
    }

    // 안쪽 판정을 기록한다. forceFirstLast면 처음 묻는 객체는 참이다.
    bool FinishesLast(ObjectHandle fresh) noexcept override {
        const bool answer = inner_.FinishesLast(fresh);
        const bool forced = forceFirstLast_ && asked_.IsEmpty();
        static_cast<void>(asked_.TryPushBack(fresh));
        static_cast<void>(answers_.TryPushBack(answer || forced));
        return answer || forced;
    }

    void Discard(ObjectHandle fresh) noexcept override {
        inner_.Discard(fresh);
    }

    void Reset() noexcept override {
        inner_.Reset();
    }

    Result<void> ListRuntimeParts(ObjectHandle root, Array<ObjectHandle>& parts) noexcept override {
        return inner_.ListRuntimeParts(root, parts);
    }

    ObjectHandle FreshRuntimePart(ObjectHandle oldPart) noexcept override {
        return inner_.FreshRuntimePart(oldPart);
    }

    void ReplaceHandles(Span<const ScriptRegenerationPair> pairs) noexcept override {
        inner_.ReplaceHandles(pairs);
    }

    ScriptRegenerationHandler& Inner() noexcept {
        return inner_;
    }

    // FinishesLast를 물은 객체들이다(물은 순서).
    Span<const ObjectHandle> Asked() const noexcept {
        return asked_.View();
    }

    // Asked와 같은 자리의 돌려준 판정이다.
    Span<const bool> Answers() const noexcept {
        return answers_.View();
    }

    // Finish를 부른 객체들이다(부른 순서).
    Span<const ObjectHandle> Finished() const noexcept {
        return finished_.View();
    }

private:
    ScriptRegenerationHandler& inner_;
    bool forceFirstLast_ = false;
    Array<ObjectHandle> asked_;
    Array<bool> answers_;
    Array<ObjectHandle> finished_;
};

} // namespace rocks::test::script_world
