#include <Object/EditorButtons.h>

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Core/Algorithms.h>
#include <Core/Text/StringView.h>
#include <Object/EditorScriptScope.h>
#include <Object/FunctionCall.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>

namespace rocks {

namespace {

StringView ButtonText(Span<const char> text) noexcept {
    return StringView(text.Data(), text.Size());
}

bool ButtonBefore(const EditorButton& left, const EditorButton& right) noexcept {
    const int category =
        StringView::CompareBytes(ButtonText(left.meta->category), ButtonText(right.meta->category));
    if (category != 0) {
        return category < 0;
    }

    if (left.meta->priority != right.meta->priority) {
        return left.meta->priority < right.meta->priority;
    }

    return StringView::CompareBytes(ButtonText(left.meta->name), ButtonText(right.meta->name)) < 0;
}

// lease 타입의 버튼을 out에 더한다. 이미 있는 이름(파생 클래스의 것)은 건너뛴다.
Result<void> AppendButtons(const TypeLease& lease, Array<EditorButton>& out) noexcept {
    const TypeEditorMeta* editor = lease.Schema().editor;
    if (editor == nullptr) {
        return Result<void>::Success();
    }

    for (const EditorButtonMeta& meta : editor->buttons) {
        bool shadowed = false;
        for (const EditorButton& known : out) {
            shadowed = shadowed || ButtonText(known.meta->name) == ButtonText(meta.name);
        }

        if (shadowed) {
            continue;
        }

        auto owner = lease.Clone();
        if (!owner) {
            return Result<void>::Failure(owner.Error());
        }

        EditorButton button;
        button.owner = Move(owner.Value());
        button.meta = &meta;
        if (auto pushed = out.TryPushBack(Move(button)); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

bool DeclaresButton(const TypeSchema& schema, const Guid& function) noexcept {
    if (schema.editor == nullptr) {
        return false;
    }

    for (const EditorButtonMeta& meta : schema.editor->buttons) {
        if (meta.function == function) {
            return true;
        }
    }

    return false;
}

} // namespace

Result<void> CollectEditorButtons(TypeRegistry& types, TypeId type,
                                  Array<EditorButton>& out) noexcept {
    out.Clear();
    TypeId at = type;
    do {
        auto lease = types.Acquire(at);
        if (!lease) {
            out.Clear();
            return Result<void>::Failure(lease.Error());
        }

        if (auto appended = AppendButtons(lease.Value(), out); !appended) {
            out.Clear();
            return appended;
        }

        at = lease.Value().Schema().baseType;
    } while (at != TypeId{});

    algo::Sort(out.View(), &ButtonBefore);
    return Result<void>::Success();
}

EditorButtonOutcome CallEditorButton(ObjectRegistry& registry, const ObjectAccessContext& access,
                                     ObjectHandle object, Guid function) noexcept {
    const auto refused = [](ErrorCode error) noexcept { return EditorButtonOutcome{false, error}; };
    auto type = registry.AcquireType(access, object);
    if (!type) {
        return refused(type.Error());
    }

    // 버튼을 선언한 타입을 찾는다(실제 타입부터 기반으로).
    TypeRegistry& types = registry.Types();
    auto owner = type.Value().Clone();
    while (owner && !DeclaresButton(owner.Value().Schema(), function)) {
        const TypeId base = owner.Value().Schema().baseType;
        if (base == TypeId{}) {
            return refused(ErrorCode::NotFound);
        }

        owner = types.Acquire(base);
    }

    if (!owner) {
        return refused(owner.Error());
    }

    EditorScriptScope scripts(registry);
    // 함수가 스스로 성공했다고 해도 막힌 변경이 있으면 끝까지 돈 호출이 아니다(관찰하는 구간).
    const auto finished = [&registry, &refused](const EditorButtonOutcome& outcome) noexcept {
        const ErrorCode blocked = EditorScriptScope::Failure(registry);
        return blocked == ErrorCode::None ? outcome : refused(blocked);
    };
    // C++이 선언한 버튼도 스크립트가 재정의했으면 host가 부른다: 생성 대리는 재정의가 fault로
    // 끝나면 C++ 구현을 대신 돌려, 실패한 버튼이 성공으로 보인다.
    const RuntimeExternalInstanceOps& external = type.Value().Ops().externalInstance;
    if ((owner.Value().Schema().flags & static_cast<uint32>(TypeFlags::Script)) != 0 ||
        (external.overrides != nullptr && external.overrides(external, function))) {
        return external.pressButton != nullptr
                   ? finished(external.pressButton(external, object, function))
                   : refused(ErrorCode::Unsupported);
    }

    auto found = types.FindFunction(owner.Value().Schema().id, function);
    if (!found) {
        return refused(found.Error());
    }

    FunctionCall call(registry.ObjectAllocator(), Move(found.Value()));
    if (auto prepared = call.Prepare(); !prepared) {
        return refused(prepared.Error());
    }

    // 부르는 쪽이 대상 객체를 이미 빌려 두었을 수 있으므로 먼저 알린다(55장 13b-D8).
    if (auto noted = EditorScriptScope::NoteWrite(registry, object); !noted) {
        return refused(noted.Error());
    }

    if (auto invoked = call.Invoke(registry, access, object); !invoked) {
        return refused(invoked.Error());
    }

    return finished(EditorButtonOutcome{true, call.FunctionError()});
}

} // namespace rocks
#endif
