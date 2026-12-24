#include <Core/Algorithms.h>
#include <Core/Guid.h>
#include <Object/ClassRef.h>
#include <Object/TypeRegistry.h>
#include <WorldBodyEditor/ScriptClassCookSource.h>
#include <WorldBodyEditor/WorldBodyClassUses.h>

// 본문을 가진 에셋이 만들 수 있는 클래스다(Docs/Design/ScriptRuntime/54-EI11.ko.md 54.4절).
namespace rocks {

namespace world_body_class_uses {

// Guid 순·중복 없음으로 줄인다.
void SortUnique(Array<Guid>& values) noexcept {
    algo::Sort(values.View(),
               [](const Guid& left, const Guid& right) noexcept { return GuidLess(left, right); });
    usize kept = 0;
    for (usize index = 0; index < values.Size(); ++index) {
        if (kept == 0 || !(values[kept - 1] == values[index])) {
            values[kept++] = values[index];
        }
    }

    // 축소는 실패하지 않는다.
    (void)values.TryResize(kept);
}

} // namespace world_body_class_uses

Result<void> AddRegisteredClasses(TypeRegistry& types, Array<Guid>& values,
                                  Array<TypeId>& out) noexcept {
    // 원소마다 같은 값이 되풀이되므로 조회 전에 줄인다.
    world_body_class_uses::SortUnique(values);
    for (const Guid& value : values) {
        auto found = detail::CheckClassReferenceLease(types.Acquire(value), TypeId{}, nullptr);
        if (!found) {
            if (found.Error() == ErrorCode::OutOfMemory) {
                return Result<void>::Failure(found.Error());
            }

            continue;
        }

        if (auto pushed = out.TryPushBack(value); !pushed) {
            return pushed;
        }
    }

    world_body_class_uses::SortUnique(out);
    return Result<void>::Success();
}

Result<void> WriteScriptClassKeys(NuggetKeyWriter& writer, const ScriptClassCookSource* source,
                                  Span<const TypeId> types, Allocator& allocator) noexcept {
    struct Row {
        TypeId type{};
        ContentHash digest{};
    };

    Array<Row> rows(allocator);
    for (const TypeId& type : types) {
        if (source == nullptr) {
            break;
        }

        NuggetKeyWriter part;
        auto scripted = source->WriteClassKey(part, type);
        if (!scripted) {
            return Result<void>::Failure(scripted.Error());
        }

        if (!scripted.Value()) {
            continue;
        }

        auto digest = part.Finish();
        if (!digest) {
            return Result<void>::Failure(digest.Error());
        }

        if (auto pushed = rows.TryPushBack(Row{type, digest.Value()}); !pushed) {
            return pushed;
        }
    }

    writer.WriteList(rows.Size());
    for (const Row& row : rows) {
        writer.WriteGuid(row.type);
        writer.WriteDigest(row.digest);
    }

    return Result<void>::Success();
}

} // namespace rocks
