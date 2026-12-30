#pragma once

#include <Object/FieldCodecHooks.h>

namespace rocks::editor::detail {

// 저장 집합 밖의 강한 참조를 모두 import로 쓴다(Docs/Design/RocksStrata/
// 17-StructuralChanges.ko.md 17.5절). 구조 기록의 스냅샷과 Actor 복제가 쓴다. 바깥 대상은 살아 있는
// 객체라 되살리는 쪽이 같은 handle을 준다.
struct ImportAllExternals final : FieldCodecHooks {
    Result<ExternalAdmission>
    AdmitExternalReference(const ExternalReferenceInfo&) noexcept override {
        return Result<ExternalAdmission>::Success(ExternalAdmission::Import);
    }
};

} // namespace rocks::editor::detail
