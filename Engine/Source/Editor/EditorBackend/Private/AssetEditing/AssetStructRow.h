#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <EditorBackend/AssetEditing/AssetStructPlace.h>
#include <Object/ObjectRegistry.h>
#include <Object/PropertyPath.h>
#include <Object/ValueLocation.h>

namespace rocks::editor::detail {

// AssetStructPlace가 가리키는 줄을 지금 에셋에서 찾은 것이다(Docs/Design/IkRig 6.11절).
//
//   AssetStructRow row;
//   if (auto found = row.Find(registry, access, place); !found) { return found; }
//   auto saved = row.Save(registry, access, allocator, bytes);
class AssetStructRow {
public:
    // 오류: 이름이 적힌 줄이 없음 NotFound, 줄이 struct가 아님 TypeMismatch, 경로의 오류.
    Result<void> Find(ObjectRegistry& registry, const ObjectAccessContext& access,
                      const AssetStructPlace& place) noexcept;

    // 줄의 struct다.
    TypeId Type() const noexcept {
        return location_.TargetType();
    }

    // 줄을 담은 최상위 필드다.
    Guid Field() const noexcept {
        return path_.steps[0].fieldId;
    }

    TypeId ObjectType() const noexcept {
        return objectType_;
    }

    // field 값의 주소에서 줄의 주소를 얻는다. 줄이 없어졌으면 null이다.
    void* At(void* field) const noexcept {
        return ResolveValueSteps(location_.Steps(), field);
    }

    // 줄의 값을 Record로 읽는다.
    Result<void> Save(ObjectRegistry& registry, const ObjectAccessContext& access,
                      Allocator& allocator, Array<uint8>& out) const noexcept;

private:
    ObjectHandle object_{};
    TypeId objectType_{};
    PropertyPathBuffer path_;
    ValueLocation location_;
};

} // namespace rocks::editor::detail
