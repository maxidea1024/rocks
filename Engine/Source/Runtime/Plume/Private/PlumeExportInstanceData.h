#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Object/ObjectHandle.h>
#include <Plume/PlumeBasicParticleData.h>
#include <Plume/PlumeUserObjectReader.h>

namespace rocks {

class PlumeSystemInstance;

// Export 포트의 인스턴스 데이터다(Docs/Design/Plume/09-DataPorts/09.15-Pu8f4ExportPort.ko.md
// 9.15.4절). 0으로 채운 블록에 InitInstance가 만들고 DestroyInstance가 없앤다.
// - instance: 경고 글·User 저장소를 읽는 인스턴스.
// - reader·userIndex·userLayout: handler binding 리더, 푼 저장소 번호(없으면 −1), 푼 때의 저장소
//   LayoutVersion.
// - handler: 이번 tick 앞 tick이 읽은 World handle(빈 handle이면 모으지 않는다).
// - warnedAsset: handler 자리의 에셋 값으로 마지막에 경고한 handle(같은 값이 이어지는 동안 경고
//   한 번 — 9.15.4절 World 객체 값).
// - gathered: 이번 tick 모음(모듈 allocator — 묶음보다 오래 산다).
struct PlumeExportInstanceData {
    explicit PlumeExportInstanceData(Allocator& allocator) noexcept
        : reader(allocator), gathered(allocator) {
    }

    const PlumeSystemInstance* instance = nullptr;
    PlumeUserObjectReader reader;
    int32 userIndex = -1;
    uint32 userLayout = 0;
    ObjectHandle handler;
    ObjectHandle warnedAsset;
    Array<PlumeBasicParticleData> gathered;
};

static_assert(alignof(PlumeExportInstanceData) <= 16, "port instance data is 16 byte aligned");

} // namespace rocks
