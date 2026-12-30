#pragma once

#include <AssetRuntime/BulkData.h>
#include <AssetRuntime/Package.h>
#include <Core/Containers/Array.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/Name.h>
#include <Meta/Annotations.h>
#include <Plume/PlumeRecordingCaptureMode.h>

namespace rocks {

// 시뮬레이션 기록 자산이다(Docs/Design/Plume/13-RecordingAndBaking.ko.md 13.1절, UE
// UNiagaraSimCache). 프레임 byte(frames) 형식은 PU13에서 정한다. 재생은 layoutHash가 컴파일 결과와
// 같을 때만 한다.
//
// 스레드: 자산 객체 Registry의 소유 스레드 전용이다.
ROCKS_CLASS()
class ROCKS_PLUME_API PlumeRecording final : public Asset {
    ROCKS_GENERATED_BODY()

public:
    explicit PlumeRecording(Allocator& allocator) noexcept : explicitAttributes(allocator) {
    }

    ROCKS_PROPERTY() ContentHash layoutHash;
    ROCKS_PROPERTY() float startTime = 0.0f;
    ROCKS_PROPERTY() float frameInterval = 0.0f;
    ROCKS_PROPERTY() int32 frameCount = 0;
    ROCKS_PROPERTY()
    PlumeRecordingCaptureMode attributeCaptureMode = PlumeRecordingCaptureMode::All;
    ROCKS_PROPERTY() Array<Name> explicitAttributes;
    ROCKS_PROPERTY() BulkDataRef frames;
};

} // namespace rocks
