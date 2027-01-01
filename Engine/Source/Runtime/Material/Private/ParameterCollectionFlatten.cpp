#include <Core/Math/Color.h>
#include <Material/ParameterCollection.generated.h>
#include <Material/ParameterCollection.h>
#include <Material/ParameterCollectionFlatten.h>
#include <Object/ObjectRegistry.h>

// 파라미터 컬렉션 펼치기다(Docs/Design/MaterialSystem 9.7절, Docs/Design/Ignis 결정 IGD54).
namespace rocks {

namespace parameter_collection_flatten_file {

namespace {

// float4 하나에 묶는 scalar 수다(UE DivideAndRoundUp(ScalarParameters.Num(), 4)).
constexpr usize ScalarsPerVector = 4;

float& ComponentOf(Vec4& vector, usize component) noexcept {
    switch (component) {
    case 0:
        return vector.x;
    case 1:
        return vector.y;
    case 2:
        return vector.z;
    default:
        return vector.w;
    }
}

// layout의 자리에 value를 쓴다. parameterId가 앞의 last개 항목에 없으면 아무 일도 하지
// 않는다(UE는 override를 파라미터 id로 찾으므로, 없는 id의 override는 쓰이지 않는다).
template <typename Write>
void WriteEntry(const FlattenedParameterCollection& flat, usize last, Guid parameterId,
                bool wholeVector, Write write) noexcept {
    for (usize index = 0; index < last; ++index) {
        const material::MaterialCollectionEntry& entry = flat.entries[index];
        const bool whole = entry.component == material::MaterialCollectionWholeVector;
        if (whole == wholeVector && entry.parameterId == parameterId) {
            write(entry);
        }
    }
}

// 항목 하나를 이름·단계와 함께 더한다(세 배열의 길이는 늘 같다).
Result<void> AppendEntry(const material::MaterialCollectionEntry& entry, Name name, uint32 level,
                         FlattenedParameterCollection& out) noexcept {
    if (auto pushed = out.entries.TryPushBack(entry); !pushed) {
        return pushed;
    }

    if (auto pushed = out.names.TryPushBack(name); !pushed) {
        return pushed;
    }

    return out.levels.TryPushBack(level);
}

// 컬렉션 하나를 이어 쌓는다: 앞서 쌓은 base 항목에 이 컬렉션의 override를 덮고, 자기 항목을 더한다.
// 깊은 쪽부터 부르므로 잎에 가까운 override가 마지막에 이긴다.
Result<void> Append(const ParameterCollection& item, uint32 itemLevel,
                    FlattenedParameterCollection& out) noexcept {
    const usize inherited = out.entries.Size();
    // 같은 id의 override가 여럿이면 처음 것이 이기도록 뒤에서부터 쓴다(UE는 맵이라 하나다).
    for (usize at = item.scalarBaseOverrides.Size(); at-- > 0;) {
        const material::ScalarCollectionBaseOverride& change = item.scalarBaseOverrides[at];
        WriteEntry(out, inherited, change.parameterId, false,
                   [&](const material::MaterialCollectionEntry& entry) noexcept {
                       ComponentOf(out.vectors[entry.vector], entry.component) = change.value;
                   });
    }

    for (usize at = item.vectorBaseOverrides.Size(); at-- > 0;) {
        const material::VectorCollectionBaseOverride& change = item.vectorBaseOverrides[at];
        WriteEntry(out, inherited, change.parameterId, true,
                   [&](const material::MaterialCollectionEntry& entry) noexcept {
                       out.vectors[entry.vector] =
                           Vec4(change.value.r, change.value.g, change.value.b, change.value.a);
                   });
    }

    const usize scalarBase = out.vectors.Size();
    const usize scalarVectors = (item.scalars.Size() + ScalarsPerVector - 1) / ScalarsPerVector;
    if (auto sized = out.vectors.TryResize(scalarBase + scalarVectors); !sized) {
        return sized;
    }

    for (usize index = 0; index < item.scalars.Size(); ++index) {
        const usize vector = scalarBase + index / ScalarsPerVector;
        const usize component = index % ScalarsPerVector;
        ComponentOf(out.vectors[vector], component) = item.scalars[index].defaultValue;
        const material::MaterialCollectionEntry entry{
            item.scalars[index].id, static_cast<uint32>(vector), static_cast<uint8>(component)};
        if (auto pushed = AppendEntry(entry, item.scalars[index].name, itemLevel, out); !pushed) {
            return pushed;
        }
    }

    for (const material::VectorCollectionParameter& parameter : item.vectors) {
        const material::MaterialCollectionEntry entry{parameter.id,
                                                      static_cast<uint32>(out.vectors.Size()),
                                                      material::MaterialCollectionWholeVector};
        if (auto pushed = AppendEntry(entry, parameter.name, itemLevel, out); !pushed) {
            return pushed;
        }

        const LinearColor& value = parameter.defaultValue;
        if (auto pushed = out.vectors.TryPushBack(Vec4(value.r, value.g, value.b, value.a));
            !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

} // namespace

} // namespace parameter_collection_flatten_file

Result<void> FlattenParameterCollection(ObjectRegistry& registry, const ObjectAccessContext& access,
                                        ObjectHandle collection,
                                        FlattenedParameterCollection& out) noexcept {
    out.entries.Clear();
    out.names.Clear();
    out.levels.Clear();
    out.vectors.Clear();
    if (collection.IsNull()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 자기 → 가장 깊은 base 순이다.
    ObjectHandle chain[MaxParameterCollectionChain];
    usize depth = 0;
    for (ObjectHandle current = collection; !current.IsNull();) {
        if (depth == MaxParameterCollectionChain) {
            return Result<void>::Failure(ErrorCode::CorruptData);
        }

        auto borrow = registry.Resolve<ParameterCollection>(access, current);
        if (!borrow) {
            return Result<void>::Failure(borrow.Error());
        }

        auto pointer = borrow.Value().Get();
        if (!pointer) {
            return Result<void>::Failure(pointer.Error());
        }

        chain[depth++] = current;
        current = pointer.Value()->base.Handle();
    }

    for (usize level = depth; level-- > 0;) {
        auto borrow = registry.Resolve<ParameterCollection>(access, chain[level]);
        if (!borrow) {
            return Result<void>::Failure(borrow.Error());
        }

        auto pointer = borrow.Value().Get();
        if (!pointer) {
            return Result<void>::Failure(pointer.Error());
        }

        if (auto appended = parameter_collection_flatten_file::Append(
                *pointer.Value(), static_cast<uint32>(depth - 1 - level), out);
            !appended) {
            return appended;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
