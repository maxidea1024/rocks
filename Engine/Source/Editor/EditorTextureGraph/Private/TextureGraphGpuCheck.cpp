#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TextureGraphGpuCheck.h"

#include "EditorTextureGraphLog.h"
#include "TextureGraphCases.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <TextureGraphGpu/TextureGraphGpuQueue.h>
#include <TextureGraphTools/TextureGraphEvaluator.h>
#include <TextureGraphTools/TextureNodeType.h>

namespace rocks::editor {

namespace {

using texturegraph::TextureImage;

// 정사각형이 아니라 가로와 세로를 바꿔 쓴 실수도 드러난다.
constexpr uint32 CheckWidth = 96;
constexpr uint32 CheckHeight = 40;
// 채널 하나의 차이로 보는 크기다(1보다 큰 값은 그 값에 대한 비율).
constexpr float ChannelTolerance = 4.0e-3f;
// 칸이나 문턱의 경계에 꼭 놓인 화소는 장치마다 반올림이 달라 갈릴 수 있다. 그 몫의 한도다.
constexpr float DifferentShareLimit = 0.02f;

// 뚜렷이 다른 채널의 몫이다.
float DifferentShare(const TextureImage& gpu, const TextureImage& cpu) noexcept {
    usize different = 0;
    for (uint32 y = 0; y < gpu.Height(); ++y) {
        for (uint32 x = 0; x < gpu.Width(); ++x) {
            const LinearColor& left = gpu.At(x, y);
            const LinearColor& right = cpu.IsConstant() ? cpu.At(0, 0) : cpu.At(x, y);
            const float pairs[][2] = {
                {left.r, right.r}, {left.g, right.g}, {left.b, right.b}, {left.a, right.a}};
            for (const auto& pair : pairs) {
                const float limit = ChannelTolerance * math::Max(1.0f, math::Abs(pair[1]));
                // 숫자가 아닌 값도 다르다고 센다.
                different += math::Abs(pair[0] - pair[1]) <= limit ? 0 : 1;
            }
        }
    }

    return static_cast<float>(different) / static_cast<float>(gpu.Texels().Size() * 4);
}

struct GpuCheck {
    Allocator& allocator;
    texturegraph::TextureGraphGpuQueue& gpu;
    TextureGraphCases& cases;
    uint32 compared = 0;
    uint32 failed = 0;

    // item의 output번째 출력을 비교한다. 거짓이면 이 장치에서는 더 볼 것이 없다.
    bool Compare(const TextureGraphCases::Case& item,
                 texturegraph::TextureGraphEvaluator& evaluator, Guid node, usize output) noexcept {
        const StringView name = item.type != nullptr ? item.type->type : StringView("chain");
        texturegraph::TextureGraphProblem problem;
        texturegraph::TextureGraphProgram program(allocator);
        TextureImage expected(allocator);
        TextureImage actual(allocator);
        Result<void> done =
            evaluator.Evaluate(node, output, CheckWidth, CheckHeight, expected, problem);
        if (done) {
            done = evaluator.Record(node, output, CheckWidth, CheckHeight, program, problem);
        }

        if (done) {
            done = gpu.RunAndWait(Move(program), actual);
        }

        if (!done && done.Error() == ErrorCode::Unsupported && !gpu.IsSupported()) {
            return false;
        }

        ++compared;
        const float share = done ? DifferentShare(actual, expected) : 1.0f;
        if (share > DifferentShareLimit) {
            ++failed;
            Log::Error(LogEditorTextureGraph,
                       "The GPU result of the texture graph node '{Node}' differs from the CPU "
                       "result (output {Output}, varied {Varied}, choice {Choice}, different "
                       "{Share}, {Error})",
                       name, output, item.varied, item.choice, share,
                       ErrorCodeName(done ? ErrorCode::None : done.Error()));
        }

        return true;
    }
};

} // namespace

bool CheckTextureGraphGpu(Allocator& allocator, texturegraph::TextureGraphGpuQueue& gpu) noexcept {
    TextureGraphCases cases(allocator);
    if (auto ready = cases.Initialize(); !ready) {
        Log::Error(LogEditorTextureGraph, "The texture graph GPU check could not start ({Error})",
                   ErrorCodeName(ready.Error()));
        return false;
    }

    GpuCheck check{.allocator = allocator, .gpu = gpu, .cases = cases};
    for (const TextureGraphCases::Case& item : cases.Cases()) {
        nodegraph::GraphDocument document(allocator);
        Guid node;
        TextureGraphCaseImages images(CheckWidth, CheckHeight);
        texturegraph::TextureGraphEvaluator evaluator(allocator, cases.Nodes());
        evaluator.SetLoader(&images);
        texturegraph::TextureGraphProblem problem;
        Result<void> built = cases.Build(item, document, node);
        if (built) {
            built = evaluator.Open(document, problem);
        }

        if (!built) {
            Log::Error(LogEditorTextureGraph,
                       "A graph of the texture graph GPU check could not be made ({Error})",
                       ErrorCodeName(built.Error()));
            return false;
        }

        const usize outputs = item.type != nullptr ? item.type->outputs.Size() : 1;
        for (usize output = 0; output < outputs; ++output) {
            if (!check.Compare(item, evaluator, node, output)) {
                Log::Info(LogEditorTextureGraph,
                          "Texture graphs are computed on the CPU on this graphics device");
                return true;
            }
        }
    }

    Log::Info(LogEditorTextureGraph,
              "The texture graph GPU check compared {Compared} images with the CPU results, "
              "{Failed} differ",
              check.compared, check.failed);
    return check.failed == 0;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
