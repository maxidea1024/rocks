#include "ClassPickerTypesFixture.h"

#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>

namespace rocks::editor::class_picker_test {

ClassPickerTypes::ClassPickerTypes() noexcept : types(allocator), modules(types, allocator) {
    ready = RegisterWorldTypes(modules).IsOk() &&
            generated::WorldTestFixtures::RegisterModuleTypes(modules).IsOk();
}

} // namespace rocks::editor::class_picker_test
