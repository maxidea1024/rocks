#pragma once

#include <Core/Containers/Array.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Result.h>
#include <IgnisCore/Backend/BakeWorkSplitter.h>
#include <IgnisCore/Scene/BakeScene.h>
#include <IgnisCore/Volume/BakeVolumeField.h>
#include <IgnisCore/Volume/BakeVolumeTree.h>
#include <IgnisCore/Volume/BakedVolumeKey.h>

namespace rocks::ignis {

// 표본을 모두 넣은 field를 후처리해 볼륨 파일의 byte로 바꾸고 파일의 해시를 돌려준다. 최종 볼륨과
// 미리보기가 함께 쓴다(Docs/Design/Ignis 14.18.7·14.20.4절). field가 바뀐다.
//
// 실패: OutOfMemory, splitter의 오류.
Result<ContentHash> BuildBakedVolume(BakeVolumeField& field, const BakeScene& scene,
                                     const BakeVolumeTree& tree, const BakedVolumeKey& key,
                                     BakeWorkSplitter& splitter, Array<uint8>& bytes) noexcept;

} // namespace rocks::ignis
