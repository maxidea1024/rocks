#pragma once

#include <AudioAssets/WaveTableBankData.h>
#include <Core/Text/String.h>
#include <EngineAudio/SoundGraphArgument.h>
#include <Object/AssetId.h>
#include <SoundGraph/SoundGraphTypes.h>

// AudioComponent가 쥐는 SoundGraph 파라미터 값이다(Docs/Design/AudioSystem 3.63.15절). 저장하지
// 않는다.
namespace rocks {

// 코드로 정한 파라미터 하나다. 저장된 값보다 먼저다.
struct ComponentGraphParameter {
    explicit ComponentGraphParameter(Allocator& allocator) noexcept : name(allocator) {
    }

    String name;
    SoundGraphArgument argument;
};

// 저장된 파라미터가 쓰는 에셋 하나의 로드 결과다. 자리 번호는 slot 순서와 같다. 로드 전이나
// 실패면 값이 비어 있다.
struct ComponentGraphAsset {
    AssetId asset;
    // WaveTableBank로 요청했는가다(거짓이면 clip).
    bool isBank = false;
    soundgraph::SoundGraphClip clip;
    WaveTableBankRef bank;
};

} // namespace rocks
