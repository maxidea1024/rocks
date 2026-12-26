#include <StateTree/Debugger/StateTreeDebugText.h>

#include <Core/Move.h>
#include <Core/Text/Json.h>
#include <Core/Text/String.h>
#include <Object/ObjectRegistry.h>
#include <ReflectionText/TextJson.h>
#include <ReflectionText/TextReference.h>
#include <StateTree/Debugger/StateTreeDebugEvent.h>
#include <StateTree/StateTreeEvent.h>
#include <StateTree/StateTreeTemplate.h>
#include <Tags/TagDictionary.h>

// 실행 사건의 값과 이름을 글로 바꾼다(Docs/Design/StateTree 14.5절).
namespace rocks {

namespace {

// builder는 두 배로 늘리며 옛 것을 함께 쥔다. 상한 크기의 글까지는 늘 담긴다.
constexpr uint64 ValueMemoryBytes = 4 * StateTreeTraceLayout::MaxValueBytes;

// 객체 참조를 `형식:자리.세대`로 쓴다. 객체를 읽지 않으므로 실행 중에도 안전하고, 이미 사라진
// 객체는 형식이 빈다.
class TraceObjectText final : public reflection_text::TextReferenceResolver {
public:
    TraceObjectText(ObjectRegistry& registry, const ObjectAccessContext& access) noexcept
        : registry_(registry), access_(access) {
    }

    Result<void> Resolve(StringView, TypeId, reflection_text::TextReferenceKind,
                         FieldValue&) noexcept override {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    Result<void> Format(reflection_text::TextReferenceKind kind, const FieldValue& value,
                        StringBuilderBase& out) noexcept override {
        if (kind == reflection_text::TextReferenceKind::Soft) {
            // 경로가 없으면 codec이 AssetId로 쓴다.
            return value.string.View().IsEmpty() ? Result<void>::Failure(ErrorCode::Unsupported)
                                                 : out.TryAppend(value.string.View());
        }

        auto type = registry_.AcquireType(access_, value.reference);
        return out.TryAppendFormat("{}:{}.{}", type ? type.Value().Name() : StringView(),
                                   value.reference.slot, value.reference.generation);
    }

private:
    ObjectRegistry& registry_;
    const ObjectAccessContext& access_;
};

} // namespace

StateTreeDebugText::StateTreeDebugText(Allocator& allocator, ObjectRegistry* registry,
                                       const ObjectAccessContext& access,
                                       const tags::TagDictionary* tags) noexcept
    : allocator_(&allocator), registry_(registry), access_(access), tags_(tags),
      valueMemory_(allocator, ValueMemoryBytes), value_(valueMemory_) {
}

StateTreeDebugText::~StateTreeDebugText() noexcept = default;

StateTreeTraceValueResult StateTreeDebugText::NodeValue(const StateTreeDebugEvent& event,
                                                        StringView& out) noexcept {
    out = StringView();
    if (registry_ == nullptr) {
        return StateTreeTraceValueResult::Unsupported;
    }

    value_.Clear();
    TraceObjectText references(*registry_, access_);
    reflection_text::TextCodecOptions options;
    options.use = reflection_text::TextUse::Report;
    options.resolver = &references;
    options.names = registry_->Names();
    // 읽기만 한다. codec의 대상이 쓰기와 형을 함께 쓴다.
    void* const value = const_cast<void*>(event.instanceValue);
    JsonWriter writer(value_);
    auto written = reflection_text::ExportJson(
        reflection_text::AssignmentTarget::Value(*registry_, access_, *event.instanceType, value,
                                                 *allocator_),
        writer, options);
    if (written) {
        written = writer.Finish();
    }

    if (!written) {
        switch (written.Error()) {
        case ErrorCode::Unsupported:
            return StateTreeTraceValueResult::Unsupported;
        case ErrorCode::CapacityExceeded:
            return StateTreeTraceValueResult::TooLarge;
        default:
            return StateTreeTraceValueResult::Failed;
        }
    }

    if (value_.ByteCount() > StateTreeTraceLayout::MaxValueBytes) {
        return StateTreeTraceValueResult::TooLarge;
    }

    out = value_.View();
    return StateTreeTraceValueResult::Written;
}

Result<void> StateTreeDebugText::EventTag(const StateTreeEvent& event,
                                          StringBuilderBase& out) const noexcept {
    if (event.tag.id == Guid{}) {
        return Result<void>::Success();
    }

    if (tags_ != nullptr) {
        const tags::TagId tag = tags_->FindById(event.tag.id);
        if (tags_->Contains(tag)) {
            return out.TryAppend(tags_->Name(tag));
        }
    }

    return out.TryAppendFormat("{}", event.tag.id);
}

NameLease StateTreeDebugText::EventOrigin(const StateTreeEvent& event) const noexcept {
    NamePool* const names = registry_ != nullptr ? registry_->Names() : nullptr;
    if (names == nullptr || event.origin.IsNone()) {
        return NameLease();
    }

    auto acquired = names->Acquire(event.origin);
    return acquired ? Move(acquired.Value()) : NameLease();
}

Result<void> StateTreeDebugText::Owner(ObjectHandle owner, String& name,
                                       String& type) const noexcept {
    name.Clear();
    type.Clear();
    if (registry_ == nullptr || owner.IsNull()) {
        return Result<void>::Success();
    }

    if (auto named = registry_->GetName(access_, owner, name); !named) {
        name.Clear();
        if (named.Error() == ErrorCode::OutOfMemory) {
            return named;
        }
    }

    auto acquired = registry_->AcquireType(access_, owner);
    return acquired ? type.TryAssign(acquired.Value().Name()) : Result<void>::Success();
}

StateTreeStateHandle StateTreeDebugText::StateOfNode(const StateTreeTemplate& templ,
                                                     uint32 node) noexcept {
    const auto holds = [node](uint16 begin, uint8 count) noexcept {
        return node >= begin && node < uint32{begin} + count;
    };

    const Span<const StateTreeCompactState> states = templ.States();
    for (usize index = 0; index < states.Size(); ++index) {
        const StateTreeCompactState& state = states[index];
        if (holds(state.tasksBegin, state.tasksNum) ||
            holds(state.enterConditionsBegin, state.enterConditionsNum) ||
            holds(state.considerationsBegin, state.considerationsNum)) {
            return StateTreeStateHandle{static_cast<uint16>(index)};
        }
    }

    for (const StateTreeCompactTransition& transition : templ.Transitions()) {
        if (holds(transition.conditionsBegin, transition.conditionsNum)) {
            return transition.state;
        }
    }

    return StateTreeStateHandle::Invalid();
}

StringView StateTreeDebugText::InstanceType(const StateTreeTemplate& templ, uint32 node) noexcept {
    const StateTreeIndex16 instance = templ.Node(node).InstanceTemplateIndex();
    return instance.IsValid() ? templ.InstanceTemplates()[instance.value].Type().Name()
                              : StringView();
}

} // namespace rocks
