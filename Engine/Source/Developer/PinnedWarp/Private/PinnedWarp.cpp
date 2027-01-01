#include <Base/PlacementNew.h>
#include <Core/Move.h>
#include <PinnedWarp/PinnedWarp.h>
#include <Platform/DynamicLibrary.h>

namespace rocks::warp {

namespace {

PinnedWarpStatus Failure(PinnedWarpCode code, platform::FileStatus file = {}) noexcept {
    PinnedWarpStatus status;
    status.code = code;
    status.file = file;
    return status;
}

PinnedWarpStatus FromStoredFile(const third_party::StoredFileStatus& status) noexcept {
    switch (status.code) {
    case third_party::StoredFileCode::Success:
        return {};
    case third_party::StoredFileCode::InvalidArgument:
        return Failure(PinnedWarpCode::InvalidArgument);
    case third_party::StoredFileCode::NotBootstrapped:
        return Failure(PinnedWarpCode::NotBootstrapped, status.file);
    case third_party::StoredFileCode::DigestMismatch:
        return Failure(PinnedWarpCode::DigestMismatch);
    case third_party::StoredFileCode::PathTooLong:
        return Failure(PinnedWarpCode::ReadFailed, {platform::FileCode::Overflow, 0});
    case third_party::StoredFileCode::ReadFailed:
        break;
    }

    return Failure(PinnedWarpCode::ReadFailed, status.file);
}

} // namespace

const char* PinnedWarpMessage(PinnedWarpCode code) noexcept {
    switch (code) {
    case PinnedWarpCode::Success:
        return "the pinned WARP is loaded";
    case PinnedWarpCode::Unsupported:
        return "there is no pinned WARP for this platform and architecture";
    case PinnedWarpCode::InvalidArgument:
        return "the third-party store root must be an absolute path";
    case PinnedWarpCode::NotBootstrapped:
        return "the pinned WARP is not in the third-party store; run the bootstrap command from "
               "the repository root: dotnet msbuild Rocks.proj /t:ThirdPartyBootstrap";
    case PinnedWarpCode::DigestMismatch:
        return "the stored WARP differs from the manifest (size or hash); delete its store "
               "directory and run the bootstrap command from the repository root: dotnet msbuild "
               "Rocks.proj /t:ThirdPartyBootstrap";
    case PinnedWarpCode::ReadFailed:
        return "the stored WARP could not be read";
    case PinnedWarpCode::OtherWarpLoaded:
        return "another d3d10warp.dll is already loaded; load the pinned WARP before creating any "
               "Direct3D device";
    case PinnedWarpCode::LoadFailed:
        return "Windows could not load the pinned WARP; without Developer Mode it must be newer "
               "than the WARP of Windows";
    }

    return "unknown pinned WARP result";
}

PinnedWarpStatus LoadPinnedWarp(const char* storeRoot, usize storeRootBytes) noexcept {
    const third_party::StoredFile* file = PinnedWarpFile();
    if (file == nullptr) {
        return Failure(PinnedWarpCode::Unsupported);
    }

    LoadedWarp loaded;
    if (QueryLoadedWarp(loaded)) {
        return IsPinnedWarp(loaded) ? PinnedWarpStatus{} : Failure(PinnedWarpCode::OtherWarpLoaded);
    }

    char path[third_party::MaxStorePathBytes];
    usize pathBytes = 0;
    if (const third_party::StoredFileStatus checked = third_party::VerifyStoredFile(
            *file, storeRoot, storeRootBytes, path, sizeof(path), pathBytes);
        !checked) {
        return FromStoredFile(checked);
    }

    platform::DynamicLibrary library;
    if (const platform::FileStatus opened = library.Open(path, pathBytes); !opened) {
        return Failure(PinnedWarpCode::LoadFailed, opened);
    }

    // 장치가 프로세스 끝까지 쓸 수 있으므로 소멸시키지 않는다.
    alignas(platform::DynamicLibrary) static unsigned char storage[sizeof(library)];
    ::new (static_cast<void*>(storage)) platform::DynamicLibrary(Move(library));
    return {};
}

PinnedWarpStatus LoadPinnedWarp() noexcept {
    if (PinnedWarpFile() == nullptr) {
        return Failure(PinnedWarpCode::Unsupported);
    }

    char root[third_party::MaxStorePathBytes];
    usize rootBytes = 0;
    if (const platform::FileStatus found = third_party::GetStoreRoot(root, sizeof(root), rootBytes);
        !found) {
        return Failure(PinnedWarpCode::ReadFailed, found);
    }

    return LoadPinnedWarp(root, rootBytes);
}

bool IsPinnedWarp(const LoadedWarp& loaded) noexcept {
    if (loaded.count != 1) {
        return false;
    }

    // 버전 글의 수를 차례로 견준다. 글에 없는 뒤쪽 수는 0이다("1.0.23"은 1.0.23.0).
    const char* text = PinnedWarpVersion();
    for (const uint32 part : loaded.version) {
        uint32 pinned = 0;
        while (*text >= '0' && *text <= '9') {
            pinned = pinned * 10 + static_cast<uint32>(*text - '0');
            ++text;
        }

        if (*text == '.') {
            ++text;
        }

        if (part != pinned) {
            return false;
        }
    }

    return *text == '\0';
}

} // namespace rocks::warp
