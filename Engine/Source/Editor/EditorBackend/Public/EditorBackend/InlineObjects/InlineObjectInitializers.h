#pragma once

#include <Core/Containers/Array.h>
#include <EditorBackend/InlineObjects/InlineObjectInitializer.h>
#include <Object/NativeClass.h>

namespace rocks::editor {

// 타입마다 새 안쪽 객체를 고치는 함수의 테이블이다(Docs/Design/RocksStrata/64-InlineObjects.ko.md
// IO-D10). 겹치지 않는 id가 있어야 하는 타입(SmartObject 슬롯)이 등록한다. 등록한 타입의 파생에도
// 듣고, 기반의 함수부터 부른다. 셸은 ShellExtensions::RegisterInlineObjectInitializer로 건다. 소유
// 스레드에서만 쓰고, 함수 안에서 등록을 바꾸지 않는다.
//
// 사용 예:
//   InlineObjectInitializers initializers(allocator);
//   auto handle = initializers.Register(ObjectTypeIdOf<SmartObjectSlot>(),
//       InlineObjectInitializer::CreateStatic(&GiveSlotNewId));
//   AssetEditing editing(allocator, set, documents);
//   editing.SetInlineObjectInitializers(&initializers);
//   ...
//   initializers.Unregister(handle.Value());
class ROCKS_EDITORBACKEND_API InlineObjectInitializers final {
public:
    explicit InlineObjectInitializers(Allocator& allocator) noexcept;
    InlineObjectInitializers(const InlineObjectInitializers&) = delete;
    InlineObjectInitializers& operator=(const InlineObjectInitializers&) = delete;

    // type의 함수를 걸고 0이 아닌 등록 번호를 준다. 오류: 빈 type이나 묶이지 않은 함수
    // InvalidArgument, 같은 type AlreadyExists, 할당 실패.
    Result<uint64> Register(TypeId type, InlineObjectInitializer&& initializer) noexcept;

    // 등록을 뗀다. 모르는 번호면 아무것도 하지 않는다.
    void Unregister(uint64 handle) noexcept;

    // args.object의 타입에 맞는 함수를 기반부터 부른다. 오류: 타입 조회의 오류, 함수의 오류(뒤의
    // 함수는 부르지 않는다), 할당 실패.
    Result<void> Run(const InlineObjectInitializerArgs& args) const noexcept;

private:
    struct Entry {
        uint64 handle = 0;
        TypeId type{};
        InlineObjectInitializer initializer{};
    };

    const Entry* Find(TypeId type) const noexcept;

    Array<Entry> entries_;
    uint64 nextHandle_ = 1;
};

} // namespace rocks::editor
