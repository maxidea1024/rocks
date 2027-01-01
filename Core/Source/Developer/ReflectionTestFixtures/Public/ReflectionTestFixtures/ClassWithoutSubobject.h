#pragma once

#include <Core/Containers/Array.h>
#include <Core/Text/StringView.h>
#include <Meta/GeneratedType.h>
#include <Meta/TypeSchema.h>
#include <Object/RuntimeTypeOps.h>

// 클래스에서 선언 subobject를 지운 상태를 만드는 시험 도구다(Docs/Design/Prefab/
// 39-VanishedSubobjects.ko.md 16.46.9절). 리플렉션 클래스의 등록 입력을 베껴 선언과 그 소유 필드를
// 뺀다. 저장은 원래 클래스를 등록한 registry에서, 읽기는 이것을 등록한 registry에서 하면 "저장한 뒤
// 누군가 선언을 지웠다"와 같다. 이미 등록한 클래스의 token이 있으면
// TypeRegistry::RegisterRevision에 넘겨 스크립트를 다시 올린 상태를 만든다.
//
// 사용 예:
//   ClassWithoutSubobject changed(allocator);
//   REQUIRE(changed.Begin<SubobjectOwner>());
//   REQUIRE(changed.Remove("arm"));
//   REQUIRE(types.Register(changed.Schema(), changed.Ops()));
//
// 등록이 입력을 복사하므로 등록한 뒤에는 지워도 된다. 파생 클래스의 표는 기반 표를 이어받아야
// 하므로 원래 표를 가진 파생 클래스는 함께 등록할 수 없다.
namespace rocks::reflection_fixture {

class ClassWithoutSubobject {
public:
    explicit ClassWithoutSubobject(Allocator& allocator) noexcept
        : fields_(allocator), fieldOps_(allocator), subobjects_(allocator),
          subobjectOps_(allocator) {
    }

    // T의 등록 입력을 베낀다. 할당에 실패하면 거짓이다.
    template <class T>
    bool Begin() noexcept {
        schema_ = GeneratedType<T>::Schema();
        ops_ = GeneratedType<T>::Ops();
        return fields_.TryAppend(schema_.fields).IsOk() &&
               fieldOps_.TryAppend(ops_.fields).IsOk() &&
               subobjects_.TryAppend(schema_.subobjects).IsOk() &&
               subobjectOps_.TryAppend(ops_.subobjects).IsOk();
    }

    // 소유 필드 이름이 name인 선언을 뺀다. 그것에 붙도록 선언된 부분은 붙을 곳이 없어진다. 그런
    // 선언이 없으면 거짓이다.
    bool Remove(StringView name) noexcept {
        const usize index = IndexOf(name);
        if (index == subobjects_.Size()) {
            return false;
        }

        const Guid id = subobjects_[index].id;
        for (SubobjectSchema& entry : subobjects_) {
            if (entry.attachParent == static_cast<int32>(index)) {
                entry.attachParent = -1;
            } else if (entry.attachParent > static_cast<int32>(index)) {
                --entry.attachParent;
            }
        }

        bool removed =
            subobjects_.TryRemoveAt(index).IsOk() && subobjectOps_.TryRemoveAt(index).IsOk();
        for (usize field = 0; field < fields_.Size(); ++field) {
            if (fields_[field].id == id) {
                removed = removed && fields_.TryRemoveAt(field).IsOk();
                break;
            }
        }

        for (usize field = 0; field < fieldOps_.Size(); ++field) {
            if (fieldOps_[field].fieldId == id) {
                removed = removed && fieldOps_.TryRemoveAt(field).IsOk();
                break;
            }
        }

        return removed;
    }

    // name 선언을 Actor의 root 선언으로 만든다(root를 지운 클래스의 새 root).
    bool MakeRoot(StringView name) noexcept {
        const usize index = IndexOf(name);
        if (index == subobjects_.Size()) {
            return false;
        }

        subobjects_[index].flags |= static_cast<uint32>(SubobjectFlags::Root);
        subobjects_[index].attachParent = -1;
        return true;
    }

    // name 선언이 앞에 있는 parent 선언에 붙게 한다. 실제 클래스는 부착 부모를 적지 않은 장면
    // 부분을 root에 붙이므로, root를 바꾼 뒤 남은 부분을 그렇게 맞출 때 쓴다.
    bool Attach(StringView name, StringView parent) noexcept {
        const usize index = IndexOf(name);
        const usize target = IndexOf(parent);
        if (index == subobjects_.Size() || target >= index) {
            return false;
        }

        subobjects_[index].attachParent = static_cast<int32>(target);
        return true;
    }

    // 필드 name을 필수 필드로 만든다. 그런 필드가 없으면 거짓이다.
    bool Require(StringView name) noexcept {
        for (FieldSchema& field : fields_) {
            if (StringView(field.name.Data(), field.name.Size()) == name) {
                field.flags |= static_cast<uint32>(FieldFlags::Required);
                return true;
            }
        }

        return false;
    }

    // name 선언의 SubobjectGuid를 id로 바꾼다(같은 모양으로 지우고 새로 더한 것과 같다).
    bool ReplaceId(StringView name, const Guid& id) noexcept {
        const usize index = IndexOf(name);
        if (index == subobjects_.Size()) {
            return false;
        }

        const Guid before = subobjects_[index].id;
        subobjects_[index].id = id;
        subobjectOps_[index].id = id;
        for (FieldSchema& field : fields_) {
            field.id = field.id == before ? id : field.id;
        }

        for (RuntimeFieldOps& field : fieldOps_) {
            field.fieldId = field.fieldId == before ? id : field.fieldId;
        }

        return true;
    }

    // 기본값 덮기 hook을 뺀다. hook이 뺀 선언의 기본값을 정하면 만들기가 실패하므로 그때 부른다.
    void DropDefaultsHook() noexcept {
        ops_.initSubobjectDefaults = nullptr;
    }

    // 등록 입력이다. 이 객체가 사는 동안 유효하다.
    TypeSchema Schema() const noexcept {
        TypeSchema schema = schema_;
        schema.fields = fields_.View();
        schema.subobjects = subobjects_.View();
        return schema;
    }

    RuntimeTypeOps Ops() const noexcept {
        RuntimeTypeOps ops = ops_;
        ops.fields = fieldOps_.View();
        ops.subobjects = subobjectOps_.View();
        return ops;
    }

private:
    // 소유 필드 이름이 name인 선언 번호다(없으면 선언 수).
    usize IndexOf(StringView name) const noexcept {
        for (usize index = 0; index < subobjects_.Size(); ++index) {
            for (const FieldSchema& field : fields_) {
                if (field.id == subobjects_[index].id &&
                    StringView(field.name.Data(), field.name.Size()) == name) {
                    return index;
                }
            }
        }

        return subobjects_.Size();
    }

    TypeSchema schema_;
    RuntimeTypeOps ops_;
    Array<FieldSchema> fields_;
    Array<RuntimeFieldOps> fieldOps_;
    Array<SubobjectSchema> subobjects_;
    Array<RuntimeSubobjectOps> subobjectOps_;
};

} // namespace rocks::reflection_fixture
