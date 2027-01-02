#include "MaterialSceneFontSample.h"

#include "NvidiaColorBlock.h"

#include <AssetRuntime/AssetManager.h>
#include <AssetRuntime/CookedManifest.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector3.h>
#include <Core/Math/Vector4.h>
#include <Core/Memory/FrameArena.h>
#include <Material/Material.generated.h>
#include <Material/Material.h>
#include <Material/MaterialBase.generated.h>
#include <Material/MaterialBase.h>
#include <Material/MaterialInstanceParameters.h>
#include <Material/MaterialReferenceTables.h>
#include <Meta/GeneratedType.h>
#include <Object/ObjectRegistry.h>
#include <Platform/Memory.h>
#include <Platform/PlatformMath.h>
#include <Platform/Thread.h>
#include <RenderBase/CookedTexture.h>
#include <RenderBase/PipelineCache.h>
#include <RenderBase/ShaderSet.h>
#include <RenderBase/SharedConstantSlotTable.h>
#include <RenderData/RenderTargetDraw.h>
#include <RenderData/RendererFramePacket.h>
#include <RenderGraph/GraphResourcePool.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/Renderer.h>
#include <Task/WorkerScheduler.h>
#include <Texture/Texture.generated.h>
#include <Texture/Texture.h>
#include <Texture/TextureBlockDecode.h>
#include <WorldIntegration/Materials/MaterialTextureTable.h>
#include <WorldIntegration/Textures/PlatformTextureSource.h>
#include <WorldIntegration/Textures/TexturePlatformDataVisitor.h>

#include <stdio.h>

namespace sandbox {

using namespace rocks;

namespace {

using graphics::PixelFormat;

// 장면이 읽는 구운 페이지다.
enum class FontPageUse : uint32 {
    ColorFirst,
    ColorSecond,
    OtherSecond,
    Distance,
    Count
};

struct FontPageDesc {
    const char* path;
    bool isDistanceField;
};

constexpr uint32 FontPageCount = static_cast<uint32>(FontPageUse::Count);
// FontPageUse 순이다.
constexpr FontPageDesc FontPages[] = {
    {"/Game/FontSample/F_SampleColor_Page0", false},
    {"/Game/FontSample/F_SampleColor_Page1", false},
    {"/Game/FontSample/F_SampleOther_Page1", false},
    {"/Game/FontSample/F_SampleDistance_Page0", true},
};
static_assert(sizeof(FontPages) / sizeof(FontPages[0]) == FontPageCount,
              "FontPages lists every page");

// 노드의 출력을 대상의 세 채널에 담는 식이다(make_font_sample.py).
enum class FontOutput : uint8 {
    // RGB 출력이다.
    Color,
    // A, R, G + 2B다.
    Pins
};

struct FontCase {
    const char* name;
    const char* path;
    FontPageUse page;
    FontOutput output;
    // 글꼴이 파라미터의 값이다.
    bool isParameter;
};

constexpr FontCase FontCases[] = {
    {"color page", "/Game/FontSample/M_FontColor", FontPageUse::ColorFirst, FontOutput::Color,
     false},
    {"second page", "/Game/FontSample/M_FontSecondPage", FontPageUse::ColorSecond, FontOutput::Pins,
     false},
    {"distance field page", "/Game/FontSample/M_FontDistance", FontPageUse::Distance,
     FontOutput::Pins, false},
    {"parameter default", "/Game/FontSample/M_FontParameter", FontPageUse::ColorFirst,
     FontOutput::Pins, true},
    {"instance override", "/Game/FontSample/MI_FontOverride", FontPageUse::OtherSecond,
     FontOutput::Pins, true},
};
constexpr uint32 FontCaseCount = static_cast<uint32>(sizeof(FontCases) / sizeof(FontCases[0]));
constexpr double FontBlueWeight = 2.0;

// 대상을 지우는 값이다. 그리지 않은 대상이 기대와 같아 보이지 않게 한다.
constexpr float FontClearedValue = 7.0f;

// 값의 허용 차이다. 블록 압축의 풀기는 장치마다 8 bit 한 칸까지 다를 수 있고, sRGB의 가장 가파른
// 곳에서 한 칸이 선형으로 0.009다. 압축하지 않은 페이지는 16 bit float의 간격보다 크면 된다.
constexpr double FontBlockTolerance = 0.012;
constexpr double FontPlainTolerance = 0.002;
// 두 페이지의 알파가 평균으로 이만큼은 달라야 다른 페이지를 읽은 것이 드러난다.
constexpr double FontMinimumPageDifference = 0.05;

// 결과를 기다리는 횟수와 간격이다(장치가 끝낸 뒤라 대개 첫 번에 온다).
constexpr uint32 FontWaitAttempts = 200;
constexpr uint32 FontWaitMilliseconds = 5;

constexpr uint32 FontTexelChannels = 4;
constexpr uint32 FontTargetTexelBytes = 8;

constexpr uint32 FontBlockRules = static_cast<uint32>(ColorBlockRule::Count);

// 쿠킹한 페이지 하나다.
struct FontScenePage {
    ObjectHandle object{};
    render::RenderHandle handle;
    uint32 width = 0;
    uint32 height = 0;
    bool isBlockCompressed = false;
    // 셰이더가 읽어야 하는 선형 RGBA다(위 왼쪽부터). 색 블록을 푸는 식마다 하나다.
    Vec4d* texels[FontBlockRules] = {};
};

double FontDecodeSrgb(double encoded) noexcept {
    return encoded <= 0.04045 ? encoded / 12.92
                              : platform::PlatformMath::Pow((encoded + 0.055) / 1.055, 2.4);
}

// 저장 형식을 푸는 방법이다. 모르는 형식이면 거짓이다(ASTC로 쿠킹한 기기).
bool FontBlockFormatOf(PixelFormat format, bool& isBlock, TextureBlockFormat& block) noexcept {
    isBlock = true;
    switch (format) {
    case PixelFormat::BC1Unorm:
    case PixelFormat::BC1UnormSrgb:
        block = TextureBlockFormat::Bc1;
        return true;
    case PixelFormat::BC3Unorm:
    case PixelFormat::BC3UnormSrgb:
        block = TextureBlockFormat::Bc3;
        return true;
    case PixelFormat::BC7Unorm:
    case PixelFormat::BC7UnormSrgb:
        block = TextureBlockFormat::Bc7;
        return true;
    case PixelFormat::R8Unorm:
    case PixelFormat::RGBA8Unorm:
    case PixelFormat::RGBA8UnormSrgb:
        isBlock = false;
        return true;
    default:
        return false;
    }
}

// 저장된 texel 하나다(0..255). 형식에 없는 성분은 G·B가 0, A가 255다.
void FontStoredTexel(PixelFormat format, bool isBlock, TextureBlockFormat block, const uint8* bytes,
                     uint32 width, uint32 x, uint32 y, ColorBlockRule rule,
                     uint8 (&out)[FontTexelChannels]) noexcept {
    if (isBlock) {
        const uint32 blocksPerRow = (width + TextureBlockSize - 1) / TextureBlockSize;
        const usize index = usize{y / TextureBlockSize} * blocksPerRow + x / TextureBlockSize;
        uint8 texels[TextureBlockRgbaBytes] = {};
        const uint8* const source = bytes + index * TextureBlockBytes(block);
        if (rule == ColorBlockRule::Nvidia) {
            DecodeTextureBlockNvidia(block, source, texels);
        } else {
            DecodeTextureBlock(block, source, texels);
        }

        const usize texel = usize{y % TextureBlockSize} * TextureBlockSize + x % TextureBlockSize;
        platform::MemoryCopy(out, texels + texel * TextureBlockTexelBytes, sizeof(out));
        return;
    }

    const usize texel = usize{y} * width + x;
    if (format == PixelFormat::R8Unorm) {
        out[0] = bytes[texel];
        out[1] = 0;
        out[2] = 0;
        out[3] = 255;
        return;
    }

    platform::MemoryCopy(out, bytes + texel * sizeof(out), sizeof(out));
}

double FontSwizzled(const double (&stored)[FontTexelChannels],
                    graphics::SwizzleSource source) noexcept {
    const uint32 channel = static_cast<uint32>(source);
    if (channel < FontTexelChannels) {
        return stored[channel];
    }

    return source == graphics::SwizzleSource::One ? 1.0 : 0.0;
}

// 노드의 출력에서 대상의 값을 셈한다.
Vec3d FontExpected(FontOutput output, const Vec4d& texel) noexcept {
    return output == FontOutput::Color
               ? Vec3d(texel.x, texel.y, texel.z)
               : Vec3d(texel.w, texel.x, texel.y + FontBlueWeight * texel.z);
}

// 머티리얼 하나의 렌더 값이다.
struct FontSceneMaterial {
    explicit FontSceneMaterial(Allocator& allocator) noexcept
        : parameters(allocator), textures(allocator), extents(allocator) {
    }

    Array<material::MaterialParameterInfo> parameters;
    Array<render::RenderTextureRef> textures;
    Array<render::RenderTextureExtent> extents;
};

class FontSampleSceneRunner {
public:
    explicit FontSampleSceneRunner(const FontSampleSceneInput& input) noexcept
        : input_(input), pool_(*input.allocator, *input.device), arena_(*input.allocator),
          cache_(*input.allocator, *input.device), scheduler_(*input.allocator),
          renderer_(*input.allocator, MakeDesc(scheduler_)),
          gpu_(*input.allocator, renderer_, input.gpuDesc), leases_(*input.allocator),
          texels_(*input.allocator), materials_(*input.allocator) {
    }

    bool Open() noexcept {
        return gpu_.Open(*input_.engineShaders, input_.projectShaders, *input_.slots) &&
               gpu_.InstallMaterialContext(input_.lane->Handles()).IsOk();
    }

    // 페이지를 읽어 올리고 CPU로 푼다. 쿠킹한 형식을 풀지 못하면 canDecode가 거짓이다.
    bool LoadPages(bool& canDecode) noexcept {
        canDecode = true;
        usize offsets[FontPageCount] = {};
        for (uint32 index = 0; index < FontPageCount; ++index) {
            offsets[index] = texels_.Size();
            const AssetLease* const lease =
                Load(FontPages[index].path, GeneratedType<Texture>::Id());
            if (lease == nullptr) {
                printf("    scene FT page %s is missing from the cook\n", FontPages[index].path);
                return false;
            }

            PageVisit visit;
            visit.runner = this;
            visit.page = &pages_[index];
            visit.isDistanceField = FontPages[index].isDistanceField;
            auto visited = VisitTexturePlatformData(*input_.allocator, *input_.assets, *lease,
                                                    &VisitPage, &visit);
            (void)input_.assets->With(
                *lease, [&](ObjectHandle object) noexcept { pages_[index].object = object; });
            canDecode = canDecode && visit.canDecode;
            if (!visited || visit.error != ErrorCode::None) {
                printf("    scene FT page %s could not be used: %s\n", FontPages[index].path,
                       ErrorCodeName(visited ? visit.error : visited.Error()));
                return false;
            }
        }

        // 다 담은 뒤에야 자리가 정해진다.
        for (uint32 index = 0; index < FontPageCount; ++index) {
            const usize count = usize{pages_[index].width} * pages_[index].height;
            for (uint32 rule = 0; rule < FontBlockRules; ++rule) {
                pages_[index].texels[rule] = texels_.Data() + offsets[index] + rule * count;
            }
        }

        return true;
    }

    // 다른 페이지를 읽은 머티리얼이 통과하지 않는지 본다.
    bool PagesDiffer() const noexcept {
        bool ok = true;
        for (uint32 first = 0; first < FontPageCount; ++first) {
            for (uint32 second = first + 1; second < FontPageCount; ++second) {
                const FontScenePage& a = pages_[first];
                const FontScenePage& b = pages_[second];
                if (a.width != b.width || a.height != b.height) {
                    continue;
                }

                double sum = 0.0;
                const usize count = usize{a.width} * a.height;
                for (usize texel = 0; texel < count; ++texel) {
                    sum += math::Abs(a.texels[0][texel].w - b.texels[0][texel].w);
                }

                const double mean = sum / static_cast<double>(count);
                if (!(mean >= FontMinimumPageDifference)) {
                    printf("    scene FT pages %s and %s differ by only %g\n",
                           FontPages[first].path, FontPages[second].path, mean);
                    ok = false;
                }
            }
        }

        return ok;
    }

    // 머티리얼과 인스턴스를 월드의 렌더 코드와 같은 함수로 푼다.
    bool LoadMaterials() noexcept {
        if (!materials_.TryEnsureCapacity(FontCaseCount)) {
            return false;
        }

        bool ok = true;
        for (uint32 index = 0; index < FontCaseCount; ++index) {
            const AssetLease* const lease =
                Load(FontCases[index].path, GeneratedType<MaterialBase>::Id());
            if (!materials_.TryPushBack(FontSceneMaterial(*input_.allocator)) || lease == nullptr) {
                printf("    scene FT material %s is missing from the cook\n",
                       FontCases[index].path);
                return false;
            }

            bool filled = false;
            (void)input_.assets->With(*lease, [&](ObjectHandle object) noexcept {
                filled = FillMaterial(index, object);
            });
            if (!filled) {
                printf("    scene FT material %s does not read its page\n", FontCases[index].path);
            }

            ok = ok && filled;
        }

        render::RenderMaterialAdd& engineDefault = adds_[FontCaseCount];
        engineDefault.id = MaterialIdOf(FontCaseCount);
        engineDefault.desc = input_.defaultMaterial;
        return ok;
    }

    bool MakeTargets() noexcept {
        for (uint32 index = 0; index < FontCaseCount; ++index) {
            auto handle = input_.lane->Handles().Reserve(render::RenderResourceKind::Texture);
            if (!handle) {
                return false;
            }

            targets_[index] = handle.Value();
            const FontScenePage& page = PageOf(index);
            graphics::TextureDesc desc;
            desc.usage = graphics::TextureUsage::RenderTarget;
            desc.format = PixelFormat::RGBA16Float;
            desc.width = page.width;
            desc.height = page.height;
            if (!Bind(handle.Value(), desc, {})) {
                return false;
            }
        }

        return true;
    }

    // 머티리얼을 더하고 모든 대상을 지운다.
    bool RunClearFrame() noexcept {
        for (uint32 index = 0; index < FontCaseCount; ++index) {
            render::RenderTargetDrawRequest& request = AddRequest(index);
            request.kind = render::RenderTargetDrawKind::Clear;
            request.color = LinearColor(FontClearedValue, FontClearedValue, FontClearedValue, 1.0f);
        }

        render::RendererFramePacket packet;
        packet.changes.materialAdds =
            Span<const render::RenderMaterialAdd>(adds_, FontCaseCount + 1);
        packet.changes.engineDefaultMaterial = MaterialIdOf(FontCaseCount);
        return Draw(packet) && Receive();
    }

    bool RunDrawFrame() noexcept {
        for (uint32 index = 0; index < FontCaseCount; ++index) {
            AddRequest(index).material = MaterialIdOf(index);
        }

        render::RendererFramePacket packet;
        return Draw(packet) && Receive();
    }

    bool CheckTarget(uint32 index) noexcept {
        const FontCase& test = FontCases[index];
        const FontScenePage& page = PageOf(index);
        const usize count = usize{page.width} * page.height;
        Array<uint8> bytes(*input_.allocator);
        auto texture = input_.lane->Handles().Texture(targets_[index]);
        if (!texture || !bytes.TryResize(count * FontTargetTexelBytes) ||
            !input_.device->ReadTexture(texture.Value(), 0, 0, bytes.View())) {
            printf("    scene FT target \"%s\" could not be read\n", test.name);
            return false;
        }

        const double tolerance = page.isBlockCompressed ? FontBlockTolerance : FontPlainTolerance;
        // 마지막 채널은 G + 2B라 차이도 그만큼 커진다.
        const double lastTolerance =
            test.output == FontOutput::Pins ? tolerance * (1.0 + FontBlueWeight) : tolerance;
        // 장치는 한 식만 쓰므로 그림 전체가 두 식 가운데 하나와 맞아야 한다.
        bool isSame = false;
        for (uint32 rule = 0; rule < FontBlockRules && !isSame; ++rule) {
            isSame = CompareTarget(test, page, page.texels[rule], bytes.View(), tolerance,
                                   lastTolerance, rule);
        }

        return isSame;
    }

    static bool CompareTarget(const FontCase& test, const FontScenePage& page, const Vec4d* texels,
                              Span<const uint8> bytes, double tolerance, double lastTolerance,
                              uint32 rule) noexcept {
        const usize count = usize{page.width} * page.height;
        uint32 wrong = 0;
        double largest = 0.0;
        for (usize texel = 0; texel < count; ++texel) {
            uint16 halfs[FontTexelChannels] = {};
            platform::MemoryCopy(halfs, bytes.Data() + texel * FontTargetTexelBytes, sizeof(halfs));
            const Vec3d actual(static_cast<double>(platform::PlatformMath::HalfToFloat(halfs[0])),
                               static_cast<double>(platform::PlatformMath::HalfToFloat(halfs[1])),
                               static_cast<double>(platform::PlatformMath::HalfToFloat(halfs[2])));
            const Vec3d wanted = FontExpected(test.output, texels[texel]);
            const Vec3d error(math::Abs(actual.x - wanted.x), math::Abs(actual.y - wanted.y),
                              math::Abs(actual.z - wanted.z));
            largest = math::Max(largest, math::Max(error.x, math::Max(error.y, error.z)));
            // NaN도 틀린 것이다.
            const bool same =
                error.x <= tolerance && error.y <= tolerance && error.z <= lastTolerance;
            if (!same && wrong++ == 0) {
                printf("    scene FT target \"%s\" at (%u, %u): (%g, %g, %g), expected "
                       "(%g, %g, %g)\n",
                       test.name, static_cast<uint32>(texel % page.width),
                       static_cast<uint32>(texel / page.width), actual.x, actual.y, actual.z,
                       wanted.x, wanted.y, wanted.z);
            }
        }

        printf("    scene FT target \"%s\" with block rule %u: %u x %u, %u wrong pixels, largest "
               "error %g\n",
               test.name, rule, page.width, page.height, wrong, largest);
        return wrong == 0;
    }

    void Close() noexcept {
        Array<render::RenderHandle> closed(*input_.allocator);
        gpu_.Close(*input_.device, closed);
        for (const render::RenderHandle handle : closed) {
            Retire(handle);
        }

        for (const render::RenderHandle target : targets_) {
            Release(target);
        }

        for (const FontScenePage& page : pages_) {
            Release(page.handle);
        }

        leases_.Clear();
    }

private:
    struct PageVisit {
        FontSampleSceneRunner* runner = nullptr;
        FontScenePage* page = nullptr;
        bool isDistanceField = false;
        bool canDecode = true;
        // 올렸으면 None이다. 부르기 전에는 연 적이 없다는 뜻의 NotFound다.
        ErrorCode error = ErrorCode::NotFound;
    };

    static render::RendererDesc MakeDesc(WorkerScheduler& scheduler) noexcept {
        render::RendererDesc desc;
        desc.scheduler = &scheduler;
        desc.frameSlots = render::DefaultFrameSlots;
        desc.gpuSceneCapacity = 64;
        return desc;
    }

    // 렌더러 id의 slot은 FontCases의 자리이고, 엔진 기본 머티리얼이 그다음이다.
    static render::RenderMaterialId MaterialIdOf(uint32 index) noexcept {
        return render::RenderMaterialId{SlotHandle{index, 1}};
    }

    const FontScenePage& PageOf(uint32 index) const noexcept {
        return pages_[static_cast<uint32>(FontCases[index].page)];
    }

    static void VisitPage(void* context, const TexturePlatformData& data, PlatformBulkReader reader,
                          void* readerContext) noexcept {
        auto& visit = *static_cast<PageVisit*>(context);
        visit.error = visit.runner->TakePage(visit, data, reader, readerContext).Error();
    }

    Result<void> TakePage(PageVisit& visit, const TexturePlatformData& data,
                          PlatformBulkReader reader, void* readerContext) noexcept {
        PlatformTextureSource converted(*input_.allocator);
        if (auto made = MakePlatformTextureSource(data, reader, readerContext, converted); !made) {
            return made;
        }

        const render::CookedTextureSource& source = converted.source;
        // 구운 페이지는 mip이 하나이고 스트리밍하지 않는다.
        if (source.mips.Size() != 1 || source.residentTailMips != 1 ||
            source.mips[0].tailOffset + source.mips[0].byteSize > source.tail.Size()) {
            return Result<void>::Failure(ErrorCode::CorruptData);
        }

        render::RenderHandleTable& handles = input_.lane->Handles();
        auto handle = handles.Reserve(render::RenderResourceKind::Texture);
        if (!handle) {
            return Result<void>::Failure(handle.Error());
        }

        visit.page->handle = handle.Value();
        auto upload =
            render::PrepareCookedTexture(*input_.allocator, source, *input_.device, handle.Value());
        if (!upload) {
            return Result<void>::Failure(upload.Error());
        }

        if (!Bind(handle.Value(), upload.Value().desc, upload.Value().pixels.View())) {
            return Result<void>::Failure(ErrorCode::DependencyFailed);
        }

        visit.page->width = source.width;
        visit.page->height = source.height;
        TextureBlockFormat block = TextureBlockFormat::Bc1;
        visit.canDecode = FontBlockFormatOf(source.format, visit.page->isBlockCompressed, block);
        if (!visit.canDecode) {
            printf("    scene FT cannot decode %s pages\n",
                   graphics::PixelFormatName(source.format));
            return Result<void>::Success();
        }

        // 색 페이지는 sRGB, 거리장 페이지는 한 채널의 선형 값이다.
        if (source.srgb == visit.isDistanceField ||
            converted.swizzle.IsIdentity() == visit.isDistanceField) {
            return Result<void>::Failure(ErrorCode::CorruptData);
        }

        const uint8* const bytes = source.tail.Data() + source.mips[0].tailOffset;
        for (uint32 rule = 0; rule < FontBlockRules; ++rule) {
            for (uint32 y = 0; y < source.height; ++y) {
                for (uint32 x = 0; x < source.width; ++x) {
                    uint8 stored[FontTexelChannels] = {};
                    FontStoredTexel(source.format, visit.page->isBlockCompressed, block, bytes,
                                    source.width, x, y, static_cast<ColorBlockRule>(rule), stored);
                    double linear[FontTexelChannels] = {};
                    for (uint32 channel = 0; channel < FontTexelChannels; ++channel) {
                        const double value = stored[channel] / 255.0;
                        linear[channel] =
                            source.srgb && channel < 3 ? FontDecodeSrgb(value) : value;
                    }

                    const Vec4d texel(FontSwizzled(linear, converted.swizzle.red),
                                      FontSwizzled(linear, converted.swizzle.green),
                                      FontSwizzled(linear, converted.swizzle.blue),
                                      FontSwizzled(linear, converted.swizzle.alpha));
                    if (auto pushed = texels_.TryPushBack(texel); !pushed) {
                        return pushed;
                    }
                }
            }
        }

        return Result<void>::Success();
    }

    const AssetLease* Load(const char* path, TypeId type) noexcept {
        AssetRequest request;
        request.expectedType = type;
        for (const CookedManifestEntry& entry : input_.manifest->entries) {
            if (entry.pathHint.View() == StringView(path)) {
                request.id = entry.asset;
            }
        }

        if (request.id.IsNull()) {
            return nullptr;
        }

        auto lease = input_.assets->LoadBlocking(request, "MaterialSceneFontSample");
        if (!lease || !leases_.TryPushBack(Move(lease.Value()))) {
            return nullptr;
        }

        return &leases_[leases_.Size() - 1];
    }

    bool FillMaterial(uint32 index, ObjectHandle object) noexcept {
        ObjectRegistry& registry = input_.assets->Registry();
        const ObjectAccessContext access = registry.OwnerAccess();
        FontSceneMaterial& out = materials_[index];
        Array<ObjectHandle> parameterTextures(*input_.allocator);
        auto resolved = ResolveMaterialInstanceParameters(registry, access, object, out.parameters,
                                                          parameterTextures);
        // 정적 변형이 없으므로 셰이더의 주인은 늘 루트다.
        if (!resolved || resolved.Value().artifactOwner != resolved.Value().root) {
            return false;
        }

        auto root = registry.Resolve<Material>(access, resolved.Value().root);
        auto value = root ? root.Value().Get() : Result<Material*>::Failure(root.Error());
        MaterialReferenceTables owner(*input_.allocator);
        Array<ObjectHandle> table(*input_.allocator);
        if (!value ||
            !ResolveMaterialReferenceTables(registry, access, resolved.Value().root, owner) ||
            !BuildMaterialTextureTable(registry, access, owner.textures.View(),
                                       parameterTextures.View(), out.parameters, table)) {
            return false;
        }

        const bool isParameter = FontCases[index].isParameter;
        if (out.parameters.Size() != (isParameter ? 1u : 0u) ||
            (isParameter && !out.parameters[0].isFont)) {
            printf("    scene FT material %s has %zu parameters\n", FontCases[index].path,
                   out.parameters.Size());
            return false;
        }

        const usize used = isParameter ? static_cast<usize>(out.parameters[0].texture) : 0;
        if (used >= table.Size() || table[used] != PageOf(index).object) {
            return false;
        }

        for (const ObjectHandle texture : table) {
            const FontScenePage* const page = FindPage(texture);
            if (page == nullptr ||
                !out.textures.TryPushBack(render::RenderTextureRef{page->handle.slot}) ||
                !out.extents.TryPushBack(
                    render::RenderTextureExtent{page->width, page->height, 1})) {
                return false;
            }
        }

        render::RenderMaterialAdd& add = adds_[index];
        add.id = MaterialIdOf(index);
        add.desc.parameters = out.parameters.View();
        add.desc.artifacts = value.Value()->artifacts.View();
        add.desc.formatArtifacts = value.Value()->formatArtifacts.View();
        add.desc.referencedTextureCount = static_cast<uint32>(out.textures.Size());
        add.desc.textures = out.textures.View();
        add.desc.textureExtents = out.extents.View();
        return true;
    }

    const FontScenePage* FindPage(ObjectHandle object) const noexcept {
        for (const FontScenePage& page : pages_) {
            if (page.object == object) {
                return &page;
            }
        }

        return nullptr;
    }

    bool Bind(render::RenderHandle handle, const graphics::TextureDesc& desc,
              Span<const uint8> pixels) noexcept {
        auto texture = input_.device->CreateTexture(desc, pixels);
        if (!texture) {
            printf("    scene FT texture could not be created: %s\n",
                   ErrorCodeName(texture.Error()));
            return false;
        }

        if (!input_.lane->Handles().BindTexture(handle, texture.Value())) {
            input_.device->Retire(texture.Value());
            return false;
        }

        return true;
    }

    render::RenderTargetDrawRequest& AddRequest(uint32 index) noexcept {
        const FontScenePage& page = PageOf(index);
        render::RenderTargetDrawRequest& request = requests_[index];
        request = render::RenderTargetDrawRequest{};
        request.number = nextNumber_++;
        request.target.texture = render::RenderTextureRef{targets_[index].slot};
        request.target.format = PixelFormat::RGBA16Float;
        request.target.width = page.width;
        request.target.height = page.height;
        request.target.mips = 1;
        isReceived_[index] = false;
        return request;
    }

    bool Draw(render::RendererFramePacket& packet) noexcept {
        graphics::Device& device = *input_.device;
        render::RenderHandleTable& handles = input_.lane->Handles();
        packet.scene = FontSampleSceneId;
        packet.targetDraws.requests =
            Span<const render::RenderTargetDrawRequest>(requests_, FontCaseCount);
        // 앞 프레임의 결과를 모두 받았으므로 가장 작은 번호는 이 프레임에 있다.
        packet.targetDraws.oldestLive = requests_[0].number;
        ++frame_;
        render::RenderGraphDesc graphDesc;
        graphDesc.device = &device;
        graphDesc.handles = &handles;
        graphDesc.pool = &pool_;
        graphDesc.arena = &arena_;
        graphDesc.frame = frame_;
        Array<render::RenderHandle> retired(*input_.allocator);
        bool ok = false;
        {
            render::RenderGraph graph(graphDesc);
            Array<render::RendererSceneOutput> outputs(*input_.allocator);
            ok = renderer_.ApplyFrame(packet, frame_).IsOk() &&
                 gpu_.UploadScene(device, handles, packet.scene).IsOk() &&
                 gpu_.AddScenePasses(device, handles, graph, cache_, packet.scene, outputs, retired)
                     .IsOk();
            auto executed =
                ok ? graph.Execute() : Result<void>::Failure(ErrorCode::InvalidArgument);
            if (!executed) {
                printf("    scene FT graph error: %.*s\n",
                       static_cast<int>(graph.LastError().ByteCount()), graph.LastError().Data());
            }

            ok = executed.IsOk();
        }

        // 렌더 lane 처리기(RendererLaneScenes)가 프레임 끝에 하는 일이다.
        gpu_.PostTargetDrawResults(*input_.lane, ok,
                                   Span<const render::RendererFramePacket>(&packet, 1));
        ok = device.WaitIdle().IsOk() && ok;
        for (const render::RenderHandle handle : retired) {
            Retire(handle);
        }

        return ok;
    }

    // 요청마다 결과가 하나씩 오고 모두 성공인지 본다.
    bool Receive() noexcept {
        Array<render::RenderNotice> notices(*input_.allocator);
        uint32 count = 0;
        bool ok = true;
        for (uint32 attempt = 0; attempt < FontWaitAttempts && count < FontCaseCount; ++attempt) {
            if (attempt != 0) {
                platform::SleepFor(FontWaitMilliseconds);
            }

            notices.Clear();
            if (!input_.lane->Drain(render::RenderDrainReason::Test) ||
                !input_.lane->Notices().TakeAll(notices)) {
                return false;
            }

            for (const render::RenderNotice& notice : notices) {
                render::RenderTargetDrawTag tag;
                if (notice.kind != render::RenderNoticeKind::ReadbackReady ||
                    !render::DecodeRenderTargetDrawTag(notice.value, tag)) {
                    continue;
                }

                ok = input_.lane->TakeReadback(notice.frame).IsOk() && Accept(tag) && ok;
                ++count;
            }
        }

        if (count != FontCaseCount) {
            printf("    scene FT got %u results for %u requests\n", count, FontCaseCount);
        }

        return ok && count == FontCaseCount;
    }

    bool Accept(const render::RenderTargetDrawTag& tag) noexcept {
        for (uint32 index = 0; index < FontCaseCount; ++index) {
            if (requests_[index].number != tag.number) {
                continue;
            }

            const bool isNew = !isReceived_[index];
            isReceived_[index] = true;
            if (isNew && tag.error == ErrorCode::None && tag.isWritten) {
                return true;
            }

            printf("    scene FT request \"%s\": %s (written %d%s)\n", FontCases[index].name,
                   ErrorCodeName(tag.error), tag.isWritten ? 1 : 0, isNew ? "" : ", again");
            return false;
        }

        printf("    scene FT got a result for an unknown request\n");
        return false;
    }

    // 텍스처를 잇지 못한 예약은 놓을 장치 자원이 없다.
    void Release(render::RenderHandle handle) noexcept {
        if (handle.IsNull()) {
            return;
        }

        if (input_.lane->Handles().Texture(handle)) {
            Retire(handle);
        } else if (input_.lane->Handles().BeginRetire(handle)) {
            (void)input_.lane->Handles().Remove(handle);
        }
    }

    void Retire(render::RenderHandle handle) noexcept {
        auto retired = handle.IsNull()
                           ? Result<render::RenderHandleTable::RetiredResource>::Failure(
                                 ErrorCode::StaleHandle)
                           : input_.lane->Handles().BeginRetire(handle);
        if (!retired) {
            return;
        }

        render::ReleaseRetiredResource(*input_.device, handle, retired.Value());
        if (!input_.removals->TryPushBack(handle)) {
            printf("    scene FT could not record a retired render handle\n");
        }
    }

    const FontSampleSceneInput& input_;
    render::GraphResourcePool pool_;
    FrameArena arena_;
    render::PipelineCache cache_;
    WorkerScheduler scheduler_;
    render::Renderer renderer_;
    render::RendererGpu gpu_;
    Array<AssetLease> leases_;
    Array<Vec4d> texels_;
    Array<FontSceneMaterial> materials_;
    FontScenePage pages_[FontPageCount];
    render::RenderHandle targets_[FontCaseCount] = {};
    render::RenderMaterialAdd adds_[FontCaseCount + 1];
    render::RenderTargetDrawRequest requests_[FontCaseCount];
    bool isReceived_[FontCaseCount] = {};
    uint64 nextNumber_ = 1;
    uint64 frame_ = 0;
};

void RunFontFrames(const FontSampleSceneInput& input, FontSampleSceneRunner& runner,
                   void (*check)(bool, const char*) noexcept) noexcept {
    bool canDecode = true;
    const bool loaded = runner.LoadPages(canDecode);
    if (!canDecode) {
        printf("  [NOT RUN] %s scene FT: the CPU cannot decode this cook's font pages\n",
               input.name);
        return;
    }

    check(loaded, "scene FT reads the cooked font pages");
    if (!loaded) {
        return;
    }

    check(runner.PagesDiffer(), "the font pages of scene FT are different pictures");
    const bool resolved = runner.LoadMaterials() && runner.MakeTargets();
    check(resolved, "scene FT materials resolve the font page that they name");
    if (!resolved) {
        return;
    }

    const bool drawn = runner.RunClearFrame() && runner.RunDrawFrame();
    check(drawn, "scene FT draws every font material");
    if (!drawn) {
        return;
    }

    bool same = true;
    for (uint32 index = 0; index < FontCaseCount; ++index) {
        same = runner.CheckTarget(index) && same;
    }

    check(same, "font sample nodes give the texels of the cooked font pages");
}

} // namespace

void RunFontSampleScene(const FontSampleSceneInput& input,
                        void (*check)(bool, const char*) noexcept) noexcept {
    printf("  scene FT\n");
    FontSampleSceneRunner runner(input);
    const bool opened = runner.Open();
    check(opened, "scene FT opens its renderer");
    if (opened) {
        RunFontFrames(input, runner, check);
    }

    runner.Close();
}

} // namespace sandbox
