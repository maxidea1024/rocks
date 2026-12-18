#include <LocalizationTools/AssetTextGather.h>

#include <Core/Guid.h>
#include <Core/Text/StringBuilder.h>
#include <Localization/Text.h>
#include <Localization/TextMemory.h>
#include <Object/ObjectRegistry.h>
#include <Object/PathKey.h>
#include <Object/PropertyPath.h>
#include <Object/TypeLease.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <ReflectionText/TextCodecOptions.h>
#include <ReflectionText/TextDiagnostics.h>
#include <ReflectionText/TextValue.h>
#include <ReflectionText/TextVisit.h>

// 열린 패키지 하나에서 에셋 문구 모으기(Docs/Design/Localization 7.3절 "LZ5c3c 구현 규칙").
namespace rocks {

namespace {

// 자리 글자에서 객체 경로와 속성 경로 사이 글자다(`Body.Socket:label`).
constexpr StringView FieldObjectSeparator = ":";
// 자리 글자에서 본문 노드 글자 뒤 글자다(`<node>/Body.Socket:label` — LZ5c3d2b).
constexpr StringView FieldNodeSeparator = "/";

// 값 순회의 열린 묶음 하나다.
enum class GatherFrameKind : uint8 {
    // struct(최상위 대상·struct 값·InstancedStruct 내용) — 필드 단계가 놓인다.
    Struct,
    // Array·StaticArray — 원소마다 필드 단계가 Index 선택자다.
    Array,
    // Map — 항목 값마다 필드 단계가 Key 선택자다.
    Map,
    // Set — 원소는 Text가 될 수 없어 자리를 만들지 않는다.
    Set
};

struct GatherFrame {
    explicit GatherFrame(GatherFrameKind frameKind) noexcept
        : kind(frameKind), keyWire(TextAllocator()) {
    }

    GatherFrameKind kind;
    // Struct: 이 struct의 필드 단계가 놓이는 steps 위치. Array·Map: 그 컨테이너 필드 단계의 위치.
    usize step = 0;
    // Struct: 지금 필드의 유효 플래그(바깥에서 전파된 플래그 포함)와 Map 키 종류.
    uint32 flags = 0;
    ValueKind fieldKeyKind = ValueKind::Opaque;
    // Array: 다음 원소 번호.
    uint32 next = 0;
    // Map: 지금 항목 키의 종류와 wire 정규형.
    ValueKind keyKind = ValueKind::Opaque;
    Array<uint8> keyWire;
};

// 지금 자리까지의 경로 단계다. Key 선택자면 keyFrame이 그 키를 가진 Map 묶음 위치다.
struct GatherStep {
    PathStep step;
    usize keyFrame = 0;
};

// 객체 하나의 값을 훑으며 Text 자리를 모은다.
class AssetTextVisitor final : public reflection_text::ValueVisitor {
public:
    AssetTextVisitor(const AssetTextGatherInput& input, reflection_text::TextCodecContext& context,
                     AssetTextGatherResult& out) noexcept
        : input_(input), context_(context), out_(out), frames_(TextAllocator()),
          steps_(TextAllocator()), objectPath_(TextAllocator()) {
    }

    // object를 훑기 전에 부른다(묶음·단계를 비우고 객체 경로를 얻는다).
    Result<void> Begin(ObjectHandle object) noexcept {
        object_ = object;
        frames_.Clear();
        steps_.Clear();
        instancedPending_ = false;
        objectPath_.Clear();
        return input_.registry->GetObjectPath(*input_.access, object, objectPath_);
    }

    Result<void> BeginStruct() noexcept override {
        if (instancedPending_) {
            // InstancedStruct 내용이다 — 원소 시작은 Instanced가 이미 셌다.
            instancedPending_ = false;
        } else {
            Starting();
        }

        GatherFrame frame(GatherFrameKind::Struct);
        frame.step = steps_.Size();
        return frames_.TryPushBack(Move(frame));
    }

    Result<void> EndStruct() noexcept override {
        if (auto popped = PopFrame(); !popped) {
            return popped;
        }

        Completed();
        return Result<void>::Success();
    }

    Result<void> Field(StringView name, const FieldSchema& field, uint32 flags) noexcept override {
        (void)name;
        GatherFrame& frame = frames_.Last();
        if (auto truncated = TruncateSteps(frame.step); !truncated) {
            return truncated;
        }

        frame.flags = flags;
        frame.fieldKeyKind = field.key.kind;
        GatherStep step;
        step.step.fieldId = field.id;
        return steps_.TryPushBack(step);
    }

    Result<void> Value(const FieldValue& value) noexcept override {
        Starting();
        if (value.kind == ValueKind::Text) {
            if (auto gathered = Site(value.text); !gathered) {
                return gathered;
            }
        }

        Completed();
        return Result<void>::Success();
    }

    Result<void> Absent() noexcept override {
        Starting();
        Completed();
        return Result<void>::Success();
    }

    Result<void> Bytes(Span<const uint8> bytes) noexcept override {
        (void)bytes;
        Starting();
        Completed();
        return Result<void>::Success();
    }

    Result<void> BeginArray(usize count) noexcept override {
        (void)count;
        return BeginContainer(GatherFrameKind::Array);
    }

    Result<void> EndArray() noexcept override {
        return EndContainer();
    }

    Result<void> BeginSet(usize count) noexcept override {
        (void)count;
        return BeginContainer(GatherFrameKind::Set);
    }

    Result<void> EndSet() noexcept override {
        return EndContainer();
    }

    Result<void> BeginMap(usize count) noexcept override {
        (void)count;
        const ValueKind keyKind = frames_.Last().fieldKeyKind;
        if (auto begun = BeginContainer(GatherFrameKind::Map); !begun) {
            return begun;
        }

        frames_.Last().keyKind = keyKind;
        return Result<void>::Success();
    }

    Result<void> MapKey(const FieldValue& key) noexcept override {
        GatherFrame& frame = frames_.Last();
        frame.keyWire.Clear();
        return AppendValuePathKey(input_.registry->Names(), TextAllocator(), key, frame.keyWire);
    }

    Result<void> EndMap() noexcept override {
        return EndContainer();
    }

    Result<void> Instanced(TypeId type, StringView toolName) noexcept override {
        (void)type;
        (void)toolName;
        Starting();
        instancedPending_ = true;
        return Result<void>::Success();
    }

private:
    // 값 하나가 시작한다: 바로 바깥이 Array면 Index, Map이면 Key 선택자로 그 필드 단계를 맞춘다.
    void Starting() noexcept {
        if (frames_.IsEmpty()) {
            return;
        }

        const usize top = frames_.Size() - 1;
        const GatherFrame& frame = frames_[top];
        if (frame.kind == GatherFrameKind::Array) {
            PathStep& step = steps_[frame.step].step;
            step.selector = PathSelector::Index;
            step.index = frame.next;
        } else if (frame.kind == GatherFrameKind::Map) {
            steps_[frame.step].step.selector = PathSelector::Key;
            steps_[frame.step].keyFrame = top;
        }
    }

    // 값 하나가 끝났다: 바로 바깥이 Array면 다음 원소 번호로.
    void Completed() noexcept {
        if (!frames_.IsEmpty() && frames_.Last().kind == GatherFrameKind::Array) {
            ++frames_.Last().next;
        }
    }

    Result<void> BeginContainer(GatherFrameKind kind) noexcept {
        Starting();
        GatherFrame frame(kind);
        frame.step = steps_.Size() - 1;
        return frames_.TryPushBack(Move(frame));
    }

    Result<void> EndContainer() noexcept {
        const usize step = frames_.Last().step;
        if (auto popped = PopFrame(); !popped) {
            return popped;
        }

        steps_[step].step.selector = PathSelector::None;
        steps_[step].step.index = 0;
        Completed();
        return Result<void>::Success();
    }

    Result<void> PopFrame() noexcept {
        if (frames_.Last().kind == GatherFrameKind::Struct) {
            if (auto truncated = TruncateSteps(frames_.Last().step); !truncated) {
                return truncated;
            }
        }

        return frames_.TryRemoveAt(frames_.Size() - 1);
    }

    Result<void> TruncateSteps(usize size) noexcept {
        if (steps_.Size() <= size) {
            return Result<void>::Success();
        }

        return steps_.TryRemoveAt(size, steps_.Size() - size);
    }

    // 지금 자리가 EditorOnly 경로인지다(가장 가까운 struct 묶음의 지금 필드 유효 플래그).
    bool InEditorOnlyPath() const noexcept {
        for (usize index = frames_.Size(); index > 0; --index) {
            const GatherFrame& frame = frames_[index - 1];
            if (frame.kind == GatherFrameKind::Struct) {
                return (frame.flags & static_cast<uint32>(FieldFlags::EditorOnly)) != 0;
            }
        }

        return false;
    }

    Result<void> Site(const Text& text) noexcept {
        TextPersistentView view;
        if (!text.TryGetPersistentForm(view)) {
            return Result<void>::Success();
        }

        const bool localized = view.form == TextPersistentForm::Localized;
        if (!localized && view.form != TextPersistentForm::CodeLiteral) {
            return Result<void>::Success();
        }

        if (InEditorOnlyPath() ||
            (!frames_.IsEmpty() && frames_.Last().kind == GatherFrameKind::Set)) {
            return Result<void>::Success();
        }

        String field(TextAllocator());
        if (auto made = FieldText(field); !made) {
            return made;
        }

        if (!localized) {
            AssetCodeTextUse use;
            if (auto assigned = use.key.TryAssign(view.key); !assigned) {
                return assigned;
            }

            use.field = Move(field);
            return out_.codeTexts.TryPushBack(Move(use));
        }

        auto key = TryFormat(TextAllocator(), "{}", view.id);
        if (!key) {
            return Result<void>::Failure(key.Error());
        }

        TextSyncText gathered;
        gathered.key = Move(key.Value());
        gathered.field = Move(field);
        if (auto assigned = gathered.source.TryAssign(view.source); !assigned) {
            return assigned;
        }

        if (auto assigned = gathered.asset.TryAssign(input_.asset); !assigned) {
            return assigned;
        }

        if (auto assigned = gathered.file.TryAssign(input_.file); !assigned) {
            return assigned;
        }

        return out_.texts.TryPushBack(Move(gathered));
    }

    // 지금 자리의 `<객체 경로>:<속성 경로>`(객체 경로가 비면 속성 경로만)를 out에 쓴다.
    Result<void> FieldText(String& out) noexcept {
        Array<PathStep> steps(TextAllocator());
        Array<PathKey> keys(TextAllocator());
        if (auto reserved = steps.TryReserve(steps_.Size()); !reserved) {
            return reserved;
        }

        for (const GatherStep& gathered : steps_) {
            PathStep step = gathered.step;
            if (step.selector == PathSelector::Key) {
                const GatherFrame& frame = frames_[gathered.keyFrame];
                step.index = static_cast<uint32>(keys.Size());
                if (auto pushed = keys.TryPushBack(PathKey{frame.keyKind, frame.keyWire.View()});
                    !pushed) {
                    return pushed;
                }
            }

            if (auto pushed = steps.TryPushBack(step); !pushed) {
                return pushed;
            }
        }

        String property(TextAllocator());
        const PropertyPath path{steps.View(), keys.View()};
        if (auto formatted = FormatPropertyPath(*input_.registry, *input_.access, object_, path,
                                                property, &context_.KeyHook());
            !formatted) {
            return formatted;
        }

        if (!input_.node.IsEmpty()) {
            if (auto appended = out.TryAppend(input_.node); !appended) {
                return appended;
            }

            if (auto appended = out.TryAppend(FieldNodeSeparator); !appended) {
                return appended;
            }
        }

        if (!objectPath_.IsEmpty()) {
            if (auto appended = out.TryAppend(objectPath_.View()); !appended) {
                return appended;
            }

            if (auto appended = out.TryAppend(FieldObjectSeparator); !appended) {
                return appended;
            }
        }

        return out.TryAppend(property.View());
    }

    const AssetTextGatherInput& input_;
    reflection_text::TextCodecContext& context_;
    AssetTextGatherResult& out_;
    ObjectHandle object_;
    Array<GatherFrame> frames_;
    Array<GatherStep> steps_;
    String objectPath_;
    // Instanced 다음 BeginStruct가 그 InstancedStruct의 내용임을 표시한다.
    bool instancedPending_ = false;
};

// 저장 불가로 거르는 클래스 표지다: 저장하지 않는 클래스(Transient·Deprecated)와 쿠킹된 게임에 없는
// EditorOnly 클래스(PackageWriter의 쿠킹 export 집합과 같다).
constexpr uint32 GatherUnsaveableMask =
    UnsaveableTypeFlags | static_cast<uint32>(TypeFlags::EditorOnly);

// 경로 위 객체 하나와 그 객체(또는 조상)가 저장 불가로 빠졌는지다.
struct GatherPathEntry {
    ObjectHandle handle;
    bool excluded = false;
};

// 객체 하나가 저장 불가(GatherUnsaveableMask 클래스·Runtime 출처)인지다.
Result<bool> IsExcludedObject(const AssetTextGatherInput& input, ObjectHandle object) noexcept {
    auto type = input.registry->AcquireType(*input.access, object);
    if (!type) {
        return Result<bool>::Failure(type.Error());
    }

    return IsUnsaveableObject(*input.registry, *input.access, object, type.Value(),
                              GatherUnsaveableMask);
}

// input.package와 그 안 객체(DepthFirst) 가운데 쿠킹된 패키지에 쓰이는 객체를 out에 모은다. 저장
// 불가 객체는 그 부분 트리째 뺀다(PackageWriter의 export 집합과 같은 규칙).
Result<void> CollectSavedObjects(const AssetTextGatherInput& input,
                                 Array<ObjectHandle>& out) noexcept {
    Array<ObjectHandle> inners(TextAllocator());
    if (auto collected = input.registry->CollectInners(*input.access, input.package,
                                                       InnerOrder::DepthFirst, inners);
        !collected) {
        return Result<void>::Failure(collected.Error());
    }

    auto packageExcluded = IsExcludedObject(input, input.package);
    if (!packageExcluded) {
        return Result<void>::Failure(packageExcluded.Error());
    }

    Array<GatherPathEntry> path(TextAllocator());
    if (auto pushed = path.TryPushBack(GatherPathEntry{input.package, packageExcluded.Value()});
        !pushed) {
        return pushed;
    }

    if (!packageExcluded.Value()) {
        if (auto pushed = out.TryPushBack(input.package); !pushed) {
            return pushed;
        }
    }

    for (const ObjectHandle inner : inners) {
        auto outer = input.registry->GetOuter(*input.access, inner);
        if (!outer) {
            return Result<void>::Failure(outer.Error());
        }

        // DepthFirst 순서라 outer는 언제나 경로 위에 있다(맨 아래는 package).
        while (path.Size() > 1 && !(path.Last().handle == outer.Value())) {
            if (auto popped = path.TryRemoveAt(path.Size() - 1); !popped) {
                return popped;
            }
        }

        bool excluded = path.Last().excluded;
        if (!excluded) {
            auto unsaveable = IsExcludedObject(input, inner);
            if (!unsaveable) {
                return Result<void>::Failure(unsaveable.Error());
            }

            excluded = unsaveable.Value();
        }

        if (auto pushed = path.TryPushBack(GatherPathEntry{inner, excluded}); !pushed) {
            return pushed;
        }

        if (!excluded) {
            if (auto pushed = out.TryPushBack(inner); !pushed) {
                return pushed;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> GatherInto(const AssetTextGatherInput& input, AssetTextGatherResult& out) noexcept {
    Array<ObjectHandle> objects(TextAllocator());
    if (auto collected = CollectSavedObjects(input, objects); !collected) {
        return collected;
    }

    reflection_text::TextCodecOptions options;
    options.use = reflection_text::TextUse::Report;
    options.names = input.registry->Names();
    options.skipFieldsWithoutText = true;
    options.resolver = input.resolver;
    reflection_text::TextDiagnostics diagnostics(TextAllocator());
    reflection_text::TextCodecContext context(input.registry->Types(), options, diagnostics,
                                              TextAllocator());
    AssetTextVisitor visitor(input, context, out);
    for (const ObjectHandle object : objects) {
        if (auto begun = visitor.Begin(object); !begun) {
            return begun;
        }

        const auto target =
            reflection_text::AssignmentTarget::Live(*input.registry, *input.access, object);
        if (auto visited = reflection_text::VisitValues(target, visitor, options); !visited) {
            return visited;
        }
    }

    return Result<void>::Success();
}

} // namespace

AssetCodeTextUse::AssetCodeTextUse() noexcept : key(TextAllocator()), field(TextAllocator()) {
}

AssetTextGatherResult::AssetTextGatherResult() noexcept
    : texts(TextAllocator()), codeTexts(TextAllocator()) {
}

Result<void> GatherAssetTexts(const AssetTextGatherInput& input,
                              AssetTextGatherResult& out) noexcept {
    out.texts.Clear();
    out.codeTexts.Clear();
    if (input.registry == nullptr || input.access == nullptr || input.asset.IsEmpty() ||
        input.file.IsEmpty() || input.node.Contains(FieldNodeSeparator)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto gathered = GatherInto(input, out);
    if (!gathered) {
        out.texts.Clear();
        out.codeTexts.Clear();
    }

    return gathered;
}

} // namespace rocks
