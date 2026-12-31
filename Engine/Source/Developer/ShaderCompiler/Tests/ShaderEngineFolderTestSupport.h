#pragma once

#include "ShaderManagerTestSupport.h"

#include <Core/FileRead.h>
#include <Core/Move.h>

// 시험의 엔진 폴더다: 저장소의 형식 정의와 엔진 셰이더 원문을 fixture의 `Engine` 아래에 복사한다.
// 엔진 폴더를 고치는 시험(형식 정의·플러그인)이 저장소를 건드리지 않고 실제로 컴파일하게 한다.
namespace rocks::shader_manager_test {

// 시험이 복사하는 형식 정의다(저장소 Engine/Config/ShaderFormats).
inline constexpr const char* CopiedFormats[] = {"D3D12_SM6", "D3D11_SM5", "VULKAN_SM5",
                                                "METAL_SM5", "GLES31_PC", "VULKAN_ANDROID"};
// 형식 정의 파일 읽기 상한이다.
inline constexpr uint64 FormatFileMaxBytes = 1u << 20;

// 디렉터리 하나의 자식 이름 목록이다(EnumerateDirectory 방문자 문맥).
struct ChildNames {
    explicit ChildNames(Allocator& allocator) noexcept : files(allocator), directories(allocator) {
    }

    Array<String> files;
    Array<String> directories;
};

inline bool CollectChild(const platform::DirectoryEntry& entry, void* context) noexcept {
    auto& names = *static_cast<ChildNames*>(context);
    String name(TestAllocator());
    if (!name.TryAssign(StringView(entry.name, entry.nameBytes))) {
        return false;
    }

    Array<String>& target =
        entry.info.type == platform::FileType::Directory ? names.directories : names.files;
    return static_cast<bool>(target.TryPushBack(Move(name)));
}

// source 디렉터리 트리를 fixture의 target(상대)으로 복사한다(시험 엔진 폴더의 Shaders — 전처리가
// /Engine/Public/Platform.rsh를 먼저 넣는다).
inline bool CopyTree(const Fixture& fixture, const char* source, const char* target) noexcept {
    ChildNames names(TestAllocator());
    if (!platform::PhysicalFileSystem().EnumerateDirectory(source, strlen(source), &CollectChild,
                                                           &names) ||
        !fixture.MakeDirectory(target)) {
        return false;
    }

    for (const String& file : names.files) {
        char from[ManagerPathBytes];
        char to[ManagerPathBytes];
        snprintf(from, sizeof(from), "%s/%s", source, file.CStr());
        snprintf(to, sizeof(to), "%s/%s", target, file.CStr());
        Array<uint8> bytes(TestAllocator());
        bool existed = false;
        if (!ReadWholeFile(platform::PhysicalFileSystem(), StringView(from), FormatFileMaxBytes,
                           bytes, existed) ||
            !existed || !fixture.WriteBytes(to, bytes.Data(), bytes.Size())) {
            return false;
        }
    }

    for (const String& directory : names.directories) {
        char from[ManagerPathBytes];
        char to[ManagerPathBytes];
        snprintf(from, sizeof(from), "%s/%s", source, directory.CStr());
        snprintf(to, sizeof(to), "%s/%s", target, directory.CStr());
        if (!CopyTree(fixture, from, to)) {
            return false;
        }
    }

    return true;
}

// 저장소의 형식 정의 id를 fixture의 엔진 폴더에 복사한다. suffix는 파일 끝에 붙인다.
inline bool CopyShaderFormat(const Fixture& fixture, const char* id,
                             StringView suffix = StringView()) noexcept {
    char source[ManagerPathBytes];
    char target[ManagerPathBytes];
    snprintf(source, sizeof(source), "%s/%s.json5", ShaderFormatDirectory, id);
    snprintf(target, sizeof(target), "Engine/Config/ShaderFormats/%s.json5", id);
    Array<uint8> bytes(TestAllocator());
    bool existed = false;
    if (!ReadWholeFile(platform::PhysicalFileSystem(), StringView(source), FormatFileMaxBytes,
                       bytes, existed) ||
        !existed ||
        !bytes.TryAppend(
            Span<const uint8>(reinterpret_cast<const uint8*>(suffix.Data()), suffix.ByteCount()))) {
        return false;
    }

    return fixture.WriteBytes(target, bytes.Data(), bytes.Size());
}

// CopiedFormats와 엔진 셰이더 원문 모두를 복사한다. 실패를 기록하고 false다.
inline bool CopyEngineShaders(const Fixture& fixture) noexcept {
    for (const char* id : CopiedFormats) {
        SHADER_MANAGER_TEST_REQUIRE(CopyShaderFormat(fixture, id));
    }

    char shaders[ManagerPathBytes];
    SHADER_MANAGER_TEST_REQUIRE(RepositoryShaderDirectory(shaders, sizeof(shaders)));
    SHADER_MANAGER_TEST_REQUIRE(CopyTree(fixture, shaders, "Engine/Shaders"));
    // 엔진 소속 외부 셰이더 루트(/ThirdParty — FSR pass가 FidelityFX를 include한다)도
    // 쿠킹이 mount하므로 같은 상대 경로로 복사한다.
    for (const shader::EngineThirdPartyShaderDirectory& entry :
         shader::EngineThirdPartyShaderDirectories) {
        char source[ManagerPathBytes];
        char target[ManagerPathBytes];
        const int sourceBytes =
            snprintf(source, sizeof(source), "%s/../%s", shaders, entry.directory);
        const int targetBytes = snprintf(target, sizeof(target), "Engine/%s", entry.directory);
        SHADER_MANAGER_TEST_REQUIRE(
            sourceBytes > 0 && static_cast<usize>(sourceBytes) < sizeof(source) &&
            targetBytes > 0 && static_cast<usize>(targetBytes) < sizeof(target));
        SHADER_MANAGER_TEST_REQUIRE(CopyTree(fixture, source, target));
    }
    return true;
}

} // namespace rocks::shader_manager_test
