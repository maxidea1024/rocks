// 질의 매개변수 수집이다(Docs/Design/AiRuntime 13.5절 — UE FEQSParamsExporter).
#include "../AiLog.h"
#include <Ai/DataProviders/AiDataProviderBoolValue.generated.h>
#include <Ai/DataProviders/AiDataProviderBoolValue.h>
#include <Ai/DataProviders/AiDataProviderFloatValue.generated.h>
#include <Ai/DataProviders/AiDataProviderFloatValue.h>
#include <Ai/DataProviders/AiDataProviderIntValue.generated.h>
#include <Ai/DataProviders/AiDataProviderIntValue.h>
#include <Ai/DataProviders/AiDataProviderQueryParams.generated.h>
#include <Ai/DataProviders/AiDataProviderQueryParams.h>
#include <Ai/Eqs/EnvQuery.generated.h>
#include <Ai/Eqs/EnvQuery.h>
#include <Ai/Eqs/EnvQueryNode.generated.h>
#include <Ai/Eqs/EnvQueryNode.h>
#include <Ai/Eqs/EnvQueryOption.generated.h>
#include <Ai/Eqs/EnvQueryOption.h>
#include <Ai/Eqs/EnvQueryParamCollect.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectRegistry.h>
#include <Object/PropertyPath.h>
#include <Object/RuntimeTypeOps.h>
#include <Object/TypeLease.h>
#include <Object/TypeRegistry.h>

namespace rocks {

namespace {

// 노드 안 노드(Composite 자식) 깊이 상한이다(순환 에셋을 끝없이 돌지 않게).
constexpr uint32 MaxEqsParamNodeDepth = 32;
// 원소 경로 글자(`필드[번호]`)의 상한이다(필드 이름은 식별자라 짧다).
constexpr usize MaxEqsParamPathBytes = 256;

// 질의가 요구하는 매개변수 하나다.
struct EqsRequiredParam {
    Name name;
    AiParamType type = AiParamType::Float;
    float defaultValue = 0.0f;
};

// option·노드 필드를 돌며 요구 매개변수를 모은다.
class EqsParamCollector {
public:
    EqsParamCollector(ObjectRegistry& assets, const ObjectAccessContext& access,
                      Allocator& allocator, Array<EqsRequiredParam>& found) noexcept
        : assets_(assets), access_(access), allocator_(allocator), found_(found) {
    }

    Result<void> CollectNode(ObjectHandle node, uint32 depth) noexcept {
        if (node.IsNull()) {
            return Result<void>::Success();
        }

        if (depth > MaxEqsParamNodeDepth) {
            Log::Error(LogEqs, "EQS query nodes nest deeper than {Max}; parameter collection stops",
                       MaxEqsParamNodeDepth);
            return Result<void>::Failure(ErrorCode::CapacityExceeded);
        }

        auto type = assets_.AcquireType(access_, node);
        if (!type) {
            return Result<void>::Failure(type.Error());
        }

        // 파생 스키마는 기반 필드를 함께 담는다(펼친 표 — UE PropertyLink).
        for (const FieldSchema& field : type.Value().Schema().fields) {
            const StringView name(field.name.Data(), field.name.Size());
            Result<void> collected = Result<void>::Success();
            if (field.value.kind == ValueKind::Struct) {
                const TypeId valueType = field.value.type;
                if (valueType == TypeIdOf<AiDataProviderIntValue>()) {
                    collected = CollectValue(node, name, AiParamType::Int);
                } else if (valueType == TypeIdOf<AiDataProviderFloatValue>()) {
                    collected = CollectValue(node, name, AiParamType::Float);
                } else if (valueType == TypeIdOf<AiDataProviderBoolValue>()) {
                    collected = CollectValue(node, name, AiParamType::Bool);
                }
            } else if (field.value.kind == ValueKind::Array &&
                       field.element.kind == ValueKind::ObjectReference &&
                       IsNodeType(field.element.type)) {
                collected = CollectNodes(node, name, depth);
            }

            if (!collected) {
                return collected;
            }
        }

        return Result<void>::Success();
    }

private:
    bool IsNodeType(TypeId type) noexcept {
        if (type == TypeId{}) {
            return false;
        }

        auto derived = assets_.Types().IsA(type, TypeIdOf<EnvQueryNode>());
        return derived && derived.Value();
    }

    // struct 형식이 AiDataProviderQueryParams이거나 그 파생인지다(UE Cast — TypeRegistry::IsA는
    // 클래스만 받아 struct base 사슬을 직접 따른다).
    Result<bool> IsQueryParamsType(const TypeLease& type) noexcept {
        const TypeId target = TypeIdOf<AiDataProviderQueryParams>();
        TypeId current = type.Id();
        for (uint32 depth = 0; depth <= MaxEqsParamNodeDepth && current != TypeId{}; ++depth) {
            if (current == target) {
                return Result<bool>::Success(true);
            }

            auto lease = assets_.Types().AcquireValueType(current, TypeKind::Struct);
            if (!lease) {
                return Result<bool>::Failure(lease.Error());
            }

            current = lease.Value().Schema().baseType;
        }

        return Result<bool>::Success(false);
    }

    // text 경로로 node의 값을 읽는다.
    Result<void> ReadPath(ObjectHandle node, StringView text, FieldValue& out) noexcept {
        PropertyPathBuffer path;
        if (auto parsed = ParsePropertyPath(assets_, access_, node, text, path); !parsed) {
            return parsed;
        }

        return PathRead(assets_, access_, node, path.View(), out);
    }

    Result<void> MakePath(StringView field, StringView suffix, String& out) noexcept {
        out.Clear();
        if (auto appended = out.TryAppend(field); !appended) {
            return appended;
        }

        return out.TryAppend(suffix);
    }

    // data provider 값 struct 필드 하나다(UE AddNamedValuesFromObject의 struct 갈래).
    Result<void> CollectValue(ObjectHandle node, StringView field, AiParamType type) noexcept {
        String text(allocator_);
        if (auto made = MakePath(field, ".binding", text); !made) {
            return made;
        }

        PropertyPathBuffer bindingPath;
        if (auto parsed = ParsePropertyPath(assets_, access_, node, text.View(), bindingPath);
            !parsed) {
            return parsed;
        }

        auto binding = PathReadInstancedType(assets_, access_, node, bindingPath.View());
        if (!binding) {
            return Result<void>::Failure(binding.Error());
        }

        // 비었거나 QueryParams 파생이 아니면 매개변수가 아니다(UE Cast).
        if (!binding.Value().IsValid()) {
            return Result<void>::Success();
        }

        auto isParams = IsQueryParamsType(binding.Value());
        if (!isParams) {
            return Result<void>::Failure(isParams.Error());
        }

        if (!isParams.Value()) {
            return Result<void>::Success();
        }

        FieldValue name(allocator_);
        if (auto made = MakePath(field, ".binding.paramName", text); !made) {
            return made;
        }

        if (auto read = ReadPath(node, text.View(), name); !read) {
            return read;
        }

        if (name.name.IsNone()) {
            return Result<void>::Success();
        }

        // 같은 이름은 처음 요구한 형식이 기준이다(UE HasNamedValue).
        for (const EqsRequiredParam& existing : found_) {
            if (existing.name == name.name) {
                return Result<void>::Success();
            }
        }

        FieldValue fallback(allocator_);
        if (auto made = MakePath(field, ".defaultValue", text); !made) {
            return made;
        }

        if (auto read = ReadPath(node, text.View(), fallback); !read) {
            return read;
        }

        EqsRequiredParam required;
        required.name = name.name;
        required.type = type;
        switch (type) {
        case AiParamType::Int:
            // UE는 int bit를 float로 읽는다 — Rocks는 값 그대로다(13.12절 차이 2).
            required.defaultValue = static_cast<float>(fallback.signedInteger);
            break;
        case AiParamType::Float:
            required.defaultValue = fallback.float32;
            break;
        case AiParamType::Bool:
            required.defaultValue = fallback.boolean ? 1.0f : -1.0f;
            break;
        }

        return found_.TryPushBack(required);
    }

    // EnvQueryNode 원소 배열 필드다(UE AddNamedValuesFromObject의 배열 갈래 — Composite 자식).
    Result<void> CollectNodes(ObjectHandle node, StringView field, uint32 depth) noexcept {
        PropertyPathBuffer arrayPath;
        if (auto parsed = ParsePropertyPath(assets_, access_, node, field, arrayPath); !parsed) {
            return parsed;
        }

        auto count = PathCount(assets_, access_, node, arrayPath.View());
        if (!count) {
            return Result<void>::Failure(count.Error());
        }

        FieldValue element(allocator_);
        for (usize index = 0; index < count.Value(); ++index) {
            char storage[MaxEqsParamPathBytes];
            FixedStringBuilder text{Span<char>(storage)};
            if (auto formatted = text.TryAppendFormat("{}[{}]", field, index); !formatted) {
                return formatted;
            }

            if (auto read = ReadPath(node, text.View(), element); !read) {
                return read;
            }

            if (auto collected = CollectNode(element.reference, depth + 1); !collected) {
                return collected;
            }
        }

        return Result<void>::Success();
    }

    ObjectRegistry& assets_;
    const ObjectAccessContext& access_;
    Allocator& allocator_;
    Array<EqsRequiredParam>& found_;
};

// query의 (생성기, 시험들)을 option마다 모은다.
Result<void> CollectEqsRequiredParams(ObjectRegistry& assets, const ObjectAccessContext& access,
                                      ObjectHandle query, Allocator& allocator,
                                      Array<EqsRequiredParam>& found) noexcept {
    Array<ObjectHandle> options(allocator);
    {
        auto borrowed = assets.Resolve<EnvQuery>(access, query);
        if (!borrowed) {
            return Result<void>::Failure(borrowed.Error());
        }

        auto data = borrowed.Value().Get();
        if (!data) {
            return Result<void>::Failure(data.Error());
        }

        if (auto copied = options.TryAppend(data.Value()->options.View()); !copied) {
            return copied;
        }
    }

    EqsParamCollector collector(assets, access, allocator, found);
    Array<ObjectHandle> tests(allocator);
    for (const ObjectHandle option : options) {
        if (option.IsNull()) {
            continue;
        }

        ObjectHandle generator;
        tests.Clear();
        {
            auto borrowed = assets.Resolve<EnvQueryOption>(access, option);
            if (!borrowed) {
                return Result<void>::Failure(borrowed.Error());
            }

            auto data = borrowed.Value().Get();
            if (!data) {
                return Result<void>::Failure(data.Error());
            }

            generator = data.Value()->generator.Handle();
            if (auto copied = tests.TryAppend(data.Value()->tests.View()); !copied) {
                return copied;
            }
        }

        // 생성기가 없는 option은 시험까지 건너뛴다(UE continue).
        if (generator.IsNull()) {
            continue;
        }

        if (auto collected = collector.CollectNode(generator, 0); !collected) {
            return collected;
        }

        for (const ObjectHandle test : tests) {
            if (auto collected = collector.CollectNode(test, 0); !collected) {
                return collected;
            }
        }
    }

    return Result<void>::Success();
}

// 이름의 요구 매개변수다(없으면 null).
const EqsRequiredParam* FindEqsRequiredParam(const Array<EqsRequiredParam>& found,
                                             Name name) noexcept {
    for (const EqsRequiredParam& candidate : found) {
        if (candidate.name == name) {
            return &candidate;
        }
    }

    return nullptr;
}

// 요구 매개변수의 새 항목이다(기본값, 형식대로 filter).
Result<AiDynamicParam> MakeEqsDynamicParam(Allocator& allocator,
                                           const EqsRequiredParam& required) noexcept {
    AiDynamicParam made(allocator);
    made.paramName = required.name;
    made.paramType = required.type;
    made.value = required.defaultValue;
    if (auto configured = made.ConfigureBlackboardKey(); !configured) {
        return Result<AiDynamicParam>::Failure(configured.Error());
    }

    return Result<AiDynamicParam>::Success(Move(made));
}

} // namespace

Result<void> CollectEnvQueryParams(ObjectRegistry& assets, const ObjectAccessContext& access,
                                   ObjectHandle query, Array<AiDynamicParam>& params) noexcept {
    // UE QueryConfig.Reset().
    if (query.IsNull()) {
        params.Clear();
        return Result<void>::Success();
    }

    Allocator& allocator = params.GetAllocator();
    Array<EqsRequiredParam> found(allocator);
    if (auto collected = CollectEqsRequiredParams(assets, access, query, allocator, found);
        !collected) {
        return collected;
    }

    // 할당이 드는 준비를 먼저 끝내고(실패하면 params는 그대로 — 13.5절) 할당 없이 적용한다.
    // 형식이 바뀐 이름은 새 형식·기본값·빈 key로 바꾼다(UE는 옛 형식을 둔다 — 13.12절 차이 3).
    Array<AiDynamicParam> replacements(allocator);
    Array<usize> replacedAt(allocator);
    for (usize index = 0; index < params.Size(); ++index) {
        const EqsRequiredParam* required = FindEqsRequiredParam(found, params[index].paramName);
        if (required == nullptr || required->type == params[index].paramType) {
            continue;
        }

        auto made = MakeEqsDynamicParam(allocator, *required);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        if (auto kept = replacements.TryPushBack(Move(made.Value())); !kept) {
            return kept;
        }

        if (auto kept = replacedAt.TryPushBack(index); !kept) {
            return kept;
        }
    }

    // 없는 이름은 발견 순서로 끝에 더한다.
    Array<AiDynamicParam> added(allocator);
    for (const EqsRequiredParam& required : found) {
        bool present = false;
        for (const AiDynamicParam& param : params) {
            present = present || param.paramName == required.name;
        }

        if (present) {
            continue;
        }

        auto made = MakeEqsDynamicParam(allocator, required);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        if (auto kept = added.TryPushBack(Move(made.Value())); !kept) {
            return kept;
        }
    }

    if (auto reserved = params.TryReserve(params.Size() + added.Size()); !reserved) {
        return reserved;
    }

    // 적용(할당 없음): 바꾸기 → 필요 없는 이름 빼기(뒤에서부터) → 더하기.
    for (usize index = 0; index < replacements.Size(); ++index) {
        params[replacedAt[index]] = Move(replacements[index]);
    }

    for (usize index = params.Size(); index > 0; --index) {
        if (FindEqsRequiredParam(found, params[index - 1].paramName) == nullptr) {
            (void)params.TryRemoveAt(index - 1);
        }
    }

    for (AiDynamicParam& param : added) {
        (void)params.TryPushBack(Move(param));
    }

    return Result<void>::Success();
}

} // namespace rocks
