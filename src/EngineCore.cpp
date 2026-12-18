#include "EngineCore.h"
#include "Textures.h"
#include <sstream>
#include "PostProcess.h"
#include "gui/Gui.h"

#include <imgui.h>

#define GLM_ENABLE_EXPERIMENTAL

// GLMs
#include <glm/gtc/matrix_inverse.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <glm/gtx/string_cast.hpp>

// STLs
#include <algorithm>
#include <exception>
#include <utility>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <iostream>
#include <vector>

namespace isola::detail {

    EngineCore* EngineCore::s_instance_ = nullptr;

    EngineCore::EngineCore() : lastFrame_(Clock::now()) {
        s_instance_ = this;
        gui_ = new GUI(this);
    }

    EngineCore::~EngineCore() {
        delete gui_;  // shuts ImGui down while the GL context still exists
        gui_ = nullptr;
        village_.clear();
        sponza_.clear();
        town_.clear();
        if (window_) {
            glfwDestroyWindow(window_);
            glfwTerminate();
        }
        if (s_instance_ == this) {
            s_instance_ = nullptr;
        }
    }

    bool EngineCore::init(const EngineConfig& config, std::string& error) {
        paths_ = config.paths;
        quitOnEscape_ = config.quitOnEscape;
        settingsPanel_ = config.settingsPanel;
        hud_ = config.hud;
        pauseMenu_ = config.pauseMenu;
        audioEnabled_ = config.audio;
        title_ = config.window.title;
        vsyncEnabled_ = config.window.vsync;

        namespace fs = std::filesystem;
        std::error_code ec;
        if (!fs::is_regular_file(paths_.shaders / "common.glsl", ec)) {
            error =
                "Isola: shader directory not found: " + fs::absolute(paths_.shaders, ec).string() + " (set EngineConfig::paths.shaders)";
            return false;
        }
        if (!fs::is_directory(paths_.assets, ec)) {
            error = "Isola: asset directory not found: " + fs::absolute(paths_.assets, ec).string() + " (set EngineConfig::paths.assets)";
            return false;
        }

        if (!glfwInit()) {
            error = "Isola: could not initialise GLFW";
            return false;
        }
        glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
        glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
        glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
#ifdef __APPLE__
        glfwWindowHint(GLFW_OPENGL_FORWARD_COMPAT, GLFW_TRUE);
#endif

        GLFWmonitor* monitor = nullptr;
        int width = std::max(config.window.width, 64), height = std::max(config.window.height, 64);
        windowedW_ = width;
        windowedH_ = height;
        fullscreen_ = config.window.fullscreen;
        if (config.window.fullscreen) {
            monitor = glfwGetPrimaryMonitor();
            const GLFWvidmode* mode = glfwGetVideoMode(monitor);
            // The window to switch back to: the configured size, centred on that monitor
            int mx = 0, my = 0;
            glfwGetMonitorPos(monitor, &mx, &my);
            windowedX_ = mx + std::max(0, (mode->width - width) / 2);
            windowedY_ = my + std::max(0, (mode->height - height) / 2);
            width = mode->width;
            height = mode->height;
        }
        window_ = glfwCreateWindow(width, height, config.window.title.c_str(), monitor, nullptr);
        if (!window_) {
            error = "Isola: could not create a window with an OpenGL 3.3 core context";
            glfwTerminate();
            return false;
        }

        // GLEW + GL context
        glfwMakeContextCurrent(window_);
        glfwSwapInterval(vsyncEnabled_ ? 1 : 0);
        glewExperimental = GL_TRUE;
        GLenum glewErr = glewInit();
#ifdef GLEW_ERROR_NO_GLX_DISPLAY
        // On Wayland, GLEW (built for GLX) reports "no GLX display" but still loads
        // every GL function, so that error is harmless.
        if (glewErr == GLEW_ERROR_NO_GLX_DISPLAY) {
            glewErr = GLEW_OK;
        }
#endif
        if (glewErr != GLEW_OK) {
            error = std::string("Isola: glewInit failed: ") + reinterpret_cast<const char*>(glewGetErrorString(glewErr));
            return false;
        }

        // Which GPU is this? Pick the quality tier before any shader is compiled: a fixed one from the
        // config, the one the benchmark chose last time for this GPU + driver, or a guess from the GPU
        // family (then benchmarked on the first frame).
        gpu_ = GpuProfile::detect();
        int tier = gpu_.suggestedTier;
        if (config.quality) {
            tier = static_cast<int>(*config.quality);
            tierFromCache_ = needBenchmark_ = false;
            benchTier_ = tier;
        } else {
            tierFromCache_ = GpuProfile::loadCache(dataPath("graphics.cfg").string(), gpu_, tier);
            needBenchmark_ = !tierFromCache_;
            benchTier_ = tierFromCache_ ? tier : 3;
        }
        std::cout << "GPU: " << gpu_.renderer << " (" << gpu_.vendorName() << ", "
                  << (gpu_.vramMB > 0 ? std::to_string(gpu_.vramMB) + " MB" : std::string("VRAM unknown")) << ", OpenGL " << gpu_.version
                  << ")\nQuality tier: " << GraphicsSettings::tierName(tier)
                  << (config.quality   ? " (fixed)"
                      : tierFromCache_ ? " (saved benchmark result)"
                                       : " (initial guess; benchmarking on start)")
                  << "\n";
        graphics_ = GraphicsSettings::forTier(tier);
        graphics_.autoTier = !config.quality;
        foliageParams_.grassEnabled = graphics_.grass;
        foliageParams_.grassDensity = graphics_.grassDensity;
        foliageParams_.grassRadius = graphics_.grassRadius;
        foliageParams_.treeDetailDistance = graphics_.treeDetailDistance;
        foliageParams_.treeDistance = graphics_.treeDistance;
        shaders_.setDefines("#define QUALITY " + std::to_string(graphics_.shaderQuality()) + "\n");

        // Input
        glfwSetInputMode(window_, GLFW_CURSOR, GLFW_CURSOR_DISABLED);
        glfwSetCursorPosCallback(window_, EngineCore::cursorPosCallbackStatic);
        glfwSetKeyCallback(window_, EngineCore::keyCallbackStatic);

        // GL settings
        glEnable(GL_DEPTH_TEST);
        glDisable(GL_CULL_FACE);

        // Shaders and textures
        auto program = [&](const char* name, const char* vs, const char* fs) {
            return shaders_.loadProgram(name, shaderPath(vs).c_str(), shaderPath(fs).c_str());
        };
        auto asset = [&](const char* rel) { return assetPath(rel).string(); };
        shaderProgram_ = program("terrain", "vertex.glsl", "fragment.glsl");
        skyShader_ = program("sky", "sky_vert.glsl", "sky_frag.glsl");
        sky_.setShader(skyShader_);
        waterShader_ = program("water", "water_vert.glsl", "water_frag.glsl");
        terrain_.loadMaterials(asset("textures/terrain"));
        grassShader_ = program("grass", "grass_vert.glsl", "grass_frag.glsl");
        treeShader_ = program("tree", "tree_vert.glsl", "tree_frag.glsl");
        treeBakeShader_ = program("treeBake", "tree_vert.glsl", "tree_bake_frag.glsl");
        impostorShader_ = program("impostor", "impostor_vert.glsl", "impostor_frag.glsl");
        sunShadowShader_ = program("sunShadow", "fullscreen_vert.glsl", "sun_shadow_frag.glsl");
        sunShadow_.init(sunShadowShader_, 1024);
        PostProcess::Programs pp;
        pp.bright = program("postBright", "fullscreen_vert.glsl", "post_bright.glsl");
        pp.blur = program("postBlur", "fullscreen_vert.glsl", "post_blur.glsl");
        pp.rays = program("postRays", "fullscreen_vert.glsl", "post_rays.glsl");
        pp.composite = program("postComposite", "fullscreen_vert.glsl", "post_composite.glsl");
        pp.ssao = program("postSsao", "fullscreen_vert.glsl", "post_ssao.glsl");
        pp.ssaoBlur = program("postSsaoBlur", "fullscreen_vert.glsl", "post_ssao_blur.glsl");
        post_.init(pp);
        FoliagePrograms fp;
        fp.grass = grassShader_;
        fp.tree = treeShader_;
        fp.treeBake = treeBakeShader_;
        fp.impostor = impostorShader_;
        foliage_.init(asset("textures/foliage"), fp);
        sky_.initFullscreenTriangle();
        terrainShader_ = program("terrainLod", "terrain_vert.glsl", "terrain_frag.glsl");
        villageShader_ = program("village", "village_vert.glsl", "village_frag.glsl");
        villageShadowShader_ = program("villageShadow", "village_shadow_vert.glsl", "village_shadow_frag.glsl");
        village_.init(asset("textures/village"));
        sponzaShader_ = program("sponza", "sponza_vert.glsl", "sponza_frag.glsl");
        sponzaShadowShader_ = program("sponzaShadow", "sponza_shadow_vert.glsl", "sponza_shadow_frag.glsl");
        if (!shaderProgram_ || !skyShader_ || !terrainShader_ || !waterShader_ || !villageShader_ || !pp.composite) {
            error = "Isola: shader compilation failed:\n" + shaders_.log();
            return false;
        }
        noiseTex_ = Textures::createNoise(256);
        waterDetailTex_ = Textures::createWaterDetail(256);
        renderer_.setPrograms(terrainShader_, shaderProgram_, skyShader_);
        renderer_.setScene(&terrain_, &sky_);

        // The island is always built (the model maps need it too when the player switches back);
        // an island start map is generated straight away from its preset
        int startMap = static_cast<int>(config.startMap);
        if (isIsland(config.startMap)) {
            terrainParams_ = islandPreset(startMap);
            map_ = startMap;
        }
        if (config.seed) {
            terrainParams_.seed = *config.seed;
        }
        terrain_.generateProcedural(terrainSize_, terrainScale_, heightScale_, textureTile_, terrainParams_);
        village_.generate(terrain_, terrainParams_.seed);
        replantTrees();
        placePlayerOnLand();

        if (gui_) {
            gui_->init(window_);
        }

        village_.setShadowResolution(graphics_.villageShadowRes);
        village_.setMaxHouseLights(graphics_.maxHouseLights);
        applyTextureQuality();
        setupSamplerUnits();

        if (!config.sky.empty() && !panorama(config.sky.string())) {
            error = "Isola: could not load the sky " + config.sky.string();
            return false;
        }
        // On the first start the benchmark comes before a model map is loaded: its textures are sized
        // for the tier, and the island is the world every tier was tuned on
        if (needBenchmark_ && !isIsland(config.startMap)) {
            runGpuBenchmark();
        }
        if (!isIsland(config.startMap) && !selectMap(startMap)) {
            // The default map must never keep the game from starting (a checkout without the town's
            // models): the island generated above is used instead. A map asked for by name is an error.
            if (config.startMap != EngineConfig().startMap) {
                error = std::string("Isola: could not load the map ") + mapName(startMap);
                return false;
            }
            std::cerr << "Isola: could not load the map " << mapName(startMap) << "; starting on " << mapName(map_) << "\n";
        }
        // Sound is never a reason not to start: without a device or the files the game runs silent
        if (audioEnabled_ && sound_.init(assetPath("sounds"))) {
            std::cout << "Audio: " << sound_.soundCount() << " sounds loaded from " << assetPath("sounds").string() << "\n";
        }
        writeGpuReport();
        return true;
    }

    // ---------------------------------------------------------------------------
    // GPU-aware quality
    // ---------------------------------------------------------------------------
    void EngineCore::refreshPrograms() {
        shaderProgram_ = shaders_.get("terrain");
        skyShader_ = shaders_.get("sky");
        waterShader_ = shaders_.get("water");
        grassShader_ = shaders_.get("grass");
        treeShader_ = shaders_.get("tree");
        treeBakeShader_ = shaders_.get("treeBake");
        impostorShader_ = shaders_.get("impostor");
        sunShadowShader_ = shaders_.get("sunShadow");
        terrainShader_ = shaders_.get("terrainLod");
        villageShader_ = shaders_.get("village");
        villageShadowShader_ = shaders_.get("villageShadow");
        sponzaShader_ = shaders_.get("sponza");
        sponzaShadowShader_ = shaders_.get("sponzaShadow");
        renderer_.setPrograms(terrainShader_, shaderProgram_, skyShader_);
        sky_.setShader(skyShader_);
        sunShadow_.setProgram(sunShadowShader_);
        FoliagePrograms fp;
        fp.grass = grassShader_;
        fp.tree = treeShader_;
        fp.treeBake = treeBakeShader_;
        fp.impostor = impostorShader_;
        foliage_.setPrograms(fp);
        PostProcess::Programs pp;
        pp.bright = shaders_.get("postBright");
        pp.blur = shaders_.get("postBlur");
        pp.rays = shaders_.get("postRays");
        pp.composite = shaders_.get("postComposite");
        pp.ssao = shaders_.get("postSsao");
        pp.ssaoBlur = shaders_.get("postSsaoBlur");
        post_.setPrograms(pp);
    }

    void EngineCore::applyTextureQuality() {
        // Anisotropic filtering is cheap on modern GPUs and very expensive on old / low-bandwidth ones
        float a = graphics_.anisotropy;
        Textures::setAnisotropy(terrain_.materialAlbedo(), GL_TEXTURE_2D_ARRAY, a);
        Textures::setAnisotropy(terrain_.materialNormal(), GL_TEXTURE_2D_ARRAY, std::max(1.0f, a * 0.5f));
        Textures::setAnisotropy(village_.albedoTexture(), GL_TEXTURE_2D_ARRAY, a);
        Textures::setAnisotropy(village_.normalTexture(), GL_TEXTURE_2D_ARRAY, std::max(1.0f, a * 0.5f));
        Textures::setAnisotropy(foliage_.textureArray(), GL_TEXTURE_2D_ARRAY, std::min(a, 4.0f));
        if (sponza_.loaded()) {
            sponza_.setAnisotropy(a);
        }
        if (town_.loaded()) {
            town_.setAnisotropy(a);
        }
    }

    void EngineCore::applyTier(int tier, const char* reason) {
        tier = glm::clamp(tier, 0, 3);
        int oldQuality = graphics_.shaderQuality();
        GraphicsSettings g = GraphicsSettings::forTier(tier);
        g.autoTier = graphics_.autoTier;
        g.autoResolution = graphics_.autoResolution;
        g.targetFps = graphics_.targetFps;
        graphics_ = g;
        foliageParams_.grassEnabled = g.grass;
        foliageParams_.grassDensity = g.grassDensity;
        foliageParams_.grassRadius = g.grassRadius;
        foliageParams_.treeDetailDistance = g.treeDetailDistance;
        foliageParams_.treeDistance = g.treeDistance;
        if (g.shaderQuality() != oldQuality) {
            // Different shader complexity: recompile everything with the new QUALITY level
            shaders_.setDefines("#define QUALITY " + std::to_string(g.shaderQuality()) + "\n");
            shaders_.reloadAll();
            refreshPrograms();
            setupSamplerUnits();
            sunShadow_.invalidate();
        }
        village_.setShadowResolution(g.villageShadowRes);
        village_.setMaxHouseLights(g.maxHouseLights);
        sponza_.setShadowResolution(g.villageShadowRes);
        town_.setShadowResolution(g.villageShadowRes);
        applyTextureQuality();
        post_.setScale(glm::clamp(post_.scale(), g.minScale, g.maxScale));
        overBudgetTime_ = underBudgetTime_ = 0.0f;
        if (reason) {
            tierReason_ = std::string(GraphicsSettings::tierName(tier)) + ": " + reason;
            std::cout << "Quality tier -> " << tierReason_ << "\n";
        }
    }

    void EngineCore::updateQualityGovernor(float dt) {
        // Dynamic resolution, when it is on, handles small swings. When even the lowest resolution (or
        // the fixed one) can't hold the target for a few seconds, drop a tier (simpler shaders, fewer
        // effects); when the GPU idles at full resolution for a long time, go back up (never above what
        // the benchmark allowed).
        if (!graphics_.autoTier || needBenchmark_) {
            return;
        }
        float gpu = gpuTimers_.lastTotalMs();
        float budget = 1000.0f / std::max(graphics_.targetFps, 10.0f);
        float s = post_.scale();
        bool lowest = !graphics_.autoResolution || s <= graphics_.minScale + 0.01f;
        bool highest = !graphics_.autoResolution || s >= graphics_.maxScale - 0.01f;
        if (lowest && gpu > budget * 0.95f) {
            overBudgetTime_ += dt;
        } else {
            overBudgetTime_ = std::max(0.0f, overBudgetTime_ - dt * 0.5f);
        }
        if (highest && gpu < budget * 0.55f) {
            underBudgetTime_ += dt;
        } else {
            underBudgetTime_ = 0.0f;
        }
        if (overBudgetTime_ > 4.0f && graphics_.tier > 0) {
            applyTier(graphics_.tier - 1, "the GPU couldn't hold the target frame rate");
        } else if (underBudgetTime_ > 20.0f && graphics_.tier < benchTier_) {
            applyTier(graphics_.tier + 1, "the GPU has plenty of headroom");
        }
    }

    void EngineCore::runGpuBenchmark() {
        // Render a demanding view (the village street, or the spawn point) at two resolutions per tier,
        // timing whole frames. Frame time ~ fixed + perPixel * scale^2, so two samples predict the
        // resolution each tier can reach at the target frame rate. Pick the best tier that still runs
        // at a decent resolution, save it in graphics.cfg and write gpu_report.txt.
        needBenchmark_ = false;
        benchSamples_.clear();
        glm::vec3 savePos = cameraPos_;
        float saveYaw = yaw_, savePitch = pitch_;
        bool saveSwim = swimming_, saveAuto = graphics_.autoTier, saveAutoRes = graphics_.autoResolution;
        float saveTarget = graphics_.targetFps;
        if (inScene()) {
            cameraPos_ = scene_->spawn();
            yaw_ = scene_->spawnYaw();
        } else if (village_.active()) {
            cameraPos_ = village_.spawn();
            yaw_ = village_.spawnYaw();
        }
        pitch_ = -4.0f;
        swimming_ = underwater_ = false;
        int fbW = 1280, fbH = 720;
        glfwGetFramebufferSize(window_, &fbW, &fbH);

        auto showMessage = [&](const std::string& msg) {
            if (gui_) {
                gui_->renderOverlayMessage(msg);
            }
            glfwSwapBuffers(window_);
            glfwPollEvents();
        };
        auto measure = [&](int tier, float scale) {
            applyTier(tier);
            graphics_.autoResolution = false;
            graphics_.renderScale = scale;
            post_.setScale(scale);
            std::string msg = "Optimizing graphics for " + gpu_.renderer + "...   (testing " + GraphicsSettings::tierName(tier) + ")";
            for (int i = 0; i < 6; ++i) {
                renderFrame(0, fbW, fbH);
                showMessage(msg);
            }
            double total = 0.0;
            const int N = 12;
            for (int i = 0; i < N; ++i) {
                glFinish();
                auto t0 = Clock::now();
                swimTime_ += 1.0f / 60.0f;
                renderFrame(0, fbW, fbH);
                glFinish();
                total += std::chrono::duration<double, std::milli>(Clock::now() - t0).count();
                showMessage(msg);
            }
            float ms = (float)(total / N);
            benchSamples_.push_back({ tier, scale, ms });
            return ms;
        };
        const float budget = 1000.0f / std::max(saveTarget, 30.0f) * 0.9f;
        static const float needScale[4] = { 0.0f, 0.5f, 0.6f, 0.72f };
        auto reachableScale = [&](int tier) {
            float a = measure(tier, 0.5f), b = measure(tier, 0.85f);
            float perPixel = std::max((b - a) / (0.85f * 0.85f - 0.25f), 0.01f);
            float fixed = a - perPixel * 0.25f;
            float s = (budget - fixed) / perPixel;
            float result = s > 0.0f ? std::sqrt(s) : 0.0f;
            std::cout << "  benchmark " << GraphicsSettings::tierName(tier) << ": " << a << " ms @50%, " << b << " ms @85% -> about "
                      << int(result * 100) << "% resolution at " << saveTarget << " fps\n";
            return result;
        };
        // With dynamic resolution a tier may run below full resolution; without it, it has to hold its own fixed one
        auto good = [&](int tier) {
            float need = saveAutoRes ? needScale[tier] : std::max(needScale[tier], GraphicsSettings::forTier(tier).renderScale * 0.95f);
            return tier == 0 || reachableScale(tier) >= need;
        };

        int t = gpu_.suggestedTier, chosen;
        if (good(t)) {
            chosen = t;
            while (chosen < 3 && good(chosen + 1)) {
                ++chosen;
            }
        } else {
            chosen = t - 1;
            while (chosen > 0 && !good(chosen)) {
                --chosen;
            }
            chosen = std::max(chosen, 0);
        }
        graphics_.autoTier = saveAuto;
        graphics_.targetFps = saveTarget;
        applyTier(chosen, "chosen by the GPU benchmark");
        graphics_.autoResolution = saveAutoRes;
        benchTier_ = chosen;
        tierFromCache_ = false;
        GpuProfile::saveCache(dataPath("graphics.cfg").string(), gpu_, chosen);
        cameraPos_ = savePos;
        yaw_ = saveYaw;
        pitch_ = savePitch;
        swimming_ = saveSwim;
        writeGpuReport();
    }

    void EngineCore::writeGpuReport() {
        std::ostringstream passes;
        for (const auto& n : gpuTimers_.names()) {
            passes << "  " << n << ": " << gpuTimers_.ms(n) << " ms\n";
        }
        if (!gpuTimers_.names().empty()) {
            passes << "  render scale: " << int(post_.scale() * 100) << "%\n";
        }
        GpuProfile::writeReport(dataPath("gpu_report.txt").string(), gpu_, graphics_.tier, tierFromCache_, benchSamples_, passes.str(),
                                shaders_.log());
    }

    void EngineCore::vsync(bool enabled) {
        vsyncEnabled_ = enabled;
        if (window_) {
            glfwSwapInterval(enabled ? 1 : 0);
        }
    }

    void EngineCore::setFullscreen(bool on) {
        if (!window_ || on == fullscreen_) {
            return;
        }
        if (on) {
            GLFWmonitor* monitor = glfwGetPrimaryMonitor();
            const GLFWvidmode* mode = monitor ? glfwGetVideoMode(monitor) : nullptr;
            if (!mode) {
                return;
            }
            glfwGetWindowPos(window_, &windowedX_, &windowedY_);
            glfwGetWindowSize(window_, &windowedW_, &windowedH_);
            glfwSetWindowMonitor(window_, monitor, 0, 0, mode->width, mode->height, mode->refreshRate);
        } else {
            glfwSetWindowMonitor(window_, nullptr, windowedX_, windowedY_, windowedW_, windowedH_, GLFW_DONT_CARE);
        }
        fullscreen_ = on;
        glfwSwapInterval(vsyncEnabled_ ? 1 : 0);  // the swap interval belongs to the surface, which just changed
        firstMouse_ = true;                       // and so did the cursor's coordinates: no camera jump
    }

    void EngineCore::setupSamplerUnits() {
        // Texture units (fixed for the whole run): 0 surface/model texture, 2 height map, 3 sky cube,
        // 4 terrain albedo array, 6 canopy shade, 7 leaf/bark cards, 8 noise, 9 water ripples,
        // 10 sun shadow height map, 11/12 tree billboard atlases
        auto set = [](GLuint p, const char* name, int unit) {
            glUseProgram(p);
            glUniform1i(glGetUniformLocation(p, name), unit);
        };
        for (GLuint p : { shaderProgram_, terrainShader_ }) {
            set(p, "texture1", 0);
            set(p, "heightTex", 2);
            set(p, "canopyShade", 6);
        }
        set(waterShader_, "heightTex", 2);
        set(grassShader_, "heightTex", 2);
        set(grassShader_, "matAlbedo", 4);
        set(treeShader_, "foliageTex", 7);
    }

    void EngineCore::renderFrame(GLuint outputFbo, int outW, int outH) {
        // Camera
        camera_.setPosition(cameraPos_ + viewOffset_);
        camera_.setYawPitch(yaw_, pitch_);
        glm::mat4 view = camera_.getView();
        glm::mat4 proj = camera_.getProj(underwater_ ? 70.0f : 60.0f, (float)outW / (float)std::max(outH, 1), 0.2f, 4000.0f);
        glm::mat4 VP = proj * view;
        glm::mat4 invProj = glm::inverse(proj);
        glm::mat4 invView = glm::inverse(view);

        gpuTimers_.newFrame();

        // Light the scene to match the sky (sun direction/colour detected from HDR panoramas)
        // or from the manual sun controls
        sky_.sunOverride = !sunFromSky_;
        if (!sunFromSky_) {
            float el = glm::radians(sunElevation_), az = glm::radians(sunAzimuth_);
            glm::vec3 toSun(std::cos(el) * std::cos(az), std::sin(el), std::cos(el) * std::sin(az));
            // Low sun: warmer and dimmer light through more atmosphere
            float low = 1.0f - glm::smoothstep(0.0f, 0.5f, toSun.y);
            sky_.overrideLightDir = -toSun;
            sky_.overrideLightColor = sunTint_ * sunIntensity_ * glm::mix(glm::vec3(1.0f), glm::vec3(1.0f, 0.62f, 0.38f), low * 0.8f) *
                                      (0.35f + 0.65f * glm::smoothstep(-0.05f, 0.25f, toSun.y));
        }
        // How dark it is: the time of day the panorama shows, or later still once a manual sun has
        // set (it is night from 8 degrees below the horizon). The palace is always shown by day
        // (it has its own eye adaptation); the town follows the sky like the island.
        float timeOfDay = sunFromSky_ ? 1.0f : std::max(0.04f, glm::smoothstep(-8.0f, 12.0f, sunElevation_));
        sky_.sceneDaylight = inScene() && !scene_->followsSky() ? 1.0f : std::min(sky_.daylight, timeOfDay);
        glm::vec3 lightDir = sky_.lightDirection();
        glm::vec3 lightCol = sky_.lightColor();
        // Colour of the water seen from inside it (dimmer when the sun is weak, dark at night)
        const TerrainParams& TP = terrain_.params();
        float sunLum = glm::clamp(glm::dot(lightCol, glm::vec3(0.3f, 0.6f, 0.1f)), 0.25f, 1.0f);
        glm::vec3 uwColor = glm::mix(TP.waterDeep, TP.waterShallow, 0.45f) * (0.35f + 0.9f * sunLum) * glm::mix(0.3f, 1.0f, sky_.dim());

        post_.setAdaptation(1.0f, false);
        if (inScene()) {
            renderScene(view, proj, invView, invProj, VP, lightDir, lightCol, uwColor, outputFbo, outW, outH);
            return;
        }

        // Sun shadows: rebuilt when the sun moves (at most 4x per second while it is being dragged)
        double nowSec = glfwGetTime();
        if (graphics_.shadows) {
            village_.buildShadow(villageShadowShader_, -lightDir);
        }
        if (graphics_.shadows && sunShadow_.needsRebuild(-lightDir) && nowSec - lastShadowBuild_ > 0.25) {
            gpuTimers_.begin("shadows");
            sunShadow_.build(terrain_, foliage_.canopyHeightTexture(), -lightDir);
            gpuTimers_.end();
            lastShadowBuild_ = nowSec;
        }
        gatherLights(lightCol);
        for (GLuint p : { shaderProgram_, terrainShader_, waterShader_, grassShader_, treeShader_, impostorShader_, villageShader_ }) {
            setPerFrameUniforms(p, lightDir, lightCol, uwColor);
        }
        // Lamp light on the grass is a per-vertex cost; only worth it once it is getting dark
        glUseProgram(grassShader_);
        glUniform1i(glGetUniformLocation(grassShader_, "grassLights"), daylight_ < 0.5f ? std::min(numOutdoorLights_, 4) : 0);
        glUseProgram(skyShader_);
        glUniform1i(glGetUniformLocation(skyShader_, "underwater"), underwater_ ? 1 : 0);
        glUniform3fv(glGetUniformLocation(skyShader_, "uwColor"), 1, &uwColor.x);
        sky_.fogColor = terrainParams_.fogColor;
        terrain_.setLodDistance(graphics_.terrainLodDistance);

        // --- 3D scene into the (dynamic resolution) scene buffer ---
        post_.beginScene(outW, outH, post_.scale());
        glEnable(GL_DEPTH_TEST);
        glDepthMask(GL_TRUE);
        glClearColor(0.53f, 0.8f, 1.0f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

        // Village first: its walls hide the terrain behind them (and everything else) early
        gpuTimers_.begin("village");
        village_.draw(villageShader_, villageShadowShader_, view, proj, foliage_.textureArray(), villageLamps_ ? lampIntensity_ : 0.0f,
                      swimTime_);
        gpuTimers_.end();

        gpuTimers_.begin("terrain+sky");
        renderer_.drawFrame(view, proj, glm::mat4(1.0f), invView, invProj, cameraPos_, sky_.hasCubemap(), swimTime_, cloudEnabled_,
                            cloudSpeed_, cloudScale_, cloudOpacity_);
        gpuTimers_.end();

        // Ambient occlusion sees the solid world only: grass blades and leaves would streak
        if (graphics_.ambientOcclusion) {
            post_.captureOcclusionDepth();
        }

        gpuTimers_.begin("trees+grass");
        foliage_.draw(terrain_, foliageParams_, view, proj, cameraPos_, swimTime_);
        gpuTimers_.end();
        gpuTimers_.begin("village glass");
        village_.drawGlass(villageShader_, view, proj);
        gpuTimers_.end();

        // Ocean last: it is transparent and must blend over everything below it
        gpuTimers_.begin("water");
        terrain_.drawWater(waterShader_, view, proj, cameraPos_, swimTime_);
        gpuTimers_.end();

        // --- Post-processing and upscale to the output ---
        gpuTimers_.begin("post");
        post_.endScene(graphics_, outputFbo, proj, VP, cameraPos_, -lightDir, lightCol, underwater_, swimTime_);
        gpuTimers_.end();

        // Dynamic resolution from the measured GPU time of the whole frame
        post_.updateScale(graphics_, gpuTimers_.lastTotalMs());
    }

    // A map made of loaded models (the Sponza palace, the old town): no terrain, water, grass or
    // village; the buildings are lit by the sun (shadow map) and their baked sky / bounce light, then
    // the sky fills what is left open.
    void EngineCore::renderScene(const glm::mat4& view, const glm::mat4& proj, const glm::mat4& invView, const glm::mat4& invProj,
                                 const glm::mat4& VP, const glm::vec3& lightDir, const glm::vec3& lightCol, const glm::vec3& uwColor,
                                 GLuint outputFbo, int outW, int outH) {
        if (graphics_.shadows) {
            gpuTimers_.begin("shadows");
            scene_->buildShadow(sponzaShadowShader_, -lightDir);
            gpuTimers_.end();
        }
        scene_->updateIndirect(lightDir);
        gatherLights(lightCol);
        setPerFrameUniforms(sponzaShader_, lightDir, lightCol, uwColor);
        glUseProgram(skyShader_);
        glUniform1i(glGetUniformLocation(skyShader_, "underwater"), 0);
        sky_.fogColor = terrainParams_.fogColor;

        post_.beginScene(outW, outH, post_.scale());
        glEnable(GL_DEPTH_TEST);
        glDepthMask(GL_TRUE);
        glClearColor(0.53f, 0.8f, 1.0f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

        gpuTimers_.begin("scene");
        scene_->draw(sponzaShader_, view, proj, sponzaIndirect_);
        gpuTimers_.end();
        gpuTimers_.begin("sky");
        sky_.setShader(skyShader_);
        sky_.draw(invView, invProj, sky_.hasCubemap(), swimTime_, cloudEnabled_, cloudSpeed_, cloudScale_, cloudOpacity_);
        gpuTimers_.end();

        // Eye adaptation: expose for the (baked) light around the camera, so the shaded galleries read
        // like they do to an adapted eye while the sunlit courtyard rolls off softly instead of clipping
        float target = 1.0f;
        if (sponzaAutoExposure_) {
            glm::vec4 L = scene_->lightAt(cameraPos_);
            float sunLum = glm::dot(lightCol, glm::vec3(0.3f, 0.59f, 0.11f));
            float level = std::max(L.x, 0.012f) * 0.55f +
                          glm::dot(glm::vec3(L.y, L.z, L.w), glm::vec3(0.3f, 0.59f, 0.11f)) * sunLum * sponzaIndirect_;
            target = scene_->exposureFor(level);
        }
        if (snapExposure_) {
            sponzaExposure_ = target;
        } else {
            sponzaExposure_ += (target - sponzaExposure_) * (1.0f - std::exp(-deltaTime_ * 1.5f));
        }
        snapExposure_ = false;
        post_.setAdaptation(sponzaExposure_, true);

        gpuTimers_.begin("post");
        post_.endScene(graphics_, outputFbo, proj, VP, cameraPos_, -lightDir, lightCol, false, swimTime_);
        gpuTimers_.end();
        post_.updateScale(graphics_, gpuTimers_.lastTotalMs());
    }

    // The frame just rendered into the window's back buffer, as an uncompressed BMP (rows bottom-up
    // and BGR, which is the order OpenGL hands them over in)
    void EngineCore::writeScreenshot(int width, int height) {
        const std::string file = std::exchange(pendingScreenshot_, std::string());
        const int rowBytes = (width * 3 + 3) & ~3;
        std::vector<unsigned char> pixels((size_t)rowBytes * height);
        glBindFramebuffer(GL_READ_FRAMEBUFFER, 0);
        glReadBuffer(GL_BACK);
        glPixelStorei(GL_PACK_ALIGNMENT, 4);
        glReadPixels(0, 0, width, height, GL_BGR, GL_UNSIGNED_BYTE, pixels.data());
        unsigned char header[54] = { 'B', 'M' };
        auto put = [&](int at, std::uint32_t v) {
            for (int k = 0; k < 4; ++k) {
                header[at + k] = (unsigned char)(v >> (8 * k));
            }
        };
        put(2, 54 + (std::uint32_t)pixels.size());
        put(10, 54);
        put(14, 40);
        put(18, (std::uint32_t)width);
        put(22, (std::uint32_t)height);
        header[26] = 1;
        header[28] = 24;
        put(34, (std::uint32_t)pixels.size());
        std::ofstream out(file, std::ios::binary);
        out.write((const char*)header, sizeof(header));
        out.write((const char*)pixels.data(), (std::streamsize)pixels.size());
        if (out) {
            std::cout << "Isola: saved " << file << "\n";
        } else {
            std::cerr << "Isola: could not write " << file << "\n";
        }
    }

    void EngineCore::run() {
        if (!window_) {
            return;
        }
        quit_ = false;
        setupSamplerUnits();
        if (needBenchmark_) {
            runGpuBenchmark();
        }
        double reportAt = glfwGetTime() + 20.0;  // refresh gpu_report.txt with real per-pass timings

        const auto start = Clock::now();
        std::uint64_t frame = 0;
        lastFrame_ = start;
        while (!quit_ && !glfwWindowShouldClose(window_)) {
            auto now = Clock::now();
            deltaTime_ = std::chrono::duration<float>(now - lastFrame_).count();
            lastFrame_ = now;
            if (deltaTime_ > 0.0f) {
                fps_ = fps_ > 0.0f ? fps_ + (1.0f / deltaTime_ - fps_) * 0.05f : 1.0f / deltaTime_;
            }
            if (pendingFullscreen_ >= 0) {
                setFullscreen(pendingFullscreen_ == 1);
                pendingFullscreen_ = -1;
            }
            if (pendingMap_ >= 0) {
                int map = pendingMap_;
                pendingMap_ = -1;
                showLoading(map, "");
                if (!selectMap(map)) {
                    std::cerr << "Isola: could not load the map " << mapName(map) << "\n";
                }
                lastFrame_ = Clock::now();  // don't count the loading time as a frame
                continue;
            }
            terrain_.setLiveParams(terrainParams_);
            // Paused: the player and the world's clock (waves, wind, fires) stand still
            if (!paused()) {
                updateMovement(deltaTime_);
                if (updateHook) {
                    updateHook(deltaTime_, std::chrono::duration<double>(now - start).count(), frame);
                }
            }
            updateAudio(deltaTime_);  // the wind and the sea carry on behind the pause menu
            ++frame;

            // Render at the framebuffer size (differs from the window size on HiDPI screens)
            int fbW, fbH;
            glfwGetFramebufferSize(window_, &fbW, &fbH);
            if (needBenchmark_) {
                runGpuBenchmark();  // requested from the settings panel
            }
            if (fbW > 0 && fbH > 0) {
                renderFrame(0, fbW, fbH);
                if (!pendingScreenshot_.empty()) {
                    writeScreenshot(fbW, fbH);
                }
                gui_->render();
            }
            updateQualityGovernor(deltaTime_);
            if (glfwGetTime() > reportAt) {
                writeGpuReport();
                reportAt = 1e30;
            }
            glfwSwapBuffers(window_);
            glfwPollEvents();
        }
        if (callbackError_) {
            std::rethrow_exception(std::exchange(callbackError_, nullptr));
        }
    }

    // ---------------- Utility / helpers ----------------

    bool EngineCore::panorama(const std::string& path) {
        if (!sky_.loadFromPath(path)) {
            return false;
        }
        panoramaPath_ = path;
        // Photographic skies already contain clouds; the procedural layer is for the
        // built-in sky (it can still be re-enabled from the GUI)
        cloudEnabled_ = path.empty();
        return true;
    }

    // Input callbacks
    void EngineCore::cursorPosCallbackStatic(GLFWwindow*, double xpos, double ypos) {
        if (s_instance_) {
            s_instance_->cursorPosCallback(xpos, ypos);
        }
    }
    void EngineCore::keyCallbackStatic(GLFWwindow* window, int key, int scancode, int action, int mods) {
        if (s_instance_) {
            s_instance_->keyCallback(key, scancode, action, mods);
        }
    }

    void EngineCore::cursorPosCallback(double xpos, double ypos) {
        // Free cursor (settings panel open / ENTER): the mouse drives the GUI, not the camera
        if (glfwGetInputMode(window_, GLFW_CURSOR) != GLFW_CURSOR_DISABLED) {
            firstMouse_ = true;
            return;
        }
        if (firstMouse_) {
            lastX_ = xpos;
            lastY_ = ypos;
            firstMouse_ = false;
        }
        double xoff = xpos - lastX_;
        double yoff = lastY_ - ypos;
        lastX_ = xpos;
        lastY_ = ypos;
        xoff *= mouseSensitivity_;
        yoff *= mouseSensitivity_;
        yaw_ += (float)xoff;
        pitch_ += (float)yoff;
        pitch_ = glm::clamp(pitch_, -89.0f, 89.0f);
    }

    void EngineCore::setGuiVisible(bool v) {
        guiVisible_ = v;
        glfwSetInputMode(window_, GLFW_CURSOR, v ? GLFW_CURSOR_NORMAL : GLFW_CURSOR_DISABLED);
        firstMouse_ = true;  // no camera jump when the cursor is captured again
    }

    void EngineCore::setPauseScreen(PauseScreen screen) {
        if (screen != PauseScreen::None && !paused()) {
            std::fill(std::begin(keys_), std::end(keys_), false);  // nothing stays held down behind the menu
        }
        if (screen == PauseScreen::Map && (pauseScreen_ == PauseScreen::Main || pauseScreen_ == PauseScreen::Settings)) {
            mapParent_ = pauseScreen_;
        }
        pauseScreen_ = screen;
        // The menu replaces the Tab panel; resuming captures the mouse again
        setGuiVisible(false);
        if (paused()) {
            glfwSetInputMode(window_, GLFW_CURSOR, GLFW_CURSOR_NORMAL);
        }
    }

    void EngineCore::pauseBack() {
        switch (pauseScreen_) {
            case PauseScreen::None: setPauseScreen(PauseScreen::Main); break;
            case PauseScreen::Main: setPauseScreen(PauseScreen::None); break;
            case PauseScreen::Sound:
            case PauseScreen::Graphics: setPauseScreen(PauseScreen::Settings); break;
            case PauseScreen::Effects: setPauseScreen(PauseScreen::Graphics); break;
            case PauseScreen::Map: setPauseScreen(mapParent_); break;
            default: setPauseScreen(PauseScreen::Main); break;
        }
    }

    void EngineCore::keyCallback(int key, int, int action, int) {
        // While typing into a GUI text field, keys belong to ImGui (releases always pass
        // through so movement keys can't get stuck)
        bool typing = guiVisible_ && ImGui::GetCurrentContext() && ImGui::GetIO().WantTextInput;
        if (typing && action != GLFW_RELEASE) {
            return;
        }

        // Key states drive the player, so nothing is pressed while the pause menu is open
        if (key >= 0 && key < 1024 && (!paused() || action == GLFW_RELEASE)) {
            keys_[key] = (action == GLFW_PRESS || action == GLFW_REPEAT);
        }

        if (key == GLFW_KEY_ESCAPE && action == GLFW_PRESS) {
            if (pauseMenu_) {
                // An open combo or colour picker gets Esc first: ImGui closes it
                bool popup = ImGui::GetCurrentContext() && ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopup);
                if (!popup) {
                    pauseBack();
                }
            } else if (quitOnEscape_) {
                quit_ = true;
            }
        }

        // The rest are gameplay keys; the pause menu reads its own input through ImGui
        if (!paused()) {
            // TAB shows / hides the settings panel (and frees the mouse to use it)
            if (settingsPanel_ && key == GLFW_KEY_TAB && action == GLFW_PRESS) {
                setGuiVisible(!guiVisible_);
            }

            // SPACE for jumping
            if (key == GLFW_KEY_SPACE && action == GLFW_PRESS && !jumping_ && !swimming_) {
                jumping_ = true;
                jumpVel_ = kJumpVelocity;
            }

            // ENTER toggles mouse visibility
            if (key == GLFW_KEY_ENTER && action == GLFW_PRESS) {
                bool captured = glfwGetInputMode(window_, GLFW_CURSOR) == GLFW_CURSOR_DISABLED;
                glfwSetInputMode(window_, GLFW_CURSOR, captured ? GLFW_CURSOR_NORMAL : GLFW_CURSOR_DISABLED);
                firstMouse_ = true;
            }
        }

        // Exceptions must not unwind through GLFW's C callback: keep it and rethrow from run()
        if (keyHook && !callbackError_) {
            try {
                keyHook(key, action);
            } catch (...) {
                callbackError_ = std::current_exception();
                quit_ = true;
            }
        }
    }

    void EngineCore::setPerFrameUniforms(GLuint prog, const glm::vec3& lightDir, const glm::vec3& lightCol, const glm::vec3& uwColor) {
        glUseProgram(prog);
        glUniform3fv(glGetUniformLocation(prog, "lightDir"), 1, &lightDir.x);
        glUniform3fv(glGetUniformLocation(prog, "lightColor"), 1, &lightCol.x);
        glUniform1i(glGetUniformLocation(prog, "fogFromSky"), fogFromSky_ ? 1 : 0);
        glUniform1i(glGetUniformLocation(prog, "underwater"), underwater_ ? 1 : 0);
        glUniform3fv(glGetUniformLocation(prog, "uwColor"), 1, &uwColor.x);
        glUniform1f(glGetUniformLocation(prog, "time"), swimTime_);
        sky_.bindForLighting(prog, 3);
        // Atmosphere (shared by every scene shader through common.glsl)
        const TerrainParams& P = terrainParams_;
        glUniform3fv(glGetUniformLocation(prog, "fogColor"), 1, &P.fogColor.x);
        glUniform1f(glGetUniformLocation(prog, "fogDensity"), P.fogDensity);
        glUniform1f(glGetUniformLocation(prog, "fogHeightDensity"), graphics_.fogHeightDensity);
        glUniform1f(glGetUniformLocation(prog, "fogHeightFalloff"), graphics_.fogHeightFalloff);
        glUniform1f(glGetUniformLocation(prog, "fogBaseY"), inScene() ? -1000.0f : terrain_.getWaterY());
        glUniform1f(glGetUniformLocation(prog, "sunGlow"), graphics_.sunGlow);
        glUniform3fv(glGetUniformLocation(prog, "viewPos"), 1, &cameraPos_.x);
        // Procedural helper textures: 8 noise, 9 water ripples
        glUniform1i(glGetUniformLocation(prog, "noiseTex"), 8);
        glUniform1i(glGetUniformLocation(prog, "waterDetail"), 9);
        glActiveTexture(GL_TEXTURE8);
        glBindTexture(GL_TEXTURE_2D, noiseTex_);
        glActiveTexture(GL_TEXTURE9);
        glBindTexture(GL_TEXTURE_2D, waterDetailTex_);
        glActiveTexture(GL_TEXTURE0);
        // Sun shadow height map on unit 10, canopy shade on unit 6
        // On a model map its own shadow map takes the village's place (same uniforms)
        sunShadow_.bind(prog, 10, terrain_.getHalfExtent(), graphics_.shadowStrength, graphics_.shadows && !inScene());
        if (inScene()) {
            scene_->bindShadow(prog, 13, graphics_.shadowStrength, graphics_.shadows);
        } else {
            village_.bindShadow(prog, 13, graphics_.shadowStrength, graphics_.shadows);
        }
        village_.bindMask(prog, 14);
        if (inScene()) {
            glUniform1i(glGetUniformLocation(prog, "hasVillageMask"), 0);
        }
        glUniform1i(glGetUniformLocation(prog, "numPointLights"), numPointLights_);
        glUniform1i(glGetUniformLocation(prog, "numOutdoorLights"), numOutdoorLights_);
        glUniform4fv(glGetUniformLocation(prog, "pointLightPos"), 16, &pointLightPos_[0].x);
        glUniform4fv(glGetUniformLocation(prog, "pointLightColor"), 16, &pointLightColor_[0].x);
        foliage_.bindCanopyShade(prog, 6, terrain_.getHalfExtent());
    }

    // ---------------------------------------------------------------------------
    // Player movement
    // ---------------------------------------------------------------------------
    namespace {
        // Moves `v` towards `target` by at most `maxStep`
        glm::vec2 approach(const glm::vec2& v, const glm::vec2& target, float maxStep) {
            glm::vec2 d = target - v;
            float len = glm::length(d);
            return len <= maxStep || len < 1e-6f ? target : v + d / len * maxStep;
        }
    }  // namespace

    void EngineCore::resetMotion() {
        velocity_ = glm::vec2(0.0f);
        bob_ = dip_ = dipVel_ = 0.0f;
        viewOffset_ = glm::vec3(0.0f);
    }

    void EngineCore::steer(float dt, const glm::vec3& forward, const glm::vec3& right, float speedScale, bool grounded) {
        float ahead = (keys_[GLFW_KEY_W] ? 1.0f : 0.0f) - (keys_[GLFW_KEY_S] ? 1.0f : 0.0f);
        float side = (keys_[GLFW_KEY_D] ? 1.0f : 0.0f) - (keys_[GLFW_KEY_A] ? 1.0f : 0.0f);
        glm::vec2 wish(forward.x * ahead + right.x * side, forward.z * ahead + right.z * side);
        bool moving = glm::dot(wish, wish) > 1e-6f;
        if (moving) {
            wish = glm::normalize(wish);
        }
        // People run forwards: sprinting needs W, and backing up or sidestepping is slower than walking ahead
        float speed = (keys_[GLFW_KEY_LEFT_SHIFT] && ahead > 0.0f) ? kSprintSpeed : kWalkSpeed;
        if (ahead < 0.0f) {
            speed *= 0.6f;
        } else if (ahead == 0.0f) {
            speed *= 0.8f;
        }
        // Feet on the ground push off and brake within a few steps. In the air there is nothing to push
        // against: momentum carries, and the keys only nudge it.
        float rate = grounded ? (moving ? 12.0f : 14.0f) : (moving ? 2.0f : 0.2f);
        velocity_ = approach(velocity_, wish * speed * speedScale, rate * dt);
    }

    void EngineCore::absorbCollision(const glm::vec3& before, float dt) {
        if (dt <= 0.0f) {
            return;
        }
        // Never faster than before: being pushed out of an obstacle is not a gain in speed
        glm::vec2 made((cameraPos_.x - before.x) / dt, (cameraPos_.z - before.z) / dt);
        if (glm::length(made) < glm::length(velocity_)) {
            velocity_ = made;
        }
    }

    void EngineCore::land(float fallSpeed) {
        if (fallSpeed > 1.0f) {
            dipVel_ -= std::min(fallSpeed, 9.0f) * 0.45f;  // about 5 cm after a jump, 12 cm after a long drop
            sound_.footstep(surfaceUnderFeet(), glm::clamp(fallSpeed / 5.0f, 0.7f, 1.25f));
        }
    }

    Surface EngineCore::surfaceUnderFeet() const {
        if (inTown()) {
            // Earth in the streets; paving, floors and stairs sound like stone
            return town_.onSand(cameraPos_ - glm::vec3(0.0f, 1.7f, 0.0f)) ? Surface::Sand : Surface::Stone;
        }
        if (inScene()) {
            return Surface::Stone;
        }
        const float x = cameraPos_.x, z = cameraPos_.z;
        const float ground = terrain_.getHeightAt(x, z);
        // Floors, stairs and cobblestones of the village
        if (village_.active() && (village_.groundAt(x, z, cameraPos_.y - 1.7f) > ground + 0.05f || village_.paved(x, z))) {
            return Surface::Stone;
        }
        if (terrain_.getWaterSurfaceAt(x, z, swimTime_) - ground > 0.12f) {
            return Surface::Water;  // wading
        }
        if (ground < terrain_.getWaterY() + terrain_.beachHeight() * 0.65f) {
            return Surface::Sand;
        }
        return Surface::Grass;
    }

    void EngineCore::findShore() {
        shoreNearTarget_ = 0.0f;
        shoreDirTarget_ = glm::vec3(0.0f);
        const float waterY = terrain_.getWaterY();
        if (inScene() || waterY < -1e8f) {
            return;
        }
        const float x = cameraPos_.x, z = cameraPos_.z;
        float nearest = 1e9f;
        if (terrain_.getHeightAt(x, z) < waterY - 0.05f) {
            nearest = 0.0f;  // standing or swimming in it
        } else {
            for (int k = 0; k < 16; ++k) {
                const float a = k * 0.3926991f, c = std::cos(a), s = std::sin(a);
                for (float r = 4.0f; r <= 120.0f && r < nearest; r += 4.0f) {
                    if (terrain_.getHeightAt(x + c * r, z + s * r) < waterY - 0.05f) {
                        nearest = r;
                        shoreDirTarget_ = glm::vec3(c, 0.0f, s);
                        break;
                    }
                }
            }
        }
        if (nearest > 1e8f) {
            return;
        }
        shoreNearTarget_ = 1.0f - glm::smoothstep(8.0f, 110.0f, nearest);
        shoreDirTarget_ *= glm::smoothstep(2.0f, 14.0f, nearest);  // all around once you are in it
    }

    void EngineCore::updateAudio(float dt) {
        if (!sound_.active()) {
            return;
        }
        sound_.setVolumes(audio_.gain(audio_.effects), audio_.gain(audio_.ambience));
        sound_.setListener(cameraPos_ + viewOffset_, camera_.forward());

        shoreTimer_ -= dt;
        if (shoreTimer_ <= 0.0f) {
            shoreTimer_ = 0.25f;
            findShore();
        }
        const float ease = std::min(1.0f, dt * 2.0f);
        shoreNear_ += (shoreNearTarget_ - shoreNear_) * ease;
        shoreDir_ += (shoreDirTarget_ - shoreDir_) * ease;

        float wind = 0.0f, sea = 0.0f;
        glm::vec3 windFrom(0.0f);
        if (!inScene()) {
            // The same wind that bends the grass and drives the waves; it blows harder up on the hills
            const float angle = glm::radians(terrainParams_.windAngle);
            windFrom = -glm::vec3(std::cos(angle), 0.0f, std::sin(angle));
            const float height = terrain_.getWaterY() > -1e8f ? cameraPos_.y - terrain_.getWaterY() : 20.0f;
            wind =
                glm::clamp(foliageParams_.windStrength / 0.6f, 0.0f, 1.5f) * glm::mix(0.5f, 1.0f, glm::clamp(height / 45.0f, 0.0f, 1.0f));
            sea = shoreNear_ * std::sqrt(shoreNear_);
            if (underwater_) {  // under the surface the world above is far away
                wind = 0.0f;
                sea *= 0.3f;
            }
            if (!audio_.wind) {
                wind = 0.0f;  // the player's choice (Sound settings); off by default
            }
        }
        sound_.setWind(windFrom, wind);
        sound_.setSea(shoreDir_, sea);
        sound_.update(dt);
    }

    void EngineCore::updateViewMotion(float dt, const glm::vec3& right, bool grounded) {
        const float twoPi = 6.2831853f;
        float speed = glm::length(velocity_);
        bool walking = grounded && !swimming_ && speed > 0.4f;
        bob_ += ((walking ? std::min(speed / kWalkSpeed, 1.7f) : 0.0f) - bob_) * std::min(1.0f, dt * 8.0f);
        // Cadence of a person: about 1.8 steps a second at a walk and 2.7 at a run, slower while
        // getting up to speed. A gait cycle is two steps.
        float run = glm::clamp((speed - kWalkSpeed) / (kSprintSpeed - kWalkSpeed), 0.0f, 1.0f);
        float stepsPerSecond = glm::mix(1.8f, 2.7f, run) * glm::clamp(speed / kWalkSpeed, 0.5f, 1.0f);
        if (walking) {
            stride_ = std::fmod(stride_ + stepsPerSecond * 0.5f * dt * twoPi, twoPi);
        }
        // A foot comes down at each low point of the bob (twice a cycle)
        int step = int((stride_ + twoPi / 8.0f) / (twoPi / 2.0f));
        if (walking && step != stepIndex_) {
            sound_.footstep(surfaceUnderFeet(), glm::mix(0.6f, 1.0f, run));
        }
        stepIndex_ = step;

        // Landing dip: a critically damped spring, integrated exactly so a long frame can't make it ring
        const float w = 12.0f;
        float c = dipVel_ + w * dip_, e = std::exp(-w * dt);
        dipVel_ = (dipVel_ - w * c * dt) * e;
        dip_ = std::max((dip_ + c * dt) * e, -0.25f);

        float lift = std::sin(stride_ * 2.0f) * 0.020f * bob_;  // the head rises and falls once per step
        float sway = std::sin(stride_) * 0.010f * bob_;         // and shifts over the foot that carries the weight
        viewOffset_ = right * sway + glm::vec3(0.0f, lift + dip_, 0.0f);
    }

    void EngineCore::updateMovement(float dt) {
        // Walking: WASD + SPACE to jump, SHIFT + W to run. The player has momentum: speed builds and
        // fades over a few steps, a jump keeps the speed it started with, slopes and stairs slow you down.
        // Swimming (deep water): the player floats at the surface and rides the waves.
        //   W swims where you look (look down to dive), SPACE swims up, CTRL / C dives,
        //   SHIFT swims faster. Oxygen drains while the head is under water.
        dt = std::min(dt, 0.1f);  // avoid tunnelling after a stall
        swimTime_ += dt;
        if (inScene()) {
            updateSceneMovement(dt);
            return;
        }

        const float eyeHeight = 1.7f;
        const float floatEye = 0.35f;   // eye height above the surface while floating
        const float swimDepth = 1.35f;  // water deeper than this and you start swimming

        glm::vec3 flatFront = glm::normalize(glm::vec3(cos(glm::radians(yaw_)), 0.0f, sin(glm::radians(yaw_))));
        glm::vec3 right = glm::normalize(glm::cross(flatFront, glm::vec3(0, 1, 0)));
        glm::vec3 lookFront = camera_.forward();

        auto input = [&](const glm::vec3& fwd) {
            glm::vec3 m(0.0f);
            if (keys_[GLFW_KEY_W]) {
                m += fwd;
            }
            if (keys_[GLFW_KEY_S]) {
                m -= fwd;
            }
            if (keys_[GLFW_KEY_A]) {
                m -= right;
            }
            if (keys_[GLFW_KEY_D]) {
                m += right;
            }
            return glm::length(m) > 0.0f ? glm::normalize(m) : m;
        };

        float ground = terrain_.getHeightAt(cameraPos_.x, cameraPos_.z);
        float surface = terrain_.getWaterSurfaceAt(cameraPos_.x, cameraPos_.z, swimTime_);
        float depth = surface - ground;

        if (!swimming_) {
            // Wading slows you down as the water gets deeper
            float wade = glm::clamp(depth / swimDepth, 0.0f, 1.0f);
            float scale = 1.0f - 0.55f * wade;
            // So does climbing: the rise half a metre ahead, in the direction of travel. A 45 degree
            // slope or a staircase is taken at under half speed; downhill is only a little quicker.
            float speed = glm::length(velocity_);
            if (!jumping_ && speed > 0.3f) {
                const float feet = cameraPos_.y - eyeHeight, reach = 0.5f;
                glm::vec2 dir = velocity_ / speed;
                float here = groundHeight(cameraPos_.x, cameraPos_.z, feet);
                float there = groundHeight(cameraPos_.x + dir.x * reach, cameraPos_.z + dir.y * reach, feet);
                float grade = (there - here) / reach;
                scale *= grade > 0.0f ? glm::clamp(1.0f - 0.75f * grade, 0.4f, 1.0f) : 1.0f + glm::clamp(-grade, 0.0f, 0.4f) * 0.15f;
            }
            steer(dt, flatFront, right, scale, !jumping_);

            glm::vec3 before = cameraPos_;
            glm::vec3 walk = glm::vec3(velocity_.x, 0.0f, velocity_.y) * dt;
            int steps = std::max(1, int(std::ceil(glm::length(walk) / 0.15f)));
            for (int step = 0; step < steps; ++step) {
                cameraPos_ += walk / float(steps);
                village_.collide(cameraPos_);
            }
            foliage_.resolveCollision(cameraPos_);
            absorbCollision(before, dt);
            // Ground under the feet: terrain, or a village floor / stair / step
            ground = groundHeight(cameraPos_.x, cameraPos_.z, cameraPos_.y - eyeHeight);
            surface = terrain_.getWaterSurfaceAt(cameraPos_.x, cameraPos_.z, swimTime_);
            depth = surface - terrain_.getHeightAt(cameraPos_.x, cameraPos_.z);

            // Walked off an edge (balcony, stairwell, a drop in the terrain): fall instead of snapping down
            if (!jumping_ && cameraPos_.y - eyeHeight > ground + 0.6f) {
                jumping_ = true;
                jumpVel_ = 0.0f;
            }
            if (jumping_) {
                cameraPos_.y += jumpVel_ * dt;
                jumpVel_ -= kGravity * dt;
                if (cameraPos_.y <= ground + eyeHeight) {
                    cameraPos_.y = ground + eyeHeight;
                    land(-jumpVel_);
                    jumping_ = false;
                    jumpVel_ = 0.0f;
                }
            } else {
                // Ease over steps and bumps instead of snapping onto them
                cameraPos_.y += (ground + eyeHeight - cameraPos_.y) * std::min(1.0f, dt * 18.0f);
            }
            // Deep enough to float: start swimming (also when jumping/falling into the sea)
            if (depth > swimDepth && cameraPos_.y < surface + eyeHeight) {
                sound_.splash(glm::clamp(0.45f + std::max(0.0f, -jumpVel_) * 0.12f, 0.45f, 1.3f));
                strokeTimer_ = 0.6f;
                swimming_ = true;
                jumping_ = false;
                jumpVel_ = std::min(jumpVel_, 0.0f) * 0.3f;  // splash: keep a little downward momentum
            }
        } else {
            // A steady swim is about 1.5 m/s; water gives way slowly, so speed builds and fades over a second
            bool fast = keys_[GLFW_KEY_LEFT_SHIFT];
            float sp = (fast ? 2.4f : 1.5f);
            bool headUnder = cameraPos_.y < surface - 0.15f;
            // At the surface W swims flat unless you look well down (to dive); under water it follows the view
            glm::vec3 fwd = (headUnder || lookFront.y < -0.45f) ? lookFront : flatFront;
            glm::vec3 move = input(fwd) * sp;
            velocity_ = approach(velocity_, glm::vec2(move.x, move.z), 3.0f * dt);
            // A stroke about once a second while making way, quieter under the surface
            if (glm::length(velocity_) > 0.4f || std::fabs(move.y) > 0.4f) {
                strokeTimer_ -= dt * (fast ? 1.4f : 1.0f);
                if (strokeTimer_ <= 0.0f) {
                    sound_.paddle(headUnder ? 0.4f : 0.9f);
                    strokeTimer_ = 0.95f;
                }
            } else {
                strokeTimer_ = std::min(strokeTimer_, 0.3f);
            }

            // Vertical: SPACE up, CTRL/C down, otherwise buoyancy pulls you to the surface
            float vy = move.y;
            bool up = keys_[GLFW_KEY_SPACE] || oxygen_ <= 0.0f;
            bool down = (keys_[GLFW_KEY_LEFT_CONTROL] || keys_[GLFW_KEY_C]) && oxygen_ > 0.0f;
            if (up) {
                vy += oxygen_ <= 0.0f ? 3.0f : 1.6f;
            }
            if (down) {
                vy -= 1.6f;
            }
            float target = surface + floatEye;
            if (!up && !down && std::fabs(move.y) < 0.2f) {
                if (cameraPos_.y > target - 1.2f) {
                    vy += (target - cameraPos_.y) * 7.0f;  // settle on the surface and ride the waves
                } else {
                    vy += 0.9f;  // buoyancy from deeper down
                }
            }
            // Leftover fall speed from a jump/dive into the water, damped by drag
            jumpVel_ *= std::exp(-3.0f * dt);
            vy += jumpVel_;

            glm::vec3 before = cameraPos_;
            cameraPos_ += glm::vec3(velocity_.x, 0.0f, velocity_.y) * dt;
            foliage_.resolveCollision(cameraPos_);
            absorbCollision(before, dt);
            cameraPos_.y += vy * dt;

            ground = terrain_.getHeightAt(cameraPos_.x, cameraPos_.z);
            surface = terrain_.getWaterSurfaceAt(cameraPos_.x, cameraPos_.z, swimTime_);
            depth = surface - ground;
            cameraPos_.y = std::min(cameraPos_.y, surface + floatEye);  // can't fly out of the water
            cameraPos_.y = std::max(cameraPos_.y, ground + 0.45f);      // don't sink into the sea floor

            // Standing depth reached (e.g. swam onto a beach): walk again
            if (depth < swimDepth - 0.1f && ground + eyeHeight >= surface + floatEye - 0.2f) {
                swimming_ = false;
                jumpVel_ = 0.0f;
                cameraPos_.y = ground + eyeHeight;
            }
        }
        updateViewMotion(dt, right, !jumping_ && !swimming_);

        // Head under water?
        float surfaceHere = terrain_.getWaterSurfaceAt(cameraPos_.x, cameraPos_.z, swimTime_);
        underwater_ = cameraPos_.y < surfaceHere - 0.05f;

        // Oxygen: ~20 s of breath, refills quickly at the surface. When empty you are pushed up.
        if (underwater_) {
            oxygen_ = std::max(0.0f, oxygen_ - dt / 20.0f);
        } else {
            oxygen_ = std::min(1.0f, oxygen_ + dt / 3.0f);
        }
    }

    // Walking around a model map: floors from the buildings' geometry, walls and columns block.
    void EngineCore::updateSceneMovement(float dt) {
        const float eyeHeight = 1.7f;
        swimming_ = underwater_ = false;
        oxygen_ = 1.0f;
        glm::vec3 flatFront = glm::normalize(glm::vec3(cos(glm::radians(yaw_)), 0.0f, sin(glm::radians(yaw_))));
        glm::vec3 right = glm::normalize(glm::cross(flatFront, glm::vec3(0, 1, 0)));
        steer(dt, flatFront, right, scene_->walkPace(), !jumping_);
        glm::vec3 start = cameraPos_;
        glm::vec3 walk = glm::vec3(velocity_.x, 0.0f, velocity_.y) * dt;
        int steps = std::max(1, int(std::ceil(glm::length(walk) / 0.1f)));
        for (int step = 0; step < steps; ++step) {
            glm::vec3 before = cameraPos_;
            cameraPos_ += walk / float(steps);
            scene_->collide(cameraPos_, eyeHeight);
            // No floor there (a hole, or a step too high to climb): stay put
            if (scene_->groundAt(cameraPos_.x, cameraPos_.z, cameraPos_.y - eyeHeight) < -1e8f) {
                cameraPos_ = before;
            }
        }
        absorbCollision(start, dt);
        float ground = scene_->groundAt(cameraPos_.x, cameraPos_.z, cameraPos_.y - eyeHeight);
        if (!jumping_ && cameraPos_.y - eyeHeight > ground + 0.5f) {  // walked off a ledge
            jumping_ = true;
            jumpVel_ = 0.0f;
        }
        if (jumping_) {
            if (jumpVel_ > 0.0f && scene_->headroom(cameraPos_) < 0.15f) {
                jumpVel_ = 0.0f;  // bumped the head
            }
            cameraPos_.y += jumpVel_ * dt;
            jumpVel_ -= kGravity * dt;
            if (cameraPos_.y <= ground + eyeHeight) {
                cameraPos_.y = ground + eyeHeight;
                land(-jumpVel_);
                jumping_ = false;
                jumpVel_ = 0.0f;
            }
        } else {
            // Ease up steps instead of popping
            cameraPos_.y += (ground + eyeHeight - cameraPos_.y) * std::min(1.0f, dt * 18.0f);
        }
        updateViewMotion(dt, right, !jumping_);
        if (cameraPos_.y < scene_->boundsMin().y - 20.0f) {
            teleportToSpawn();  // fell out of the world
        }
    }

    // ----------------- Maps -----------------
    int EngineCore::mapCount() {
        return static_cast<int>(kAllMaps.size());
    }

    const char* EngineCore::mapName(int map) {
        // The names are string literals, so the view's data is a C string
        return map >= 0 && map < mapCount() ? toString(static_cast<Map>(map)).data() : "?";
    }

    bool EngineCore::inSponza() const {
        return map_ == static_cast<int>(Map::SponzaPalace);
    }

    bool EngineCore::inTown() const {
        return map_ == static_cast<int>(Map::OldTown);
    }

    void EngineCore::showLoading(int map, const std::string& detail) {
        if (!window_) {
            return;
        }
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);
        if (gui_) {
            gui_->renderOverlayMessage(std::string("Loading ") + mapName(map) + "...", detail);
        }
        glfwSwapBuffers(window_);
    }

    bool EngineCore::selectMap(int map) {
        if (map < 0 || map >= mapCount()) {
            return false;
        }
        // Low tiers keep the textures smaller (each model map is a hundred or so images of 1024 px and more)
        const int texSize = graphics_.tier <= 1 ? 512 : 1024;
        if (map == static_cast<int>(Map::SponzaPalace)) {
            if (!sponza_.load(assetPath("maps/sponza/Sponza.gltf").string(), texSize, graphics_.anisotropy)) {
                return false;
            }
            sponza_.setShadowResolution(graphics_.villageShadowRes);
            map_ = map;
            scene_ = &sponza_;
            teleportToSpawn();
            return true;
        }
        if (map == static_cast<int>(Map::OldTown)) {
            if (!town_.load(assetPath("maps/arabian_town").string(), texSize, graphics_.anisotropy,
                            [this, map](const std::string& step) { showLoading(map, step); })) {
                return false;
            }
            town_.setShadowResolution(graphics_.villageShadowRes);
            map_ = map;
            scene_ = &town_;
            teleportToSpawn();
            return true;
        }
        bool wasScene = inScene();
        int seed = terrainParams_.seed;
        terrainParams_ = islandPreset(map);
        terrainParams_.seed = seed;
        map_ = map;
        scene_ = nullptr;
        regenerateTerrain();
        if (wasScene) {
            sunShadow_.invalidate();
        }
        return true;
    }

    void EngineCore::teleport(const glm::vec3& eye, float yaw, float pitch) {
        cameraPos_ = eye;
        yaw_ = yaw;
        pitch_ = glm::clamp(pitch, -89.0f, 89.0f);
        swimming_ = underwater_ = jumping_ = false;
        jumpVel_ = 0.0f;
        snapExposure_ = true;
        resetMotion();
    }

    void EngineCore::teleportToSpawn() {
        if (inScene()) {
            cameraPos_ = scene_->spawn();
            yaw_ = scene_->spawnYaw();
            pitch_ = 4.0f;
            snapExposure_ = true;
            swimming_ = underwater_ = jumping_ = false;
            jumpVel_ = 0.0f;
            oxygen_ = 1.0f;
            resetMotion();
        } else {
            placePlayerOnLand();
        }
    }

    // ----------------- Runtime config API -----------------
    float EngineCore::groundHeight(float x, float z, float feetY) const {
        return std::max(terrain_.getHeightAt(x, z), village_.groundAt(x, z, feetY));
    }

    void EngineCore::gatherLights(const glm::vec3& sunColor) {
        // Pick the 16 lights nearest to the camera. Outdoor lamps are dimmed in bright daylight
        // (they still glow), interior lamps and fires always matter because interiors are shaded.
        numPointLights_ = numOutdoorLights_ = 0;
        // Dark because the sun is weak, or because the sky says it is evening
        daylight_ = std::min(glm::smoothstep(0.3f, 0.9f, glm::dot(sunColor, glm::vec3(0.3f, 0.6f, 0.1f))),
                             glm::smoothstep(0.3f, 0.8f, sky_.sceneDaylight));
        // In full daylight a lamp's pool of light is invisible: skip the per-pixel light loops then
        // (lantern glass still glows; interior lamps and fires are applied per house regardless)
        if (inScene() || !villageLamps_ || !village_.active() || daylight_ > 0.8f) {
            return;
        }
        const auto& all = village_.lights();
        std::vector<std::pair<float, int>> order;
        for (int i = 0; i < (int)all.size(); ++i) {
            if (!all[i].outdoor) {
                continue;  // interior lights are applied per house by the village
            }
            float d = glm::length(all[i].pos - cameraPos_);
            if (d < 160.0f) {
                order.push_back({ d, i });
            }
        }
        std::sort(order.begin(), order.end());
        if ((int)order.size() > graphics_.maxOutdoorLights) {
            order.resize(std::max(0, graphics_.maxOutdoorLights));
        }
        float daylight = daylight_;
        float t = swimTime_;
        for (const auto& o : order) {
            const VillageLight& L = all[o.second];
            float f = 1.0f;
            if (L.flicker > 0.0f) {
                f += L.flicker * (0.5f * std::sin(t * 13.0f + o.second * 1.7f) + 0.3f * std::sin(t * 7.3f + o.second * 2.9f) +
                                  0.2f * std::sin(t * 23.0f + o.second));
            }
            float scale = lampIntensity_ * f * (L.outdoor ? glm::mix(1.0f, 0.3f, daylight) : 1.0f);
            pointLightPos_[numPointLights_] = glm::vec4(L.pos, L.radius);
            pointLightColor_[numPointLights_] = glm::vec4(L.color * scale, 0.0f);
            ++numPointLights_;
            if (L.outdoor) {
                ++numOutdoorLights_;
            }
        }
    }

    void EngineCore::regenerateVillage() {
        // A new village needs fresh terrain (the old terraces are carved into it)
        regenerateTerrain();
    }

    void EngineCore::teleportToVillage() {
        if (!village_.active()) {
            return;
        }
        cameraPos_ = village_.spawn();
        yaw_ = village_.spawnYaw();
        pitch_ = -4.0f;
        swimming_ = underwater_ = jumping_ = false;
        jumpVel_ = 0.0f;
        resetMotion();
    }

    void EngineCore::regenerateTerrain() {
        terrain_.generateProcedural(terrainSize_, terrainScale_, heightScale_, textureTile_, terrainParams_);
        village_.generate(terrain_, terrainParams_.seed);
        replantTrees();
        placePlayerOnLand();
    }

    void EngineCore::replantTrees() {
        foliage_.setClearing(village_.clearing());
        foliage_.setPlantedTrees(village_.plantedTrees());
        foliage_.generate(terrain_, foliageParams_, terrainParams_.seed);
        terrain_.buildMinimap(512, &foliage_.treeDots());
        sunShadow_.invalidate();  // trees and terrain changed: shadows are rebuilt next frame
    }

    void EngineCore::placePlayerOnLand() {
        resetMotion();
        if (village_.active()) {
            cameraPos_ = village_.spawn();
            yaw_ = village_.spawnYaw();
            pitch_ = -4.0f;
            swimming_ = underwater_ = jumping_ = false;
            jumpVel_ = 0;
            oxygen_ = 1;
            return;
        }
        // Start on a beach looking out to sea. Walk outward from the centre in 16 directions
        // to the coast, step back inland a little, and keep the lowest spot (a beach, not a cliff).
        float waterY = terrain_.getWaterY();
        float half = terrain_.getHalfExtent();
        swimming_ = underwater_ = jumping_ = false;
        oxygen_ = 1.0f;
        float bestH = 1e9f;
        cameraPos_ = glm::vec3(0.0f, terrain_.getHeightAt(0, 0) + 1.7f, 0.0f);
        for (int k = 0; k < 16; ++k) {
            float a = 0.8f + k * 0.3927f;
            glm::vec2 dir(cos(a), sin(a));
            float lastLand = -1.0f;
            for (float r = 0.0f; r < half * 0.95f; r += 2.0f) {
                float h = terrain_.getHeightAt(dir.x * r, dir.y * r);
                if (h > waterY + 0.8f) {
                    lastLand = r;
                } else if (lastLand >= 0.0f && r - lastLand > 30.0f) {
                    break;  // reached open water
                }
            }
            if (lastLand < 0.0f) {
                continue;
            }
            float r = std::max(0.0f, lastLand - 12.0f);
            float x = dir.x * r, z = dir.y * r;
            float h = terrain_.getHeightAt(x, z);
            if (h > waterY + 1.0f && h < bestH) {
                bestH = h;
                cameraPos_ = glm::vec3(x, h + 1.7f, z);
                yaw_ = glm::degrees(a);
                pitch_ = -6.0f;
            }
        }
        foliage_.resolveCollision(cameraPos_);  // don't start inside a tree trunk
    }

}  // namespace isola::detail
