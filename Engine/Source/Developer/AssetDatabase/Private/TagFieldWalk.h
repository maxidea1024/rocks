#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Meta/TypeSchema.h>
#include <Object/TypeLease.h>
#include <ReflectionText/TextVisit.h>

// 저장하는 객체의 값에서 색인 태그를 만드는 수집기(AssetBundleTags·ScriptClassTags)가 함께 쓰는
// 순회 부품이다. 찾는 값을 담을 수 없는 타입은 순회하지 않고(TypeMayCarryField), 순회할 때는
// 뿌리에서 지금 값까지의 필드 단계를 알 수 있다(FieldPathVisitor).
namespace rocks {

// 필드가 스스로 찾는 값을 담는지다(하위 struct의 멤버는 TypeMayCarryField가 따로 묻는다).
using TagFieldPredicate = bool (*)(const FieldSchema& field) noexcept;

// type의 필드나 그 하위 struct의 필드 가운데 carries가 참인 것이 있는지다. 저장마다 모든 에셋의
// 값을 돌지 않으려고 먼저 묻는다. 오류: 할당 실패.
//
// 사용 예:
//   auto carries = TypeMayCarryField(lease, HoldsClassReference, allocator);
//   if (!carries || !carries.Value()) { ... 순회하지 않는다 ... }
Result<bool> TypeMayCarryField(const TypeLease& type, TagFieldPredicate carries,
                               Allocator& allocator) noexcept;

// 값 순회에서 필드 단계를 쌓는 visitor다. 파생은 값 하나마다 불리는 OnValue에서 Path로 그 값까지의
// 필드(뿌리부터)를 본다. Map의 키도 그 필드 단계 안에서 OnValue로 온다.
//
// 사용 예:
//   class Finder final : public FieldPathVisitor {
//       Result<void> OnValue(const FieldValue& value) noexcept override { ... Path() ... }
//   };
class FieldPathVisitor : public reflection_text::ValueVisitor {
public:
    // 경로의 필드 한 단계다. open은 그 필드 값 안에서 열린 묶음(struct·배열·집합·사전) 수다. 묶음이
    // 모두 닫히거나 단일 값이 끝나면 단계를 내린다.
    struct Step {
        const FieldSchema* field = nullptr;
        bool editorOnly = false;
        uint32 open = 0;
    };

    explicit FieldPathVisitor(Allocator& allocator) noexcept : steps_(allocator) {
    }

    Result<void> BeginStruct() noexcept final;
    Result<void> EndStruct() noexcept final;
    Result<void> Field(StringView name, const FieldSchema& field, uint32 flags) noexcept final;
    Result<void> Value(const FieldValue& value) noexcept final;
    Result<void> Absent() noexcept final;
    Result<void> Bytes(Span<const uint8> bytes) noexcept final;
    Result<void> BeginArray(usize count) noexcept final;
    Result<void> EndArray() noexcept final;
    Result<void> BeginSet(usize count) noexcept final;
    Result<void> EndSet() noexcept final;
    Result<void> BeginMap(usize count) noexcept final;
    Result<void> MapKey(const FieldValue& key) noexcept final;
    Result<void> EndMap() noexcept final;
    Result<void> Instanced(TypeId type, StringView toolName) noexcept final;

protected:
    // 단일 값이나 Map 키 하나다. 실패를 돌려주면 순회가 그 오류로 끝난다.
    virtual Result<void> OnValue(const FieldValue& value) noexcept = 0;

    Span<const Step> Path() const noexcept {
        return steps_.View();
    }

private:
    void Open() noexcept;
    void Close() noexcept;
    void Complete() noexcept;

    Array<Step> steps_;
};

} // namespace rocks
