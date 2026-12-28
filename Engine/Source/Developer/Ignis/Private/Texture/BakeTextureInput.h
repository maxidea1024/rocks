#pragma once

#include "BakeTextureOptions.h"
#include "BakeTextureSource.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>

// 굽기 텍스처의 빌드 입력 byte다(Docs/Design/Ignis 14.9.4절 "검사와 빌드를 나눈다"). 게임 스레드가
// 복사해 두므로 BuildBakeTexture는 Registry와 패키지를 만지지 않는다.
namespace rocks::bake_texture {

struct BakeTextureInput {
    explicit BakeTextureInput(Allocator& allocator) noexcept
        : bytes(allocator), compositeBytes(allocator) {
    }

    BakeTextureInput(BakeTextureInput&&) noexcept = default;
    BakeTextureInput& operator=(BakeTextureInput&&) noexcept = default;

    // 원본 byte다. 쿠킹 데이터면 쓰는 mip의 byte를 상위 mip부터 이어 붙인 것이다.
    Array<uint8> bytes;
    // 합성 원본 byte다(source.composite일 때).
    Array<uint8> compositeBytes;
};

// source(failure가 없는 검사 결과)의 byte를 out에 복사한다(앞 값은 지운다). 읽을 수 없으면
// failure에 남기고 성공을 돌려준다. 오류: 할당 실패. 스레드: 게임 스레드.
ROCKS_IGNIS_API Result<void> ReadBakeTextureInput(EditorPackageSet& packages,
                                                  const BakeTextureSource& source,
                                                  const BakeTextureOptions& options,
                                                  BakeTextureInput& out,
                                                  BakeTextureFailure& failure) noexcept;

} // namespace rocks::bake_texture
