#include "SaveGameLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Guid.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <SaveGame/SaveDataContent.h>

namespace rocks {

namespace {

// 지금 클래스에 있는 필드면 이름을, 없으면 빈 글자를 준다.
StringView FindFieldName(const TypeLease& type, const Guid& field) noexcept {
    for (const FieldSchema& schema : type.Schema().fields) {
        if (schema.id == field) {
            return StringView(schema.name.Data(), schema.name.Size());
        }
    }

    return {};
}

// 저장할 수 없는 참조가 있는 필드를 기억한다.
class SaveEncodeHooks final : public FieldCodecHooks {
public:
    Result<void> Report(const FieldDiagnostic& diagnostic) noexcept override {
        // value 0은 저장을 실패시키는 강한 참조다. 약한 참조는 null로 저장된다.
        if (diagnostic.kind == FieldDiagnosticKind::ExternalReference && diagnostic.value == 0) {
            rejected = true;
            rejectedField = diagnostic.field;
        }

        return Result<void>::Success();
    }

    bool rejected = false;
    Guid rejectedField{};
};

class SaveDecodeHooks final : public FieldCodecHooks {
public:
    explicit SaveDecodeHooks(SaveDataIssues* issues) noexcept : issues_(issues) {
    }

    Result<void> Report(const FieldDiagnostic& diagnostic) noexcept override {
        ++total;
        if (issues_ == nullptr) {
            return Result<void>::Success();
        }

        ++issues_->total;
        if (issues_->items.Size() >= MaxSaveDataIssues) {
            return Result<void>::Success();
        }

        return issues_->items.TryPushBack(
            SaveDataIssue{diagnostic.kind, diagnostic.field, diagnostic.value});
    }

    uint32 total = 0;

private:
    SaveDataIssues* issues_ = nullptr;
};

} // namespace

Result<void> EncodeSaveData(ObjectRegistry& registry, const ObjectAccessContext& access,
                            ObjectHandle data, Array<uint8>& content,
                            SaveDescription& description) noexcept {
    content.Clear();
    auto type = registry.AcquireType(access, data);
    if (!type) {
        return Result<void>::Failure(type.Error());
    }

    uint32 dataVersion = 0;
    {
        auto borrowed = registry.Resolve<SaveData>(access, data);
        if (!borrowed) {
            return Result<void>::Failure(borrowed.Error());
        }

        const auto object = borrowed.Value().Get();
        if (!object) {
            return Result<void>::Failure(object.Error());
        }

        dataVersion = object.Value()->DataVersion();
    }

    SaveEncodeHooks hooks;
    ObjectGraphSaveOptions options;
    options.hooks = &hooks;
    // 게임 중에 만든 객체다. 패키지 저장의 "저장 불가 객체" 규칙은 여기에 맞지 않는다.
    options.unsaveable = UnsaveablePolicy::Keep;
    options.limits.maxBytes = MaxSaveContentBytes;
    // 배포한 게임에는 편집기 전용 필드가 없다. 넣으면 개발 중의 저장을 읽을 때마다 경고가 난다.
    options.policy.excludedFlags = static_cast<uint32>(FieldFlags::EditorOnly);
    // 노드 표를 쓰지 않으므로 Outer와 이름이 남지 않는다. 다른 World에서도 읽을 수 있다.
    const ObjectHandle nodes[] = {data};
    auto saved = SaveObjectGraphSet(content.GetAllocator(), registry, access, nodes, options);
    if (!saved) {
        if (hooks.rejected) {
            Log::Error(LogSaveGame,
                       "Save data field {Field} ({FieldId}) refers to another object. Use a soft "
                       "reference or an identifier instead",
                       FindFieldName(type.Value(), hooks.rejectedField), hooks.rejectedField);
        }

        return Result<void>::Failure(saved.Error());
    }

    content = saved.Value().TakeBytes();
    description.kind = SaveContentKind::Object;
    description.dataVersion = dataVersion;
    description.classId = type.Value().Schema().id;
    return Result<void>::Success();
}

Result<RootRef<SaveData>> DecodeSaveData(ObjectRegistry& registry,
                                         const ObjectAccessContext& access,
                                         const SaveDescription& description,
                                         Span<const uint8> content,
                                         const SaveDataLoadOptions& options, Allocator& allocator,
                                         SaveDataIssues* issues) noexcept {
    using Out = RootRef<SaveData>;
    if (issues != nullptr) {
        issues->items.Clear();
        issues->total = 0;
    }

    if (description.kind != SaveContentKind::Object) {
        return Result<Out>::Failure(ErrorCode::TypeMismatch);
    }

    TypeRegistry& types = registry.Types();
    {
        auto type = types.Acquire(description.classId);
        if (!type) {
            if (type.Error() == ErrorCode::NotFound) {
                Log::Error(LogSaveGame, "The class {ClassId} of the save data is not registered",
                           description.classId);
            }

            return Result<Out>::Failure(type.Error());
        }

        const TypeId base = ObjectTypeIdOf<SaveData>();
        const TypeId expected = options.expectedType == TypeId{} ? base : options.expectedType;
        if (!type.Value().IsA(base) || !type.Value().IsA(expected)) {
            return Result<Out>::Failure(ErrorCode::TypeMismatch);
        }
    }

    SaveDecodeHooks hooks(issues);
    ObjectGraphLoadOptions load;
    load.hooks = &hooks;
    load.limits.maxBytes = MaxSaveContentBytes;
    load.policy.undeclaredEnum = UndeclaredEnumPolicy::ReportAndDefault;
    load.policy.unknownField = UnknownFieldPolicy::SkipAndReport;
    load.policy.retypedField = RetypedFieldPolicy::SkipAndReport;
    load.policy.unknownClass = UnknownClassPolicy::ReportAndNull;
    load.policy.unknownStructType = UnknownStructTypePolicy::ReportAndClear;

    GraphNodeDesc node;
    node.type = description.classId;
    ObjectGraphInput input;
    input.bytes = content;
    input.nodes = Span<const GraphNodeDesc>(&node, 1);
    if (options.outer != ObjectHandle{}) {
        const auto outer = registry.DescribeOuter(access, options.outer);
        if (!outer) {
            return Result<Out>::Failure(outer.Error());
        }

        input.hasBase = true;
        input.base = outer.Value();
    }

    ObjectGraphStage stage(allocator, registry, types, access, load);
    if (auto valid = stage.Validate(input); !valid) {
        return Result<Out>::Failure(valid.Error());
    }

    ConstructionContext transaction(registry, access);
    if (auto created = stage.CreateObjects(transaction, options.outer); !created) {
        return Result<Out>::Failure(created.Error());
    }

    if (auto applied = stage.ApplyFields(transaction); !applied) {
        return Result<Out>::Failure(applied.Error());
    }

    if (auto checked = stage.CheckRequired(transaction); !checked) {
        return Result<Out>::Failure(checked.Error());
    }

    const ObjectHandle roots[] = {stage.Nodes()[0]};
    RootRef<Object> held[1];
    if (auto committed = transaction.Commit(roots, held); !committed) {
        return Result<Out>::Failure(committed.Error());
    }

    if (auto bound = stage.BindEvents(); !bound) {
        return Result<Out>::Failure(bound.Error());
    }

    auto root = registry.TryPin<SaveData>(access, held[0].Handle());
    if (!root) {
        return Result<Out>::Failure(root.Error());
    }

    {
        auto borrowed = registry.Resolve<SaveData>(access, root.Value().Handle());
        if (!borrowed) {
            return Result<Out>::Failure(borrowed.Error());
        }

        const auto object = borrowed.Value().Get();
        if (!object) {
            return Result<Out>::Failure(object.Error());
        }

        object.Value()->OnLoaded(description.dataVersion);
    }

    if (hooks.total != 0) {
        Log::Warning(LogSaveGame,
                     "{Count} values of the save data no longer match the class {ClassId} and were "
                     "replaced with defaults",
                     hooks.total, description.classId);
    }

    return root;
}

} // namespace rocks
