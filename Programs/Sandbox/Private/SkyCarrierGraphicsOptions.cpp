#include "SkyCarrierGraphicsOptions.h"

namespace sandbox {

namespace {

using Choice = SkyCarrierGraphicsChoice;
using Option = SkyCarrierGraphicsOption;
using Tab = SkyCarrierGraphicsTab;

// 여러 옵션을 한 번에 정하는 품질 묶음이다. High는 데모가 시작할 때의 값이다. 묶음을 고른 뒤 바꾼
// 줄은 묶음보다 우선한다.
constexpr Choice Presets[] = {
    {"Low", "quality.anti_aliasing=1 quality.global_illumination=1 "
            "render.polyte.max_pixels_per_edge=4 render.ssr.quality=1 render.shadow.quality=2 "
            "render.shadow.csm.max_resolution=1024 "
            "render.shadow.max_resolution=1024 render.shadow.csm.max_cascades=2 "
            "render.shadow.distance_scale=0.75 "
            "render.volumetric_cloud.view_ray_sample_max_count=192 "
            "render.volumetric_render_target.mode=0 render.volumetric_cloud.shadow_map=1 "
            "render.volumetric_cloud.shadow_map.max_resolution=512 render.light_shaft.quality=1 "
            "render.light_shaft.downsample_factor=4 render.lens_flare.quality=1 "
            "render.motion_blur.quality=1 render.motion_blur.separable=0 "
            "render.depth_of_field.quality=1 render.max_anisotropy=2 "
            "render.texture_streaming.mip_bias=1 render.texture_streaming.pool_size_mb=400 "
            "render.texture_streaming.limit_to_vram=true "
            "render.contact_shadows=0"},
    {"Medium", "quality.anti_aliasing=2 quality.global_illumination=2 "
               "render.polyte.max_pixels_per_edge=2 render.ssr.quality=2 render.shadow.quality=3 "
               "render.shadow.csm.max_resolution=1024 "
               "render.shadow.max_resolution=1024 render.shadow.csm.max_cascades=3 "
               "render.shadow.distance_scale=1 "
               "render.volumetric_cloud.view_ray_sample_max_count=384 "
               "render.volumetric_render_target.mode=0 render.volumetric_cloud.shadow_map=1 "
               "render.volumetric_cloud.shadow_map.max_resolution=512 render.light_shaft.quality=1 "
               "render.light_shaft.downsample_factor=2 render.lens_flare.quality=2 "
               "render.motion_blur.quality=3 render.motion_blur.separable=0 "
               "render.depth_of_field.quality=2 "
               "render.texture_streaming.mip_bias=0 render.texture_streaming.pool_size_mb=600 "
               "render.texture_streaming.limit_to_vram=true "
               "render.max_anisotropy=4 render.contact_shadows=1"},
    {"High", "quality.anti_aliasing=3 quality.global_illumination=3 "
             "render.polyte.max_pixels_per_edge=1 render.ssr.quality=3 render.shadow.quality=5 "
             "render.shadow.csm.max_resolution=2048 "
             "render.shadow.max_resolution=2048 render.shadow.csm.max_cascades=4 "
             "render.shadow.distance_scale=1 "
             "render.volumetric_cloud.view_ray_sample_max_count=768 "
             "render.volumetric_render_target.mode=0 render.volumetric_cloud.shadow_map=1 "
             "render.volumetric_cloud.shadow_map.max_resolution=2048 render.light_shaft.quality=1 "
             "render.light_shaft.downsample_factor=2 render.lens_flare.quality=2 "
             "render.motion_blur.quality=4 render.motion_blur.separable=1 "
             "render.depth_of_field.quality=2 render.max_anisotropy=8 "
             "render.texture_streaming.mip_bias=0 render.texture_streaming.pool_size_mb=1000 "
             "render.texture_streaming.limit_to_vram=false "
             "render.contact_shadows=1"},
    {"Ultra", "quality.anti_aliasing=4 quality.global_illumination=4 "
              "render.polyte.max_pixels_per_edge=1 render.ssr.quality=4 render.shadow.quality=5 "
              "render.shadow.csm.max_resolution=4096 "
              "render.shadow.max_resolution=4096 render.shadow.csm.max_cascades=4 "
              "render.shadow.distance_scale=1.5 "
              "render.volumetric_cloud.view_ray_sample_max_count=1536 "
              "render.volumetric_render_target.mode=1 render.volumetric_cloud.shadow_map=1 "
              "render.volumetric_cloud.shadow_map.max_resolution=2048 render.light_shaft.quality=1 "
              "render.light_shaft.downsample_factor=1 render.lens_flare.quality=3 "
              "render.motion_blur.quality=4 render.motion_blur.separable=1 "
              "render.depth_of_field.quality=4 "
              "render.texture_streaming.mip_bias=0 render.texture_streaming.pool_size_mb=3000 "
              "render.texture_streaming.limit_to_vram=false "
              "render.max_anisotropy=16 render.contact_shadows=1"}};

// 장면을 그리는 방식이다. 경로 추적은 느리지만 정확한 기준 그림이고, 카메라가 멈춰 있는 동안
// 표본을 쌓는다. 저장하지 않는다(SkyCarrierGraphics::Save): 다음 실행은 늘 Real-Time으로 시작한다.
constexpr Choice RenderModes[] = {{"Real-Time", "debug.path_tracing=0"},
                                  {"Path Tracing (Experimental)", "debug.path_tracing=1"}};

// 화면이다. 크기는 Fullscreen에서 모니터의 해상도, Windowed에서 창의 크기다. Borderless는 늘
// 모니터의 지금 해상도다: 그때 크기를 고르면 Fullscreen이 된다(SkyCarrierGraphics::Stage).
constexpr Choice WindowModes[] = {{"Fullscreen", "window.mode=2"},
                                  {"Borderless", "window.mode=1"},
                                  {"Windowed", "window.mode=0"}};
// 번호는 platform::Window::MonitorIndex다. 연결되지 않은 모니터는 고를 수 없다
// (SkyCarrierGraphics::IsOffered).
constexpr Choice Monitors[] = {
    {"Monitor 1", "window.monitor=0"}, {"Monitor 2", "window.monitor=1"},
    {"Monitor 3", "window.monitor=2"}, {"Monitor 4", "window.monitor=3"},
    {"Monitor 5", "window.monitor=4"}, {"Monitor 6", "window.monitor=5"}};
constexpr Choice WindowSizes[] = {
    {"1280 x 720", "window.size=1280x720"},   {"1600 x 900", "window.size=1600x900"},
    {"1920 x 1080", "window.size=1920x1080"}, {"2560 x 1080", "window.size=2560x1080"},
    {"2560 x 1440", "window.size=2560x1440"}, {"3440 x 1440", "window.size=3440x1440"},
    {"3840 x 2160", "window.size=3840x2160"}};
constexpr Choice VerticalSync[] = {{"Off", "window.vsync=0"}, {"On", "window.vsync=1"}};
// 셋이면 화면에 나갈 차례를 기다리는 그림이 있어도 다음 그림을 그린다.
constexpr Choice TripleBuffering[] = {{"Off", "window.triple_buffer=0"},
                                      {"On", "window.triple_buffer=1"}};
// GPU가 아직 끝내지 않은 프레임의 수다(RenderBase 5.3절).
constexpr Choice PreRenderedFrames[] = {{"2", "window.frames_in_flight=2"},
                                        {"3", "window.frames_in_flight=3"}};
// 그린 프레임 사이마다 하나를 만들어 보인다(render.frame_generation의 값).
constexpr Choice FrameGenerations[] = {{"Off", "render.frame_generation=0"},
                                       {"AMD FSR", "render.frame_generation=1"}};
constexpr Choice FrameLimits[] = {
    {"30", "window.frame_limit=30"},   {"60", "window.frame_limit=60"},
    {"120", "window.frame_limit=120"}, {"144", "window.frame_limit=144"},
    {"240", "window.frame_limit=240"}, {"Unlimited", "window.frame_limit=0"}};
constexpr Choice HdrOutput[] = {{"Off", "render.hdr.enable=0"}, {"On", "render.hdr.enable=1"}};
constexpr Choice Brightness[] = {
    {"-3", "render.display.gamma=1.9"}, {"-2", "render.display.gamma=2.0"},
    {"-1", "render.display.gamma=2.1"}, {"0", "render.display.gamma=2.2"},
    {"+1", "render.display.gamma=2.3"}, {"+2", "render.display.gamma=2.4"},
    {"+3", "render.display.gamma=2.5"}};

// 배율과 안티에일리어싱이다. window.upscaling은 업스케일을 고른 상태다: 끄면 출력 해상도로 그린다.
// 안티에일리어싱도 업스케일러의 몫이라 함께 정한다. 외부 업스케일러는 TSR(4) 위에서 돌린다: 쓸 수
// 없으면 렌더러가 TSR로 그린다.
constexpr const char* UpscalerCompanions = "render.upscaler_quality=2";
constexpr const char* EngineCompanions = "render.upscaler_quality=0 render.screen_percentage=67";
constexpr Choice Upscalers[] = {
    {"Off", "window.upscaling=0 render.screen_percentage=100", "render.upscaler_quality=0"},
    {"Rocks TSR", "window.upscaling=1 render.temporal_upscaler=0 render.anti_aliasing.method=4",
     EngineCompanions},
    {"Rocks TAA",
     "window.upscaling=1 render.temporal_upscaler=0 render.anti_aliasing.method=2 "
     "render.temporal_aa.upsampling=1",
     EngineCompanions},
    {"AMD FSR", "window.upscaling=1 render.temporal_upscaler=1 render.anti_aliasing.method=4",
     UpscalerCompanions},
    {"NVIDIA DLSS", "window.upscaling=1 render.temporal_upscaler=2 render.anti_aliasing.method=4",
     UpscalerCompanions},
    {"Intel XeSS", "window.upscaling=1 render.temporal_upscaler=3 render.anti_aliasing.method=4",
     UpscalerCompanions},
    {"Apple MetalFX", "window.upscaling=1 render.temporal_upscaler=4 render.anti_aliasing.method=4",
     UpscalerCompanions}};
constexpr Choice UpscalerQualities[] = {{"Render Scale", "render.upscaler_quality=0"},
                                        {"Native AA", "render.upscaler_quality=1"},
                                        {"Quality", "render.upscaler_quality=2"},
                                        {"Balanced", "render.upscaler_quality=3"},
                                        {"Performance", "render.upscaler_quality=4"},
                                        {"Ultra Performance", "render.upscaler_quality=5"}};
constexpr Choice RenderScales[] = {
    {"Auto", "render.screen_percentage=0"},    {"50 %", "render.screen_percentage=50"},
    {"58 %", "render.screen_percentage=58"},   {"67 %", "render.screen_percentage=67"},
    {"77 %", "render.screen_percentage=77"},   {"85 %", "render.screen_percentage=85"},
    {"100 %", "render.screen_percentage=100"}, {"125 %", "render.screen_percentage=125"},
    {"150 %", "render.screen_percentage=150"}, {"200 %", "render.screen_percentage=200"}};
constexpr Choice FsrSharpness[] = {{"Off", "render.fsr.sharpness=0"},
                                   {"25 %", "render.fsr.sharpness=0.25"},
                                   {"50 %", "render.fsr.sharpness=0.5"},
                                   {"75 %", "render.fsr.sharpness=0.75"},
                                   {"100 %", "render.fsr.sharpness=1.0"}};
// 업스케일러를 출력 해상도 그대로 쓰면 안티에일리어싱이다(DLAA).
constexpr Choice AntiAliasing[] = {
    {"Off", "render.anti_aliasing.method=0"},
    {"FXAA", "render.anti_aliasing.method=1"},
    {"SMAA", "render.anti_aliasing.method=5"},
    {"TAA", "render.anti_aliasing.method=2 render.temporal_upscaler=0"},
    {"TSR", "render.anti_aliasing.method=4 render.temporal_upscaler=0"},
    {"NVIDIA DLAA",
     "render.anti_aliasing.method=4 render.temporal_upscaler=2 render.upscaler_quality=1"},
    {"AMD FSR Native AA",
     "render.anti_aliasing.method=4 render.temporal_upscaler=1 render.upscaler_quality=1", "", "",
     "AMD FSR Native"},
    {"Intel XeSS Native AA",
     "render.anti_aliasing.method=4 render.temporal_upscaler=3 render.upscaler_quality=1", "", "",
     "Intel XeSS Native"},
    {"Apple MetalFX Native AA",
     "render.anti_aliasing.method=4 render.temporal_upscaler=4 render.upscaler_quality=1", "", "",
     "Apple MetalFX Native"}};
// 글자는 NVIDIA가 붙인 모델의 이름이다. L과 M은 RTX 20·30에서 부담이 크다.
constexpr Choice DlssModels[] = {{"Auto (Recommended)", "render.dlss.model=0"},
                                 {"DLSS 4 (K)", "render.dlss.model=1"},
                                 {"DLSS 4.5 (M)", "render.dlss.model=3"},
                                 {"DLSS 4.5 (L)", "render.dlss.model=2"}};
constexpr Choice SmaaQualities[] = {{"Low", "render.smaa.quality=0"},
                                    {"Medium", "render.smaa.quality=1"},
                                    {"High", "render.smaa.quality=2"},
                                    {"Ultra", "render.smaa.quality=3"}};

// Ultra부터 이력을 출력의 두 배 해상도로 쌓는다.
constexpr Choice TsrQualities[] = {{"Low", "quality.anti_aliasing=0"},
                                   {"Medium", "quality.anti_aliasing=1"},
                                   {"High", "quality.anti_aliasing=2"},
                                   {"Ultra", "quality.anti_aliasing=3"},
                                   {"Cinematic", "quality.anti_aliasing=4"}};

// 빛이다. SVOTI의 integration mode는 1이 확산, 2가 확산과 반사다(0은 가려짐만 그린다). 터널은
// 지름이 12 m보다 커서 확산 빛도 50 m까지 찾는다. 거친 단계는 촘촘한 단계에서 방향별로 줄여
// 만들고(directional) 세 번 튄 빛까지 모은다: 조명 확인 방에서 기준 그림과 가장 가깝다.
constexpr const char* DiffuseCompanions =
    "render.voxel_gi.cone_max_length=5000 render.voxel_gi.bounces=3";
// Ray Traced는 UE가 하드웨어 광선을 켰을 때 쓰는 조합이다: 화면 probe가 삼각형에 광선을 쏘고 맞은
// 자리에서 머티리얼을 비춘다. Radia와 post.gi가 같으므로 먼저 둔다(앞에서부터 맞는 값을 찾는다).
// Radia를 고르면 Radia Hit Lighting을 되돌려 둘을 가른다.
constexpr Choice GlobalIllumination[] = {
    {"Off", "post.gi=0"},
    {"SVOTI Occlusion", "post.gi=1 render.voxel_gi.integration_mode=0"},
    {"SVOTI Diffuse",
     "post.gi=1 render.voxel_gi.integration_mode=1 render.voxel_gi.relight_budget=64 "
     "render.voxel_gi.directional=1",
     DiffuseCompanions},
    {"SVOTI Diffuse + Specular",
     "post.gi=1 render.voxel_gi.integration_mode=2 render.voxel_gi.relight_budget=64 "
     "render.voxel_gi.directional=1",
     DiffuseCompanions},
    {"Ray Traced",
     "post.gi=2 render.radia.hardware_ray_tracing=true "
     "render.radia.hardware_ray_tracing.lighting_mode=1",
     "render.radia.hardware_ray_tracing=true render.radia.hardware_ray_tracing.lighting_mode=1", "",
     "Ray Traced (Experimental)"},
    {"Radia", "post.gi=2", "render.radia.hardware_ray_tracing.lighting_mode=0"}};
constexpr Choice RadiaQualities[] = {{"Low", "quality.global_illumination=1"},
                                     {"Medium", "quality.global_illumination=2"},
                                     {"High", "quality.global_illumination=3"},
                                     {"Cinematic", "quality.global_illumination=4"}};
// 가장 촘촘한 voxel은 단계를 하나 더해 같은 거리를 덮는다.
constexpr Choice VoxelSizes[] = {
    {"Low (100 cm)", "render.voxel_gi.min_voxel_size=100 render.voxel_gi.levels=4"},
    {"Medium (50 cm)", "render.voxel_gi.min_voxel_size=50 render.voxel_gi.levels=4"},
    {"High (25 cm)", "render.voxel_gi.min_voxel_size=25 render.voxel_gi.levels=5"}};
constexpr Choice VoxelReach[] = {{"12 m", "render.voxel_gi.cone_max_length=1200"},
                                 {"25 m", "render.voxel_gi.cone_max_length=2500"},
                                 {"50 m", "render.voxel_gi.cone_max_length=5000"},
                                 {"100 m", "render.voxel_gi.cone_max_length=10000"}};
constexpr Choice VoxelBounces[] = {{"0", "render.voxel_gi.bounces=0"},
                                   {"1", "render.voxel_gi.bounces=1"},
                                   {"2", "render.voxel_gi.bounces=2"},
                                   {"3", "render.voxel_gi.bounces=3"}};
// Radia 반사는 간접광도 Radia일 때만 고를 수 있다. quality.reflections 2부터 Radia 반사가 켜진다.
// 화면 공간 반사의 단계는 render.ssr.quality가 정한다: 데모의 후처리가 볼륨 쪽 상한을 100으로 연다.
constexpr Choice Reflections[] = {
    {"Off", "post.reflections=0"},
    {"Screen Low", "post.reflections=1 render.ssr.quality=1"},
    {"Screen Medium", "post.reflections=1 render.ssr.quality=2"},
    {"Screen High", "post.reflections=1 render.ssr.quality=3"},
    {"Screen Ultra", "post.reflections=1 render.ssr.quality=4"},
    {"Radia Medium", "post.reflections=2 quality.reflections=2", "", "post.gi=2"},
    {"Radia High", "post.reflections=2 quality.reflections=3", "", "post.gi=2"},
    {"Radia Cinematic", "post.reflections=2 quality.reflections=4", "", "post.gi=2"},
    {"Ray Traced (Experimental)", "post.reflections=3"}};
constexpr Choice AmbientOcclusion[] = {{"Off", "post.ao=0"},
                                       {"50 %", "post.ao=0.35"},
                                       {"100 %", "post.ao=0.7"},
                                       {"140 %", "post.ao=1"}};
constexpr Choice ShadowFilters[] = {{"Off", "render.shadow.quality=0"},
                                    {"Hard", "render.shadow.quality=1"},
                                    {"Bilinear", "render.shadow.quality=2"},
                                    {"Soft 3x3", "render.shadow.quality=3"},
                                    {"Soft 5x5", "render.shadow.quality=5"}};
constexpr Choice ShadowResolutions[] = {
    {"512", "render.shadow.csm.max_resolution=512 render.shadow.max_resolution=512"},
    {"1024", "render.shadow.csm.max_resolution=1024 render.shadow.max_resolution=1024"},
    {"2048", "render.shadow.csm.max_resolution=2048 render.shadow.max_resolution=2048"},
    {"4096", "render.shadow.csm.max_resolution=4096 render.shadow.max_resolution=4096"}};
constexpr Choice ShadowCascades[] = {{"1", "render.shadow.csm.max_cascades=1"},
                                     {"2", "render.shadow.csm.max_cascades=2"},
                                     {"3", "render.shadow.csm.max_cascades=3"},
                                     {"4", "render.shadow.csm.max_cascades=4"}};
constexpr Choice ShadowDistances[] = {{"50 %", "render.shadow.distance_scale=0.5"},
                                      {"75 %", "render.shadow.distance_scale=0.75"},
                                      {"100 %", "render.shadow.distance_scale=1"},
                                      {"150 %", "render.shadow.distance_scale=1.5"},
                                      {"200 %", "render.shadow.distance_scale=2"}};
constexpr Choice ContactShadows[] = {{"Off", "render.contact_shadows=0"},
                                     {"On", "render.contact_shadows=1"}};

// 광선이다. Default는 장면(후처리 볼륨이나 광원)이 정한 값을 쓴다.
constexpr Choice RayTracedShadows[] = {{"Off", "render.ray_shadows.enabled=false"},
                                       {"On (Experimental)", "render.ray_shadows.enabled=true"}};
constexpr Choice ShadowRays[] = {
    {"Default", "render.ray_shadows.samples=-1"}, {"1", "render.ray_shadows.samples=1"},
    {"2", "render.ray_shadows.samples=2"},        {"4", "render.ray_shadows.samples=4"},
    {"8", "render.ray_shadows.samples=8"},        {"16", "render.ray_shadows.samples=16"}};
constexpr Choice ShadowNoiseFilter[] = {{"Off", "render.ray_shadows.denoiser.enabled=false"},
                                        {"On", "render.ray_shadows.denoiser.enabled=true"}};
constexpr Choice ReflectionDetails[] = {
    {"Half Resolution", "render.radia.reflection.downsample=2"},
    {"Full Resolution", "render.radia.reflection.downsample=1"}};
constexpr Choice ReflectionBounces[] = {{"Default", "render.radia.reflection.max_bounces=0"},
                                        {"1", "render.radia.reflection.max_bounces=1"},
                                        {"2", "render.radia.reflection.max_bounces=2"},
                                        {"4", "render.radia.reflection.max_bounces=4"},
                                        {"8", "render.radia.reflection.max_bounces=8"}};
constexpr Choice RadiaRays[] = {{"Distance Fields", "render.radia.hardware_ray_tracing=false"},
                                {"Hardware", "render.radia.hardware_ray_tracing=true"}};
constexpr Choice RadiaHitLighting[] = {
    {"Surface Cache", "render.radia.hardware_ray_tracing.lighting_mode=0"},
    {"Reflections", "render.radia.hardware_ray_tracing.lighting_mode=2"},
    {"Light and Reflections", "render.radia.hardware_ray_tracing.lighting_mode=1"}};
constexpr Choice PathSamples[] = {{"Default", "render.path_tracing.samples_per_pixel=-1"},
                                  {"64", "render.path_tracing.samples_per_pixel=64"},
                                  {"256", "render.path_tracing.samples_per_pixel=256"},
                                  {"1024", "render.path_tracing.samples_per_pixel=1024"},
                                  {"4096", "render.path_tracing.samples_per_pixel=4096"},
                                  {"16384", "render.path_tracing.samples_per_pixel=16384"}};
constexpr Choice PathBounces[] = {
    {"Default", "render.path_tracing.max_bounces=-1"}, {"1", "render.path_tracing.max_bounces=1"},
    {"2", "render.path_tracing.max_bounces=2"},        {"4", "render.path_tracing.max_bounces=4"},
    {"8", "render.path_tracing.max_bounces=8"},        {"16", "render.path_tracing.max_bounces=16"},
    {"64", "render.path_tracing.max_bounces=64"}};
constexpr Choice BrightDotFilter[] = {{"Off", "render.path_tracing.max_path_intensity=0"},
                                      {"Default", "render.path_tracing.max_path_intensity=-1"},
                                      {"Strong", "render.path_tracing.max_path_intensity=8"}};
constexpr Choice AdaptiveSampling[] = {{"Off", "render.path_tracing.adaptive_sampling=false"},
                                       {"On", "render.path_tracing.adaptive_sampling=true"}};

// 하늘이다.
constexpr Choice Clouds[] = {{"Off", "render.volumetric_cloud=0"},
                             {"On", "render.volumetric_cloud=1"}};
constexpr Choice CloudSamples[] = {
    {"Low", "render.volumetric_cloud.view_ray_sample_max_count=192"},
    {"Medium", "render.volumetric_cloud.view_ray_sample_max_count=384"},
    {"High", "render.volumetric_cloud.view_ray_sample_max_count=768"},
    {"Ultra", "render.volumetric_cloud.view_ray_sample_max_count=1536"}};
// 구름을 16프레임에 걸쳐 나눠 그리는 방식(mode 2)은 없다: 가까운 구름을 뚫고 날면 길게 끌린다.
constexpr Choice CloudTargets[] = {{"Quarter", "render.volumetric_render_target.mode=0"},
                                   {"Half", "render.volumetric_render_target.mode=1"},
                                   {"Full", "render.volumetric_render_target.mode=3"}};
constexpr Choice CloudShadows[] = {
    {"Off", "render.volumetric_cloud.shadow_map=0"},
    {"Low",
     "render.volumetric_cloud.shadow_map=1 render.volumetric_cloud.shadow_map.max_resolution=512"},
    {"High", "render.volumetric_cloud.shadow_map=1 "
             "render.volumetric_cloud.shadow_map.max_resolution=2048"}};
constexpr Choice VolumetricFog[] = {
    {"Off", "render.volumetric_fog=0"},
    {"Low", "render.volumetric_fog=1 render.volumetric_fog.grid_pixel_size=32 "
            "render.volumetric_fog.grid_size_z=32"},
    {"Medium", "render.volumetric_fog=1 render.volumetric_fog.grid_pixel_size=16 "
               "render.volumetric_fog.grid_size_z=64"},
    {"High", "render.volumetric_fog=1 render.volumetric_fog.grid_pixel_size=8 "
             "render.volumetric_fog.grid_size_z=128"}};
constexpr Choice LightShafts[] = {
    {"Off", "render.light_shaft.quality=0"},
    {"Low", "render.light_shaft.quality=1 render.light_shaft.downsample_factor=4"},
    {"High", "render.light_shaft.quality=1 render.light_shaft.downsample_factor=2"},
    {"Ultra", "render.light_shaft.quality=1 render.light_shaft.downsample_factor=1"}};
constexpr Choice TranslucentLight[] = {{"Off", "render.translucency_lighting_volume=0"},
                                       {"On", "render.translucency_lighting_volume=1"}};

// 효과다.
constexpr Choice Bloom[] = {{"Off", "post.bloom=0"},
                            {"50 %", "post.bloom=0.3375"},
                            {"100 %", "post.bloom=0.675"},
                            {"150 %", "post.bloom=1.0125"}};
constexpr Choice LensFlares[] = {{"Off", "render.lens_flare.quality=0"},
                                 {"Low", "render.lens_flare.quality=1"},
                                 {"Medium", "render.lens_flare.quality=2"},
                                 {"High", "render.lens_flare.quality=3"}};
constexpr Choice MotionBlur[] = {
    {"Off", "render.motion_blur.quality=0 render.motion_blur.separable=0"},
    {"Low", "render.motion_blur.quality=1 render.motion_blur.separable=0"},
    {"Medium", "render.motion_blur.quality=2 render.motion_blur.separable=0"},
    {"High", "render.motion_blur.quality=3 render.motion_blur.separable=0"},
    {"Ultra", "render.motion_blur.quality=4 render.motion_blur.separable=1"}};
constexpr Choice DepthOfField[] = {{"Off", "render.depth_of_field.quality=0"},
                                   {"Low", "render.depth_of_field.quality=1"},
                                   {"Medium", "render.depth_of_field.quality=2"},
                                   {"High", "render.depth_of_field.quality=3"},
                                   {"Ultra", "render.depth_of_field.quality=4"}};
constexpr Choice FilmGrain[] = {
    {"Off", "post.grain=0"}, {"Low", "post.grain=0.2"}, {"High", "post.grain=0.5"}};
constexpr Choice Fringe[] = {
    {"Off", "post.fringe=0"}, {"Low", "post.fringe=0.5"}, {"High", "post.fringe=1.5"}};
constexpr Choice Vignette[] = {
    {"Off", "post.vignette=0"}, {"Low", "post.vignette=0.4"}, {"High", "post.vignette=0.8"}};
constexpr Choice AutoExposure[] = {{"Basic", "render.eye_adaptation_quality=1"},
                                   {"Histogram", "render.eye_adaptation_quality=2"}};

// 세밀함이다.

// 텍스처의 가장 큰 밉 몇 단을 올리지 않는가다. 데모의 텍스처는 모두 더해도 풀보다 작아서, 화면을
// 바꾸는 것은 풀이 아니라 이 값이다.
constexpr Choice TextureQualities[] = {{"Low", "render.texture_streaming.mip_bias=2"},
                                       {"Medium", "render.texture_streaming.mip_bias=1"},
                                       {"High", "render.texture_streaming.mip_bias=0"}};
// 스트리밍이 쓰는 풀이다. 작은 둘은 남은 장치 메모리까지로도 줄인다(품질 묶음 quality.texture와
// 같다).
constexpr Choice TextureMemory[] = {
    {"400 MB",
     "render.texture_streaming.pool_size_mb=400 render.texture_streaming.limit_to_vram=true"},
    {"600 MB",
     "render.texture_streaming.pool_size_mb=600 render.texture_streaming.limit_to_vram=true"},
    {"1000 MB",
     "render.texture_streaming.pool_size_mb=1000 render.texture_streaming.limit_to_vram=false"},
    {"3000 MB",
     "render.texture_streaming.pool_size_mb=3000 render.texture_streaming.limit_to_vram=false"}};
constexpr Choice Anisotropy[] = {{"Off", "render.max_anisotropy=1"},
                                 {"2x", "render.max_anisotropy=2"},
                                 {"4x", "render.max_anisotropy=4"},
                                 {"8x", "render.max_anisotropy=8"},
                                 {"16x", "render.max_anisotropy=16"}};
constexpr Choice ViewDistances[] = {{"50 %", "render.view_distance_scale=0.5"},
                                    {"75 %", "render.view_distance_scale=0.75"},
                                    {"100 %", "render.view_distance_scale=1"},
                                    {"150 %", "render.view_distance_scale=1.5"},
                                    {"200 %", "render.view_distance_scale=2"}};
// Polyte를 끄면 원본 메시를 보통 길로 그린다.
constexpr Choice Polyte[] = {{"Off", "render.polyte.enabled=0"}, {"On", "render.polyte.enabled=1"}};
constexpr Choice PolyteDetails[] = {{"Low (4 px)", "render.polyte.max_pixels_per_edge=4"},
                                    {"Medium (2 px)", "render.polyte.max_pixels_per_edge=2"},
                                    {"High (1 px)", "render.polyte.max_pixels_per_edge=1"},
                                    {"Ultra (0.5 px)", "render.polyte.max_pixels_per_edge=0.5"}};
constexpr Choice Occlusion[] = {{"Off", "render.occlusion=0"}, {"On", "render.occlusion=1"}};
constexpr Choice Subsurface[] = {
    {"Off", "render.subsurface.enable=0"},
    {"Half Resolution", "render.subsurface.enable=1 render.subsurface.half_res=1"},
    {"Full Resolution", "render.subsurface.enable=1 render.subsurface.half_res=0"}};
constexpr Choice RoughRefraction[] = {{"Off", "render.refraction.blur=0"},
                                      {"On", "render.refraction.blur=1"}};

// 화면 표시다.
constexpr Choice OsdRate[] = {{"Off", "osd.frame_rate=0"}, {"On", "osd.frame_rate=1"}};
constexpr Choice OsdTime[] = {{"Off", "osd.frame_time=0"}, {"On", "osd.frame_time=1"}};
constexpr Choice OsdSize[] = {{"Off", "osd.resolution=0"}, {"On", "osd.resolution=1"}};
constexpr Choice OsdCorners[] = {{"Top Left", "osd.corner=0"},
                                 {"Top Right", "osd.corner=1"},
                                 {"Bottom Left", "osd.corner=2"},
                                 {"Bottom Right", "osd.corner=3"}};

// 검증용 화면이다. 값은 SkyCarrierGraphics.cpp의 DebugKind와 렌더러 enum의 값이다. 종류를 고르면
// 그 화면을 켠다.
constexpr Choice DebugViews[] = {{"Lit", "debug.view=0"},
                                 {"Unlit", "debug.view=1"},
                                 {"Wireframe", "debug.view=2"},
                                 {"Detail Lighting", "debug.view=3"},
                                 {"Lighting Only", "debug.view=4"},
                                 {"Reflections", "debug.view=5"},
                                 {"Polyte", "debug.view=100"},
                                 {"Radia", "debug.view=101"},
                                 {"Distance Field", "debug.view=102"},
                                 {"Post Process", "debug.view=103"}};
constexpr Choice DebugPolyte[] = {{"Overview", "debug.polyte=12", "debug.view=100"},
                                  {"Mask", "debug.polyte=4", "debug.view=100"},
                                  {"Fallback Reasons", "debug.polyte=13", "debug.view=100"},
                                  {"Triangles", "debug.polyte=1", "debug.view=100"},
                                  {"Clusters", "debug.polyte=2", "debug.view=100"},
                                  {"Groups", "debug.polyte=5", "debug.view=100"},
                                  {"Pages", "debug.polyte=7", "debug.view=100"},
                                  {"Instances", "debug.polyte=6", "debug.view=100"},
                                  {"Overdraw", "debug.polyte=11", "debug.view=100"},
                                  {"Raster Mode", "debug.polyte=3", "debug.view=100"},
                                  {"Raster Bins", "debug.polyte=8", "debug.view=100"},
                                  {"Shading Bins", "debug.polyte=9", "debug.view=100"},
                                  {"Material Count", "debug.polyte=10", "debug.view=100"}};
constexpr Choice DebugRadia[] = {{"Surface Cache", "debug.radia=3", "debug.view=101"},
                                 {"Scene", "debug.radia=2", "debug.view=101"},
                                 {"Card Placement", "debug.radia=1", "debug.view=101"},
                                 {"Geometry Normals", "debug.radia=4", "debug.view=101"},
                                 {"Albedo", "debug.radia=5", "debug.view=101"},
                                 {"Normals", "debug.radia=6", "debug.view=101"},
                                 {"Emissive", "debug.radia=7", "debug.view=101"},
                                 {"Card Weights", "debug.radia=8", "debug.view=101"},
                                 {"Direct Lighting", "debug.radia=9", "debug.view=101"},
                                 {"Direct Updates", "debug.radia=10", "debug.view=101"},
                                 {"Indirect Lighting", "debug.radia=11", "debug.view=101"},
                                 {"Indirect Updates", "debug.radia=12", "debug.view=101"},
                                 {"Radiosity Frames", "debug.radia=13", "debug.view=101"}};
constexpr Choice DebugDistanceField[] = {{"Meshes", "debug.distance_field=1", "debug.view=102"},
                                         {"Global", "debug.distance_field=2", "debug.view=102"}};
constexpr Choice DebugPost[] = {{"Local Exposure", "debug.post=1", "debug.view=103"},
                                {"HDR", "debug.post=2", "debug.view=103"},
                                {"Depth of Field", "debug.post=3", "debug.view=103"},
                                {"Motion Blur", "debug.post=4", "debug.view=103"},
                                {"Reprojection", "debug.post=5", "debug.view=103"},
                                {"Super Resolution", "debug.post=6", "debug.view=103"},
                                {"Color Grading", "debug.post=7", "debug.view=103"}};

constexpr Option Options[] = {
    {Tab::Display, "Quality Preset", "Sets shadows, clouds, reflections and effects together.",
     Presets},
    {Tab::Display, "Render Mode",
     "Path tracing is a slow reference picture. Hold the camera still to clean it.", RenderModes,
     "", Tab::RayTracing},
    {Tab::Display, "Window Mode",
     "Fullscreen switches the monitor to the resolution below. Borderless keeps it.", WindowModes},
    {Tab::Display, "Monitor", "Shows the demo on another monitor.", Monitors, "window.monitors!=1"},
    {Tab::Display, "Resolution", "Of the monitor in Fullscreen, of the window in Windowed.",
     WindowSizes},
    {Tab::Display, "HDR Output", "Needs a monitor with HDR turned on in Windows.", HdrOutput},
    {Tab::Display, "Brightness", "Brightness of the final picture.", Brightness},

    {Tab::FrameRate, "Vertical Sync", "Waits for the monitor. Turn it off to measure speed.",
     VerticalSync},
    {Tab::FrameRate, "Triple Buffering",
     "Keeps the graphics card busy with a third picture. Off can lower the delay.",
     TripleBuffering},
    {Tab::FrameRate, "Pre-Rendered Frames",
     "Frames sent ahead to the graphics card. 3 can keep it busier but adds delay.",
     PreRenderedFrames},
    {Tab::FrameRate, "Frame Rate Limit", "Highest number of frames per second.", FrameLimits},
    {Tab::FrameRate, "Frame Generation",
     "Shows an extra picture between rendered ones. Smoother, but adds delay.", FrameGenerations},

    {Tab::Scaling, "Upscaler",
     "Rebuilds the full picture from fewer pixels. Off draws every pixel.", Upscalers},
    {Tab::Scaling, "Upscaler Quality", "Render Scale uses a percentage of your own.",
     UpscalerQualities, "window.upscaling=1 render.temporal_upscaler!=0"},
    {Tab::Scaling, "Render Scale", "Size of the rendered picture. Auto follows the output size.",
     RenderScales, "window.upscaling=1 render.upscaler_quality=0"},
    {Tab::Scaling, "FSR Sharpness", "Sharpening after AMD FSR.", FsrSharpness,
     "render.temporal_upscaler=1"},
    {Tab::Scaling, "Anti-Aliasing", "Smooths edges at full resolution. An upscaler brings its own.",
     AntiAliasing, "window.upscaling=0"},
    {Tab::Scaling, "DLSS Model", "DLSS 4.5 models are slower on GeForce RTX 20 and 30 cards.",
     DlssModels, "render.temporal_upscaler=2"},
    {Tab::Scaling, "SMAA Quality", "Smoothness of SMAA.", SmaaQualities,
     "window.upscaling=0 render.anti_aliasing.method=5"},
    {Tab::Scaling, "TSR Quality", "Ultra and above keep the history at twice the resolution.",
     TsrQualities, "render.anti_aliasing.method=4 render.temporal_upscaler=0"},

    {Tab::Lighting, "Global Illumination",
     "Light that bounces between surfaces. Ray Traced is the slowest.", GlobalIllumination, "",
     Tab::RayTracing},
    {Tab::Lighting, "SVOTI Voxels", "Smaller voxels are sharper and reach less far.", VoxelSizes,
     "post.gi=1"},
    {Tab::Lighting, "SVOTI Reach", "How far bounced light is searched for.", VoxelReach,
     "post.gi=1"},
    {Tab::Lighting, "SVOTI Bounces", "Number of times light bounces.", VoxelBounces,
     "post.gi=1 render.voxel_gi.integration_mode!=0"},
    {Tab::Lighting, "Radia Quality", "Detail and update speed of Radia global illumination.",
     RadiaQualities, "post.gi=2"},
    {Tab::Lighting, "Reflections",
     "Radia reflections also show what is off the screen. They need Radia light.", Reflections, "",
     Tab::RayTracing},
    {Tab::Lighting, "Ambient Occlusion", "Darkens corners and gaps.", AmbientOcclusion},
    {Tab::Lighting, "Shadow Filter", "Softness of shadow edges.", ShadowFilters},
    {Tab::Lighting, "Shadow Resolution", "Detail of shadows.", ShadowResolutions},
    {Tab::Lighting, "Shadow Cascades", "Steps of detail in the shadow of the sun.", ShadowCascades},
    {Tab::Lighting, "Shadow Distance", "How far the sun casts shadows.", ShadowDistances},
    {Tab::Lighting, "Contact Shadows", "Fine shadows where things touch.", ContactShadows},

    {Tab::RayTracing, "Ray Traced Shadows", "Rays instead of shadow maps for the lights.",
     RayTracedShadows, "debug.path_tracing=0"},
    {Tab::RayTracing, "Shadow Rays", "Rays per pixel for each light. More are smoother and slower.",
     ShadowRays, "debug.path_tracing=0 render.ray_shadows.enabled=true"},
    {Tab::RayTracing, "Shadow Noise Filter", "Removes the grain of soft traced shadows.",
     ShadowNoiseFilter, "debug.path_tracing=0 render.ray_shadows.enabled=true"},
    {Tab::RayTracing, "Reflection Detail", "Rays for every pixel, or for every second one.",
     ReflectionDetails, "debug.path_tracing=0 post.reflections!=0 post.reflections!=1"},
    {Tab::RayTracing, "Reflection Bounces", "2 and more show reflections inside reflections.",
     ReflectionBounces, "debug.path_tracing=0 post.reflections=3"},
    {Tab::RayTracing, "Radia Rays", "Hardware rays hit the real triangles of the scene.", RadiaRays,
     "debug.path_tracing=0 post.gi=2"},
    {Tab::RayTracing, "Radia Hit Lighting",
     "Where the real materials are lit instead of a stored copy of them.", RadiaHitLighting,
     "debug.path_tracing=0 post.gi=2 render.radia.hardware_ray_tracing=true"},
    {Tab::RayTracing, "Path Samples", "Samples per pixel until the picture is finished.",
     PathSamples, "debug.path_tracing=1"},
    {Tab::RayTracing, "Path Bounces", "Number of times each path bounces.", PathBounces,
     "debug.path_tracing=1"},
    {Tab::RayTracing, "Bright Dot Filter", "Removes bright dots. Strong also loses some light.",
     BrightDotFilter, "debug.path_tracing=1"},
    {Tab::RayTracing, "Adaptive Sampling", "Stops at pixels that are already smooth.",
     AdaptiveSampling, "debug.path_tracing=1"},

    {Tab::Sky, "Volumetric Clouds", "Turns the clouds on or off.", Clouds},
    {Tab::Sky, "Cloud Samples", "Fewer samples are faster and grainier.", CloudSamples,
     "render.volumetric_cloud=1"},
    {Tab::Sky, "Cloud Resolution", "Full is the most expensive setting of this demo.", CloudTargets,
     "render.volumetric_cloud=1"},
    {Tab::Sky, "Cloud Shadows", "Shadows that clouds cast.", CloudShadows,
     "render.volumetric_cloud=1"},
    {Tab::Sky, "Volumetric Fog", "Fog that catches light.", VolumetricFog},
    {Tab::Sky, "Light Shafts", "Rays around the sun.", LightShafts},
    {Tab::Sky, "Translucent Lighting", "Light on glass and smoke.", TranslucentLight},

    {Tab::Effects, "Bloom", "Glow around bright things.", Bloom},
    {Tab::Effects, "Lens Flares", "Flares of the lens when the sun is in view.", LensFlares},
    {Tab::Effects, "Motion Blur", "Blur of fast things.", MotionBlur},
    {Tab::Effects, "Depth of Field", "Blur of things out of focus.", DepthOfField},
    {Tab::Effects, "Film Grain", "Fine noise like film.", FilmGrain},
    {Tab::Effects, "Chromatic Aberration", "Color fringes near the border.", Fringe},
    {Tab::Effects, "Vignette", "Darker corners.", Vignette},
    {Tab::Effects, "Auto Exposure", "How brightness adapts to the scene.", AutoExposure},

    {Tab::Detail, "Texture Quality",
     "Low and Medium show textures at a quarter and at half of their size.", TextureQualities},
    {Tab::Detail, "Texture Memory",
     "Graphics memory for textures. Too little makes some of them blurry.", TextureMemory},
    {Tab::Detail, "Anisotropic Filter", "Sharper textures at a slant.", Anisotropy},
    {Tab::Detail, "View Distance", "How far small things are drawn.", ViewDistances},
    {Tab::Detail, "Polyte", "Draws the carrier and the tunnel as fine clusters of triangles.",
     Polyte},
    {Tab::Detail, "Polyte Detail", "Size of the triangles that Polyte aims for.", PolyteDetails,
     "render.polyte.enabled=1"},
    {Tab::Detail, "Occlusion Culling", "Skips things that are hidden.", Occlusion},
    {Tab::Detail, "Subsurface Scattering", "Light inside skin and wax.", Subsurface},
    {Tab::Detail, "Rough Refraction", "Blurs what is seen through rough glass.", RoughRefraction},

    {Tab::Osd, "Show Frame Rate", "Frames per second, always on the screen.", OsdRate},
    {Tab::Osd, "Show Frame Time", "Milliseconds that one frame takes.", OsdTime},
    {Tab::Osd, "Show Resolution", "Rendered size and output size.", OsdSize},
    {Tab::Osd, "Position", "Corner of the screen for the lines above.", OsdCorners},

    {Tab::Debug, "View Mode", "What the screen shows. Lit is the normal picture.", DebugViews},
    {Tab::Debug, "Polyte View", "Dark things are not drawn by Polyte.", DebugPolyte,
     "debug.view=100"},
    {Tab::Debug, "Radia View", "What Radia sees when it gathers light.", DebugRadia,
     "debug.view=101"},
    {Tab::Debug, "Distance Field View", "Shapes that Radia traces rays through.",
     DebugDistanceField, "debug.view=102"},
    {Tab::Debug, "Post Process View", "Values inside the picture effects.", DebugPost,
     "debug.view=103"}};

static_assert(sizeof(Options) / sizeof(Options[0]) == SkyCarrierGraphicsOptionCount);

constexpr const char* TabNames[] = {"DISPLAY", "FPS",     "SCALING", "LIGHTING", "RAY TRACING",
                                    "SKY",     "EFFECTS", "DETAIL",  "OSD",      "DEBUG"};
static_assert(sizeof(TabNames) / sizeof(TabNames[0]) == SkyCarrierGraphicsTabCount);

} // namespace

rocks::Span<const SkyCarrierGraphicsOption> SkyCarrierGraphicsOptions() noexcept {
    return Options;
}

const char* SkyCarrierGraphicsTabName(SkyCarrierGraphicsTab tab) noexcept {
    return TabNames[static_cast<rocks::usize>(tab)];
}

bool NextSkyCarrierAssignment(rocks::StringView& assignments, rocks::StringView& name,
                              rocks::StringView& value) noexcept {
    const char* const data = assignments.Data();
    const rocks::usize count = assignments.ByteCount();
    rocks::usize equals = 0;
    while (equals < count && data[equals] != '=') {
        ++equals;
    }

    if (equals == count) {
        return false;
    }

    rocks::usize end = equals + 1;
    while (end < count && data[end] != ' ') {
        ++end;
    }

    name = rocks::StringView(data, equals);
    value = rocks::StringView(data + equals + 1, end - equals - 1);
    const rocks::usize next = end < count ? end + 1 : end;
    assignments = rocks::StringView(data + next, count - next);
    return true;
}

} // namespace sandbox
