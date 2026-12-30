#include "SaveGameLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Guid.h>
#include <Object/NativeClass.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <SaveGame/SaveData.generated.h>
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

// 저장 때보다 버전이 오른 타입 가운데 마이그레이션이 없는 것이다.
struct MissingMigration {
    explicit MissingMigration(TypeRegistry& registry) noexcept : types(registry) {
    }

    void Note(TypeId id, uint32 from, uint32 to) noexcept {
        type = id;
        stored = from;
        current = to;
        found = true;
    }

    TypeRegistry& types;
    TypeId type{};
    uint32 stored = 0;
    uint32 current = 0;
    bool found = false;
};

// 그래프 로드의 마이그레이션 override 자리다. 값은 고치지 않고(늘 Unsupported — 타입이 등록한
// 마이그레이션으로 넘어간다) 그것이 없는 타입을 user(MissingMigration)에 적는다.
Result<Array<uint8>> NoteClassMigration(Allocator&, TypeId type, uint32 from, uint32 to,
                                        Span<const uint8>, void* user) noexcept {
    MissingMigration& missing = *static_cast<MissingMigration*>(user);
    const auto lease = missing.types.Acquire(type);
    if (lease && lease.Value().Ops().migrate == nullptr) {
        missing.Note(type, from, to);
    }

    return Result<Array<uint8>>::Failure(ErrorCode::Unsupported);
}

Result<Array<uint8>> NoteStructMigration(Allocator&, TypeId type, uint32 from, uint32 to,
                                         Span<const uint8>, void* user) noexcept {
    MissingMigration& missing = *static_cast<MissingMigration*>(user);
    const auto lease = missing.types.AcquireValueType(type, TypeKind::Struct);
    if (lease && lease.Value().StructOps().migrate == nullptr) {
        missing.Note(type, from, to);
    }

    return Result<Array<uint8>>::Failure(ErrorCode::Unsupported);
}

// World 상태는 긴 byte 배열이라 배열 원소 수의 기본 누계에 먼저 걸린다. 원소는 적어도 1 byte이므로
// 내용의 상한만 건다.
ObjectGraphLimits SaveContentLimits() noexcept {
    ObjectGraphLimits limits;
    limits.maxBytes = MaxSaveContentBytes;
    limits.maxTotalElements = static_cast<uint32>(MaxSaveContentBytes);
    limits.maxWork =
        8 * (uint64{limits.maxTotalFields} + limits.maxTotalElements + limits.maxBytes);
    return limits;
}

// 내용으로 객체를 만들고 OnLoaded를 부른다. 오류는 그래프 로드의 것 그대로다.
Result<RootRef<SaveData>>
CreateSavedObject(ObjectRegistry& registry, const ObjectAccessContext& access,
                  const SaveDescription& description, Span<const uint8> content,
                  const SaveDataLoadOptions& options, Allocator& allocator, SaveDecodeHooks& hooks,
                  MissingMigration& missing) noexcept {
    using Out = RootRef<SaveData>;
    ObjectGraphLoadOptions load;
    load.hooks = &hooks;
    load.limits = SaveContentLimits();
    load.policy.undeclaredEnum = UndeclaredEnumPolicy::ReportAndDefault;
    load.policy.unknownField = UnknownFieldPolicy::SkipAndReport;
    load.policy.retypedField = RetypedFieldPolicy::SkipAndReport;
    load.policy.unknownClass = UnknownClassPolicy::ReportAndNull;
    load.policy.unknownStructType = UnknownStructTypePolicy::ReportAndClear;
    load.policy.transientField = TransientFieldPolicy::SkipAndReport;
    load.migrate = &NoteClassMigration;
    load.migrateStruct = &NoteStructMigration;
    load.migrationUser = &missing;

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

    ObjectGraphStage stage(allocator, registry, registry.Types(), access, load);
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

    if (options.beforeLoaded != nullptr) {
        if (auto adjusted = options.beforeLoaded(options.hookContext, root.Value().Handle());
            !adjusted) {
            return Result<Out>::Failure(adjusted.Error());
        }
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

    if (options.afterLoaded != nullptr) {
        if (auto checked = options.afterLoaded(options.hookContext, root.Value().Handle());
            !checked) {
            return Result<Out>::Failure(checked.Error());
        }
    }

    return root;
}

// 파일은 온전한데 지금 게임이 읽을 수 없는 경우를 가른다. NotFound는 "저장이 없음", Unsupported는
// "새 버전의 저장"이라는 뜻으로만 밖에 알린다. 섞이면 게임이 새 저장으로 덮거나 엉뚱한 안내를 한다.
ErrorCode ExplainLoadError(ErrorCode error, TypeId classId,
                           const MissingMigration& missing) noexcept {
    if (error == ErrorCode::NotFound) {
        Log::Error(LogSaveGame,
                   "The save data of the class {ClassId} uses a class or struct that is not "
                   "registered",
                   classId);
        return ErrorCode::DependencyFailed;
    }

    if (error == ErrorCode::Unsupported && missing.found) {
        Log::Error(LogSaveGame,
                   "The version of the type {TypeId} was raised from {Stored} to {Current} without "
                   "a migration, so the save data of the class {ClassId} cannot be read",
                   missing.type, missing.stored, missing.current, classId);
        return ErrorCode::DependencyFailed;
    }

    return error;
}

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
    options.limits = SaveContentLimits();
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
            if (type.Error() != ErrorCode::NotFound) {
                return Result<Out>::Failure(type.Error());
            }

            // NotFound로 알리면 게임이 "저장이 없다"로 읽고 새 저장으로 덮는다.
            Log::Error(LogSaveGame, "The class {ClassId} of the save data is not registered",
                       description.classId);
            return Result<Out>::Failure(ErrorCode::DependencyFailed);
        }

        const TypeId base = ObjectTypeIdOf<SaveData>();
        const TypeId expected = options.expectedType == TypeId{} ? base : options.expectedType;
        if (!type.Value().IsA(base) || !type.Value().IsA(expected)) {
            return Result<Out>::Failure(ErrorCode::TypeMismatch);
        }
    }

    SaveDecodeHooks hooks(issues);
    MissingMigration missing(types);
    auto loaded = CreateSavedObject(registry, access, description, content, options, allocator,
                                    hooks, missing);
    if (!loaded) {
        return Result<Out>::Failure(ExplainLoadError(loaded.Error(), description.classId, missing));
    }

    if (hooks.total != 0) {
        Log::Warning(LogSaveGame,
                     "{Count} values of the save data no longer match the class {ClassId} and were "
                     "replaced with defaults",
                     hooks.total, description.classId);
    }

    return loaded;
}

} // namespace rocks
