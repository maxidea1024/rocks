#pragma once

#include <Core/Memory/SystemAllocator.h>
#include <Object/ModuleRegistration.h>
#include <Object/NativeClass.h>
#include <Object/TypeRegistry.h>
#include <TestSupport/Test.h>
#include <World/World.h>

// 클래스 고르기 시험이 함께 쓰는 타입 등록부다(Docs/Design/RocksStrata 56.5절): World 타입과 시험
// 타입.
namespace rocks::editor::class_picker_test {

struct ClassPickerTypes {
    ClassPickerTypes() noexcept;

    ~ClassPickerTypes() noexcept {
        CHECK(modules.Unregister().IsOk());
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    bool ready = false;
};

} // namespace rocks::editor::class_picker_test
