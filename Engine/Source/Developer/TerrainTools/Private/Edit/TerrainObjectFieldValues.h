#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Meta/TypeSchema.h>
#include <Object/DetachedPath.h>
#include <Object/ObjectHandle.h>
#include <Terrain/TerrainAllocator.h>

namespace rocks {

class World;

// 객체 하나에서 떠 둔 리플렉션 필드 값이다(Docs/Design/Terrain 8.9.8절, 9.8.3절). 원래 객체를 지운
// 뒤에 새로 만든 객체에 쓸 수 있다. 하위 클래스가 더한 필드까지 담는다. 저장하지 않는
// 값(Transient)과 이벤트는 담지 않는다.
//
// 사용 예:
//   TerrainObjectFieldValues values;
//   if (values.Capture(world, component, TerrainObjectFieldValues::Fields::Edited)) { ... }
//   (void)values.Apply(world, made);
class TerrainObjectFieldValues {
public:
    TerrainObjectFieldValues() noexcept = default;
    TerrainObjectFieldValues(TerrainObjectFieldValues&&) noexcept = default;
    TerrainObjectFieldValues& operator=(TerrainObjectFieldValues&&) noexcept = default;

    // 담을 필드다.
    enum class Fields : uint8 {
        // 저장하는 값 모두다. 엔진이 유지하는 값(ReadOnly이고 편집할 수 없는 것)은 뺀다.
        Saved,
        // Inspector에서 고칠 수 있는 값만이다. 자료에서 계산한 값은 뺀다.
        Edited
    };

    // source의 값을 깊은 복사로 담는다(앞에 담은 것은 버린다). 오류: 형 찾기와 읽기의 오류. 다른
    // 객체를 강하게 가리키는 필드는 사본이 무엇을 가리켜야 할지 정할 수 없어 Unsupported이고 필드
    // 이름을 Error로 남긴다. 오류면 비어 있다.
    Result<void> Capture(World& world, ObjectHandle source, Fields which) noexcept;

    // 담은 값을 같은 형의 target에 쓴다. 비어 있으면 아무것도 하지 않는다. 편집 통지와 Transaction
    // 밖의 쓰기이고 target 형의 적용 hook은 불린다. 새로 만든 객체에 쓴다. 오류: 형이 다르면
    // TypeMismatch, 쓰기의 오류. 오류면 target은 바뀌지 않는다.
    Result<void> Apply(World& world, ObjectHandle target) const noexcept;

    bool IsEmpty() const noexcept {
        return fields_.IsEmpty();
    }

private:
    TypeId type_{};
    Array<Guid> fields_{TerrainAllocator()};
    Array<UniquePtr<DetachedValue>> values_{TerrainAllocator()};
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
