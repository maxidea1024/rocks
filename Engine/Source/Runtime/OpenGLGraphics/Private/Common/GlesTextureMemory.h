#pragma once

#include "GlesApi.h"

#include <Core/Error.h>

// 텍스처 저장소를 잡고 mip을 복사하는 GL 호출과 그 오류 확인이다. GL은 메모리가 모자라도 함수가
// 돌아오고 오류를 표지로만 남긴다. 확인하지 않으면 저장소 없는 텍스처가 성공으로 돌아가 검게
// 그려진다. 함수 표만 받으므로 시험은 가짜 함수로 실패를 만든다.
namespace rocks::graphics::gles {

// glTexStorage 계열 하나의 인자다. samples는 target이 다중 표본일 때만 본다.
struct GlesTextureStorage {
    GLenum target = 0;
    GLsizei levels = 1;
    GLsizei samples = 0;
    GLenum internalFormat = 0;
    GLsizei width = 1;
    GLsizei height = 1;
    // 2D 배열과 cube 배열의 layer 수, 3D의 깊이다. 2D와 cube면 보지 않는다.
    GLsizei layers = 1;
};

// 앞선 호출이 남긴 오류를 버린다. context를 잃으면 glGetError가 오류를 끝없이 줄 수 있으므로
// 횟수를 제한한다(오류 표지의 종류보다 많으면 된다).
inline void DiscardGlErrors(const GlesFunctions& gl) noexcept {
    constexpr uint32 MaxErrors = 16;
    for (uint32 index = 0; index < MaxErrors && gl.GetError() != GL_NO_ERROR; ++index) {
    }
}

// 지금 묶인 텍스처의 저장소를 잡는다. 이 호출이 남긴 오류를 돌려준다(성공이면 GL_NO_ERROR).
inline GLenum AllocateTextureStorage(const GlesFunctions& gl,
                                     const GlesTextureStorage& storage) noexcept {
    DiscardGlErrors(gl);
    if (storage.target == GL_TEXTURE_2D_MULTISAMPLE) {
        // 표본 위치는 고정이다(fixedsamplelocations, D3D 표준 배치와 같은 결정성).
        gl.TexStorage2DMultisample(storage.target, storage.samples, storage.internalFormat,
                                   storage.width, storage.height, GL_TRUE);
    } else if (storage.target == GL_TEXTURE_2D_MULTISAMPLE_ARRAY) {
        gl.TexStorage3DMultisample(storage.target, storage.samples, storage.internalFormat,
                                   storage.width, storage.height, storage.layers, GL_TRUE);
    } else if (storage.target == GL_TEXTURE_2D || storage.target == GL_TEXTURE_CUBE_MAP) {
        // cube는 6면을 한 번에 잡는다.
        gl.TexStorage2D(storage.target, storage.levels, storage.internalFormat, storage.width,
                        storage.height);
    } else {
        gl.TexStorage3D(storage.target, storage.levels, storage.internalFormat, storage.width,
                        storage.height, storage.layers);
    }

    return gl.GetError();
}

// 저장소를 잡지 못한 까닭을 엔진 오류로 바꾼다. 메모리 부족만 부른 쪽이 가려 다룬다.
constexpr ErrorCode TextureStorageError(GLenum error) noexcept {
    return error == GL_OUT_OF_MEMORY ? ErrorCode::OutOfMemory : ErrorCode::DependencyFailed;
}

} // namespace rocks::graphics::gles
