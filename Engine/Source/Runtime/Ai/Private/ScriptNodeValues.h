#pragma once

#include <Core/Result.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectHandle.h>
#include <Object/ObjectRegistry.h>
#include <Object/PropertyBag.h>
#include <Object/TypeLease.h>
#include <PropertyBinding/PropertyBagObjectLink.h>

namespace rocks {

// 만드는 중인 스크립트 객체의 필드에 노드별 값을 쓴다(Docs/Design/AiRuntime 14.9절 — `$init` 뒤,
// Awake 전). 멤버 이름이 필드 이름이고 종류와 형식이 같아야 한다. 맞지 않는 멤버는
// failed(desc, error)로 알리고 건너뛰며 나머지는 쓴다(AID108).
template <class Failed>
void WriteScriptNodeValues(ObjectRegistry& registry, const ObjectAccessContext& access,
                           ObjectHandle object, const TypeLease& type, const PropertyBag& values,
                           Failed&& failed) noexcept {
    for (const PropertyBagPropertyDesc& desc : values.Descs()) {
        auto link = PropertyBagObjectLink::ToObject(registry, access, type, values, desc);
        const Result<void> written = link ? link.Value().Write(registry, access, object, values)
                                          : Result<void>::Failure(link.Error());
        if (!written) {
            failed(desc, written.Error());
        }
    }
}

} // namespace rocks
