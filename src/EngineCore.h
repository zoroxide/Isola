#pragma once

#include <GL/glew.h>
#include <GLFW/glfw3.h>
#include <glm/glm.hpp>

#include <chrono>
#include <exception>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

#include <isola/Audio.hpp>
#include <isola/Config.hpp>
#include <isola/Graphics.hpp>

#include "Audio.h"
#include "Camera.h"
#include "Foliage.h"
#include "GpuProfile.h"
#include "PostProcess.h"
#include "Renderer.h"
#include "Shaders.h"
#include "Skybox.h"
#include "StaticModel.h"
#include "Town.h"
#include "SunShadow.h"
#include "Terrain.h"
#include "Village.h"

namespace isola::detail {

    class GUI;
    using Clock = std::chrono::high_resolution_clock;

    // What the pause menu shows (None: the game is running). Sound and Graphics are the parts of
    // Settings; Map is reached from the first screen and from Settings.
    enum class PauseScreen { None, Main, Settings, Sound, Graphics, Effects, Map, ConfirmExit };

    // The engine's implementation: window, subsystems, player and main loop. isola::Engine is the
    // public facade over it; the settings panel (GUI) uses this class directly.
    class EngineCore {
    public:
        EngineCore();
        ~EngineCore();
        EngineCore(const EngineCore&) = delete;
        EngineCore& operator=(const EngineCore&) = delete;

        // Creates the window and GL context, compiles the shaders and builds the start map.
        // On failure returns false with a message in `error`.
        bool init(const EngineConfig& config, std::string& error);

        // --- Main loop ---
        void run();
        void requestQuit() { quit_ = true; }
        std::function<void(float dt, double time, std::uint64_t frame)> updateHook;
        std::function<void(int key, int action)> keyHook;
        bool isKeyDown(int key) const { return key >= 0 && key < 1024 && keys_[key]; }
        // Render one frame of the 3D world (with post-processing) into outputFbo (0 = window)
        void renderFrame(GLuint outputFbo, int outW, int outH);
        float fps() const { return fps_; }

        // --- Paths ---
        std::string shaderPath(const char* file) const { return (paths_.shaders / file).string(); }
        std::filesystem::path assetPath(const std::filesystem::path& rel) const { return paths_.assets / rel; }
        std::filesystem::path dataPath(const char* file) const { return paths_.data / file; }

        // --- Sky / sun ---
        // Equirect image or cube-face folder; empty path: procedural sky. False if it fails to load.
        bool panorama(const std::string& path);
        const std::string& getPanoramaPath() const { return panoramaPath_; }
        Skybox& sky() { return sky_; }
        bool& sunFromSky() { return sunFromSky_; }
        bool& fogFromSky() { return fogFromSky_; }
        // Manual sun (when "sun from sky" is off): elevation / azimuth in degrees, intensity
        float& sunElevation() { return sunElevation_; }
        float& sunAzimuth() { return sunAzimuth_; }
        float& sunIntensity() { return sunIntensity_; }
        glm::vec3& sunTint() { return sunTint_; }
        // Procedural cloud layer
        bool& cloudEnabled() { return cloudEnabled_; }
        float& cloudSpeed() { return cloudSpeed_; }
        float& cloudScale() { return cloudScale_; }
        float& cloudOpacity() { return cloudOpacity_; }

        // --- Island ---
        TerrainParams& terrainParams() { return terrainParams_; }
        void regenerateTerrain();
        void placePlayerOnLand();
        // Mesh size: vertices per side, metres per vertex, height range, texture tiling
        int& terrainSize() { return terrainSize_; }
        float& terrainScale() { return terrainScale_; }
        float& heightScale() { return heightScale_; }
        float& textureTile() { return textureTile_; }
        FoliageParams& foliageParams() { return foliageParams_; }
        void replantTrees();
        int getTreeCount() const { return foliage_.treeCount(); }
        const Terrain& terrain() const { return terrain_; }
        const Village& village() const { return village_; }
        bool& villageLamps() { return villageLamps_; }
        float& lampIntensity() { return lampIntensity_; }
        void regenerateVillage();
        void teleportToVillage();

        // --- Maps: indexed by the value of isola::Map (the island presets, then the maps made of
        // loaded models: the Sponza palace and the old town) ---
        static int mapCount();
        static const char* mapName(int map);
        int currentMap() const { return map_; }
        // On a map made of loaded models rather than a generated island
        bool inScene() const { return scene_ != nullptr; }
        bool inSponza() const;
        bool inTown() const;
        // Switch map (an island preset regenerates the island; the others load on first use). False on failure.
        bool selectMap(int map);
        // Switch on the next frame, with a loading message (for the GUI)
        void requestMap(int map) { pendingMap_ = map; }
        // The current model map; only valid while inScene()
        const StaticScene& scene() const { return *scene_; }
        const StaticModel& sponza() const { return sponza_; }
        const Town& town() const { return town_; }
        float& sponzaIndirect() { return sponzaIndirect_; }
        bool& sponzaAutoExposure() { return sponzaAutoExposure_; }
        float sponzaExposure() const { return sponzaExposure_; }

        // Saves the next finished frame (without the menus) as a 24-bit BMP
        void requestScreenshot(const std::string& file) { pendingScreenshot_ = file; }

        // --- Player ---
        void teleportToSpawn();
        void teleport(const glm::vec3& eye, float yaw, float pitch);
        float groundHeight(float x, float z, float feetY) const;
        const glm::vec3& getPlayerPos() const { return cameraPos_; }
        float getYaw() const { return yaw_; }
        float getPitch() const { return pitch_; }
        bool isSwimming() const { return swimming_; }
        bool isUnderwater() const { return underwater_; }
        float getOxygen() const { return oxygen_; }

        // --- Graphics ---
        GraphicsSettings& graphics() { return graphics_; }
        void vsync(bool enabled);
        bool getVsyncEnabled() const { return vsyncEnabled_; }
        // Fullscreen on the primary monitor at its desktop resolution, or back to the window
        bool fullscreen() const { return fullscreen_; }
        void setFullscreen(bool on);
        // Switch at the start of the next frame (for the GUI, which is in the middle of drawing one)
        void requestFullscreen(bool on) { pendingFullscreen_ = on ? 1 : 0; }
        // GPU-aware quality: tier per GPU (benchmarked once, cached in graphics.cfg), adjusted at runtime
        const GpuInfo& gpu() const { return gpu_; }
        void applyTier(int tier, const char* reason = nullptr);
        void requestBenchmark() { needBenchmark_ = true; }
        const std::string& lastQualityChange() const { return tierReason_; }
        int benchmarkTier() const { return benchTier_; }
        const GpuTimers& gpuTimers() const { return gpuTimers_; }
        float renderScale() const { return post_.scale(); }
        int terrainTriangles() const { return terrain_.lastDrawnTriangles(); }
        int treesDrawn() const { return foliage_.lastDrawnMeshTrees(); }
        int impostorsDrawn() const { return foliage_.lastDrawnImpostors(); }

        // --- UI ---
        bool isGuiVisible() const { return guiVisible_; }
        void setGuiVisible(bool v);
        bool hudEnabled() const { return hud_; }
        const std::string& title() const { return title_; }
        AudioSettings& audio() { return audio_; }

        // --- Pause menu (Esc) ---
        // While paused the player and the world's clock stand still; the scene keeps being drawn
        bool pauseMenuEnabled() const { return pauseMenu_; }
        bool paused() const { return pauseScreen_ != PauseScreen::None; }
        PauseScreen pauseScreen() const { return pauseScreen_; }
        // Frees / captures the mouse and hides the Tab panel
        void setPauseScreen(PauseScreen screen);
        // Esc: open the menu, go back one screen, or resume from the first one
        void pauseBack();

    private:
        // The player moves like a person (metres, seconds): a brisk walk, a run, and a jump that
        // lifts the body about half a metre
        static constexpr float kWalkSpeed = 3.8f;
        static constexpr float kSprintSpeed = 7.0f;
        static constexpr float kJumpVelocity = 3.6f;
        static constexpr float kGravity = 12.5f;

        // Input
        static void cursorPosCallbackStatic(GLFWwindow*, double xpos, double ypos);
        static void keyCallbackStatic(GLFWwindow*, int key, int scancode, int action, int mods);
        void cursorPosCallback(double xpos, double ypos);
        void keyCallback(int key, int scancode, int action, int mods);
        void updateMovement(float dt);
        void updateSceneMovement(float dt);
        // Turns velocity_ towards what WASD / Shift ask for: quickly on the ground, barely in the air
        void steer(float dt, const glm::vec3& forward, const glm::vec3& right, float speedScale, bool grounded);
        // After moving and colliding: speed a wall or a trunk took away is gone
        void absorbCollision(const glm::vec3& before, float dt);
        // Touching down at fallSpeed (m/s): the knees give
        void land(float fallSpeed);
        // Head bob in step with the stride, and the landing dip
        void updateViewMotion(float dt, const glm::vec3& right, bool grounded);
        // Standing still (after a teleport)
        void resetMotion();
        // What a footstep lands on here
        Surface surfaceUnderFeet() const;
        // Once a frame: volumes, the listener, and the wind and sea around the player
        void updateAudio(float dt);
        // Direction and distance of the nearest sea water
        void findShore();
        static EngineCore* s_instance_;  // for the GLFW callbacks

        // Rendering
        void setupSamplerUnits();
        void setPerFrameUniforms(GLuint prog, const glm::vec3& lightDir, const glm::vec3& lightCol, const glm::vec3& uwColor);
        void gatherLights(const glm::vec3& sunColor);
        void renderScene(const glm::mat4& view, const glm::mat4& proj, const glm::mat4& invView, const glm::mat4& invProj,
                         const glm::mat4& VP, const glm::vec3& lightDir, const glm::vec3& lightCol, const glm::vec3& uwColor,
                         GLuint outputFbo, int outW, int outH);
        // "Loading <map>" with a line of detail under it, shown at once (for slow loading steps)
        void showLoading(int map, const std::string& detail);

        // GPU profile / auto quality
        void runGpuBenchmark();
        void refreshPrograms();
        void applyTextureQuality();
        void updateQualityGovernor(float dt);
        void writeGpuReport();

        // Configuration
        ResourcePaths paths_;
        bool quitOnEscape_ = true, settingsPanel_ = true, hud_ = true, pauseMenu_ = true;
        std::string title_;
        PauseScreen pauseScreen_ = PauseScreen::None;
        PauseScreen mapParent_ = PauseScreen::Main;  // where the Map screen was opened from
        AudioSettings audio_;

        // Window / loop
        GLFWwindow* window_ = nullptr;
        bool vsyncEnabled_ = true;
        bool fullscreen_ = false;
        int pendingFullscreen_ = -1;                                                // 0 / 1: requested mode
        int windowedX_ = 80, windowedY_ = 80, windowedW_ = 1280, windowedH_ = 720;  // the window to return to
        bool quit_ = false;
        std::exception_ptr callbackError_;  // thrown by a key callback, rethrown by run()
        bool cursorEnabled_ = false;
        Clock::time_point lastFrame_;
        float deltaTime_ = 0.0f;
        float fps_ = 0.0f;
        GUI* gui_ = nullptr;

        // Programs
        ShaderManager shaders_;
        GLuint shaderProgram_ = 0;  // flat terrain
        GLuint skyShader_ = 0, waterShader_ = 0, grassShader_ = 0, treeShader_ = 0;
        GLuint terrainShader_ = 0;  // chunked LOD terrain
        GLuint impostorShader_ = 0, treeBakeShader_ = 0, sunShadowShader_ = 0;
        GLuint villageShader_ = 0, villageShadowShader_ = 0;
        GLuint sponzaShader_ = 0, sponzaShadowShader_ = 0;

        // Subsystems
        Skybox sky_;
        SunShadow sunShadow_;
        PostProcess post_;
        GpuTimers gpuTimers_;
        Renderer renderer_;
        Terrain terrain_;
        Foliage foliage_;
        Village village_;
        StaticModel sponza_;
        Town town_;
        StaticScene* scene_ = nullptr;  // the model map the player is on: &sponza_, &town_, or none on an island
        GLuint noiseTex_ = 0, waterDetailTex_ = 0;
        double lastShadowBuild_ = -1.0;
        GraphicsSettings graphics_;

        // Camera / player
        Camera camera_;
        glm::vec3 cameraPos_{ 0.0f, 6.0f, 12.0f };
        float yaw_ = -90.0f, pitch_ = -15.0f;
        float mouseSensitivity_ = 0.12f;
        glm::vec2 velocity_{ 0.0f };        // horizontal speed (x, z), m/s
        float stride_ = 0.0f;               // gait phase in radians: one cycle is two steps
        float bob_ = 0.0f;                  // how much the head bobs (0 standing, 1 walking, more running)
        float dip_ = 0.0f, dipVel_ = 0.0f;  // landing: eye offset (m) and its speed, a damped spring
        glm::vec3 viewOffset_{ 0.0f };      // bob + dip, added to the eye for drawing only

        AudioSystem sound_;
        bool audioEnabled_ = true;
        int stepIndex_ = 0;                                    // which footfall of the gait cycle was last heard
        float strokeTimer_ = 0.0f;                             // seconds to the next swimming stroke
        float shoreTimer_ = 0.0f;                              // seconds to the next search for the shore
        glm::vec3 shoreDir_{ 0.0f }, shoreDirTarget_{ 0.0f };  // towards the nearest sea, shorter when it is all around
        float shoreNear_ = 0.0f, shoreNearTarget_ = 0.0f;      // 0 out of earshot .. 1 at the water
        double lastX_ = 0.0, lastY_ = 0.0;
        bool firstMouse_ = true;
        bool keys_[1024] = {};
        bool jumping_ = false;
        float jumpVel_ = 0.0f;
        bool swimming_ = false;
        bool underwater_ = false;
        float oxygen_ = 1.0f;    // 0..1, drains while the head is under water
        float swimTime_ = 0.0f;  // running time used for the waves

        // Island
        int terrainSize_ = 1024;
        float terrainScale_ = 1.2f;
        float heightScale_ = 100.0f;
        float textureTile_ = 22.0f;
        TerrainParams terrainParams_;
        FoliageParams foliageParams_;
        bool villageLamps_ = true;
        float lampIntensity_ = 1.0f;

        // Maps
        std::string pendingScreenshot_;
        void writeScreenshot(int width, int height);
        int map_ = 0, pendingMap_ = -1;
        float sponzaIndirect_ = 1.0f;
        bool sponzaAutoExposure_ = true;
        float sponzaExposure_ = 1.0f;
        bool snapExposure_ = true;  // jump straight to the target exposure (after teleporting)

        // Sky / sun / clouds
        std::string panoramaPath_;
        bool sunFromSky_ = true, fogFromSky_ = true;
        float sunElevation_ = 40.0f, sunAzimuth_ = 35.0f, sunIntensity_ = 1.0f;
        glm::vec3 sunTint_{ 1.0f, 0.96f, 0.88f };
        bool cloudEnabled_ = true;
        float cloudSpeed_ = 0.02f, cloudScale_ = 1.0f, cloudOpacity_ = 0.55f;

        // GPU profile / auto quality
        GpuInfo gpu_;
        bool needBenchmark_ = false, tierFromCache_ = false;
        int benchTier_ = 3;  // highest tier the benchmark allowed
        float overBudgetTime_ = 0.0f, underBudgetTime_ = 0.0f;
        std::string tierReason_;
        std::vector<BenchmarkSample> benchSamples_;

        // Point lights this frame (outdoor ones first), uploaded to every scene shader
        int numPointLights_ = 0, numOutdoorLights_ = 0;
        float daylight_ = 1.0f;
        glm::vec4 pointLightPos_[16], pointLightColor_[16];

        // GUI state
        bool guiVisible_ = false;
    };

}  // namespace isola::detail
