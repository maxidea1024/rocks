#include "../Private/Common/GlesTextureMemory.h"

#include <Base/InitializerList.h>
#include <TestSupport/Test.h>

// GL이 표지로만 알리는 메모리 부족을 놓치지 않는지 보는
// 시험이다(Docs/Design/OpenGLESGraphics). 가짜 GL 함수가 받은 인자를 적고 정한 오류를 남긴다.
using namespace rocks;

namespace gles_texture_memory_tests_file {

using namespace rocks::graphics::gles;

namespace {

enum class StorageCall : uint8 {
    None,
    Flat,
    Layered,
    MultisampleFlat,
    MultisampleLayered
};

// 함수 표에는 문맥을 넘길 자리가 없어 전역 하나를 쓴다. 시험마다 새로 채운다.
struct FakeGl {
    StorageCall call = StorageCall::None;
    GlesTextureStorage storage;
    // 저장소를 잡는 호출이 남길 오류다.
    GLenum storageError = GL_NO_ERROR;
    // 지금 서 있는 오류 표지다. GetError가 앞에서부터 하나씩 지운다.
    GLenum errors[4] = {};
    uint32 errorCount = 0;
    // 참이면 GetError가 오류를 끝없이 준다(context를 잃은 드라이버).
    bool endless = false;
    uint32 errorReads = 0;
};

FakeGl fake;

void Raise(GLenum error) noexcept {
    if (error != GL_NO_ERROR) {
        fake.errors[fake.errorCount++] = error;
    }
}

GLenum FakeGetError() {
    ++fake.errorReads;
    if (fake.endless) {
        return GL_CONTEXT_LOST;
    }

    if (fake.errorCount == 0) {
        return GL_NO_ERROR;
    }

    const GLenum first = fake.errors[0];
    --fake.errorCount;
    for (uint32 index = 0; index < fake.errorCount; ++index) {
        fake.errors[index] = fake.errors[index + 1];
    }

    return first;
}

void FakeStorage2D(GLenum target, GLsizei levels, GLenum format, GLsizei width, GLsizei height) {
    fake.call = StorageCall::Flat;
    fake.storage = {.target = target,
                    .levels = levels,
                    .internalFormat = format,
                    .width = width,
                    .height = height};
    Raise(fake.storageError);
}

void FakeStorage3D(GLenum target, GLsizei levels, GLenum format, GLsizei width, GLsizei height,
                   GLsizei layers) {
    fake.call = StorageCall::Layered;
    fake.storage = {.target = target,
                    .levels = levels,
                    .internalFormat = format,
                    .width = width,
                    .height = height,
                    .layers = layers};
    Raise(fake.storageError);
}

void FakeMultisample2D(GLenum target, GLsizei samples, GLenum format, GLsizei width, GLsizei height,
                       GLboolean) {
    fake.call = StorageCall::MultisampleFlat;
    fake.storage = {.target = target,
                    .samples = samples,
                    .internalFormat = format,
                    .width = width,
                    .height = height};
    Raise(fake.storageError);
}

void FakeMultisample3D(GLenum target, GLsizei samples, GLenum format, GLsizei width, GLsizei height,
                       GLsizei layers, GLboolean) {
    fake.call = StorageCall::MultisampleLayered;
    fake.storage = {.target = target,
                    .samples = samples,
                    .internalFormat = format,
                    .width = width,
                    .height = height,
                    .layers = layers};
    Raise(fake.storageError);
}

GlesFunctions FakeFunctions() noexcept {
    fake = FakeGl{};
    GlesFunctions gl;
    gl.GetError = &FakeGetError;
    gl.TexStorage2D = &FakeStorage2D;
    gl.TexStorage3D = &FakeStorage3D;
    gl.TexStorage2DMultisample = &FakeMultisample2D;
    gl.TexStorage3DMultisample = &FakeMultisample3D;
    return gl;
}

} // namespace

TEST(GlesTextureMemory_ChoosesTheStorageCallOfTheTarget) {
    struct Case {
        GLenum target;
        StorageCall call;
    };
    const Case cases[] = {{GL_TEXTURE_2D, StorageCall::Flat},
                          {GL_TEXTURE_CUBE_MAP, StorageCall::Flat},
                          {GL_TEXTURE_2D_ARRAY, StorageCall::Layered},
                          {GL_TEXTURE_CUBE_MAP_ARRAY, StorageCall::Layered},
                          {GL_TEXTURE_3D, StorageCall::Layered},
                          {GL_TEXTURE_2D_MULTISAMPLE, StorageCall::MultisampleFlat},
                          {GL_TEXTURE_2D_MULTISAMPLE_ARRAY, StorageCall::MultisampleLayered}};
    for (const Case& value : cases) {
        const GlesFunctions gl = FakeFunctions();
        const GlesTextureStorage storage{.target = value.target,
                                         .levels = 5,
                                         .samples = 4,
                                         .internalFormat = 0x8058,
                                         .width = 32,
                                         .height = 16,
                                         .layers = 6};
        CHECK(AllocateTextureStorage(gl, storage) == GL_NO_ERROR);
        CHECK(fake.call == value.call && fake.storage.target == value.target);
        CHECK(fake.storage.internalFormat == 0x8058);
        CHECK(fake.storage.width == 32 && fake.storage.height == 16);
        const bool multisample = value.call == StorageCall::MultisampleFlat ||
                                 value.call == StorageCall::MultisampleLayered;
        CHECK(multisample ? fake.storage.samples == 4 : fake.storage.levels == 5);
        const bool layered =
            value.call == StorageCall::Layered || value.call == StorageCall::MultisampleLayered;
        CHECK(!layered || fake.storage.layers == 6);
    }
}

// 저장소를 잡다 난 오류만 돌려준다. 앞선 호출이 남긴 오류를 이 텍스처의 실패로 읽지 않는다.
TEST(GlesTextureMemory_ReportsOnlyItsOwnError) {
    for (const GLenum target : {GL_TEXTURE_2D, GL_TEXTURE_3D, GL_TEXTURE_2D_MULTISAMPLE,
                                GL_TEXTURE_2D_MULTISAMPLE_ARRAY}) {
        GlesFunctions gl = FakeFunctions();
        Raise(GL_INVALID_ENUM);
        Raise(GL_OUT_OF_MEMORY);
        CHECK(AllocateTextureStorage(gl, {.target = target}) == GL_NO_ERROR);

        gl = FakeFunctions();
        Raise(GL_INVALID_ENUM);
        fake.storageError = GL_OUT_OF_MEMORY;
        CHECK(AllocateTextureStorage(gl, {.target = target}) == GL_OUT_OF_MEMORY);
        CHECK(fake.errorCount == 0);
    }

    CHECK(TextureStorageError(GL_OUT_OF_MEMORY) == ErrorCode::OutOfMemory);
    CHECK(TextureStorageError(GL_INVALID_VALUE) == ErrorCode::DependencyFailed);
    CHECK(TextureStorageError(GL_CONTEXT_LOST) == ErrorCode::DependencyFailed);
}

// context를 잃은 드라이버가 오류를 끝없이 주어도 돌아온다.
TEST(GlesTextureMemory_StopsWhenErrorsNeverEnd) {
    const GlesFunctions gl = FakeFunctions();
    fake.endless = true;
    DiscardGlErrors(gl);
    CHECK(fake.errorReads == 16);
    CHECK(AllocateTextureStorage(gl, {.target = GL_TEXTURE_2D}) == GL_CONTEXT_LOST);
    CHECK(fake.call == StorageCall::Flat);
}

} // namespace gles_texture_memory_tests_file
