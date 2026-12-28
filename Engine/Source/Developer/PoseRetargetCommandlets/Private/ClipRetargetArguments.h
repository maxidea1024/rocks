#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>

namespace rocks::commandlet_host {

// clip-retarget의 인수다. 문자열은 명령행을 빌린다. 에셋은 논리 경로나 AssetId다.
struct ClipRetargetArguments {
    explicit ClipRetargetArguments(Allocator& allocator) noexcept
        : sources(allocator), profiles(allocator), gameValues(allocator) {
    }

    StringView retarget;
    StringView sourceMesh;
    StringView targetMesh;
    // 옮길 에셋이나 폴더다. 적은 차례다.
    Array<StringView> sources;

    StringView folder;
    StringView prefix;
    StringView suffix;
    StringView replaceFrom;
    StringView replaceTo;

    // 비었으면 기본으로 켜진 프로필을 쓴다. disablesProfiles면 비었고 아무것도 켜지 않는다.
    Array<StringView> profiles;
    bool disablesProfiles = false;
    // `이름=값`이다.
    Array<StringView> gameValues;

    StringView project;
    StringView wait;
    bool keepsAllBones = false;
    bool overwrites = false;
    bool isCheck = false;
    bool isHelp = false;
};

// args를 읽는다. 사용법에 맞지 않으면 거짓이다. 오류: OutOfMemory.
ROCKS_POSERETARGETCOMMANDLETS_API Result<bool>
ParseClipRetargetArguments(Span<const StringView> args, ClipRetargetArguments& out) noexcept;

} // namespace rocks::commandlet_host
