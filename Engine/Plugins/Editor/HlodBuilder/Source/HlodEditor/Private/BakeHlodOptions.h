#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Progress/CommandProgress.h>

namespace rocks {

// bake-hlod의 인자다(Docs/Design/Hlod 3.7절). 문자열은 명령줄의 것을 빌린다.
struct BakeHlodOptions {
    // 저장이 다른 프로세스의 쓰기와 겹칠 때 기다리는 기본 시간이다. 몇 시간을 굽고 나서 에디터의
    // 저장과 잠깐 겹쳤다고 실패하지 않게 한다.
    static constexpr uint32 DefaultWaitMilliseconds = 10'000;
    static constexpr StringView Usage =
        "usage: --run=bake-hlod --level=<level> [--force] [--discard]\n"
        "                       [--cell=<cell>]... [--layer=<layer>]...\n"
        "                       [--check | --delete] [--wait=<seconds>]\n"
        "                       [--progress=console|jsonl | --no-progress] [--parent-control]\n"
        "  --force    bake everything again, even what has not changed\n"
        "  --cell     bake only this streaming cell and keep the rest as it is\n"
        "  --layer    bake only the results of this HLOD layer asset\n"
        "  --discard  throw away an unfinished bake instead of continuing it\n"
        "  --check    bake nothing; list what a bake would change and exit with 5 if anything\n"
        "  --delete   remove the saved HLOD of the level instead of baking it\n"
        "  --wait     how long to wait when another process is saving (default 10)\n";

    StringView level;
    uint32 waitMilliseconds = DefaultWaitMilliseconds;
    CommandProgressOptions progress;
    // 받은 인자다. 여러 번 줄 수 있는 --cell과 --layer는 ListBakeHlodValues로 읽는다.
    Span<const StringView> arguments;
    bool isPartial = false;
    bool isForced = false;
    bool isDiscarding = false;
    bool isChecking = false;
    bool isDeleting = false;
};

// args를 읽는다. 잘못되면 거짓이고 problem이 그 인자나 빠진 것이다.
//
// 사용 예:
//   BakeHlodOptions options;
//   StringView problem;
//   if (!ReadBakeHlodOptions(args, options, problem)) { ... 사용법을 알린다 ... }
bool ReadBakeHlodOptions(Span<const StringView> args, BakeHlodOptions& out,
                         StringView& problem) noexcept;

// options에서 name(예: "--cell")으로 준 값을 받은 차례대로 out 뒤에 더한다. 오류: 할당 실패.
Result<void> ListBakeHlodValues(const BakeHlodOptions& options, StringView name,
                                Array<StringView>& out) noexcept;

} // namespace rocks
