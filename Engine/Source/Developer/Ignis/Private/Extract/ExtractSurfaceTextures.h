#pragma once

#include "../Texture/BakeTexture.h"
#include "../Texture/BakeTextureFailure.h"
#include "ExtractState.h"

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/UniquePtr.h>

namespace rocks::bake_extract {

// 표면 평가가 표본하는 텍스처 자료다(Docs/Design/Ignis 14.9.4절 "빌드"). 번호는
// ExtractState::materialTextures 번호다. 묶음마다 Load로 바꿔 끼우고, 평가 작업들은 Find로 읽기만
// 한다.
//
// 사용 예:
//   SurfaceTextures textures(state);
//   if (auto ready = textures.Initialize(); !ready) { return ready; }
//   if (auto loaded = textures.Load(wanted.View()); !loaded) { return loaded; }
//   const bake_texture::BakeTexture* texture = textures.Find(source);   // 다음 Load까지 유효
//
// 스레드: Load는 게임 스레드에서 부른다(패키지를 읽는다). Find는 Load 사이에 아무 스레드나 부른다.
class SurfaceTextures {
public:
    explicit SurfaceTextures(ExtractState& state) noexcept;

    // 오류: 할당 실패.
    Result<void> Initialize() noexcept;

    // wanted(겹치지 않는 번호)만 남긴다: 없는 것은 입력을 복사해 빌드하고 나머지는 버린다. 읽거나
    // 빌드할 수 없는 텍스처는 Failure에 남기고 다시 시도하지 않는다. 오류: 할당 실패.
    Result<void> Load(Span<const uint32> wanted) noexcept;

    // 지금 있는 자료다(없거나 실패했으면 null).
    const bake_texture::BakeTexture* Find(uint32 source) const noexcept {
        return entries_[source].texture.Get();
    }

    const bake_texture::BakeTextureFailure& Failure(uint32 source) const noexcept {
        return entries_[source].failure;
    }

private:
    struct Entry {
        UniquePtr<bake_texture::BakeTexture> texture;
        bake_texture::BakeTextureFailure failure;
        bool wanted = false;
    };

    ExtractState& state_;
    Array<Entry> entries_;
};

// 조합이 표본하는 텍스처 번호를 out에 오름차순으로, 겹치지 않게 담는다. 오류: 할당 실패.
Result<void> ListMaterialTextures(const ExtractState& state, const MaterialRecord& record,
                                  Array<uint32>& out) noexcept;

// 조합의 번역 slot마다 올린 자료를 out(slot 수만큼)에 잇는다. 읽거나 빌드할 수 없는 텍스처마다
// IGN034를 낸다. 참이면 평가할 수 있다. 오류: 할당 실패.
Result<bool> BindMaterialTextures(ExtractState& state, const MaterialRecord& record,
                                  const SurfaceTextures& textures,
                                  Span<const bake_texture::BakeTexture*> out) noexcept;

} // namespace rocks::bake_extract
