#include <EnginePlume/PlumeUserPortObject.h>

#include <Core/Text/NamePool.h>
#include <Core/Text/StringView.h>
#include <Plume/PlumeStoredParameter.h>
#include <Plume/PlumeSystem.h>
#include <Plume/PlumeTypeClass.h>
#include <Plume/PlumeTypeLayout.h>
#include <Plume/PlumeTypeRegistry.h>

// 시스템의 DataPort User 매개변수 기본 객체 찾기다(Docs/Design/Plume/09-DataPorts/
// 09.10-Pu8dPortRuntime.ko.md 9.10.7절).
namespace rocks {

Result<ObjectHandle> PlumeUserPortObject(const PlumeSystem& system, NamePool& names,
                                         StringView name) noexcept {
    const Span<const ObjectHandle> objects = system.userParameterObjects.View();
    usize nextObject = 0;
    for (const PlumeStoredParameter& stored : system.userParameters) {
        auto typeText = names.Acquire(stored.type);
        if (!typeText) {
            return Result<ObjectHandle>::Failure(typeText.Error());
        }

        auto type = PlumeTypeRegistry::Find(typeText.Value().View());
        if (!type) {
            return Result<ObjectHandle>::Failure(type.Error());
        }

        const PlumeTypeClass typeClass = PlumeTypeRegistry::Layout(type.Value())->typeClass;
        if (typeClass != PlumeTypeClass::Object && typeClass != PlumeTypeClass::DataPort) {
            continue;
        }

        if (nextObject >= objects.Size()) {
            return Result<ObjectHandle>::Failure(ErrorCode::CorruptData);
        }

        auto nameText = names.Acquire(stored.name);
        if (!nameText) {
            return Result<ObjectHandle>::Failure(nameText.Error());
        }

        if (typeClass == PlumeTypeClass::DataPort &&
            EqualsIgnoringAsciiCase(nameText.Value().View(), name)) {
            return Result<ObjectHandle>::Success(objects[nextObject]);
        }

        ++nextObject;
    }

    return Result<ObjectHandle>::Success(ObjectHandle{});
}

} // namespace rocks
