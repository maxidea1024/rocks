#include <AssetDatabase/ScriptClassTags.h>

#include <AssetRuntime/PackageTags.h>
#include <Core/Text/StringBuilder.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <ReflectionText/TextVisit.h>
#include "TagFieldWalk.h"

namespace rocks {

namespace {

constexpr usize ScriptClassTagBytes = 64;

// 필드가 클래스 참조나 내용 값(InstancedStruct·PropertyBag — 담긴 struct가 가질 수 있다)인지다.
bool HoldsClassReference(const FieldSchema& field) noexcept {
    const ValueKind target = FieldTargetType(field).kind;
    return target == ValueKind::ClassReference || ValueKindHoldsContent(target) ||
           FieldKeyType(field).kind == ValueKind::ClassReference;
}

// type이 Sparks 클래스거나 등록되지 않은 타입이면 태그를 더한다.
Result<void> AddScriptClass(TypeRegistry& types, TypeId type, Allocator& allocator,
                            AssetTagSink& sink) noexcept {
    auto lease = types.Acquire(type);
    if (!lease && lease.Error() != ErrorCode::NotFound) {
        return Result<void>::Failure(lease.Error());
    }

    if (lease && !HasFlag(lease.Value().Schema().flags, TypeFlags::Script)) {
        return Result<void>::Success();
    }

    StringBuilder<ScriptClassTagBytes> text(allocator);
    if (auto made = text.TryAppendFormat("{}", type); !made) {
        return made;
    }

    return sink.Add(ScriptClassTagKey, text.View());
}

class ScriptClassVisitor final : public FieldPathVisitor {
public:
    ScriptClassVisitor(TypeRegistry& types, Allocator& allocator, AssetTagSink& sink) noexcept
        : FieldPathVisitor(allocator), types_(types), allocator_(allocator), sink_(sink) {
    }

protected:
    Result<void> OnValue(const FieldValue& value) noexcept override {
        if (value.kind != ValueKind::ClassReference || value.guid == Guid{}) {
            return Result<void>::Success();
        }

        for (const Step& step : Path()) {
            if (step.editorOnly) {
                return Result<void>::Success();
            }
        }

        return AddScriptClass(types_, value.guid, allocator_, sink_);
    }

private:
    TypeRegistry& types_;
    Allocator& allocator_;
    AssetTagSink& sink_;
};

} // namespace

Result<void> CollectScriptClassTags(ObjectRegistry& registry, const ObjectAccessContext& access,
                                    ObjectHandle package, Allocator& allocator,
                                    AssetTagSink& sink) noexcept {
    // 쿠킹 쓰기가 빼는 객체와 같은 규칙이다(WritePackage의 export 고르기).
    constexpr uint32 LeftOut = UnsaveableTypeFlags | static_cast<uint32>(TypeFlags::EditorOnly);
    struct Level {
        ObjectHandle object{};
        bool leftOut = false;
    };

    // 타입마다 답이 같다(값을 돌지 않아도 되는 타입이 대부분이다).
    struct Known {
        TypeId type{};
        bool carries = false;
    };

    Array<ObjectHandle> inners(allocator);
    if (auto collected = registry.CollectInners(access, package, InnerOrder::DepthFirst, inners);
        !collected) {
        return collected;
    }

    Array<Level> path(allocator);
    Array<Known> known(allocator);
    if (auto pushed = path.TryPushBack(Level{package, false}); !pushed) {
        return pushed;
    }

    for (const ObjectHandle inner : inners) {
        auto outer = registry.GetOuter(access, inner);
        if (!outer) {
            return Result<void>::Failure(outer.Error());
        }

        // DepthFirst라 바깥 객체는 늘 경로 위에 있다.
        while (path.Size() > 1 && !(path[path.Size() - 1].object == outer.Value())) {
            (void)path.TryPopBack();
        }

        auto type = registry.AcquireType(access, inner);
        if (!type) {
            return Result<void>::Failure(type.Error());
        }

        bool leftOut = path[path.Size() - 1].leftOut;
        if (!leftOut) {
            auto unsaveable = IsUnsaveableObject(registry, access, inner, type.Value(), LeftOut);
            if (!unsaveable) {
                return Result<void>::Failure(unsaveable.Error());
            }

            leftOut = unsaveable.Value();
        }

        if (auto pushed = path.TryPushBack(Level{inner, leftOut}); !pushed) {
            return pushed;
        }

        if (leftOut) {
            continue;
        }

        const TypeId id = type.Value().Id();
        const Known* answer = nullptr;
        for (const Known& row : known) {
            answer = row.type == id ? &row : answer;
        }

        if (answer == nullptr) {
            if (auto added = AddScriptClass(registry.Types(), id, allocator, sink); !added) {
                return added;
            }

            auto carries = TypeMayCarryField(type.Value(), HoldsClassReference, allocator);
            if (!carries) {
                return Result<void>::Failure(carries.Error());
            }

            if (auto pushed = known.TryPushBack(Known{id, carries.Value()}); !pushed) {
                return pushed;
            }

            answer = &known[known.Size() - 1];
        }

        if (!answer->carries) {
            continue;
        }

        ScriptClassVisitor visitor(registry.Types(), allocator, sink);
        reflection_text::TextCodecOptions options;
        // 저장되는 값만 본다(AssetBundleTags와 같은 순회다).
        options.use = reflection_text::TextUse::Report;
        options.skipFieldsWithoutText = true;
        const auto target = reflection_text::AssignmentTarget::Live(registry, access, inner);
        if (auto visited = reflection_text::VisitValues(target, visitor, options); !visited) {
            return visited;
        }
    }

    return Result<void>::Success();
}

Result<uint32> AppendTypeTags(const AssetIndexEntry& entry, StringView tagKey,
                              Array<TypeId>& out) noexcept {
    uint32 invalid = 0;
    for (const PackageTag& tag : entry.tags) {
        if (tag.key.View() != tagKey) {
            continue;
        }

        auto parsed = TryParseGuid(tag.value.View());
        if (!parsed) {
            ++invalid;
            continue;
        }

        if (auto pushed = out.TryPushBack(parsed.Value()); !pushed) {
            return Result<uint32>::Failure(pushed.Error());
        }
    }

    return Result<uint32>::Success(invalid);
}

} // namespace rocks
